#include "graphics/host_gpu/renderer/cache/sparseAddressTable.h"

#include "common/assert.h"
#include "graphics/host_gpu/graphicContext.h"
#include "graphics/host_gpu/renderer/cache/streamBuffer.h"
#include "graphics/host_gpu/renderer/commandScheduler.h"

#include <vk_mem_alloc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string_view>
#include <utility>
#include <vector>

namespace Libs::Graphics::SparseAddressTable {

namespace {

bool Requested() {
	static const bool enabled = [] {
		const char* value = std::getenv("KYTY_SPARSE_ADDRESS_TABLE");
		return value && std::string_view(value) == "1";
	}();
	return enabled;
}

struct NewPage {
	uint64_t offset;
	uint64_t clear_bytes;
};

class PacketPages {
  public:
	PacketPages(uint64_t bytes, uint64_t alignment) : size(bytes), page_size(alignment) {
		if (!bytes || !alignment || bytes % 4 || alignment % 4) {
			std::abort();
		}
		allocated.resize(1 + (bytes - 1) / alignment);
	}

	[[nodiscard]] bool Reserve(uint64_t tick, uint64_t offset, uint64_t length) {
		if (offset > size || length > size - offset) {
			return false;
		}
		if (!length) {
			return true;
		}
		std::lock_guard guard(lock);
		if (tick <= last_submission || tick < last_reservation) {
			return false;
		}
		last_reservation = tick;
		const auto last_page = (offset + length - 1) / page_size;
		for (auto page = offset / page_size; page <= last_page; ++page) {
			if (allocated[page]) {
				continue;
			}
			const auto start = page * page_size;
			pending[tick].push_back({start, std::min(page_size, size - start)});
			allocated[page] = true;
		}
		return true;
	}

	[[nodiscard]] bool Take(uint64_t tick, std::vector<NewPage>& result) {
		std::lock_guard guard(lock);
		if (tick <= last_submission || (!pending.empty() && pending.begin()->first < tick)) {
			return false;
		}
		last_submission = tick;
		auto node = pending.extract(tick);
		result.clear();
		if (!node.empty()) {
			result = std::move(node.mapped());
		}
		return true;
	}

  private:
	const uint64_t size;
	const uint64_t page_size;
	std::mutex lock;
	std::vector<bool> allocated;
	std::map<uint64_t, std::vector<NewPage>> pending;
	uint64_t last_reservation{};
	uint64_t last_submission{};
};

class Backing {
  public:
	static std::unique_ptr<Backing> Create(GraphicContext& graphics, uint64_t bytes,
										   vk::BufferUsageFlags usage) {
		if (!Supported(graphics)) {
			return {};
		}
		vk::BufferCreateInfo info{};
		info.flags = vk::BufferCreateFlagBits::eSparseBinding | vk::BufferCreateFlagBits::eSparseResidency;
		info.size = bytes;
		info.usage = usage | vk::BufferUsageFlagBits::eShaderDeviceAddress;
		vk::Buffer handle;
		if (graphics.device.createBuffer(&info, nullptr, &handle) != vk::Result::eSuccess) {
			return {};
		}
		const auto req = graphics.device.getBufferMemoryRequirements(handle);
		const auto props = graphics.physical_device.getMemoryProperties();
		bool local = false;
		for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
			if ((req.memoryTypeBits & (1u << i)) &&
				bool(props.memoryTypes[i].propertyFlags & vk::MemoryPropertyFlagBits::eDeviceLocal)) {
				local = true;
			}
		}
		if (!req.alignment || !local || req.size < bytes || req.size % req.alignment) {
			graphics.device.destroyBuffer(handle);
			return {};
		}
		auto state = std::unique_ptr<Backing>(new Backing(graphics, handle, bytes, req));
		vk::SemaphoreTypeCreateInfo type{};
		type.semaphoreType = vk::SemaphoreType::eTimeline;
		vk::SemaphoreCreateInfo semaphore{};
		semaphore.pNext = &type;
		vk::CommandPoolCreateInfo pool{};
		pool.queueFamilyIndex = graphics.queue_family;
		pool.flags = vk::CommandPoolCreateFlagBits::eTransient;
		if (graphics.device.createSemaphore(&semaphore, nullptr, &state->ready) != vk::Result::eSuccess ||
			graphics.device.createCommandPool(&pool, nullptr, &state->pool) != vk::Result::eSuccess ||
			!state->GrowSlab()) {
			return {};
		}
		return state;
	}

	~Backing() {
		if (pool) {
			graphics.device.destroyCommandPool(pool);
		}
		if (ready) {
			graphics.device.destroySemaphore(ready);
		}
		if (owns_buffer) {
			graphics.device.destroyBuffer(table);
		}
		for (const auto& slab : slabs) {
			vmaFreeMemory(graphics.allocator, slab.allocation);
		}
	}

