#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_GPUWRITEEPOCHS_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_GPUWRITEEPOCHS_H_

#include "graphics/host_gpu/sparseArray.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <vector>

namespace Libs::Graphics {

class GpuWriteEpochTracker final {
public:
	static constexpr size_t DefaultJournalCapacity = 4096;

	GpuWriteEpochTracker(size_t region_count, uint64_t region_size, size_t journal_capacity = DefaultJournalCapacity)
	    : m_region_count(region_count),
	      m_region_size(region_size),
	      m_journal_mask(journal_capacity - 1),
	      m_region_epochs(region_count),
	      m_journal(journal_capacity) {
		if (region_size == 0 || journal_capacity == 0 || !std::has_single_bit(journal_capacity)) {
			std::abort();
		}
	}

	[[nodiscard]] uint64_t Generation() const noexcept { return m_generation; }

	void NoteGlobal() noexcept {
		const uint64_t gen = ++m_generation;
		m_global_epoch     = gen;
		m_journal[gen & m_journal_mask] = {.generation = gen, .begin = 0, .end = 0, .global = true};
	}

	void NoteNonGuest() noexcept {
		const uint64_t gen              = ++m_generation;
		m_journal[gen & m_journal_mask] = {.generation = gen, .begin = 0, .end = 0, .global = false};
	}

	void NoteWrite(uint64_t vaddr, uint64_t size) noexcept {
		if (size == 0) {
			NoteNonGuest();
			return;
		}
		if (size > std::numeric_limits<uint64_t>::max() - vaddr) {
			NoteGlobal();
			return;
		}
		const uint64_t end   = vaddr + size;
		const uint64_t first = vaddr / m_region_size;
		const uint64_t last  = (end - 1) / m_region_size;
		if (last >= m_region_count || (last - first) >= m_journal.size()) {
			NoteGlobal();
			return;
		}
		const uint64_t gen              = ++m_generation;
		m_journal[gen & m_journal_mask] = {.generation = gen, .begin = vaddr, .end = end, .global = false};
		for (uint64_t r = first; r <= last; ++r) {
			m_region_epochs.Store(r, gen);
		}
	}

	[[nodiscard]] bool UnwrittenSince(uint64_t epoch, uint64_t vaddr, uint64_t size) const noexcept {
		if (epoch == m_generation) {
			return true;
		}
		if (epoch > m_generation || epoch < m_global_epoch || size == 0 ||
		    size > std::numeric_limits<uint64_t>::max() - vaddr) {
			return false;
		}
		const uint64_t end   = vaddr + size;
		const uint64_t first = vaddr / m_region_size;
		const uint64_t last  = (end - 1) / m_region_size;
		if (last >= m_region_count) {
			return false;
		}
		bool region_dirty = false;
		for (uint64_t r = first; r <= last; ++r) {
			if (m_region_epochs.Load(r) > epoch) {
				region_dirty = true;
				break;
			}
		}
		if (!region_dirty) {
			return true;
		}
		if (m_generation - epoch <= m_journal.size()) {
			for (uint64_t g = epoch + 1; g <= m_generation; ++g) {
				const auto& rec = m_journal[g & m_journal_mask];
				if (rec.generation != g || rec.global) {
					return false;
				}
				if (rec.begin < rec.end && rec.begin < end && vaddr < rec.end) {
					return false;
				}
			}
			return true;
		}
		return false;
	}

	template <typename Fn>
	[[nodiscard]] bool ForEachWriteSince(uint64_t epoch, Fn&& fn) const noexcept {
		if (epoch == m_generation) {
			return true;
		}
		if (epoch > m_generation || epoch < m_global_epoch || m_generation - epoch > m_journal.size()) {
			return false;
		}
		for (uint64_t g = epoch + 1; g <= m_generation; ++g) {
			const auto& rec = m_journal[g & m_journal_mask];
			if (rec.generation != g || rec.global) {
				return false;
			}
			if (rec.begin < rec.end) {
				fn(rec.begin, rec.end - rec.begin);
			}
		}
		return true;
	}

private:
	struct Record {
		uint64_t generation = 0;
		uint64_t begin      = 0;
		uint64_t end        = 0;
		bool     global     = false;
	};

	size_t                      m_region_count = 0;
	uint64_t                    m_region_size  = 0;
	size_t                        m_journal_mask = 0;
	SparseDynamicArray<uint64_t>  m_region_epochs;
	std::vector<Record>           m_journal;
	uint64_t                    m_generation   = 0;
	uint64_t                    m_global_epoch = 0;
};

}

#endif
