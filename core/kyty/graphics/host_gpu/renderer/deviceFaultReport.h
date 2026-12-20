#pragma once

#include "graphics/host_gpu/vulkanCommon.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <new>

namespace Libs::Graphics::DeviceFault {

inline bool Requested() {
	static const bool requested = [] {
		const char* value = std::getenv("KYTY_DEVICE_FAULT_REPORT");
		return value != nullptr && std::strcmp(value, "1") == 0;
	}();
	return requested;
}

inline bool BinaryRequested() {
	const char* value = std::getenv("KYTY_DEVICE_FAULT_BINARY");
	return value != nullptr && std::strcmp(value, "1") == 0;
}

inline void Write(VkDevice device, PFN_vkGetDeviceFaultInfoEXT query, std::FILE* output,
				  const std::filesystem::path& binary_path = {}) {
	VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
	const auto count_status = query(device, &counts, nullptr);
	if (count_status != VK_SUCCESS) {
		std::fprintf(output, "[kyty-device-fault] counts_result=%d\n", static_cast<int>(count_status));
		return;
	}
	std::array<VkDeviceFaultAddressInfoEXT, 32> addresses{};
	std::array<VkDeviceFaultVendorInfoEXT, 16> vendor{};
	const auto available_addresses = counts.addressInfoCount;
	const auto available_vendor = counts.vendorInfoCount;
	const auto available_binary = counts.vendorBinarySize;
	constexpr VkDeviceSize max_dump = 16 * 1024 * 1024;
	std::unique_ptr<char[]> binary;
	if (!binary_path.empty() && available_binary != 0 && available_binary <= max_dump) {
		binary.reset(new (std::nothrow) char[static_cast<size_t>(available_binary)]);
		if (!binary) {
			std::fprintf(output, "[kyty-device-fault] binary_allocation_failed bytes=%" PRIu64 "\n",
						 available_binary);
		}
	}
	counts.addressInfoCount = std::min<uint32_t>(available_addresses, addresses.size());
	counts.vendorInfoCount = std::min<uint32_t>(available_vendor, vendor.size());
	counts.vendorBinarySize = binary ? available_binary : 0;

	VkDeviceFaultInfoEXT fault{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
	fault.pAddressInfos = counts.addressInfoCount != 0 ? addresses.data() : nullptr;
	fault.pVendorInfos = counts.vendorInfoCount != 0 ? vendor.data() : nullptr;
	fault.pVendorBinaryData = binary.get();
	const auto status = query(device, &counts, &fault);
	std::fprintf(output, "[kyty-device-fault] result=%d address_records=%u/%u vendor_records=%u/%u\n",
				 static_cast<int>(status), counts.addressInfoCount, available_addresses, counts.vendorInfoCount,
				 available_vendor);
	if (status != VK_SUCCESS && status != VK_INCOMPLETE) {
		return;
	}

	std::fprintf(output, "[kyty-device-fault] description=%.*s\n", static_cast<int>(sizeof(fault.description)),
				 fault.description);
	for (uint32_t i = 0; i < std::min<uint32_t>(counts.addressInfoCount, addresses.size()); ++i) {
		const auto& entry = addresses[i];
		std::fprintf(output,
					 "[kyty-device-fault] address_type=%d address=0x%" PRIx64 " precision=0x%" PRIx64 "\n",
					 static_cast<int>(entry.addressType), entry.reportedAddress, entry.addressPrecision);
	}
	for (uint32_t i = 0; i < std::min<uint32_t>(counts.vendorInfoCount, vendor.size()); ++i) {
		const auto& entry = vendor[i];
		std::fprintf(output,
					 "[kyty-device-fault] vendor_code=0x%" PRIx64 " data=0x%" PRIx64 " description=%.*s\n",
					 entry.vendorFaultCode, entry.vendorFaultData, static_cast<int>(sizeof(entry.description)),
					 entry.description);
	}
	if (!binary_path.empty()) {
		const auto returned = counts.vendorBinarySize;
		const auto valid = binary && returned != 0 && returned == available_binary;
		bool saved = false;
		if (valid) {
			std::ofstream stream(binary_path, std::ios::binary);
			stream.write(binary.get(), static_cast<std::streamsize>(returned));
			stream.close();
			saved = static_cast<bool>(stream);
		}
		std::fprintf(output, "[kyty-device-fault] binary=%s available=%" PRIu64 " returned=%" PRIu64 "\n",
					 saved ? "saved" : "unavailable", available_binary, returned);
	}
}

inline void Capture(VkDevice device, PFN_vkGetDeviceFaultInfoEXT query) {
	if (!Requested() || query == nullptr) {
		return;
	}
	static std::mutex mutex;
	static bool captured = false;
	const std::scoped_lock lock(mutex);
	if (captured) {
		return;
	}
	captured = true;
	std::filesystem::path dump;
	if (BinaryRequested()) {
		if (const char* root = std::getenv("KYTY_RUNTIME_LOG_ROOT"); root != nullptr && *root != '\0') {
			dump = std::filesystem::path(root) / "device-fault-vendor.bin";
		}
	}
	Write(device, query, stderr, dump);
	std::fflush(stderr);
}

inline void Report(vk::Device device, vk::Result status) {
	if (status == vk::Result::eErrorDeviceLost && Requested()) {
		Capture(device,
				reinterpret_cast<PFN_vkGetDeviceFaultInfoEXT>(device.getProcAddr("vkGetDeviceFaultInfoEXT")));
	}
}

} // namespace Libs::Graphics::DeviceFault