	void QueueGrowth(const std::vector<NewPage>& growth, vk::Semaphore master, uint64_t previous_tick,
					 uint64_t tick) {
		if (growth.empty()) {
			return;
		}
		auto& api = VULKAN_HPP_DEFAULT_DISPATCHER;
		uint64_t reached{};
		VkCheck(api.vkGetSemaphoreCounterValue(graphics.device, master, &reached),
				"read sparse retirement tick");
		while (!clears.empty() && clears.front().first <= reached) {
			api.vkFreeCommandBuffers(graphics.device, pool, 1, &clears.front().second);
			clears.pop_front();
		}
		std::vector<VkSparseMemoryBind> bindings;
		bindings.reserve(growth.size());
		for (const auto& page : growth) {
			if (slabs.back().next == slabs.back().bytes && !GrowSlab()) {
				EXIT("sparse table backing exhausted\n");
			}
			auto& slab = slabs.back();
			bindings.push_back(
				{page.offset, requirements.alignment, slab.info.deviceMemory, slab.info.offset + slab.next, 0});
			slab.next += requirements.alignment;
		}
		VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
		allocation.commandPool = static_cast<VkCommandPool>(pool);
		allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		allocation.commandBufferCount = 1;
		VkCommandBuffer clear{};
		VkCheck(api.vkAllocateCommandBuffers(graphics.device, &allocation, &clear),
				"allocate sparse init commands");
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		VkCheck(api.vkBeginCommandBuffer(clear, &begin), "begin sparse init");
		for (const auto& page : growth) {
			api.vkCmdFillBuffer(clear, table, page.offset, page.clear_bytes, 0);
		}
		VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		api.vkCmdPipelineBarrier(clear, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
								 1, &barrier, 0, nullptr, 0, nullptr);
		VkCheck(api.vkEndCommandBuffer(clear), "end sparse init");
		const VkSemaphore prior = master;
		const VkSemaphore signal = ready;
		VkSparseBufferMemoryBindInfo range{table, static_cast<uint32_t>(bindings.size()), bindings.data()};
		VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
		timeline.waitSemaphoreValueCount = previous_tick ? 1u : 0u;
		timeline.pWaitSemaphoreValues = &previous_tick;
		timeline.signalSemaphoreValueCount = 1;
		timeline.pSignalSemaphoreValues = &tick;
		VkBindSparseInfo bind{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO, &timeline};
		bind.bufferBindCount = 1;
		bind.pBufferBinds = &range;
		bind.waitSemaphoreCount = timeline.waitSemaphoreValueCount;
		bind.pWaitSemaphores = &prior;
		bind.signalSemaphoreCount = 1;
		bind.pSignalSemaphores = &signal;
		VkCheck(api.vkQueueBindSparse(graphics.queue, 1, &bind, VK_NULL_HANDLE), "bind sparse pages");
		timeline.waitSemaphoreValueCount = 1;
		timeline.pWaitSemaphoreValues = &tick;
		timeline.signalSemaphoreValueCount = 0;
		VkSubmitInfo init{VK_STRUCTURE_TYPE_SUBMIT_INFO, &timeline};
		const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		init.waitSemaphoreCount = 1;
		init.pWaitSemaphores = &signal;
		init.pWaitDstStageMask = &stage;
		init.commandBufferCount = 1;
		init.pCommandBuffers = &clear;
		VkCheck(api.vkQueueSubmit(graphics.queue, 1, &init, VK_NULL_HANDLE), "clear sparse pages");
		clears.emplace_back(tick, clear);
		for (const auto& binding : bindings) {
			bound_offsets.push_back(binding.resourceOffset);
		}
		std::fprintf(stderr, "[kyty-sparse-table] tick=%llu added=%zu pages=%zu backing=%llu\n",
					 static_cast<unsigned long long>(tick), growth.size(), bound_offsets.size(),
					 static_cast<unsigned long long>(backing_bytes));
	}

	void Unbind() {
		if (bound_offsets.empty()) {
			return;
		}
		auto& api = VULKAN_HPP_DEFAULT_DISPATCHER;
		std::vector<VkSparseMemoryBind> bindings;
		bindings.reserve(bound_offsets.size());
		for (const auto offset : bound_offsets) {
			bindings.push_back({offset, requirements.alignment, VK_NULL_HANDLE, 0, 0});
		}
		VkSparseBufferMemoryBindInfo range{table, static_cast<uint32_t>(bindings.size()), bindings.data()};
		VkBindSparseInfo bind{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO};
		bind.bufferBindCount = 1;
		bind.pBufferBinds = &range;
		VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
		VkFence fence{};
		VkCheck(api.vkCreateFence(graphics.device, &info, nullptr, &fence), "create sparse shutdown fence");
		{
			Common::LockGuard guard(graphics.queue_mutex);
			VkCheck(api.vkQueueBindSparse(graphics.queue, 1, &bind, fence), "unbind sparse table");
		}
		VkCheck(api.vkWaitForFences(graphics.device, 1, &fence, VK_TRUE, UINT64_MAX), "wait for sparse unbind");
		api.vkDestroyFence(graphics.device, fence, nullptr);
	}

