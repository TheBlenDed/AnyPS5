#include "graphics/host_gpu/renderer/image/textureCommon.h"

#include "common/assert.h"
#include "common/logging/log.h"
#include "graphics/guest_gpu/gpu_defs.h"
#include "graphics/guest_gpu/gpu_format.h"
#include "graphics/host_gpu/graphicContext.h"
#include "graphics/host_gpu/vulkanCommon.h"
#include "graphics/shader/shader.h"

#include <algorithm>
#include <array>
#include <atomic>

namespace Libs::Graphics {
namespace {

constexpr Prospero::ColorComponentMapping kRenderTargetColorMappings[4][4] = {
    {Prospero::ColorMappingRgba, Prospero::ColorMappingRgba, Prospero::ColorMappingRgba,
     Prospero::ColorMappingRgba},
    {Prospero::ColorMappingGr, Prospero::ColorMappingRabg, Prospero::ColorMappingRgab,
     Prospero::ColorMappingBgra},
    {Prospero::ColorMappingBgra, Prospero::ColorMappingGr, Prospero::ColorMappingBgra,
     Prospero::ColorMappingAbgr},
    {Prospero::ColorMappingAgba, Prospero::ColorMappingArbg, Prospero::ColorMappingAgbr,
     Prospero::ColorMappingArgb},
};

struct HostFormatInfo {
	vk::Format                      format = vk::Format::eUndefined;
	Prospero::ColorComponentMapping host_to_storage;
};

HostFormatInfo ResolveHostFormat(Prospero::BufferFormat guest_format,
                                 Prospero::ChannelOrder order) {
	switch (guest_format) {
		case Prospero::BufferFormat::k10_11_11Float:
			return {vk::Format::eB10G11R11UfloatPack32, Prospero::ColorMappingBgra};
		case Prospero::BufferFormat::k2_10_10_10UNorm:
			return {vk::Format::eA2R10G10B10UnormPack32, Prospero::ColorMappingAbgr};
		default: break;
	}
	if (order == Prospero::ChannelOrder::kAlt) {
		switch (guest_format) {
			case Prospero::BufferFormat::k8_8_8_8UNorm:
				return {vk::Format::eB8G8R8A8Unorm, Prospero::ColorMappingBgra};
			case Prospero::BufferFormat::k8_8_8_8SNorm:
				return {vk::Format::eB8G8R8A8Snorm, Prospero::ColorMappingBgra};
			case Prospero::BufferFormat::k8_8_8_8Srgb:
				return {vk::Format::eB8G8R8A8Srgb, Prospero::ColorMappingBgra};
			case Prospero::BufferFormat::k10_10_10_2UNorm:
				return {vk::Format::eA2R10G10B10UnormPack32, Prospero::ColorMappingBgra};
			default: break;
		}
	}
	const auto format = VulkanFormat(guest_format);
	switch (guest_format) {
		case Prospero::BufferFormat::k5_5_5_1UNorm: return {format, Prospero::ColorMappingBgra};
		case Prospero::BufferFormat::k1_5_5_5UNorm:
		case Prospero::BufferFormat::k4_4_4_4UNorm: return {format, Prospero::ColorMappingAbgr};
		default: return {format, {}};
	}
}

constexpr size_t kRtLayoutCount = 32u;
constexpr size_t kRtTypeCount   = 8u;
constexpr size_t kRtOrderCount  = 4u;
constexpr size_t kSurfaceCount  = 256u;

[[gnu::noinline]] void WarnR4G4B4A4Fallback() {
	static std::atomic_bool warned = false;
	if (!warned.exchange(true, std::memory_order_relaxed)) {
		Log::WriteToConsoleAndLog("Warning: rendering 4_4_4_4 targets as 5_5_5_1.\n");
	}
}

[[gnu::noinline]] [[noreturn]] void FailUnsupportedRenderTargetFormat(Prospero::ChannelLayout layout,
                                                                      Prospero::ChannelType   type,
                                                                      Prospero::ChannelOrder  order) {
	EXIT("unsupported render-target format combination: layout=%u type=%u order=%u\n",
	     static_cast<uint32_t>(layout), static_cast<uint32_t>(type), static_cast<uint32_t>(order));
}

[[gnu::noinline]] [[noreturn]] void FailUnknownSwizzle(uint32_t swizzle) {
	for (uint32_t component = 0; component < 4u; ++component) {
		const auto selector = GetDstSel(swizzle, component);
		if ((selector & 6u) == 2u) {
			EXIT("unknown swizzle: %u\n", static_cast<uint32_t>(selector));
		}
	}
	EXIT("unknown swizzle: %u\n", 0u);
}

[[gnu::noinline]] [[noreturn]] void FailUnknownSurfaceFormat(Prospero::BufferFormat format) {
	EXIT("unknown format: fmt = %u\n", static_cast<uint32_t>(format));
}

[[gnu::noinline]] std::array<RenderTargetFormatInfo, kRtLayoutCount * kRtTypeCount * kRtOrderCount>
BuildRenderTargetFormatTable() {
	std::array<RenderTargetFormatInfo, kRtLayoutCount * kRtTypeCount * kRtOrderCount> table {};
	for (size_t layout = 0; layout < kRtLayoutCount; ++layout) {
		for (size_t type = 0; type < kRtTypeCount; ++type) {
			const auto encoding = Prospero::ResolveRenderTargetFormat(
			    static_cast<Prospero::ChannelLayout>(layout),
			    static_cast<Prospero::ChannelType>(type));
			if (encoding.buffer_format == Prospero::BufferFormat::kInvalid) {
				continue;
			}
			const auto backing_format =
			    encoding.buffer_format == Prospero::BufferFormat::k11_11_10UNorm
			        ? Prospero::RemapTextureFormat(encoding.buffer_format)
			        : encoding.buffer_format;
			const auto bytes = Prospero::RenderTargetBytesPerElement(encoding.buffer_format);
			if (bytes == 0) {
				continue;
			}
			for (size_t order = 0; order < kRtOrderCount; ++order) {
				const auto ch_order = static_cast<Prospero::ChannelOrder>(order);
				if (!encoding.SupportsOrder(ch_order)) {
					continue;
				}
				const auto host_format = ResolveHostFormat(backing_format, ch_order);
				if (host_format.format == vk::Format::eUndefined) {
					continue;
				}
				const auto order_mapping =
				    kRenderTargetColorMappings[order][encoding.components - 1u];
				table[(layout << 5u) | (type << 2u) | order] = {
				    host_format.format, bytes, host_format.host_to_storage.Then(order_mapping),
				    encoding.buffer_format};
			}
		}
	}
	return table;
}

const auto& GetRenderTargetFormatTable() {
	static const auto table = BuildRenderTargetFormatTable();
	return table;
}

[[gnu::noinline]] std::array<SurfaceFormatInfo, kSurfaceCount> BuildSurfaceFormatTable() {
	std::array<SurfaceFormatInfo, kSurfaceCount> table {};
	for (size_t i = 0; i < kSurfaceCount; ++i) {
		const auto format         = static_cast<Prospero::BufferFormat>(i);
		const auto backing_format = Prospero::RemapTextureFormat(format);
		const auto host_format    = ResolveHostFormat(backing_format, Prospero::ChannelOrder::kStandard);
		if (host_format.format == vk::Format::eUndefined) {
			table[i] = {vk::Format::eUndefined, Prospero::BufferFormat::kInvalid, {}};
			continue;
		}
		const auto conversion_format =
		    backing_format != format ? format : Prospero::BufferFormat::kInvalid;
		table[i] = {host_format.format, conversion_format, host_format.host_to_storage};
	}
	return table;
}

const auto& GetSurfaceFormatTable() {
	static const auto table = BuildSurfaceFormatTable();
	return table;
}

}

RenderTargetFormatInfo TextureGetRenderTargetFormat(const GraphicContext&   graphics,
                                                    Prospero::ChannelLayout layout,
                                                    Prospero::ChannelType   type,
                                                    Prospero::ChannelOrder  order) {
	if (layout == Prospero::ChannelLayout::k4_4_4_4 && !graphics.r4g4b4a4_render_targets) [[unlikely]] {
		WarnR4G4B4A4Fallback();
		layout = Prospero::ChannelLayout::k5_5_5_1;
	}
	const auto l = static_cast<uint32_t>(layout);
	const auto t = static_cast<uint32_t>(type);
	const auto o = static_cast<uint32_t>(order);
	if (l < kRtLayoutCount && t < kRtTypeCount && o < kRtOrderCount) [[likely]] {
		const auto& entry = GetRenderTargetFormatTable()[(l << 5u) | (t << 2u) | o];
		if (entry.format != vk::Format::eUndefined) [[likely]] {
			return entry;
		}
	}
	FailUnsupportedRenderTargetFormat(layout, type, order);
}

vk::ComponentMapping TextureGetComponentMapping(uint32_t                        swizzle,
                                                Prospero::ColorComponentMapping host_to_storage) {
	const uint32_t s0 = GetDstSel(swizzle, 0);
	const uint32_t s1 = GetDstSel(swizzle, 1);
	const uint32_t s2 = GetDstSel(swizzle, 2);
	const uint32_t s3 = GetDstSel(swizzle, 3);
	if ((((s0 & 6u) == 2u) | ((s1 & 6u) == 2u) | ((s2 & 6u) == 2u) | ((s3 & 6u) == 2u)) != 0u)
	    [[unlikely]] {
		FailUnknownSwizzle(swizzle);
	}
	if (host_to_storage.IsIdentity()) [[likely]] {
		constexpr std::array<vk::ComponentSwizzle, 8> kIdentitySwizzle {
		    vk::ComponentSwizzle::eZero,     vk::ComponentSwizzle::eOne,
		    vk::ComponentSwizzle::eIdentity, vk::ComponentSwizzle::eIdentity,
		    vk::ComponentSwizzle::eR,        vk::ComponentSwizzle::eG,
		    vk::ComponentSwizzle::eB,        vk::ComponentSwizzle::eA};
		return {kIdentitySwizzle[s0], kIdentitySwizzle[s1], kIdentitySwizzle[s2],
		        kIdentitySwizzle[s3]};
	}
	constexpr std::array host_components {vk::ComponentSwizzle::eR, vk::ComponentSwizzle::eG,
	                                      vk::ComponentSwizzle::eB, vk::ComponentSwizzle::eA};
	std::array<vk::ComponentSwizzle, 8> lut {
	    vk::ComponentSwizzle::eZero, vk::ComponentSwizzle::eOne, {}, {}, {}, {}, {}, {}};
	for (uint32_t host_component = 0; host_component < 4u; ++host_component) {
		lut[4u + host_to_storage.Map(host_component)] = host_components[host_component];
	}
	return {lut[s0], lut[s1], lut[s2], lut[s3]};
}

SurfaceFormatInfo TextureGetSurfaceFormatInfo(Prospero::BufferFormat format) {
	const auto index = static_cast<uint32_t>(format);
	if (index < kSurfaceCount) [[likely]] {
		const auto& entry = GetSurfaceFormatTable()[index];
		if (entry.vk_format != vk::Format::eUndefined) [[likely]] {
			return entry;
		}
	}
	FailUnknownSurfaceFormat(format);
}

}
