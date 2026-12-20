#include "graphics/host_gpu/memoryTracker.h"

#include "common/alignment.h"
#include "common/assert.h"
#include "graphics/host_gpu/trackerTrace.h"

namespace Libs::Graphics {

static_assert(std::atomic<void*>::is_always_lock_free);

#if defined(ANYPS5_KYTY_DLL)
thread_local std::vector<MemoryTracker::DeferredProtect> MemoryTracker::s_deferred;
#endif

MemoryTracker::MemoryTracker(PageManager& page_manager): m_page_manager(page_manager) {
#if defined(ANYPS5_KYTY_TRACKER_TRACE)
	TrackerTrace::Call trace(TrackerTrace::Op::TrackerCreate, reinterpret_cast<uintptr_t>(this));
#endif
}

#if defined(ANYPS5_KYTY_TRACKER_TRACE)
MemoryTracker::~MemoryTracker() {
	TrackerTrace::Call trace(TrackerTrace::Op::TrackerDestroy, reinterpret_cast<uintptr_t>(this));
	if (trace.Active()) {
		uint64_t digest = 0x6A09E667F3BCC908ull;
		for (const auto& manager: m_region_storage) {
			Common::ScopedLock lock(manager->lock);
			digest = (digest ^ manager->TraceDigest()) * 0x100000001B3ull;
		}
		trace.Result(digest, m_region_storage.size());
	}
	m_region_storage.clear();
}
#else
MemoryTracker::~MemoryTracker() = default;
#endif

#if KYTY_BUILD == KYTY_BUILD_DEBUG
void MemoryTracker::ValidateGpuDirtyPages(const RangeSet& dirty, uint64_t vaddr, uint64_t size,
                                          const char* operation) const noexcept {
	if (!GuestRange {vaddr, size}.Valid() || (vaddr & (TRACKER_PAGE_SIZE - 1)) != 0 ||
	    (size & (TRACKER_PAGE_SIZE - 1)) != 0) {
		EXIT("MemoryTracker: invalid dirty-page validation range\n");
	}
	for (auto page = vaddr; page < vaddr + size; page += TRACKER_PAGE_SIZE) {
		if (!dirty.Intersects(page, TRACKER_PAGE_SIZE)) {
			EXIT("MemoryTracker: GPU-dirty tracker page has no dirty bytes, operation=%s "
			     "addr=0x%016" PRIx64 "\n",
			     operation, page);
		}
	}
}

void MemoryTracker::ValidateGpuDirtyOwnership(const RangeSet& dirty, uint64_t vaddr, uint64_t size,
                                              const char* operation) {
	ValidateRange(vaddr, size);
	const auto begin = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
	const auto end   = Common::AlignUp(vaddr + size, TRACKER_PAGE_SIZE);
	for (auto page = begin; page < end; page += TRACKER_PAGE_SIZE) {
		const bool has_dirty_bytes = dirty.Intersects(page, TRACKER_PAGE_SIZE);
		if (IsRegionGpuModified(page, TRACKER_PAGE_SIZE) != has_dirty_bytes) {
			EXIT("MemoryTracker: tracker and byte ownership disagree, operation=%s "
			     "addr=0x%016" PRIx64 "\n",
			     operation, page);
		}
	}
}
#endif

void MemoryTracker::ValidateRange(uint64_t vaddr, uint64_t size) {
	if (!GuestRange {vaddr, size}.Valid()) {
		EXIT("invalid memory tracker range: addr=0x%016" PRIx64 " size=0x%016" PRIx64 "\n", vaddr, size);
	}
}

RegionManager* MemoryTracker::GetOrCreateRegion(uint64_t index) {
	if (auto* manager = m_regions[index].load(std::memory_order_acquire); manager != nullptr) {
		return manager;
	}
	std::lock_guard lock(m_region_mutex);
	if (auto* manager = m_regions[index].load(std::memory_order_acquire); manager != nullptr) {
		return manager;
	}
	auto  manager = std::make_unique<RegionManager>(m_page_manager, index * TRACKER_REGION_SIZE);
	auto* ptr     = manager.get();
	m_region_storage.push_back(std::move(manager));
	m_regions.Store(index, ptr, std::memory_order_release);
	return ptr;
}

bool MemoryTracker::IsRegionCpuModified(uint64_t vaddr, uint64_t size) {
	TrackerTrace::Call trace(TrackerTrace::Op::IsRegionCpuModified, vaddr, size);
	ValidateRange(vaddr, size);
	const auto last = (vaddr + size - 1) / TRACKER_REGION_SIZE;
	for (auto index = vaddr / TRACKER_REGION_SIZE; index <= last; index++) {
		const auto* manager = m_regions[index].load(std::memory_order_acquire);
		if (manager == nullptr) {
			trace.Result(true);
			return true;
		}
		const auto begin = std::max(vaddr, index * TRACKER_REGION_SIZE);
		const auto end   = std::min(vaddr + size, (index + 1) * TRACKER_REGION_SIZE);
		if (manager->IsModifiedUnlocked<DirtySource::Cpu>(begin - index * TRACKER_REGION_SIZE, end - begin)) {
			trace.Result(true);
			return true;
		}
	}
	trace.Result(false);
	return false;
}

bool MemoryTracker::IsRegionGpuModified(uint64_t vaddr, uint64_t size) {
	TrackerTrace::Call trace(TrackerTrace::Op::IsRegionGpuModified, vaddr, size);
	if (!MayBeGpuModified(vaddr, size)) {
		ValidateRange(vaddr, size);
		trace.Result(false);
		return false;
	}
	const bool result = Iterate<false>(vaddr, size, [](RegionManager* manager, uint64_t offset, uint64_t bytes) {
		return manager->IsModifiedUnlocked<DirtySource::Gpu>(offset, bytes);
	});
	trace.Result(result);
	return result;
}

void MemoryTracker::MarkRegionAsCpuModified(uint64_t vaddr, uint64_t size) {
	TrackerTrace::Call trace(TrackerTrace::Op::MarkRegionAsCpuModified, vaddr, size);
	Iterate<false>(vaddr, size, [](RegionManager* manager, uint64_t offset, uint64_t bytes) {
		Common::ScopedLock lock(manager->lock);
		manager->ChangeState<DirtySource::Cpu, true>(offset, bytes);
	});
}

void MemoryTracker::UnmarkRegionAsGpuModified(uint64_t vaddr, uint64_t size) {
	TrackerTrace::Call trace(TrackerTrace::Op::UnmarkRegionAsGpuModified, vaddr, size);
	Iterate<false>(vaddr, size, [](RegionManager* manager, uint64_t offset, uint64_t bytes) {
		Common::ScopedLock lock(manager->lock);
		manager->ChangeState<DirtySource::Gpu, false>(offset, bytes);
	});
}

void MemoryTracker::HandOverGpuToCpu(uint64_t gpu_vaddr, uint64_t gpu_size, uint64_t cpu_vaddr, uint64_t cpu_size) {
	ValidateRange(gpu_vaddr, gpu_size);
	ValidateRange(cpu_vaddr, cpu_size);
	const auto gpu_begin = Common::AlignDown(gpu_vaddr, TRACKER_PAGE_SIZE);
	const auto gpu_end   = Common::AlignUp(gpu_vaddr + gpu_size, TRACKER_PAGE_SIZE);
	const auto cpu_begin = Common::AlignDown(cpu_vaddr, TRACKER_PAGE_SIZE);
	const auto cpu_end   = Common::AlignUp(cpu_vaddr + cpu_size, TRACKER_PAGE_SIZE);
	if (cpu_begin < gpu_begin) {
		MarkRegionAsCpuModified(cpu_begin, std::min(cpu_end, gpu_begin) - cpu_begin);
	}
	const auto last_index = (gpu_end - 1) / TRACKER_REGION_SIZE;
	for (auto index = gpu_begin / TRACKER_REGION_SIZE; index <= last_index; index++) {
		auto* manager = m_regions[index].load(std::memory_order_acquire);
		if (manager == nullptr) continue;
		const auto region_base = index * TRACKER_REGION_SIZE;
		const auto chunk_begin = std::max(gpu_begin, region_base);
		const auto chunk_end   = std::min(gpu_end, region_base + TRACKER_REGION_SIZE);
		const auto ov_begin    = std::max(chunk_begin, cpu_begin);
		const auto ov_end      = std::min(chunk_end, cpu_end);
		Common::ScopedLock lock(manager->lock);
		if (ov_begin < ov_end) {
			manager->HandOverGpuToCpu(chunk_begin - region_base, chunk_end - chunk_begin,
			                          ov_begin - region_base, ov_end - ov_begin);
		} else {
			manager->ChangeState<DirtySource::Gpu, false>(chunk_begin - region_base, chunk_end - chunk_begin);
		}
	}
	if (cpu_end > gpu_end) {
		const auto tail = std::max(cpu_begin, gpu_end);
		MarkRegionAsCpuModified(tail, cpu_end - tail);
	}
}

}