	vk::Buffer table;
	PacketPages pages;
	bool owns_buffer = true;

  private:
	struct Slab {
		VmaAllocation allocation{};
		VmaAllocationInfo info{};
		uint64_t next{};
		uint64_t bytes{};
	};
	Backing(GraphicContext& context, vk::Buffer handle, uint64_t bytes, vk::MemoryRequirements req)
		: table(handle), pages(bytes, req.alignment), graphics(context), requirements(req) {}

	static void VkCheck(VkResult result, const char* operation) {
		RequireVulkanSuccess(static_cast<vk::Result>(result), operation);
	}

	bool GrowSlab() {
		if (backing_bytes >= requirements.size) {
			return false;
		}
		const auto bytes = std::min<uint64_t>(16 * requirements.alignment, requirements.size - backing_bytes);
		VkMemoryRequirements request{bytes, requirements.alignment, requirements.memoryTypeBits};
		VmaAllocationCreateInfo ci{};
		ci.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
		ci.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
		Slab slab{};
		slab.bytes = bytes;
		if (vmaAllocateMemory(graphics.allocator, &request, &ci, &slab.allocation, &slab.info) != VK_SUCCESS) {
			return false;
		}
		slabs.push_back(slab);
		backing_bytes += bytes;
		return true;
	}

	GraphicContext& graphics;
	vk::MemoryRequirements requirements;
	vk::CommandPool pool;
	vk::Semaphore ready;
	std::vector<Slab> slabs;
	std::deque<std::pair<uint64_t, VkCommandBuffer>> clears;
	std::vector<VkDeviceSize> bound_offsets;
	uint64_t backing_bytes{};
};

std::shared_mutex registry_lock;
std::map<CommandScheduler*, std::unique_ptr<Backing>> tables;

} // namespace

bool Supported(const GraphicContext& graphics) {
	if (!Requested()) {
		return false;
	}
	const auto features = graphics.physical_device.getFeatures();
	if (!features.sparseBinding || !features.sparseResidencyBuffer ||
		!graphics.physical_device_properties.sparseProperties.residencyNonResidentStrict) {
		return false;
	}
	uint32_t count = 0;
	graphics.physical_device.getQueueFamilyProperties(&count, nullptr);
	std::vector<vk::QueueFamilyProperties> families(count);
	graphics.physical_device.getQueueFamilyProperties(&count, families.data());
	return graphics.queue_family < count &&
		   bool(families[graphics.queue_family].queueFlags & vk::QueueFlagBits::eSparseBinding);
}

Buffer Create(GraphicContext& graphics, CommandScheduler& scheduler, uint64_t size,
			  vk::BufferUsageFlags usage) {
	auto backing = Backing::Create(graphics, size, usage);
	if (backing) {
		const auto handle = backing->table;
		const vk::BufferDeviceAddressInfo info{.buffer = handle};
		const auto address = graphics.device.getBufferAddress(info);
		if (address) {
			std::unique_lock guard(registry_lock);
			EXIT_IF(tables.contains(&scheduler));
			auto& entry = tables[&scheduler] = std::move(backing);
			entry->owns_buffer = false;
			std::fprintf(stderr, "[kyty-sparse-table] active logical=%llu\n",
						 static_cast<unsigned long long>(size));
			return Buffer(graphics, scheduler, 0, size, handle, address);
		}
	}
	if (Requested()) {
		std::fprintf(stderr, "[kyty-sparse-table] dense fallback\n");
	}
	return Buffer(graphics, scheduler, MemoryUsage::DeviceLocal, 0, usage, size);
}

bool Reserve(CommandScheduler& scheduler, uint64_t offset, uint64_t size) {
	if (!Requested()) {
		return false;
	}
	std::shared_lock guard(registry_lock);
	auto table = tables.find(&scheduler);
	if (table == tables.end()) {
		return false;
	}
	EXIT_IF(!table->second->pages.Reserve(scheduler.CurrentTick(), offset, size));
	return true;
}

void BeforeSubmit(CommandScheduler& scheduler, vk::Semaphore master, uint64_t previous, uint64_t tick) {
	if (!Requested()) {
		return;
	}
	std::shared_lock guard(registry_lock);
	auto table = tables.find(&scheduler);
	if (table == tables.end()) {
		return;
	}
	std::vector<NewPage> growth;
	EXIT_IF(!table->second->pages.Take(tick, growth));
	table->second->QueueGrowth(growth, master, previous, tick);
}

void Close(CommandScheduler& scheduler) {
	if (!Requested()) {
		return;
	}
	std::unique_ptr<Backing> state;
	{
		std::unique_lock guard(registry_lock);
		auto node = tables.extract(&scheduler);
		if (node.empty()) {
			return;
		}
		state = std::move(node.mapped());
	}
	state->Unbind();
}

} // namespace Libs::Graphics::SparseAddressTable
