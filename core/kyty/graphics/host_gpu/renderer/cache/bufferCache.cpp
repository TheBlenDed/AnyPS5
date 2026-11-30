#include "graphics/host_gpu/renderer/cache/bufferCache.h"
#if defined(ANYPS5_KYTY)
#include "graphics/host_gpu/renderer/cache/sparseAddressTable.h"
#include "graphics/host_gpu/renderer/deviceFaultReport.h"
#include "graphics/host_gpu/renderer/queueCheckpoints.h"
#endif


#include "graphics/host_gpu/renderer/cache/eagerReadbackWindows.h"
#include "common/alignment.h"
#include "gpu_tiler_shaders/buffer_scatter_spv.h"
#include "common/assert.h"
#include "common/debugCounters.h"
#include "common/hackNotice.h"
#include "common/leverStats.h"
#include "common/logging/log.h"
#include "common/profiler.h"
#include "common/spscQueue.h"
#include "common/threads.h"
#include "graphics/guest_gpu/graphicsRun.h"
#include "graphics/guest_gpu/scout.h"
#include "graphics/host_gpu/graphicContext.h"
#include "graphics/host_gpu/renderer/cache/textureCache.h"
#include "graphics/host_gpu/renderer/commandScheduler.h"
#include "graphics/host_gpu/renderer/execHelpers.h"
#include "graphics/host_gpu/renderer/render.h"
#include "graphics/host_gpu/renderer/renderContext.h"
#include "graphics/host_gpu/bdaDirtyRegions.h"
#include "graphics/host_gpu/vulkanCommon.h"
#include "kernel/memory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cinttypes>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Libs::Graphics {

namespace {

constexpr uint64_t MiB           = 1024 * 1024;
constexpr uint64_t GdsBufferSize = 64 * 1024;

std::pair<Buffer*, uint64_t> UploadMemory(GraphicContext& graphics, CommandScheduler& scheduler,
                                        StreamBuffer& staging, uint64_t size, uint64_t alignment,
                                        vk::BufferUsageFlags usage, const auto& write,
                                        bool wait = true) {
	const auto [mapped, offset] = staging.Map(size, alignment, wait);
	if (mapped != nullptr) {
		write(mapped, offset);
		staging.Commit();
		return {&staging, offset};
	}

	auto temporary = std::make_unique<Buffer>(graphics, scheduler, MemoryUsage::Upload, 0,
	                                         usage, size);
	write(temporary->Mapped().data(), 0);
	temporary->Flush(0, size);
	auto* buffer = temporary.get();
	scheduler.DeferHostOperation([owner = std::move(temporary)]() mutable { owner.reset(); });
	return {buffer, 0};
}

constexpr uint64_t ReadAheadLimit = 256 * 1024;

struct ReadbackStats {
	std::atomic<uint64_t> cp_reads {0};
	std::atomic<uint64_t> cp_ns {0};
	std::atomic<uint64_t> cp_ordered {0};
	std::atomic<uint64_t> cp_ordered_ns {0};
	std::atomic<uint64_t> cp_not_waited {0};
	std::atomic<uint64_t> other_reads {0};
	std::atomic<uint64_t> other_ns {0};
	std::atomic<uint64_t> other_gpu_bytes {0};
	std::atomic<uint64_t> other_false_sharing {0};
	std::atomic<uint64_t> cp_staged {0};
	std::atomic<uint64_t> other_replayed {0};
	std::atomic<uint64_t> other_dispatch_ns {0};
	std::atomic<uint64_t> other_wait_ns {0};
	std::atomic<uint64_t> other_release_ns {0};
	std::atomic<uint64_t> released_async {0};
	std::atomic<uint64_t> replayed_after_copy {0};
	std::atomic<uint64_t> waited_after_copy {0};
	std::atomic<bool>     line_overflow {false};
	std::atomic<int64_t>  last_line {0};
};

ReadbackStats g_readback_stats;

struct WriteBlockStats {
	std::atomic<uint64_t> faults {0};
	std::atomic<uint64_t> blocks {0};
	std::atomic<uint64_t> pages {0};
	std::atomic<uint64_t> uploaded {0};
	std::atomic<uint64_t> command {0};
	std::atomic<uint64_t> segment {0};
	std::atomic<uint64_t> gpu {0};
	std::atomic<uint64_t> image {0};
	std::atomic<uint64_t> buffer {0};
	std::atomic<uint64_t> other {0};
	std::atomic<uint64_t> already_open {0};
	std::atomic<uint64_t> command_image {0};
	std::atomic<int64_t>  last_line {0};
};

WriteBlockStats g_write_block_stats;


struct ReadbackReplay {
	bool     allowed   = false;
	bool     published = false;
	uint64_t begin     = 0;
	uint64_t end       = 0;
};

thread_local ReadbackReplay g_readback_replay;

int64_t SteadyNs() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
	    .count();
}

enum class ReadbackTracePath { Queue, Timeline, Publish, Count };

int64_t StartReadbackTrace() {
	static const bool enabled = [] {
		const auto* value = std::getenv("KYTY_READBACK_SLOW_TRACE");
		return value != nullptr && std::strcmp(value, "1") == 0;
	}();
	return enabled ? SteadyNs() : 0;
}

void NoteSlowReadback(ReadbackTracePath path, uint64_t needed, uint64_t recorded, uint64_t submitted,
                      uint64_t bytes, const std::array<int64_t, 5>& times) {
	const auto [start, gpu, priority, invalidate, done] = times;
	if (start == 0 || done - start < 20'000'000) {
		return;
	}
	static constexpr std::array names {"queue", "timeline", "publish"};
	static std::array<std::atomic<int64_t>, static_cast<size_t>(ReadbackTracePath::Count)> previous {};
	const auto index = static_cast<size_t>(path);
	auto last = previous[index].load(std::memory_order_relaxed);
	if (done - last < 250'000'000 ||
	    !previous[index].compare_exchange_strong(last, done, std::memory_order_relaxed)) {
		return;
	}
#ifdef _WIN32
	const auto tid = ::GetCurrentThreadId();
#else
	const auto tid = Common::Thread::GetThreadIdUnique();
#endif
	const auto ms = [](int64_t duration) { return static_cast<double>(duration) / 1'000'000.0; };
	::Log::WriteToConsoleAndLog(fmt::format(
	    "[kyty-readback-slow] path={} tid={} needed={} recorded={} submitted={} bytes={} "
	    "gpu_ms={:.3f} priority_ms={:.3f} invalidate_ms={:.3f} backing_ms={:.3f} start={} end={}\n",
	    names[index], tid, needed, recorded, submitted, bytes, ms(gpu - start), ms(priority - gpu),
	    ms(invalidate - priority), ms(done - invalidate), start, done));
}

bool ReadbackStudyOn() {
	static const bool on = [] {
		const char* value = std::getenv("KYTY_READBACK_STATS");
		return value != nullptr && value[0] == '1';
	}();
	return on;
}

struct ReadbackStudy {
	static constexpr size_t   PageSlots      = size_t {1} << 16;
	static constexpr size_t   PageLimit      = PageSlots / 4 * 3;
	static constexpr size_t   BufferSlots    = 256;
	static constexpr size_t   ThreadSlots    = 16;
	static constexpr size_t   RecentPages    = 512;
	static constexpr uint64_t RecentLifetime = 16384;
	static constexpr size_t   WindowPages    = ReadAheadLimit / TRACKER_PAGE_SIZE;
	enum : uint32_t { Read, Write, Other, Kinds };
	enum : uint32_t { None, Queue, Timeline, Paths };
	enum : uint32_t { Joined, NoQueue, PendingWrite, Unsubmitted, NoSlot, Rest, Reasons };
	enum : uint32_t { Overlap, NotGpu, InFlight, Texture, NoBuffer, NotSubmitted, NotComplete, Carried, Rejects };
	enum : uint32_t { NoPrevious, Same, Next, Near, Window, Far, Previous, NearBack, WindowBack, FarBack, Distances };
	struct Page {
		uint64_t page          = 0;
		uint64_t last_seq      = 0;
		uint64_t last_frame    = 0;
		uint64_t carried       = 0;
		uint32_t window_count  = 0;
		uint32_t window_frames = 0;
		bool     extra         = false;
	};
	struct Recent {
		uint64_t page = 0;
		uint64_t seq  = 0;
	};
	struct BufferSlot {
		uint64_t buffer = 0;
		uint64_t page   = 0;
	};
	struct ThreadSlot {
		uint32_t tid   = 0;
		uint64_t count = 0;
		uint64_t ns    = 0;
	};
	struct Pending {
		uint32_t                          kind         = Other;
		uint32_t                          reason       = Rest;
		bool                              ready        = false;
		bool                              page_unknown = false;
		uint64_t                          page         = 0;
		uint64_t                          page_tick    = 0;
		uint64_t                          pages_begin  = 0;
		uint64_t                          pages_end    = 0;
		uint64_t                          buffer       = 0;
		uint64_t                          frame        = 0;
		uint64_t                          window       = 0;
		uint64_t                          extra        = 0;
		uint64_t                          candidates   = 0;
		uint32_t                          extra_gpu    = 0;
		uint32_t                          followers    = 0;
		std::array<uint64_t, Rejects>     rejects {};
		std::array<uint64_t, WindowPages> extra_pages {};
		std::array<Recent, RecentPages>   follower_pages {};
	};
	struct Counters {
		uint64_t   count[Kinds][Paths] {};
		uint64_t   ns[Kinds][Paths] {};
		uint64_t   ready[Kinds][Paths] {};
		uint64_t   phase[Kinds][3] {};
		uint64_t   flushes[Kinds] {};
		uint64_t   reason[Kinds][Reasons] {};
		uint64_t   writes            = 0;
		uint64_t   untracked         = 0;
		uint64_t   first             = 0;
		uint64_t   same_frame        = 0;
		uint64_t   within_one        = 0;
		uint64_t   within_two        = 0;
		uint64_t   within_lifetime   = 0;
		uint64_t   queue_writes      = 0;
		uint64_t   candidates        = 0;
		uint64_t   would_follow      = 0;
		uint64_t   with_followers    = 0;
		uint64_t   most_followers    = 0;
		uint64_t   rejects[Rejects] {};
		uint64_t   avoidable         = 0;
		uint64_t   carried_rewritten = 0;
		uint64_t   distance[Distances] {};
		uint64_t   window_pages      = 0;
		uint64_t   extra_pages       = 0;
		uint64_t   extra_gpu         = 0;
		uint64_t   with_extra        = 0;
		uint64_t   window_saved      = 0;
		uint64_t   window_rewritten  = 0;
		ThreadSlot threads[ThreadSlots] {};
		uint64_t   thread_count      = 0;
	};

	std::mutex                          mutex;
	std::unique_ptr<Page[]>             pages;
	size_t                              page_count   = 0;
	uint64_t                            frame_seen   = 0;
	uint64_t                            frame_logged = 0;
	Counters                            counters;
	std::vector<uint32_t>               sorted;
	std::vector<Recent>                 recent;
	std::array<BufferSlot, BufferSlots> buffers {};
	uint64_t                            write_seq = 0;
	Pending                             pending;

	Page* FindPage(uint64_t page, bool insert) {
		if (!pages) {
			if (!insert) {
				return nullptr;
			}
			pages = std::make_unique<Page[]>(PageSlots);
		}
		auto index = static_cast<size_t>(((page / TRACKER_PAGE_SIZE) * 0x9E3779B97F4A7C15ull) >> 48);
		for (;; index = (index + 1) & (PageSlots - 1)) {
			auto& entry = pages[index];
			if (entry.page == page) {
				return &entry;
			}
			if (entry.page == 0) {
				if (!insert || page_count >= PageLimit) {
					return nullptr;
				}
				page_count++;
				entry.page = page;
				return &entry;
			}
		}
	}

	uint64_t CarriedTick(uint64_t page) {
		std::scoped_lock lock {mutex};
		const auto*      known = FindPage(page, false);
		return known != nullptr ? known->carried : 0;
	}

	template <typename Modified>
	void NoteGuestWrite(uint64_t page, Modified&& gpu_modified) {
		{
			std::scoped_lock lock {mutex};
			const auto*      known = FindPage(page, false);
			if (known == nullptr || !known->extra) {
				return;
			}
		}
		if (gpu_modified()) {
			return;
		}
		std::scoped_lock lock {mutex};
		auto*            known = FindPage(page, false);
		if (known != nullptr && known->extra) {
			known->extra = false;
			counters.window_saved++;
		}
	}

	void Commit(uint32_t path) {
		const auto&      sample = pending;
		std::scoped_lock lock {mutex};
		auto&            sums = counters;
		if (sample.ready) {
			sums.ready[sample.kind][path]++;
		}
		if (path == Timeline) {
			sums.reason[sample.kind][sample.reason]++;
		}
		if (sample.kind != Write) {
			return;
		}
		const auto seq = ++write_seq;
		frame_seen     = std::max(frame_seen, sample.frame);
		sums.writes++;
		if (auto* page = FindPage(sample.page, true); page == nullptr) {
			sums.untracked++;
		} else {
			if (std::exchange(page->extra, false)) {
				sums.window_rewritten++;
			}
			if (const auto carried = std::exchange(page->carried, 0); carried != 0) {
				(!sample.page_unknown && sample.page_tick <= carried ? sums.avoidable : sums.carried_rewritten)++;
			}
			if (page->last_seq == 0) {
				sums.first++;
			} else {
				const auto frames = sample.frame - page->last_frame;
				sums.same_frame      += frames == 0;
				sums.within_one      += frames <= 1;
				sums.within_two      += frames <= 2;
				sums.within_lifetime += seq - page->last_seq <= RecentLifetime;
			}
			if (page->window_count++ == 0 || page->last_frame != sample.frame) {
				page->window_frames++;
			}
			page->last_seq   = seq;
			page->last_frame = sample.frame;
		}
		auto& slot = buffers[static_cast<size_t>((sample.buffer * 0x9E3779B97F4A7C15ull) >> 56)];
		if (slot.buffer != sample.buffer) {
			slot.buffer = sample.buffer;
			sums.distance[NoPrevious]++;
		} else {
			const auto apart = (static_cast<int64_t>(sample.page) - static_cast<int64_t>(slot.page)) /
			                   static_cast<int64_t>(TRACKER_PAGE_SIZE);
			const auto limit = static_cast<int64_t>(WindowPages);
			sums.distance[apart == 0       ? Same
			              : apart == 1     ? Next
			              : apart == -1    ? Previous
			              : apart > limit  ? Far
			              : apart < -limit ? FarBack
			              : apart > 16     ? Window
			              : apart < -16    ? WindowBack
			              : apart > 0      ? Near
			                               : NearBack]++;
		}
		slot.page          = sample.page;
		sums.window_pages += sample.window;
		sums.extra_pages  += sample.extra;
		sums.extra_gpu    += sample.extra_gpu;
		sums.with_extra   += sample.extra_gpu != 0;
		if (path != None) {
			for (uint32_t i = 0; i < sample.extra_gpu; i++) {
				if (auto* extra = FindPage(sample.extra_pages[i], true); extra != nullptr) {
					extra->extra = true;
				} else {
					sums.untracked++;
				}
			}
		}
		if (path == Queue) {
			sums.queue_writes++;
			sums.candidates     += sample.candidates;
			sums.would_follow   += sample.followers;
			sums.with_followers += sample.followers != 0;
			sums.most_followers  = std::max<uint64_t>(sums.most_followers, sample.followers);
			for (uint32_t i = 0; i < Rejects; i++) {
				sums.rejects[i] += sample.rejects[i];
			}
			for (uint32_t i = 0; i < sample.followers; i++) {
				if (auto* carried = FindPage(sample.follower_pages[i].page, true); carried != nullptr) {
					carried->carried = sample.follower_pages[i].seq;
				} else {
					sums.untracked++;
				}
			}
		}
		for (auto page = sample.pages_begin; page < sample.pages_end; page += TRACKER_PAGE_SIZE) {
			auto found = std::ranges::find(recent, page, &Recent::page);
			if (found == recent.end()) {
				if (recent.size() >= RecentPages) {
					found = std::ranges::min_element(recent, {}, &Recent::seq);
				} else {
					found = recent.emplace(recent.end());
				}
				found->page = page;
			}
			found->seq = seq;
		}
	}

	void NoteTimes(uint32_t kind, uint32_t path, const std::array<uint64_t, 3>& phases, bool flushed) {
#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
		static thread_local const uint32_t tid = ::GetCurrentThreadId();
#else
		static thread_local const uint32_t tid = static_cast<uint32_t>(Common::Thread::GetThreadIdUnique());
#endif
		const auto       total = phases[0] + phases[1] + phases[2];
		std::scoped_lock lock {mutex};
		auto&            sums = counters;
		sums.count[kind][path]++;
		sums.ns[kind][path] += total;
		for (uint32_t i = 0; i < 3; i++) {
			sums.phase[kind][i] += phases[i];
		}
		sums.flushes[kind] += flushed;
		if (kind != Write) {
			return;
		}
		uint64_t index = 0;
		while (index < sums.thread_count && sums.threads[index].tid != tid) {
			index++;
		}
		if (index == sums.thread_count) {
			if (index >= ThreadSlots - 1) {
				index = ThreadSlots - 1;
			} else {
				sums.thread_count++;
				sums.threads[index].tid = tid;
			}
		}
		sums.threads[index].count++;
		sums.threads[index].ns += total;
	}

	void Log(double seconds) {
		Counters sums;
		uint64_t frames       = 0;
		uint64_t distinct     = 0;
		uint64_t half         = 0;
		uint64_t half_pages   = 0;
		uint64_t most         = 0;
		uint64_t most_pages   = 0;
		uint64_t half_count   = 0;
		uint64_t ninety_count = 0;
		uint64_t top          = 0;
		size_t   tracked      = 0;
		{
			std::scoped_lock lock {mutex};
			sums         = std::exchange(counters, {});
			frames       = std::max<uint64_t>(frame_seen - frame_logged, 1);
			frame_logged = frame_seen;
			tracked      = page_count;
			sorted.clear();
			uint64_t total = 0;
			for (size_t i = 0; pages && i < PageSlots; i++) {
				auto& page = pages[i];
				if (page.window_count == 0) {
					continue;
				}
				sorted.push_back(page.window_count);
				total += page.window_count;
				if (uint64_t {page.window_frames} * 2 >= frames) {
					half_pages++;
					half += page.window_count;
				}
				if (uint64_t {page.window_frames} * 10 >= frames * 9) {
					most_pages++;
					most += page.window_count;
				}
				page.window_count  = 0;
				page.window_frames = 0;
			}
			std::ranges::sort(sorted, std::greater {});
			distinct     = sorted.size();
			top          = sorted.empty() ? 0 : sorted.front();
			uint64_t run = 0;
			for (size_t i = 0; i < sorted.size(); i++) {
				run += sorted[i];
				if (half_count == 0 && run * 2 >= total) {
					half_count = i + 1;
				}
				if (ninety_count == 0 && run * 10 >= total * 9) {
					ninety_count = i + 1;
				}
			}
		}
		uint64_t all = 0;
		for (uint32_t kind = 0; kind < Kinds; kind++) {
			for (uint32_t path = 0; path < Paths; path++) {
				all += sums.count[kind][path];
			}
		}
		if (all == 0) {
			return;
		}
		const auto  secs    = [](uint64_t ns) { return static_cast<double>(ns) / 1e9; };
		const char* names[] = {"read faults", "write faults", "other"};
		std::string line =
		    fmt::format("[kyty-readback-stats] summary of the last {:.1f} s: guest threads, by kind", seconds);
		for (uint32_t kind = 0; kind < Kinds; kind++) {
			const auto& count  = sums.count[kind];
			const auto& ns     = sums.ns[kind];
			const auto& ready  = sums.ready[kind];
			const auto& reason = sums.reason[kind];
			line += fmt::format(
			    "; {} {} readbacks in {:.3f} s: queue {} in {:.3f} s ({} with the GPU write complete at dispatch), "
			    "timeline {} in {:.3f} s ({} complete at dispatch, {} forced flushes; not on the queue because: {} "
			    "joined a copy in flight, {} no queue, {} write pending in the open command buffer, {} write not "
			    "submitted, {} no free slot, {} other), no copy {} in {:.3f} s ({} complete at dispatch); handing "
			    "{:.3f} s, GPU wait {:.3f} s, releasing {:.3f} s",
			    names[kind], count[None] + count[Queue] + count[Timeline], secs(ns[None] + ns[Queue] + ns[Timeline]),
			    count[Queue], secs(ns[Queue]), ready[Queue], count[Timeline], secs(ns[Timeline]), ready[Timeline],
			    sums.flushes[kind], reason[Joined], reason[NoQueue], reason[PendingWrite], reason[Unsubmitted],
			    reason[NoSlot], reason[Rest], count[None], secs(ns[None]), ready[None], secs(sums.phase[kind][0]),
			    secs(sums.phase[kind][1]), secs(sums.phase[kind][2]));
		}
		line += "; write-fault readbacks by thread id";
		std::sort(sums.threads, sums.threads + sums.thread_count,
		          [](const ThreadSlot& a, const ThreadSlot& b) { return a.count > b.count; });
		for (uint64_t i = 0; i < sums.thread_count; i++) {
			line += fmt::format("{} {}: {} in {:.3f} s", i == 0 ? "" : ",", sums.threads[i].tid, sums.threads[i].count,
			                    secs(sums.threads[i].ns));
		}
		if (const auto& rest = sums.threads[ThreadSlots - 1]; rest.count != 0) {
			line += fmt::format(", further threads: {} in {:.3f} s", rest.count, secs(rest.ns));
		}
		line += "\n";
		::Log::WriteToConsoleAndLog(line);
		if (sums.writes == 0) {
			return;
		}
		const auto& rejects  = sums.rejects;
		const auto& distance = sums.distance;
		::Log::WriteToConsoleAndLog(fmt::format(
		    "[kyty-readback-stats] summary of the last {:.1f} s: write-fault readbacks {} over {} suspend-point frames "
		    "({} pages in the table of {}, {} lookups dropped); repeats: {} on a page not read back before, {} again in "
		    "the same frame, {} in the same or the previous frame, {} within 2 frames, {} within the last {} write-fault "
		    "readbacks; {} distinct pages, {} of them make 50 % and {} make 90 % of the readbacks, the top page {}; {} "
		    "pages read back in at least half of the frames make {} readbacks, {} pages in at least 90 % of the frames "
		    "make {}; followers dry run on {} queue readbacks: {} recent pages looked at, {} would be carried by {} "
		    "readbacks (at most {} by one), not carried: {} in the read window, {} not GPU-written, {} copy in flight, "
		    "{} under a GPU-written image, {} without a buffer, {} write not submitted, {} write not complete, {} "
		    "carried before; {} readbacks avoidable (page carried before, no newer GPU write), {} on a carried page "
		    "the GPU wrote again; pages from the previous write-fault readback in the same buffer: {} no previous, {} "
		    "same page, {} +1, {} +2..+16, {} +17..+{}, {} beyond, {} -1, {} -2..-16, {} -17..-{}, {} beyond; read "
		    "window: {} pages copied, {} after the faulted pages, {} of those GPU-written (in {} readbacks), {} of "
		    "those later written by the guest without a readback, {} written again by the GPU and read back\n",
		    seconds, sums.writes, frames, tracked, PageLimit, sums.untracked, sums.first, sums.same_frame, sums.within_one,
		    sums.within_two, sums.within_lifetime, RecentLifetime, distinct, half_count, ninety_count, top, half_pages,
		    half, most_pages, most, sums.queue_writes, sums.candidates, sums.would_follow, sums.with_followers,
		    sums.most_followers, rejects[Overlap], rejects[NotGpu], rejects[InFlight], rejects[Texture], rejects[NoBuffer],
		    rejects[NotSubmitted], rejects[NotComplete], rejects[Carried], sums.avoidable, sums.carried_rewritten,
		    distance[NoPrevious], distance[Same], distance[Next], distance[Near], distance[Window], WindowPages,
		    distance[Far], distance[Previous], distance[NearBack], distance[WindowBack], WindowPages, distance[FarBack],
		    sums.window_pages, sums.extra_pages, sums.extra_gpu, sums.with_extra, sums.window_saved,
		    sums.window_rewritten));
	}
};

ReadbackStudy g_readback_study;

bool EagerReadbackOn() {
	static const bool on = [] {
		const char* value = std::getenv("KYTY_EAGER_READBACK");
		return value != nullptr && value[0] == '1';
	}();
	return on;
}

uint64_t EagerReadbackNumber(const char* name, uint64_t fallback, uint64_t low, uint64_t high) {
	const char* value = std::getenv(name);
	if (value == nullptr || value[0] == '\0') {
		return fallback;
	}
	char*      end    = nullptr;
	const auto number = std::strtoull(value, &end, 10);
	if (end == value || *end != '\0') {
		return fallback;
	}
	return std::clamp<uint64_t>(number, low, high);
}

EagerReadbackWindows::Settings ReadEagerReadbackSettings() {
	using Windows = EagerReadbackWindows;
	Windows::Settings settings;
	settings.hot_hits   = static_cast<uint32_t>(EagerReadbackNumber("KYTY_EAGER_READBACK_HOT", Windows::HotHits, 1, 1000000));
	settings.hit_frames = EagerReadbackNumber("KYTY_EAGER_READBACK_FRAMES", Windows::HitFrames, 0, 1000000000);
	settings.idle_limit = static_cast<uint32_t>(EagerReadbackNumber("KYTY_EAGER_READBACK_IDLE", Windows::IdleLimit, 1, 1000000));
	settings.wake_hits  = static_cast<uint32_t>(EagerReadbackNumber("KYTY_EAGER_READBACK_WAKE", Windows::WakeHits, 1, 1000000));
	settings.probes     = EagerReadbackNumber("KYTY_EAGER_READBACK_PROBES", Windows::Probes, 1, Windows::Slots);
	return settings;
}

const EagerReadbackWindows::Settings& EagerReadbackSettings() {
	static const EagerReadbackWindows::Settings settings = ReadEagerReadbackSettings();
	return settings;
}

struct EagerReadbackStats {
	std::atomic<uint64_t> hot {0};
	std::atomic<uint64_t> faults {0};
	std::atomic<uint64_t> woken {0};
	std::atomic<uint64_t> slept {0};
	std::atomic<uint64_t> blocked {0};
	std::atomic<uint64_t> dropped {0};
	std::atomic<uint64_t> issued {0};
	std::atomic<uint64_t> bytes {0};
	std::atomic<uint64_t> pages {0};
	std::atomic<uint64_t> skipped_command {0};
	std::atomic<uint64_t> skipped_busy {0};
	std::atomic<uint64_t> skipped_slots {0};
	std::atomic<uint64_t> skipped_image_pages {0};
	std::atomic<uint64_t> windows_published {0};
	std::atomic<uint64_t> published {0};
	std::atomic<uint64_t> released {0};
	std::atomic<uint64_t> rewritten {0};
	std::atomic<uint64_t> returned {0};
	std::atomic<uint64_t> left {0};
	std::atomic<uint64_t> orphaned {0};
	std::atomic<uint64_t> waited {0};
	std::atomic<uint64_t> idle {0};
	std::atomic<uint64_t> around {0};
	std::atomic<uint64_t> settled {0};
	std::atomic<uint64_t> reclaimed {0};
	std::atomic<uint64_t> skipped_device {0};
	std::atomic<uint64_t> dropped_full {0};
	std::atomic<uint64_t> asleep {0};
	std::atomic<uint64_t> deferred {0};
	std::atomic<uint64_t> issued_idle {0};
	std::atomic<uint64_t> empty {0};
	std::atomic<uint64_t> empty_idle {0};
	std::atomic<uint64_t> scan_ns {0};
	std::atomic<uint64_t> issue_ns {0};
	std::atomic<uint64_t> apply_ns {0};
	std::atomic<uint64_t> apply_other_ns {0};
	std::atomic<uint64_t> write_ns {0};
};

EagerReadbackStats g_eager_stats;

constexpr uint64_t BufferCacheEagerDeviceFrames = 2;

void Count(std::atomic<uint64_t>& counter, uint64_t value = 1) {
	counter.fetch_add(value, std::memory_order_relaxed);
}

struct EagerReadbackTimer {
	std::atomic<uint64_t>& total;
	int64_t                start = SteadyNs();
	explicit EagerReadbackTimer(std::atomic<uint64_t>& counter): total(counter) {}
	EagerReadbackTimer(const EagerReadbackTimer&)            = delete;
	EagerReadbackTimer& operator=(const EagerReadbackTimer&) = delete;
	~EagerReadbackTimer() { Count(total, static_cast<uint64_t>(SteadyNs() - start)); }
};

void LogEagerReadbackSettings(const EagerReadbackWindows::Settings& settings, size_t copies) {
	::Log::WriteToConsoleAndLog(fmt::format(
	    "[kyty-eager-readback] settings: KYTY_EAGER_READBACK_HOT={} KYTY_EAGER_READBACK_FRAMES={} "
	    "KYTY_EAGER_READBACK_IDLE={} KYTY_EAGER_READBACK_WAKE={} KYTY_EAGER_READBACK_PROBES={}; {} windows of {} KiB, "
	    "{} copies in flight\n",
	    settings.hot_hits, settings.hit_frames, settings.idle_limit, settings.wake_hits, settings.probes,
	    EagerReadbackWindows::Slots, EagerReadbackWindows::WindowSize / 1024, copies));
}

void LogEagerReadbackSummary(double seconds, const EagerReadbackWindows::Settings& settings) {
	auto&      stats               = g_eager_stats;
	const auto take                = [](std::atomic<uint64_t>& counter) { return counter.exchange(0, std::memory_order_relaxed); };
	const auto hot                 = stats.hot.load(std::memory_order_relaxed);
	const auto faults              = take(stats.faults);
	const auto woken               = take(stats.woken);
	const auto slept               = take(stats.slept);
	const auto blocked             = take(stats.blocked);
	const auto dropped             = take(stats.dropped);
	const auto issued              = take(stats.issued);
	const auto bytes               = take(stats.bytes);
	const auto pages               = take(stats.pages);
	const auto skipped_command     = take(stats.skipped_command);
	const auto skipped_busy        = take(stats.skipped_busy);
	const auto skipped_slots       = take(stats.skipped_slots);
	const auto skipped_image_pages = take(stats.skipped_image_pages);
	const auto windows_published   = take(stats.windows_published);
	const auto published           = take(stats.published);
	const auto released            = take(stats.released);
	const auto rewritten           = take(stats.rewritten);
	const auto returned            = take(stats.returned);
	const auto left                = take(stats.left);
	const auto orphaned            = take(stats.orphaned);
	const auto waited              = take(stats.waited);
	const auto idle                = take(stats.idle);
	const auto around              = take(stats.around);
	const auto settled             = take(stats.settled);
	const auto reclaimed           = take(stats.reclaimed);
	const auto skipped_device      = take(stats.skipped_device);
	const auto dropped_full        = take(stats.dropped_full);
	const auto asleep              = take(stats.asleep);
	const auto deferred            = take(stats.deferred);
	const auto issued_idle         = take(stats.issued_idle);
	const auto empty               = take(stats.empty);
	const auto empty_idle          = take(stats.empty_idle);
	const auto scan_ms             = static_cast<double>(take(stats.scan_ns)) / 1e6;
	const auto issue_ms            = static_cast<double>(take(stats.issue_ns)) / 1e6;
	const auto apply_ms            = static_cast<double>(take(stats.apply_ns)) / 1e6;
	const auto apply_other_ms      = static_cast<double>(take(stats.apply_other_ns)) / 1e6;
	const auto write_ms            = static_cast<double>(take(stats.write_ns)) / 1e6;
	::Log::WriteToConsoleAndLog(fmt::format(
	    "[kyty-eager-readback] summary of the last {:.1f} s: {} windows hot now ({} guest fault readbacks counted, {} "
	    "windows woken by a fault, {} put to sleep after {} idle publications in a row, {} blocked by a command "
	    "processor readback, {} faults without a table slot); {} eager copies issued with {} bytes of {} pages, not "
	    "issued: {} windows in command buffer memory, {} with a readback in flight, {} without a free slot, {} within "
	    "{} frames of a draw with device address stores, {} pages under an image; {} windows published with {} pages "
	    "handed to the CPU side, {} of those publications idle (no fault and no guest write seen since the one "
	    "before); pages not handed over: {} discarded because a newer GPU write was recorded, {} returned to the GPU "
	    "side (device address stores after the copy, an image, command buffer memory or a command processor "
	    "readback), {} already released, {} left to another readback in flight, {} without a buffer; {} pages taken "
	    "back from the CPU side before device address stores or after a command processor readback; {} faults waited "
	    "for an eager copy in flight, {} copies taken back for a fault of the execution thread, {} label writes sent "
	    "to the fault path because of a copy in flight; {} of the faults without a table slot found no slot to take in "
	    "the whole table (the others only within {} probes), {} faults on a sleeping window below the {} faults that "
	    "wake it; {} copies issued for windows whose last publication was idle, {} copies put off because the copy of "
	    "the window before was not published yet, {} copies finished without a page handed over ({} of them with no "
	    "fault and no guest write seen); execution thread time: {:.1f} ms looking up written windows, {:.1f} ms "
	    "issuing copies, {:.1f} ms publishing; {:.1f} ms publishing on other threads, {:.1f} ms writing guest memory "
	    "on the priority operations thread\n",
	    seconds, hot, faults, woken, slept, settings.idle_limit, blocked, dropped, issued, bytes, pages, skipped_command,
	    skipped_busy, skipped_slots, skipped_device, BufferCacheEagerDeviceFrames, skipped_image_pages, windows_published,
	    published, idle, rewritten, returned, released, left, orphaned, reclaimed, waited, settled, around, dropped_full,
	    settings.probes, asleep, settings.wake_hits, issued_idle, deferred, empty, empty_idle, scan_ms, issue_ms, apply_ms,
	    apply_other_ms, write_ms));
}

}

struct BufferCache::EagerReadback {
	static constexpr size_t   SlotCount      = 128;
	static constexpr uint64_t SlotSize       = EagerReadbackWindows::WindowSize;
	static constexpr uint64_t PagesPerWindow = SlotSize / TRACKER_PAGE_SIZE;
	static_assert(PagesPerWindow <= 32);
	struct Entry {
		size_t                                     window     = 0;
		uint32_t                                   slot       = 0;
		uint32_t                                   pages      = 0;
		uint64_t                                   begin      = 0;
		uint64_t                                   span_begin = 0;
		uint64_t                                   span_end   = 0;
		uint64_t                                   tick       = 0;
		bool                                       finished   = false;
		std::vector<std::pair<uint64_t, uint64_t>> bytes;
	};
	struct Batch {
		uint64_t                           device_uses = 0;
		std::shared_ptr<std::atomic<bool>> done;
		std::vector<Entry>                 entries;
	};
	struct Part {
		uint64_t address = 0;
		uint64_t size    = 0;
		uint64_t offset  = 0;
	};
	struct Released {
		uint32_t                                   pages = 0;
		std::vector<std::pair<uint64_t, uint64_t>> bytes;
	};
	static constexpr size_t MaxReleased     = 1024;
	static constexpr size_t MaxInFlightRuns = 4;

	EagerReadbackWindows                   windows {EagerReadbackSettings()};
	std::unique_ptr<Buffer>                staging;
	std::vector<uint32_t>                  free_slots;
	std::vector<size_t>                    queued;
	std::vector<Batch>                     batches;
	std::atomic<uint32_t>                  ready {0};
	std::unordered_map<uint64_t, Released> released;
	uint64_t                               device_frame = 0;
	bool                                   device_seen  = false;

	EagerReadback() {
		free_slots.reserve(SlotCount);
		for (uint32_t slot = SlotCount; slot-- > 0;) {
			free_slots.push_back(slot);
		}
	}

	[[nodiscard]] bool InFlight(uint64_t begin, uint64_t end) const noexcept {
		for (const auto& batch: batches) {
			for (const auto& entry: batch.entries) {
				if (!entry.finished && entry.span_begin < end && begin < entry.span_end) {
					return true;
				}
			}
		}
		return false;
	}

	[[nodiscard]] bool CopyPending(uint64_t begin, uint64_t end, bool bytes) const noexcept {
		for (const auto& batch: batches) {
			if (batch.done->load(std::memory_order_acquire)) {
				continue;
			}
			for (const auto& entry: batch.entries) {
				if (entry.finished || entry.span_begin >= end || begin >= entry.span_end) {
					continue;
				}
				if (!bytes) {
					return true;
				}
				for (const auto& [from, to]: entry.bytes) {
					if (from < end && begin < to) {
						return true;
					}
				}
			}
		}
		return false;
	}

	void Queue(size_t index) {
		auto& window = windows.At(index);
		if (window.in_flight) {
			if (!std::exchange(window.again, true)) {
				Count(g_eager_stats.deferred);
			}
		} else if (!window.queued) {
			window.queued = true;
			queued.push_back(index);
		}
	}

	void Finish(BufferCache& cache, Entry& entry, bool give_back, uint64_t frame);
	void Reclaim(BufferCache& cache, uint64_t begin, const Released& record);
	void ReclaimAll(BufferCache& cache);
	void ReclaimWindows(BufferCache& cache, uint64_t begin, uint64_t end);
};

void BufferCache::EagerReadback::Reclaim(BufferCache& cache, uint64_t begin, const Released& record) {
	for (uint64_t bit = 0; bit < PagesPerWindow; bit++) {
		if ((record.pages >> bit & 1u) == 0) {
			continue;
		}
		const auto page = begin + bit * TRACKER_PAGE_SIZE;
		if (cache.m_memory_tracker.IsRegionGpuModified(page, TRACKER_PAGE_SIZE)) {
			continue;
		}
		const auto* owner = cache.m_page_table.Find(page >> PageTable::kPageBits);
		if (owner == nullptr || !*owner || !cache.m_slot_buffers[*owner].IsInBounds(page, TRACKER_PAGE_SIZE)) {
			continue;
		}
		bool marked = false;
		cache.m_memory_tracker.MarkRegionAsGpuModifiedUnlessCpuDirty(page, TRACKER_PAGE_SIZE,
		                                                             [&](uint64_t, uint64_t) { marked = true; });
		if (!marked) {
			continue;
		}
		for (const auto& [from, to]: record.bytes) {
			const auto first = std::max(from, page);
			const auto last  = std::min(to, page + TRACKER_PAGE_SIZE);
			if (first < last && cache.m_gpu_modified_ranges.Add(first, last - first)) {
				cache.NoteGpuModifiedChange(first, last - first, true);
			}
		}
		Count(g_eager_stats.reclaimed);
	}
}

void BufferCache::EagerReadback::ReclaimAll(BufferCache& cache) {
	for (const auto& [begin, record]: released) {
		Reclaim(cache, begin, record);
	}
	released.clear();
}

void BufferCache::EagerReadback::ReclaimWindows(BufferCache& cache, uint64_t begin, uint64_t end) {
	for (auto window = EagerReadbackWindows::Start(begin); window < end && !released.empty(); window += SlotSize) {
		if (const auto record = released.find(window); record != released.end()) {
			Reclaim(cache, window, record->second);
			released.erase(record);
		}
	}
}

void BufferCache::EagerReadback::Finish(BufferCache& cache, Entry& entry, bool give_back, uint64_t frame) {
	auto& stats    = g_eager_stats;
	auto& window   = windows.At(entry.window);
	entry.finished = true;
	std::erase_if(cache.m_inflight_readbacks, [&](const InFlightReadback& readback) {
		return readback.eager && readback.tick == entry.tick && readback.begin >= entry.span_begin &&
		       readback.end <= entry.span_end;
	});
	give_back = give_back || window.blocked || cache.m_memory_tracker.IsCommandBlock(entry.begin) ||
	            cache.m_memory_tracker.IsSegmentBlock(entry.begin);
	const bool images    = !give_back && cache.m_texture_cache.IsRegionRegistered(entry.begin, SlotSize);
	uint64_t   run_begin = 0;
	uint64_t   run_end   = 0;
	uint64_t   published = 0;
	uint32_t   handed    = 0;
	const auto flush     = [&] {
		if (run_begin < run_end) {
			cache.UnmarkGpuModified(run_begin, run_end - run_begin);
		}
		run_begin = 0;
		run_end   = 0;
	};
	for (uint64_t bit = 0; bit < PagesPerWindow; bit++) {
		if ((entry.pages >> bit & 1u) == 0) {
			continue;
		}
		const auto page = entry.begin + bit * TRACKER_PAGE_SIZE;
		if (!cache.m_memory_tracker.IsRegionGpuModified(page, TRACKER_PAGE_SIZE)) {
			Count(stats.released);
			continue;
		}
		if (give_back || (images && cache.m_texture_cache.IsRegionRegistered(page, TRACKER_PAGE_SIZE))) {
			const auto* owner = cache.m_page_table.Find(page >> PageTable::kPageBits);
			if (owner == nullptr || !*owner || !cache.m_slot_buffers[*owner].IsInBounds(page, TRACKER_PAGE_SIZE)) {
				Count(stats.orphaned);
				continue;
			}
			for (const auto& [from, to]: entry.bytes) {
				const auto first = std::max(from, page);
				const auto last  = std::min(to, page + TRACKER_PAGE_SIZE);
				if (first < last && cache.m_gpu_modified_ranges.Add(first, last - first)) {
					cache.NoteGpuModifiedChange(first, last - first, true);
				}
			}
			Count(stats.returned);
			continue;
		}
		if (cache.InFlightReadbackTick(page, page + TRACKER_PAGE_SIZE) != 0) {
			Count(stats.left);
			continue;
		}
		if (cache.m_gpu_modified_ranges.Intersects(page, TRACKER_PAGE_SIZE)) {
			Count(stats.rewritten);
			continue;
		}
		if (page != run_end) {
			flush();
			run_begin = page;
		}
		run_end = page + TRACKER_PAGE_SIZE;
		handed |= 1u << bit;
		published++;
	}
	flush();
	window.in_flight = false;
	free_slots.push_back(entry.slot);
	if (published != 0) {
		if (released.size() >= MaxReleased && !released.contains(entry.begin)) {
			ReclaimAll(cache);
		}
		auto& record = released[entry.begin];
		std::erase_if(record.bytes, [&](const std::pair<uint64_t, uint64_t>& bytes) {
			return (handed >> ((bytes.first - entry.begin) / TRACKER_PAGE_SIZE) & 1u) != 0;
		});
		for (const auto& [from, to]: entry.bytes) {
			for (auto page = Common::AlignDown(from, TRACKER_PAGE_SIZE); page < to; page += TRACKER_PAGE_SIZE) {
				if ((handed >> ((page - entry.begin) / TRACKER_PAGE_SIZE) & 1u) != 0) {
					record.bytes.emplace_back(std::max(from, page), std::min(to, page + TRACKER_PAGE_SIZE));
				}
			}
		}
		record.pages |= handed;
		Count(stats.windows_published);
		Count(stats.published, published);
		const auto state = windows.NotePublished(entry.window, frame);
		if (state != EagerReadbackWindows::Published::Touched) {
			Count(stats.idle);
		}
		if (state == EagerReadbackWindows::Published::Asleep) {
			Count(stats.slept);
		}
	} else {
		Count(stats.empty);
		if (window.touched.load(std::memory_order_relaxed) == 0) {
			Count(stats.empty_idle);
		}
	}
	if (std::exchange(window.again, false) && windows.Active(entry.window)) {
		Queue(entry.window);
	}
}

void BufferCache::WriteDataBuffer(Buffer& buffer, uint64_t address, const void* source,
                                  uint64_t size) {
	auto* bytes = static_cast<const uint8_t*>(source);
	while (size != 0) {
		const auto chunk  = std::min(size, m_staging_buffer.Size());
		const auto offset = m_staging_buffer.Copy(bytes, chunk, 4);
		const auto destination_offset = buffer.Offset(address);
		EXIT_IF(destination_offset > buffer.Size() || chunk > buffer.Size() - destination_offset);
		m_scheduler.EndRendering();
		const auto command = m_scheduler.Current().Handle();
		vk::BufferMemoryBarrier2 before {};
		before.srcStageMask  = vk::PipelineStageFlagBits2::eAllCommands;
		before.srcAccessMask = vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite;
		before.dstStageMask  = vk::PipelineStageFlagBits2::eTransfer;
		before.dstAccessMask = vk::AccessFlagBits2::eTransferWrite;
		before.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		before.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		before.buffer        = buffer.Handle();
		before.offset        = destination_offset;
		before.size          = chunk;
		vk::DependencyInfo dependency {};
		dependency.dependencyFlags          = vk::DependencyFlagBits::eByRegion;
		dependency.bufferMemoryBarrierCount = 1;
		dependency.pBufferMemoryBarriers    = &before;
		command.pipelineBarrier2(dependency);
		const vk::BufferCopy copy {offset, destination_offset, chunk};
		command.copyBuffer(m_staging_buffer.Handle(), buffer.Handle(), 1, &copy);
		auto after          = before;
		after.srcStageMask  = vk::PipelineStageFlagBits2::eTransfer;
		after.srcAccessMask = vk::AccessFlagBits2::eTransferWrite;
		after.dstStageMask  = vk::PipelineStageFlagBits2::eAllCommands;
		after.dstAccessMask = vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite;
		dependency.pBufferMemoryBarriers = &after;
		command.pipelineBarrier2(dependency);
		bytes += chunk;
		address += chunk;
		size -= chunk;
	}
}

void BufferCache::Register(BufferId id) {
	ChangeRegister<true>(id);
}

void BufferCache::Unregister(BufferId id) {
	ChangeRegister<false>(id);
}

template <bool insert>
void BufferCache::ChangeRegister(BufferId id) {
	auto& buffer = m_slot_buffers[id];
	if constexpr (!insert) InvalidateCopyFeedback(buffer.CpuAddress(), buffer.Size());
	PageTable::PageRange pages {};
	EXIT_IF(!(GuestRange {buffer.CpuAddress(), buffer.Size()}.Valid()) ||
	        !PageTable::TryGetPageRange(buffer.CpuAddress(), buffer.Size(), pages));
	for (size_t page = pages.first; page < pages.last_exclusive; ++page) {
		if constexpr (insert) {
			m_page_table[page] = id;
		} else {
			m_page_table[page] = {};
		}
	}
	{
		const auto epoch = m_registration_epoch.load(std::memory_order_relaxed) + 1;
		for (auto region = buffer.CpuAddress() / TRACKER_REGION_SIZE,
		          last   = (buffer.CpuAddress() + buffer.Size() - 1) / TRACKER_REGION_SIZE;
		     region <= last && region < TRACKER_ADDRESS_SIZE / TRACKER_REGION_SIZE; ++region) {
			m_region_registrations[region].store(epoch, std::memory_order_release);
			BdaDirtyRegions::Mark(region);
		}
		m_registration_epoch.store(epoch, std::memory_order_release);
	}
	const auto size_pages = pages.last_exclusive - pages.first;
	const auto table_offset = PageIndex(buffer.CpuAddress()) * sizeof(vk::DeviceAddress);
#if defined(ANYPS5_KYTY)
	SparseAddressTable::Reserve(m_scheduler, table_offset, size_pages * sizeof(vk::DeviceAddress));
#endif
	if constexpr (insert) {
		m_buffers.emplace(buffer.CpuAddress(), id);
		m_register_epoch++;
		m_buffer_set_epoch++;
		NoteBufferRegions(buffer, true);
		if (buffer.InPlace()) {
			m_in_place->Register(buffer.Size(), m_memory_tracker.SetInPlace(buffer.CpuAddress(), buffer.Size()));
		} else {
			m_total_used_memory += buffer.Size();
		}
		buffer.lru_id = m_lru_cache.Insert(id, m_gc_tick);
		std::vector<vk::DeviceAddress> addresses;
		addresses.reserve(size_pages);
		for (uint64_t i = 0; i < size_pages; ++i) {
			addresses.push_back(buffer.BufferDeviceAddress() + (i << CACHING_PAGEBITS));
		}
		WriteDataBuffer(m_bda_pagetable_buffer, table_offset,
		                addresses.data(), addresses.size() * sizeof(vk::DeviceAddress));
	} else {
		m_buffers.erase(m_buffers.find(buffer.CpuAddress()));
		m_buffer_set_epoch++;
		NoteBufferRegions(buffer, false);
		if (buffer.InPlace()) {
			m_in_place->Unregister(buffer.Size(), m_memory_tracker.ClearInPlace(buffer.CpuAddress(), buffer.Size()));
		} else {
			m_total_used_memory -= buffer.Size();
		}
		m_lru_cache.Free(buffer.lru_id);
		m_bda_pagetable_buffer.Fill(table_offset,
		                            size_pages * sizeof(vk::DeviceAddress), 0);
		buffer.is_deleted = true;
	}
}

bool BufferCache::TouchLiveBuffer(BufferId id, vk::Buffer handle, uint64_t vaddr, uint64_t size) {
	auto* buffer = GetBufferIfLive(id);
	if (buffer == nullptr || buffer->Handle() != handle || !buffer->IsInBounds(vaddr, size)) {
		return false;
	}
	TouchBuffer(*buffer);
	return true;
}

void BufferCache::EnsureBufferContents(uint64_t vaddr, uint64_t size) {
	auto& buffer = m_slot_buffers[FindBuffer(vaddr, size)];
	(void)SynchronizeBuffer(buffer, vaddr, size, false, false);
}

void BufferCache::TouchBuffer(const Buffer& buffer) {
	m_lru_cache.Touch(buffer.lru_id, m_gc_tick);
}

void BufferCache::DeleteBuffer(BufferId id) {
	Unregister(id);
	if (m_scheduler.Active()) {
		m_scheduler.DeferHostOperation([this, id] {
			WaitReadbackQueueCopies(m_slot_buffers[id].Handle());
			m_slot_buffers.erase(id);
		});
	} else {
		m_slot_buffers.erase(id);
	}
}

void BufferCache::CollectDownloadCopies(const Buffer& buffer, uint64_t vaddr, uint64_t size,
                                        std::vector<vk::BufferCopy>& copies,
                                        uint64_t&                    total_size) {
	const auto buffer_address = buffer.CpuAddress();
	m_memory_tracker.ForEachDownloadRange<false>(
	    vaddr, size, [&](uint64_t address, uint64_t bytes) noexcept {
		    m_memory_tracker.ValidateGpuDirtyPages(m_gpu_modified_ranges, address, bytes,
		                                           "buffer download");
		    m_gpu_modified_ranges.ForEachInRange(address, bytes, [&](uint64_t start, uint64_t end) {
			    copies.emplace_back(start - buffer_address, total_size, end - start);
			    total_size += Common::AlignUp(end - start, 64);
		    });
		    if (m_gpu_modified_ranges.Subtract(address, bytes)) {
			    NoteGpuModifiedChange(address, bytes, false);
		    }
		    ForgetColorMetadataChecks(address, bytes);
	    });
	if (!copies.empty()) {
		Common::DebugCounters::Add(Common::DebugCounters::Counter::BufferDownloadBytes, total_size);
	}
}

template <bool async>
bool BufferCache::DownloadBufferMemory(Buffer& buffer, uint64_t vaddr, uint64_t size) {
	std::vector<vk::BufferCopy> copies;
	uint64_t                    total_size     = 0;
	const auto                  buffer_address = buffer.CpuAddress();
	CollectDownloadCopies(buffer, vaddr, size, copies, total_size);
	if (copies.empty()) {
		return false;
	}

	if constexpr (!async) {
		if (DownloadOnReadbackQueue(buffer, copies, total_size)) {
#if defined(ANYPS5_KYTY)
			Common::LeverStats::MarkFault(Common::LeverStats::MarkQueue);
#endif
			return true;
		}
#if defined(ANYPS5_KYTY)
		Common::LeverStats::MarkFault(Common::LeverStats::MarkFlush);
#endif
	}
	auto download = m_download_buffer.MapDownload(total_size, 64);
	for (auto& copy: copies) {
		copy.dstOffset += download.offset;
	}

	auto& command = m_scheduler.Current();
	command.EndRendering();
	const auto              native = command.Handle();
	vk::BufferMemoryBarrier before {};
	before.srcAccessMask       = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	before.dstAccessMask       = vk::AccessFlagBits::eTransferRead;
	before.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	before.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	before.buffer              = buffer.Handle();
	before.offset              = 0;
	before.size                = buffer.Size();
	native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
	                       vk::PipelineStageFlagBits::eTransfer, {}, 0, nullptr, 1, &before, 0,
	                       nullptr);
	native.copyBuffer(buffer.Handle(), download.buffer->Handle(),
	                  static_cast<uint32_t>(copies.size()), copies.data());

	auto after          = before;
	after.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
	after.dstAccessMask = vk::AccessFlagBits::eHostRead;
	after.buffer        = download.buffer->Handle();
	after.offset        = download.offset;
	after.size          = total_size;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
	                       vk::PipelineStageFlagBits::eAllCommands |
	                           vk::PipelineStageFlagBits::eHost,
	                       {}, 0, nullptr, 1, &after, 0, nullptr);
	uint64_t written_begin = UINT64_MAX;
	uint64_t written_end   = 0;
	for (const auto& copy: copies) {
		written_begin = std::min(written_begin, buffer_address + copy.srcOffset);
		written_end   = std::max(written_end, buffer_address + copy.srcOffset + copy.size);
	}
	auto publish = [total_size, buffer_address, tick = m_scheduler.CurrentTick(), copies = std::move(copies),
	                download = std::move(download)] {
		const auto start = StartReadbackTrace();
		download.buffer->Invalidate(download.offset, total_size);
		const auto invalidated = start != 0 ? SteadyNs() : 0;
		for (const auto& copy: copies) {
			Libs::LibKernel::Memory::WriteBacking(
			    buffer_address + copy.srcOffset,
			    download.mapped + (copy.dstOffset - download.offset), copy.size);
		}
		if (start != 0) {
			NoteSlowReadback(ReadbackTracePath::Publish, tick, tick, 0, total_size,
			                 {start, start, start, invalidated, SteadyNs()});
		}
	};
	if constexpr (async) {
		m_scheduler.DeferPriorityOperation(std::move(publish), written_begin,
		                                   written_end - written_begin);
	} else {
		const auto tick = m_scheduler.CurrentTick();
		m_scheduler.Wait(tick);
		m_scheduler.WaitPriorityOperations(tick);
		publish();
	}
	return true;
}

static bool WriteFaultBlocks() {
	static const bool on = [] {
		const char* value = std::getenv("KYTY_WRITE_FAULT_BLOCKS");
		return value == nullptr || value[0] != '0';
	}();
	return on;
}

static bool WriteFaultFastPath() {
	static const bool on = [] {
		const char* value = std::getenv("KYTY_WRITE_FAULT_FAST_PATH");
		return value == nullptr || value[0] != '0';
	}();
	return on;
}

BufferCache::BufferCache(GraphicContext& graphics, CommandScheduler& scheduler,
                         PageManager& page_manager, TextureCache& texture_cache, RenderContext* resources)
    : m_graphics(graphics), m_scheduler(scheduler), m_resources(resources),
      m_fault_manager(graphics, scheduler, *this),
      m_gds_buffer(graphics, scheduler, MemoryUsage::Stream, 0, AllFlags, GdsBufferSize),
#if defined(ANYPS5_KYTY)
      m_bda_pagetable_buffer(SparseAddressTable::Create(graphics, scheduler, BDA_PAGETABLE_SIZE, AllFlags)),
#else
      m_bda_pagetable_buffer(graphics, scheduler, MemoryUsage::DeviceLocal, 0, AllFlags,
                             BDA_PAGETABLE_SIZE),
#endif
      m_memory_tracker(page_manager),
      m_staging_buffer(graphics, scheduler, MemoryUsage::Upload, 512 * MiB),
      m_stream_buffer(graphics, scheduler, MemoryUsage::Stream, 64 * MiB),
      m_download_buffer(graphics, scheduler, MemoryUsage::Download, 64 * MiB),
      m_device_buffer(graphics, scheduler, MemoryUsage::DeviceLocal, 128 * MiB),
      m_texture_cache(texture_cache) {
	(void)WriteFaultBlocks();
	(void)WriteFaultFastPath();
	if (InPlaceMemory::Requested()) {
		m_in_place = std::make_unique<InPlaceMemory>();
	}
	std::memset(m_gds_buffer.Mapped().data(), 0, static_cast<size_t>(m_gds_buffer.Size()));
	m_gds_buffer.Flush(0, m_gds_buffer.Size());
	SetVulkanObjectNameF(m_graphics.device, m_bda_pagetable_buffer.Handle(),
	                     "BDA Page Table Buffer");
	m_scheduler.BeginCommand();
#if defined(ANYPS5_KYTY)
	if (!SparseAddressTable::Reserve(m_scheduler, m_bda_pagetable_buffer.Size() - sizeof(vk::DeviceAddress),
	                                 sizeof(vk::DeviceAddress)))
#endif
	{
		m_bda_pagetable_buffer.Fill(0, m_bda_pagetable_buffer.Size(), 0);
	}
	auto* fault = m_fault_manager.GetFaultBuffer();
	fault->Fill(0, fault->Size(), 0);
	const auto null_id =
	    m_slot_buffers.insert(m_graphics, m_scheduler, MemoryUsage::DeviceLocal, 0, AllFlags, 16);
	EXIT_IF(null_id != NULL_BUFFER_ID);
	SetVulkanObjectNameF(m_graphics.device, GetBuffer(null_id).Handle(), "Kyty.NullBuffer");
	GetBuffer(null_id).Fill(0, 16, 0);
	m_scheduler.SetSubmitHook(
	    [](void* self, CommandBuffer& command) {
		    static_cast<BufferCache*>(self)->RecordMirrorCopies(command);
	    },
	    this);
	if (EagerReadbackOn()) {
		m_eager = std::make_unique<EagerReadback>();
		LogEagerReadbackSettings(m_eager->windows.Parameters(), EagerReadback::SlotCount);
	}
	if (!m_graphics.CanReportMemoryUsage()) {
		return;
	}
	constexpr int64_t GiB              = 1024ll * 1024 * 1024;
	constexpr int64_t target_threshold = 8 * GiB;
	const auto        budget =
	    static_cast<int64_t>(std::min<uint64_t>(m_graphics.GetTotalMemoryBudget(), INT64_MAX));
	const auto threshold = std::min(budget, target_threshold);
	const auto expected  = std::min(budget - 6 * threshold / 10, budget - GiB);
	const auto critical  = std::min(budget - 2 * threshold / 10, budget - GiB / 2);
	m_trigger_gc_memory  = static_cast<uint64_t>(std::max<int64_t>(expected, GiB));
	m_critical_gc_memory = static_cast<uint64_t>(std::max<int64_t>(critical, 2 * GiB));
}

BufferCache::~BufferCache() {
	m_scheduler.SetSubmitHook(nullptr, nullptr);
#if defined(ANYPS5_KYTY)
	SparseAddressTable::Close(m_scheduler);
#endif
	if (m_scatter_pipeline) {
		m_graphics.device.destroyPipeline(m_scatter_pipeline);
	}
	if (m_scatter_layout) {
		m_graphics.device.destroyPipelineLayout(m_scatter_layout);
	}
	if (m_readback.pool) {
		m_graphics.device.destroyFence(m_readback.fence);
		m_graphics.device.destroyCommandPool(m_readback.pool);
	}
	for (auto& slot: m_readback_slots) {
		if (slot.queue.pool) {
			(void)m_graphics.device.waitForFences(1, &slot.queue.fence, VK_TRUE, UINT64_MAX);
			m_graphics.device.destroyFence(slot.queue.fence);
			m_graphics.device.destroyCommandPool(slot.queue.pool);
		}
	}
	if (!m_gpu_modified_ranges.Empty()) {
		EXIT("BufferCache: destroyed with pending GPU-modified ranges\n");
	}
	for (const auto& [vaddr, id]: m_buffers) {
		(void)vaddr;
		const auto& buffer = m_slot_buffers[id];
		if (m_memory_tracker.IsRegionGpuModified(buffer.CpuAddress(), buffer.Size())) {
			EXIT("BufferCache: destroyed with GPU-modified buffer\n");
		}
	}
}

void BufferCache::InvalidateMemory(uint64_t vaddr, uint64_t size, bool guest_fault) {
	for (;;) {
		bool gpu_modified = false;
		m_memory_tracker.InvalidateRegion(vaddr, size, [&gpu_modified] { gpu_modified = true; });
		if (!gpu_modified) {
			return;
		}
		ReadMemory(vaddr, size, true, guest_fault);
	}
}

void BufferCache::InvalidateMemoryForWrite(uint64_t vaddr, uint64_t size) {
	if (!GuestRange {vaddr, size}.Valid()) {
		EXIT("BufferCache: invalid memory-invalidation range\n");
	}
	bool requested = false;
	m_memory_tracker.InvalidateRegion(vaddr, size, [&] {
		if (std::exchange(requested, true)) return;
		if (GuestGpu::IsGpuThread()) {
			DiscardGpuWrites(vaddr, size);
			return;
		}
		m_scheduler.Context().GetGpu().SendUrgentCommandSync([this, vaddr, size] { DiscardGpuWrites(vaddr, size); });
	});
}

void BufferCache::DiscardGpuWrites(uint64_t vaddr, uint64_t size) {
	const auto end   = vaddr + size;
	const auto first = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
	const auto last  = Common::AlignUp(end, TRACKER_PAGE_SIZE);
	if (!IsRegionRegistered(vaddr, size)) {
		return;
	}
	if (const auto inflight = InFlightReadbackTick(first, last); inflight != 0) {
		m_scheduler.Wait(inflight);
		m_scheduler.WaitPriorityOperations(inflight);
		std::erase_if(m_inflight_readbacks,
		              [inflight](const InFlightReadback& readback) { return readback.tick <= inflight && !readback.eager; });
	}
	if (m_eager) {
		SettleEagerReadbacks(first, last);
	}
	for (const auto& [begin, stop]: {std::pair {first, vaddr}, std::pair {end, last}}) {
		if (begin >= stop || !m_gpu_modified_ranges.Intersects(begin, stop - begin)) continue;
		auto& buffer = m_slot_buffers[FindBuffer(Common::AlignDown(begin, TRACKER_PAGE_SIZE), TRACKER_PAGE_SIZE)];
		(void)DownloadBufferMemory<false>(buffer, begin, stop - begin);
	}
	if (m_gpu_modified_ranges.Subtract(first, last - first)) {
		NoteGpuModifiedChange(first, last - first, false);
	}
	ForgetColorMetadataChecks(first, last - first);
	UnmarkGpuModified(first, last - first);
	m_memory_tracker.MarkRegionAsCpuModified(vaddr, size);
}

void BufferCache::InvalidateUnlessGpuModified(uint64_t vaddr, uint64_t size) noexcept {
	if (GuestRange {vaddr, size}.Valid()) {
		m_memory_tracker.InvalidateRegion(vaddr, size, [] {});
	}
}

BufferCache::WriteFaultOwner BufferCache::InvalidateGuestWriteFault(uint64_t vaddr) {
	static constexpr uint64_t FaultBlockSize = CommandBlocks::BlockSize;
	const auto page       = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
	const auto block      = Common::AlignDown(page, FaultBlockSize);
	const bool command    = m_memory_tracker.IsCommandBlock(page);
	const bool segment    = !command && m_memory_tracker.IsSegmentBlock(page);
	const bool open_block = (command || segment) && WriteFaultBlocks();
	const auto owner_of   = [&](bool gpu, bool tracked) {
		return command   ? WriteFaultOwner::CommandBuffer
		       : segment ? WriteFaultOwner::CommandSegment
		       : gpu     ? WriteFaultOwner::GpuNeighbor
		       : tracked ? WriteFaultOwner::Buffer
		                 : WriteFaultOwner::Other;
	};
	const auto end  = block + FaultBlockSize;
	uint64_t   mark = TRACKER_PAGE_SIZE;
	if (!open_block && page >= TRACKER_PAGE_SIZE && GuestRange {page - TRACKER_PAGE_SIZE, end - page}.Valid() &&
	    m_memory_tracker.IsRegionCpuModified(page - TRACKER_PAGE_SIZE, TRACKER_PAGE_SIZE) &&
	    !m_memory_tracker.IsRegionGpuModified(page, end - page)) {
		mark = end - page;
	}
	auto& stats   = g_write_block_stats;
	bool  gpu_any = false;
	if (m_memory_tracker.WriteFaultFindsOpen(page, FaultBlockSize, open_block, mark, &gpu_any)) {
		stats.already_open.fetch_add(1, std::memory_order_relaxed);
		return owner_of(gpu_any, false);
	}
	const auto probe = m_memory_tracker.FaultWrite(page, FaultBlockSize, open_block, mark);
	const auto owner = owner_of(probe.gpu, probe.tracked);
	if (m_in_place && (command || segment) && probe.tracked) {
		m_in_place->RequestConversion(page);
	}
	if (probe.opened != 0) {
		stats.blocks.fetch_add(1, std::memory_order_relaxed);
		stats.pages.fetch_add(probe.opened, std::memory_order_relaxed);
	}
	if (!probe.done) {
		if (mark == TRACKER_PAGE_SIZE) {
			InvalidateMemory(vaddr, 1, true);
		} else {
			InvalidateMemory(page, mark, true);
		}
	}
	return owner;
}

BufferCache::WriteFaultOwner BufferCache::InvalidateFaultedPage(uint64_t vaddr) {
	static constexpr uint64_t FaultBlockSize = CommandBlocks::BlockSize;
	static_assert(TRACKER_REGION_SIZE % FaultBlockSize == 0);
	const auto page  = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
	auto       owner = WriteFaultOwner::Other;
	if (m_eager && !GuestGpu::IsGpuThread() && !GuestGpu::IsCommandProcessorThread()) {
		m_eager->windows.NoteGuestWrite(vaddr);
	}
	if (ReadbackStudyOn() && !GuestGpu::IsGpuThread() && !GuestGpu::IsCommandProcessorThread()) {
		g_readback_study.NoteGuestWrite(
		    page, [&] { return m_memory_tracker.IsRegionGpuModified(page, TRACKER_PAGE_SIZE); });
	}
	if (GuestGpu::IsGpuThread() || GuestGpu::IsCommandProcessorThread() ||
	    !GuestRange {Common::AlignDown(page, FaultBlockSize), FaultBlockSize}.Valid()) {
		m_memory_tracker.NoteGuestWriteFault(page);
	} else if (WriteFaultFastPath()) {
		return InvalidateGuestWriteFault(vaddr);
	} else {
		const bool command = m_memory_tracker.IsCommandBlock(page);
		const bool segment = !command && m_memory_tracker.IsSegmentBlock(page);
		const auto probe   = m_memory_tracker.OpenWriteBlock(page, FaultBlockSize, (command || segment) && WriteFaultBlocks());
		if (m_in_place && (command || segment) && probe.tracked) {
			m_in_place->RequestConversion(page);
		}
		owner              = command       ? WriteFaultOwner::CommandBuffer
		                     : segment       ? WriteFaultOwner::CommandSegment
		                     : probe.gpu     ? WriteFaultOwner::GpuNeighbor
		                     : probe.tracked ? WriteFaultOwner::Buffer
		                                     : WriteFaultOwner::Other;
		if (probe.opened != 0) {
			auto& stats = g_write_block_stats;
			stats.blocks.fetch_add(1, std::memory_order_relaxed);
			stats.pages.fetch_add(probe.opened, std::memory_order_relaxed);
			return owner;
		}
	}
	const auto end  = Common::AlignDown(page, FaultBlockSize) + FaultBlockSize;
	if (page >= TRACKER_PAGE_SIZE && GuestRange {page - TRACKER_PAGE_SIZE, end - page}.Valid() &&
	    m_memory_tracker.IsRegionCpuModified(page - TRACKER_PAGE_SIZE, TRACKER_PAGE_SIZE) &&
	    !m_memory_tracker.IsRegionGpuModified(page, end - page)) {
		InvalidateMemory(page, end - page, true);
		return owner;
	}
	InvalidateMemory(vaddr, 1, true);
	return owner;
}

void BufferCache::CountWriteFault(WriteFaultOwner owner, bool image) {
	auto& stats = g_write_block_stats;
	stats.faults.fetch_add(1, std::memory_order_relaxed);
	if (image && (owner == WriteFaultOwner::CommandBuffer || owner == WriteFaultOwner::CommandSegment)) {
		stats.command_image.fetch_add(1, std::memory_order_relaxed);
	}
	auto& counter = owner == WriteFaultOwner::CommandBuffer    ? stats.command
	                : owner == WriteFaultOwner::CommandSegment ? stats.segment
	                : owner == WriteFaultOwner::GpuNeighbor    ? stats.gpu
	                : image                                 ? stats.image
	                : owner == WriteFaultOwner::Buffer      ? stats.buffer
	                                                        : stats.other;
	counter.fetch_add(1, std::memory_order_relaxed);
}

void BufferCache::ReadMemory(uint64_t vaddr, uint64_t size, bool is_write, bool guest_fault) {
	if (!GuestGpu::IsGpuThread() && CommandScheduler::InDeferredOperation()) {
		EXIT("unsupported buffer readback from an asynchronous GPU completion, "
		     "addr=0x%016" PRIx64 " size=0x%016" PRIx64 "\n",
		     vaddr, size);
	}
	if (!GuestGpu::IsGpuThread()) {
		ReadMemoryAsync(vaddr, size, is_write, guest_fault);
		return;
	}
	m_scheduler.Context().GetGpu().SendUrgentCommandSync([this, vaddr, size, is_write, guest_fault] {
		if (is_write && !IsRegionRegistered(vaddr, size)) {
			return;
		}
		if (TryGuestReadFromFeedback(vaddr, size, is_write)) {
#if defined(ANYPS5_KYTY)
			Common::LeverStats::MarkFault(Common::LeverStats::MarkFeedback);
#endif
			return;
		}
		if (const auto in_place = InPlaceGpuWriteTick(vaddr, size); in_place != 0) {
			InPlaceMemory::NoteReadWait();
			m_scheduler.Wait(in_place);
		}
		auto&      buffer    = m_slot_buffers[FindBuffer(vaddr, size)];
		const auto read_size = guest_fault ? ReadAheadSize(buffer, vaddr, size) : size;

		const auto pages_begin = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
		const auto pages_end   = Common::AlignUp(vaddr + read_size, TRACKER_PAGE_SIZE);
		if (const auto inflight = InFlightReadbackTick(pages_begin, pages_end); inflight != 0) {
			m_scheduler.Wait(inflight);
			m_scheduler.WaitPriorityOperations(inflight);
			std::erase_if(m_inflight_readbacks, [inflight](const InFlightReadback& readback) {
				return readback.tick <= inflight && !readback.eager;
			});
		}
		if (m_eager) {
			SettleEagerReadbacks(pages_begin, pages_end);
		}
		if (DownloadBufferMemory<false>(buffer, vaddr, read_size) ||
		    !m_gpu_modified_ranges.Intersects(pages_begin, pages_end - pages_begin)) {
			UnmarkGpuModified(vaddr, read_size);
		}
		if (is_write) {
			m_memory_tracker.MarkRegionAsCpuModified(vaddr, size);
		}
	}, false);
}

void BufferCache::ReadMemoryAsync(uint64_t vaddr, uint64_t size, bool is_write, bool guest_fault) {
	const bool command_processor = GuestGpu::IsCommandProcessorThread();
	const auto started           = SteadyNs();
	ReadMemoryAsyncTimed(vaddr, size, is_write, guest_fault, command_processor);
	auto&      stats   = g_readback_stats;
	const auto elapsed = static_cast<uint64_t>(SteadyNs() - started);
	(command_processor ? stats.cp_reads : stats.other_reads).fetch_add(1, std::memory_order_relaxed);
	(command_processor ? stats.cp_ns : stats.other_ns).fetch_add(elapsed, std::memory_order_relaxed);
}

void BufferCache::AllowReplayAfterReadback() noexcept {
	g_readback_replay = {.allowed = true};
}

bool BufferCache::TakeReplayAfterReadback(uint64_t* begin, uint64_t* end) noexcept {
	const auto replay = std::exchange(g_readback_replay, {});
	*begin            = replay.begin;
	*end              = replay.end;
	return replay.published;
}

void BufferCache::NoteReplayAfterReadback(bool replayed) noexcept {
	(replayed ? g_readback_stats.replayed_after_copy : g_readback_stats.waited_after_copy)
	    .fetch_add(1, std::memory_order_relaxed);
}

void BufferCache::WaitReadbackRelease() {
	m_scheduler.Context().GetGpu().SendReadbackCommandSync([] {});
}

void BufferCache::NoteReplayedRead() {
	g_readback_stats.other_replayed.fetch_add(1, std::memory_order_relaxed);
}

void BufferCache::NoteStagedCommandProcessorRead() {
	g_readback_stats.cp_staged.fetch_add(1, std::memory_order_relaxed);
}

void BufferCache::LogWriteBlockSummary() {
	auto&      stats = g_write_block_stats;
	const auto now   = SteadyNs();
	auto       last  = stats.last_line.load(std::memory_order_relaxed);
	if (last == 0) {
		stats.last_line.compare_exchange_strong(last, now, std::memory_order_relaxed);
		return;
	}
	if (now - last < 10'000'000'000 || !stats.last_line.compare_exchange_strong(last, now, std::memory_order_relaxed)) {
		return;
	}
	const auto faults   = stats.faults.exchange(0, std::memory_order_relaxed);
	const auto blocks   = stats.blocks.exchange(0, std::memory_order_relaxed);
	const auto pages    = stats.pages.exchange(0, std::memory_order_relaxed);
	const auto uploaded = stats.uploaded.exchange(0, std::memory_order_relaxed);
	const auto command  = stats.command.exchange(0, std::memory_order_relaxed);
	const auto segment  = stats.segment.exchange(0, std::memory_order_relaxed);
	const auto gpu      = stats.gpu.exchange(0, std::memory_order_relaxed);
	const auto image    = stats.image.exchange(0, std::memory_order_relaxed);
	const auto buffer   = stats.buffer.exchange(0, std::memory_order_relaxed);
	const auto other    = stats.other.exchange(0, std::memory_order_relaxed);
	const auto open     = stats.already_open.exchange(0, std::memory_order_relaxed);
	const auto cmd_img  = stats.command_image.exchange(0, std::memory_order_relaxed);
	const auto opened   = RegionManager::TakeOpenedUploadBytes();
	const auto written  = MemoryTracker::TakeWrittenUploadStats();
	const auto tracker  = TrackingSpinLock::TakeContention(SpinLockClass::Tracker);
	const auto pagelock = TrackingSpinLock::TakeContention(SpinLockClass::Pages);
	const auto textures = TrackingSpinLock::TakeContention(SpinLockClass::Textures);
	const auto others   = TrackingSpinLock::TakeContention(SpinLockClass::Other);
	const auto seconds  = static_cast<double>(now - last) / 1e9;
	InPlaceMemory::LogSummary(seconds);
	if (tracker.waits + pagelock.waits + textures.waits + others.waits != 0) {
		::Log::WriteToConsoleAndLog(fmt::format(
		    "[kyty-locks] summary of the last {:.0f} s: contended acquisitions of a TrackingSpinLock and time spent waiting: "
		    "{} on tracker regions ({:.1f} ms), {} on page manager regions ({:.1f} ms), {} on the texture cache ({:.1f} ms), {} "
		    "on others ({:.1f} ms)\n",
		    seconds, tracker.waits, static_cast<double>(tracker.ns) / 1e6, pagelock.waits,
		    static_cast<double>(pagelock.ns) / 1e6, textures.waits, static_cast<double>(textures.ns) / 1e6, others.waits,
		    static_cast<double>(others.ns) / 1e6));
	}
	if (faults == 0 && uploaded == 0 && written.uploads == 0) {
		return;
	}
	::Log::WriteToConsoleAndLog(fmt::format(
	    "[kyty-write-blocks] summary of the last {:.0f} s: {} guest write faults, {} opened their 64 KiB block ({} clean pages "
	    "marked written with them), {} left to the page path; {:.1f} MiB of buffer uploads; faults by owner, first match: {} in "
	    "a command buffer the CP read, {} elsewhere in a command buffer segment, {} in a block with a page the GPU wrote, {} "
	    "watched by an image or texture, {} in a buffer of the cache, {} other; {:.1f} MiB of pages opened with a block handed "
	    "to uploads; {} found their page already open, {} in command memory also watched by an image or table; {} uploads of "
	    "buffers the GPU writes, {} copies made again for pages the guest wrote during the copy, {} uploads that kept the "
	    "region locks through the copy\n",
	    seconds, faults, blocks, pages, faults - std::min(faults, blocks),
	    static_cast<double>(uploaded) / (1024.0 * 1024.0), command, segment, gpu, image, buffer, other,
	    static_cast<double>(opened) / (1024.0 * 1024.0), open, cmd_img, written.uploads, written.again, written.locked));
}

void BufferCache::LogReadbackSummary() {
	LogWriteBlockSummary();
	auto&      stats = g_readback_stats;
	const auto now   = SteadyNs();
	auto       last  = stats.last_line.load(std::memory_order_relaxed);
	if (last == 0) {
		stats.last_line.compare_exchange_strong(last, now, std::memory_order_relaxed);
		return;
	}
	if (now - last < 10'000'000'000 || !stats.last_line.compare_exchange_strong(last, now, std::memory_order_relaxed)) {
		return;
	}
	if (ReadbackStudyOn()) {
		g_readback_study.Log(static_cast<double>(now - last) / 1e9);
	}
	if (EagerReadbackOn()) {
		LogEagerReadbackSummary(static_cast<double>(now - last) / 1e9, EagerReadbackSettings());
	}
	const auto cp_reads    = stats.cp_reads.exchange(0, std::memory_order_relaxed);
	const auto other_reads = stats.other_reads.exchange(0, std::memory_order_relaxed);
	const auto cp_ns       = stats.cp_ns.exchange(0, std::memory_order_relaxed);
	const auto other_ns    = stats.other_ns.exchange(0, std::memory_order_relaxed);
	const auto ordered     = stats.cp_ordered.exchange(0, std::memory_order_relaxed);
	const auto ordered_ns  = stats.cp_ordered_ns.exchange(0, std::memory_order_relaxed);
	const auto not_waited  = stats.cp_not_waited.exchange(0, std::memory_order_relaxed);
	const auto gpu_bytes   = stats.other_gpu_bytes.exchange(0, std::memory_order_relaxed);
	const auto false_share = stats.other_false_sharing.exchange(0, std::memory_order_relaxed);
	const auto staged      = stats.cp_staged.exchange(0, std::memory_order_relaxed);
	const auto replayed    = stats.other_replayed.exchange(0, std::memory_order_relaxed);
	const auto dispatch_ns = stats.other_dispatch_ns.exchange(0, std::memory_order_relaxed);
	const auto wait_ns     = stats.other_wait_ns.exchange(0, std::memory_order_relaxed);
	const auto release_ns  = stats.other_release_ns.exchange(0, std::memory_order_relaxed);
	const auto async_rel   = stats.released_async.exchange(0, std::memory_order_relaxed);
	const auto replayed_cp = stats.replayed_after_copy.exchange(0, std::memory_order_relaxed);
	const auto waited_cp   = stats.waited_after_copy.exchange(0, std::memory_order_relaxed);
	if (cp_reads + other_reads + staged + replayed == 0) {
		return;
	}
	const auto seconds = [](uint64_t ns) { return static_cast<double>(ns) / 1e9; };
	::Log::WriteToConsoleAndLog(fmt::format(
	    "[kyty-readback] summary of the last {:.0f} s: command processor {} readbacks in {:.3f} s ({} after the "
	    "operations it is ordered after only, {:.3f} s waiting for them, {} operations not waited for), {} register "
	    "tables read without a fault; other threads {} readbacks in {:.3f} s ({} of faulted reads on bytes the GPU "
	    "wrote, {} on other bytes of a GPU written page, {} on other bytes replayed on the backing view without a readback; "
	    "{:.3f} s handing them to the execution thread, {:.3f} s waiting for the GPU copy, {:.3f} s releasing them through "
	    "the execution thread; {} released without waiting, the faulted instruction replayed on the copy {} times and "
	    "waiting for the release {} times){}\n",
	    seconds(static_cast<uint64_t>(now - last)), cp_reads, seconds(cp_ns), ordered, seconds(ordered_ns), not_waited,
	    staged, other_reads, seconds(other_ns), gpu_bytes, false_share, replayed, seconds(dispatch_ns), seconds(wait_ns),
	    seconds(release_ns), async_rel, replayed_cp, waited_cp,
	    stats.line_overflow.load(std::memory_order_relaxed) ? "; GPU line table overflowed" : ""));
}

void BufferCache::ReadMemoryAsyncTimed(uint64_t vaddr, uint64_t size, bool is_write, bool guest_fault,
                                       bool command_processor) {
	auto&             gpu         = m_scheduler.Context().GetGpu();
	uint64_t          tick        = 0;
	uint64_t          read_size   = size;
	uint64_t          pages_begin = 0;
	uint64_t          pages_end   = 0;
	ReadbackQueueRead queue_read;
	const bool        ordered        = command_processor;
	const bool        readback_queue = !command_processor || ordered;
	if (ordered) {
		const auto started = SteadyNs();
		const auto skipped = gpu.WaitForOrderedOperations(
		    Common::AlignDown(vaddr, TRACKER_PAGE_SIZE), Common::AlignUp(vaddr + size, TRACKER_PAGE_SIZE) + ReadAheadLimit);
		auto& stats = g_readback_stats;
		stats.cp_ordered.fetch_add(1, std::memory_order_relaxed);
		stats.cp_ordered_ns.fetch_add(static_cast<uint64_t>(SteadyNs() - started), std::memory_order_relaxed);
		stats.cp_not_waited.fetch_add(skipped, std::memory_order_relaxed);
	}
	auto&      split          = g_readback_stats;
	const auto dispatch_start = SteadyNs();
	const bool              study       = !command_processor && ReadbackStudyOn();
	const uint32_t          study_kind  = !guest_fault ? ReadbackStudy::Other
	                                      : is_write   ? ReadbackStudy::Write
	                                                   : ReadbackStudy::Read;
	uint32_t                study_path  = ReadbackStudy::None;
	bool                    study_flush = false;
	std::array<uint64_t, 3> phases {};
	const auto              note_split  = [&](std::atomic<uint64_t>& counter, int64_t since, uint64_t& phase) {
		if (!command_processor) {
			phase = static_cast<uint64_t>(SteadyNs() - since);
			counter.fetch_add(phase, std::memory_order_relaxed);
		}
	};
	gpu.SendReadbackCommandSync([&] {
		if (is_write && !IsRegionRegistered(vaddr, size)) {
			return;
		}
		if (m_eager) {
			NoteEagerFault(vaddr, size, guest_fault, command_processor);
		}
		if (TryGuestReadFromFeedback(vaddr, size, is_write)) {
			return;
		}
		auto& buffer = m_slot_buffers[FindBuffer(vaddr, size)];
		read_size    = guest_fault ? ReadAheadSize(buffer, vaddr, size) : size;
		pages_begin  = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
		pages_end    = Common::AlignUp(vaddr + read_size, TRACKER_PAGE_SIZE);
		tick         = InFlightReadbackTick(pages_begin, pages_end);
		if (m_eager && tick != 0 && m_eager->CopyPending(pages_begin, pages_end, false)) {
			Count(g_eager_stats.waited);
		}
		if (const auto in_place = InPlaceGpuWriteTick(pages_begin, pages_end - pages_begin); in_place != 0) {
			InPlaceMemory::NoteReadWait();
			tick = std::max(tick, in_place);
		}
		NoteReadbackWait(pages_begin, pages_end, false,
		                 m_write_ticks.Latest(pages_begin, pages_end) >= m_scheduler.CurrentTick());
		if (study) {
			StudyReadback(buffer, vaddr, size, pages_begin, pages_end, tick, study_kind);
		}
		const bool guest_read = guest_fault && !is_write;
		if (guest_read && !command_processor) {
			(m_gpu_modified_ranges.Intersects(vaddr, size) ? g_readback_stats.other_gpu_bytes
			                                                : g_readback_stats.other_false_sharing)
			    .fetch_add(1, std::memory_order_relaxed);
		}
		if (tick == 0 && readback_queue &&
		    StartReadbackQueueRead(buffer, vaddr, read_size, pages_begin, pages_end, queue_read,
		                           guest_read)) {
			tick = queue_read.recorded;
		} else if (DownloadBufferMemory<true>(buffer, vaddr, read_size)) {
			const auto recorded = m_scheduler.CurrentTick();
			m_inflight_readbacks.push_back({pages_begin, pages_end, recorded});
			tick = std::max(tick, recorded);
		}
		if (study) {
			study_path = queue_read.slot != nullptr ? ReadbackStudy::Queue
			             : tick != 0                ? ReadbackStudy::Timeline
			                                        : ReadbackStudy::None;
			g_readback_study.Commit(study_path);
		}
		if (guest_read) {
			NoteGuestReadPages(pages_begin, pages_end);
		}
		if (tick == 0) {
			ReleaseReadback(vaddr, size, pages_begin, pages_end, 0, is_write);
			return;
		}
		if (queue_read.slot == nullptr && tick >= m_scheduler.CurrentTick()) {
			study_flush = true;
			m_scheduler.Flush();
		}
	});
	note_split(split.other_dispatch_ns, dispatch_start, phases[0]);
	if (tick == 0) {
		if (study) {
			g_readback_study.NoteTimes(study_kind, study_path, phases, study_flush);
		}
		return;
	}
	const bool replay_after = g_readback_replay.allowed && !is_write && !command_processor;
	const auto release      = [&](Common::UniqueFunction<void>&& operation) {
		const auto release_start = SteadyNs();
		if (replay_after && gpu.PostReadbackCommand(std::move(operation))) {
			g_readback_replay.published = true;
			g_readback_replay.begin     = vaddr;
			g_readback_replay.end       = vaddr + read_size;
			split.released_async.fetch_add(1, std::memory_order_relaxed);
		} else {
			gpu.SendReadbackCommandSync(std::move(operation));
		}
		note_split(split.other_release_ns, release_start, phases[2]);
	};
	const auto wait_start = SteadyNs();
	if (queue_read.slot != nullptr) {
		FinishReadbackQueueRead(queue_read);
		note_split(split.other_wait_ns, wait_start, phases[1]);
		release([this, vaddr, size, pages_begin, pages_end, is_write, recorded = queue_read.recorded,
		         followers = std::move(queue_read.followers)] {
			const auto own = std::find_if(m_inflight_readbacks.begin(), m_inflight_readbacks.end(),
			                              [&](const InFlightReadback& readback) {
				                              return readback.begin == pages_begin &&
				                                     readback.end == pages_end &&
				                                     readback.tick == recorded;
			                              });
			if (own != m_inflight_readbacks.end()) {
				m_inflight_readbacks.erase(own);
			}
			ReleaseReadback(vaddr, size, pages_begin, pages_end, 0, is_write);
			if (!followers.empty()) {
				std::vector<uint64_t> pages;
				pages.reserve(followers.size());
				for (const auto& follower: followers) {
					pages.push_back(follower.page);
				}
				std::sort(pages.begin(), pages.end());
				std::erase_if(m_inflight_readbacks, [&](const InFlightReadback& readback) {
					return readback.tick == recorded &&
					       readback.end - readback.begin == TRACKER_PAGE_SIZE &&
					       std::binary_search(pages.begin(), pages.end(), readback.begin);
				});
				for (const auto& follower: followers) {
					if (InFlightReadbackTick(follower.page, follower.page + TRACKER_PAGE_SIZE) == 0 &&
					    !m_gpu_modified_ranges.Intersects(follower.page, TRACKER_PAGE_SIZE)) {
						UnmarkGpuModified(follower.page, TRACKER_PAGE_SIZE);
					}
				}
			}
		});
	} else {
		const auto trace = StartReadbackTrace();
		const auto submitted = trace != 0 ? m_scheduler.SubmittedTick() : 0;
		m_scheduler.GetMasterSemaphore().Wait(tick);
		const auto gpu_ready = trace != 0 ? SteadyNs() : 0;
		m_scheduler.WaitPriorityOperations(tick);
		note_split(split.other_wait_ns, wait_start, phases[1]);
		if (trace != 0) {
			const auto ready = SteadyNs();
			NoteSlowReadback(ReadbackTracePath::Timeline, tick, tick, submitted, read_size,
			                 {trace, gpu_ready, ready, ready, ready});
		}
		release([this, vaddr, size, pages_begin, pages_end, tick, is_write] {
			ReleaseReadback(vaddr, size, pages_begin, pages_end, tick, is_write);
		});
	}
	if (study) {
		g_readback_study.NoteTimes(study_kind, study_path, phases, study_flush);
	}
}

void BufferCache::StudyReadback(const Buffer& buffer, uint64_t vaddr, uint64_t size, uint64_t pages_begin,
                                uint64_t pages_end, uint64_t inflight, uint32_t kind) {
	static_assert(ReadbackStudy::RecentPages == MaxGuestReadPages &&
	              ReadbackStudy::RecentLifetime == GuestReadPageLifetime);
	auto&      study        = g_readback_study;
	auto&      sample       = study.pending;
	const auto latest_write = [&](uint64_t begin, uint64_t bytes, uint64_t& latest, bool& unknown) {
		bool written = false;
		m_gpu_modified_ranges.ForEachInRange(begin, bytes, [&](uint64_t start, uint64_t end) {
			const auto tick = m_write_ticks.Latest(start, end);
			unknown |= tick == UINT64_MAX;
			latest  = std::max(latest, tick);
			written = true;
			for (const auto& [pending, length]: m_pending_writes) {
				unknown |= pending < end && start < pending + length;
			}
		});
		return written;
	};
	uint64_t   needed    = m_device_address_tick;
	bool       unknown   = false;
	const bool written   = latest_write(pages_begin, pages_end - pages_begin, needed, unknown);
	const bool free_slot = std::ranges::any_of(
	    m_readback_slots, [](const auto& slot) { return !slot.busy.load(std::memory_order_acquire); });
	sample.kind   = kind;
	sample.ready  = written && !unknown && m_scheduler.IsFree(needed);
	sample.reason = inflight != 0                                            ? ReadbackStudy::Joined
	                : !m_graphics.readback_queue || m_device_address_pending ? ReadbackStudy::NoQueue
	                : !written                                               ? ReadbackStudy::Rest
	                : unknown                                                ? ReadbackStudy::PendingWrite
	                : needed > m_scheduler.SubmittedTick()                   ? ReadbackStudy::Unsubmitted
	                : !free_slot                                             ? ReadbackStudy::NoSlot
	                                                                         : ReadbackStudy::Rest;
	if (kind != ReadbackStudy::Write) {
		return;
	}
	const auto faulted_end = std::min(Common::AlignUp(vaddr + size, TRACKER_PAGE_SIZE), pages_end);
	sample.page            = pages_begin;
	sample.page_tick       = 0;
	sample.page_unknown    = false;
	(void)latest_write(pages_begin, TRACKER_PAGE_SIZE, sample.page_tick, sample.page_unknown);
	sample.pages_begin = pages_begin;
	sample.pages_end   = pages_end;
	sample.buffer      = buffer.CpuAddress();
	sample.frame       = m_scheduler.Context().FrameNumber();
	sample.window      = (pages_end - pages_begin) / TRACKER_PAGE_SIZE;
	sample.extra       = (pages_end - faulted_end) / TRACKER_PAGE_SIZE;
	sample.extra_gpu   = 0;
	sample.followers   = 0;
	sample.rejects     = {};
	for (auto page = faulted_end; page < pages_end && sample.extra_gpu < sample.extra_pages.size();
	     page += TRACKER_PAGE_SIZE) {
		if (m_gpu_modified_ranges.Intersects(page, TRACKER_PAGE_SIZE)) {
			sample.extra_pages[sample.extra_gpu++] = page;
		}
	}
	std::erase_if(study.recent, [&](const ReadbackStudy::Recent& entry) {
		return entry.seq + ReadbackStudy::RecentLifetime < study.write_seq;
	});
	sample.candidates = study.recent.size();
	for (const auto& entry: study.recent) {
		const auto page = entry.page;
		const auto end  = page + TRACKER_PAGE_SIZE;
		if (page < pages_end && pages_begin < end) {
			sample.rejects[ReadbackStudy::Overlap]++;
			continue;
		}
		if (!m_gpu_modified_ranges.Intersects(page, TRACKER_PAGE_SIZE)) {
			sample.rejects[ReadbackStudy::NotGpu]++;
			continue;
		}
		if (InFlightReadbackTick(page, end) != 0) {
			sample.rejects[ReadbackStudy::InFlight]++;
			continue;
		}
		if (m_texture_cache.IsRegionGpuModified(page, TRACKER_PAGE_SIZE)) {
			sample.rejects[ReadbackStudy::Texture]++;
			continue;
		}
		const auto* owner = m_page_table.Find(page >> PageTable::kPageBits);
		if (owner == nullptr || !*owner || !m_slot_buffers[*owner].IsInBounds(page, TRACKER_PAGE_SIZE)) {
			sample.rejects[ReadbackStudy::NoBuffer]++;
			continue;
		}
		uint64_t latest       = m_device_address_tick;
		bool     page_unknown = false;
		(void)latest_write(page, TRACKER_PAGE_SIZE, latest, page_unknown);
		if (page_unknown || latest > m_scheduler.SubmittedTick()) {
			sample.rejects[ReadbackStudy::NotSubmitted]++;
			continue;
		}
		if (latest > needed && !m_scheduler.IsFree(latest)) {
			sample.rejects[ReadbackStudy::NotComplete]++;
			continue;
		}
		if (const auto carried = study.CarriedTick(page); carried != 0 && latest <= carried) {
			sample.rejects[ReadbackStudy::Carried]++;
			continue;
		}
		sample.follower_pages[sample.followers++] = {page, latest};
		needed                                    = std::max(needed, latest);
	}
}

void BufferCache::NoteGuestReadPages(uint64_t pages_begin, uint64_t pages_end) {
	const auto read = ++m_guest_reads;
	for (auto page = pages_begin; page < pages_end; page += TRACKER_PAGE_SIZE) {
		auto found = std::ranges::find(m_guest_read_pages, page, &GuestReadPage::page);
		if (found == m_guest_read_pages.end()) {
			if (m_guest_read_pages.size() >= MaxGuestReadPages) {
				found = std::ranges::min_element(m_guest_read_pages, {}, &GuestReadPage::read);
			} else {
				found = m_guest_read_pages.emplace(m_guest_read_pages.end());
			}
			found->page = page;
		}
		found->read = read;
	}
}

bool BufferCache::StartReadbackQueueRead(const Buffer& buffer, uint64_t vaddr, uint64_t size,
                                         uint64_t pages_begin, uint64_t pages_end,
                                         ReadbackQueueRead& read, bool followers) {
	if (!m_graphics.readback_queue || m_device_address_pending) {
		return false;
	}
	uint64_t needed  = m_device_address_tick;
	bool     unknown = false;
	bool     written = false;
	m_gpu_modified_ranges.ForEachInRange(pages_begin, pages_end - pages_begin, [&](uint64_t start,
	                                                                              uint64_t end) {
		const auto latest = m_write_ticks.Latest(start, end);
		unknown |= latest == UINT64_MAX;
		needed  = std::max(needed, latest);
		written = true;
		for (const auto& [pending, bytes]: m_pending_writes) {
			unknown |= pending < end && start < pending + bytes;
		}
	});
	if (!written || unknown || needed > m_scheduler.SubmittedTick()) {
		return false;
	}
	ReadbackQueueSlot* slot = nullptr;
	for (auto& candidate: m_readback_slots) {
		if (!candidate.busy.load(std::memory_order_acquire)) {
			slot = &candidate;
			break;
		}
	}
	if (slot == nullptr) {
		return false;
	}
	read.copies.clear();
	read.followers.clear();
	read.total_size = 0;
	CollectDownloadCopies(buffer, vaddr, size, read.copies, read.total_size);
	if (read.copies.empty()) {
		return false;
	}
	if (followers) {
		std::erase_if(m_guest_read_pages, [&](const GuestReadPage& entry) {
			return entry.read + GuestReadPageLifetime < m_guest_reads;
		});
		for (const auto& entry: m_guest_read_pages) {
			const auto page = entry.page;
			const auto end  = page + TRACKER_PAGE_SIZE;
			if ((page < pages_end && pages_begin < end) ||
			    !m_gpu_modified_ranges.Intersects(page, TRACKER_PAGE_SIZE) ||
			    InFlightReadbackTick(page, end) != 0 ||
			    m_texture_cache.IsRegionGpuModified(page, TRACKER_PAGE_SIZE)) {
				continue;
			}
			const auto* owner = m_page_table.Find(page >> PageTable::kPageBits);
			if (owner == nullptr || !*owner) {
				continue;
			}
			const auto& other = m_slot_buffers[*owner];
			if (!other.IsInBounds(page, TRACKER_PAGE_SIZE)) {
				continue;
			}
			uint64_t latest       = m_device_address_tick;
			bool     page_unknown = false;
			m_gpu_modified_ranges.ForEachInRange(page, TRACKER_PAGE_SIZE,
			                                     [&](uint64_t start, uint64_t finish) {
				                                     const auto tick = m_write_ticks.Latest(start, finish);
				                                     page_unknown |= tick == UINT64_MAX;
				                                     latest = std::max(latest, tick);
				                                     for (const auto& [pending, bytes]: m_pending_writes) {
					                                     page_unknown |=
					                                         pending < finish && start < pending + bytes;
				                                     }
			                                     });
			if (page_unknown || latest > m_scheduler.SubmittedTick() ||
			    (latest > needed && !m_scheduler.IsFree(latest))) {
				continue;
			}
			auto& follower = read.followers.emplace_back();
			CollectDownloadCopies(other, page, TRACKER_PAGE_SIZE, follower.copies, read.total_size);
			if (follower.copies.empty()) {
				read.followers.pop_back();
				continue;
			}
			follower.page           = page;
			follower.buffer_address = other.CpuAddress();
			follower.source         = other.Handle();
			needed                  = std::max(needed, latest);
		}
	}
	slot->follower_sources.clear();
	slot->follower_sources.reserve(read.followers.size());
	for (const auto& follower: read.followers) {
		slot->follower_sources.push_back(follower.source);
	}
	slot->source = buffer.Handle();
	slot->busy.store(true, std::memory_order_release);
	auto& queue  = slot->queue;
	auto& device = m_graphics.device;
	if (!queue.pool) {
		vk::CommandPoolCreateInfo pool_info {};
		pool_info.flags            = vk::CommandPoolCreateFlagBits::eResetCommandBuffer |
		                             vk::CommandPoolCreateFlagBits::eTransient;
		pool_info.queueFamilyIndex = m_graphics.readback_family;
		vk::CommandBufferAllocateInfo allocate {};
		allocate.level              = vk::CommandBufferLevel::ePrimary;
		allocate.commandBufferCount = 1;
		vk::FenceCreateInfo fence_info {};
		fence_info.flags = vk::FenceCreateFlagBits::eSignaled;
		if (device.createCommandPool(&pool_info, nullptr, &queue.pool) != vk::Result::eSuccess ||
		    (allocate.commandPool = queue.pool,
		     device.allocateCommandBuffers(&allocate, &queue.command) != vk::Result::eSuccess) ||
		    device.createFence(&fence_info, nullptr, &queue.fence) != vk::Result::eSuccess) {
			EXIT("BufferCache: could not create the readback queue resources\n");
		}
	}
	if (!queue.staging || queue.staging->Size() < read.total_size) {
		queue.staging = std::make_unique<Buffer>(
		    m_graphics, m_scheduler, MemoryUsage::Download, 0,
		    vk::BufferUsageFlagBits::eTransferDst,
		    std::max<uint64_t>(Common::AlignUp(read.total_size, 1024 * 1024), 1024 * 1024));
	}
	const auto command = queue.command;
	(void)device.resetFences(1, &queue.fence);
	(void)command.reset({});
	vk::CommandBufferBeginInfo begin_info {};
	begin_info.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit;
	(void)command.begin(&begin_info);
#if defined(ANYPS5_KYTY)
	QueueCheckpoints::Mark(m_graphics.device, command, 0, m_scheduler.CurrentTick(), "readback-begin", 0, needed);
#endif
	command.copyBuffer(buffer.Handle(), queue.staging->Handle(),
	                   static_cast<uint32_t>(read.copies.size()), read.copies.data());
	for (const auto& follower: read.followers) {
		command.copyBuffer(follower.source, queue.staging->Handle(),
		                   static_cast<uint32_t>(follower.copies.size()), follower.copies.data());
	}
	vk::BufferMemoryBarrier after {};
	after.srcAccessMask       = vk::AccessFlagBits::eTransferWrite;
	after.dstAccessMask       = vk::AccessFlagBits::eHostRead;
	after.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	after.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	after.buffer              = queue.staging->Handle();
	after.offset              = 0;
	after.size                = read.total_size;
	command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost,
	                        {}, 0, nullptr, 1, &after, 0, nullptr);
	#if defined(ANYPS5_KYTY)
	QueueCheckpoints::Mark(m_graphics.device, command, 0, m_scheduler.CurrentTick(), "readback-end", 0, needed);
#endif
	(void)command.end();
	const auto                      semaphore  = m_scheduler.GetMasterSemaphore().Handle();
	const vk::PipelineStageFlags    wait_stage = vk::PipelineStageFlagBits::eTransfer;
	vk::TimelineSemaphoreSubmitInfo timeline {};
	timeline.waitSemaphoreValueCount = 1;
	timeline.pWaitSemaphoreValues    = &needed;
	vk::SubmitInfo submit {};
	submit.pNext              = &timeline;
	submit.waitSemaphoreCount = 1;
	submit.pWaitSemaphores    = &semaphore;
	submit.pWaitDstStageMask  = &wait_stage;
	submit.commandBufferCount = 1;
	submit.pCommandBuffers    = &command;
	if (m_graphics.readback_queue.submit(1, &submit, queue.fence) != vk::Result::eSuccess) {
		EXIT("BufferCache: readback queue submission failed\n");
	}
	read.slot           = slot;
	read.buffer_address = buffer.CpuAddress();
	read.needed         = needed;
	read.recorded       = m_scheduler.CurrentTick();
	read.published      = std::make_shared<std::atomic<bool>>(false);
	m_inflight_readbacks.push_back({pages_begin, pages_end, read.recorded});
	if (read.followers.empty()) {
		m_scheduler.DeferPriorityOperation(
		    [published = read.published] { published->wait(false, std::memory_order_acquire); },
		    pages_begin, pages_end - pages_begin);
		return true;
	}
	std::vector<std::pair<uint64_t, uint64_t>> ranges;
	ranges.reserve(read.followers.size() + 1);
	ranges.emplace_back(pages_begin, pages_end - pages_begin);
	for (const auto& follower: read.followers) {
		m_inflight_readbacks.push_back({follower.page, follower.page + TRACKER_PAGE_SIZE, read.recorded});
		ranges.emplace_back(follower.page, TRACKER_PAGE_SIZE);
	}
	m_scheduler.DeferPriorityOperation(
	    [published = read.published] { published->wait(false, std::memory_order_acquire); }, ranges);
	return true;
}

void BufferCache::WaitReadbackQueueCopies(vk::Buffer buffer) {
	for (auto& slot: m_readback_slots) {
		if (slot.busy.load(std::memory_order_acquire) &&
		    (slot.source == buffer ||
		     std::ranges::find(slot.follower_sources, buffer) != slot.follower_sources.end())) {
			(void)m_graphics.device.waitForFences(1, &slot.queue.fence, VK_TRUE, UINT64_MAX);
		}
	}
}

void BufferCache::FinishReadbackQueueRead(ReadbackQueueRead& read) {
	auto& queue = read.slot->queue;
	const auto trace = StartReadbackTrace();
	const auto submitted = trace != 0 ? m_scheduler.SubmittedTick() : 0;
	static const bool split = [] {
		const auto* setting = std::getenv("KYTY_READBACK_DEPENDENCY_TRACE");
		return setting != nullptr && std::strcmp(setting, "1") == 0;
	}();
	const bool diagnose = trace != 0 && split;
	auto status = m_graphics.device.waitForFences(1, &queue.fence, VK_TRUE, diagnose ? 50'000'000 : UINT64_MAX);
	int64_t observed = 0;
	int64_t producer_ready = 0;
	uint64_t reached = 0;
	if (diagnose && status == vk::Result::eTimeout) {
		const auto semaphore = m_scheduler.GetMasterSemaphore().Handle();
		if (m_graphics.device.getSemaphoreCounterValue(semaphore, &reached) == vk::Result::eSuccess) {
			observed = SteadyNs();
			if (reached < read.needed) {
				vk::SemaphoreWaitInfo wait {};
				wait.semaphoreCount = 1;
				wait.pSemaphores = &semaphore;
				wait.pValues = &read.needed;
				if (m_graphics.device.waitSemaphores(&wait, UINT64_MAX) == vk::Result::eSuccess) {
					producer_ready = SteadyNs();
				}
			}
		}
		status = m_graphics.device.waitForFences(1, &queue.fence, VK_TRUE, UINT64_MAX);
	}
	if (status != vk::Result::eSuccess) {
#if defined(ANYPS5_KYTY)
		DeviceFault::Report(m_graphics.device, status);
#endif
		EXIT("BufferCache: readback queue wait failed\n");
	}
	const auto gpu_ready = trace != 0 ? SteadyNs() : 0;
	m_scheduler.WaitPriorityOperations(read.needed);
	const auto priority_ready = trace != 0 ? SteadyNs() : 0;
	queue.staging->Invalidate(0, read.total_size);
	const auto invalidated = trace != 0 ? SteadyNs() : 0;
	const auto* mapped = queue.staging->Mapped().data();
	for (const auto& copy: read.copies) {
		Libs::LibKernel::Memory::WriteBacking(read.buffer_address + copy.srcOffset,
		                                      mapped + copy.dstOffset, copy.size);
	}
	for (const auto& follower: read.followers) {
		for (const auto& copy: follower.copies) {
			Libs::LibKernel::Memory::WriteBacking(follower.buffer_address + copy.srcOffset,
			                                      mapped + copy.dstOffset, copy.size);
		}
	}
	read.slot->busy.store(false, std::memory_order_release);
	read.published->store(true, std::memory_order_release);
	read.published->notify_all();
	if (observed != 0) {
		::Log::WriteToConsoleAndLog(fmt::format(
		    "[kyty-readback-dependency] needed={} reached={} recorded={} bytes={} start={} probe={} producer_observed={} fence_observed={}\n",
		    read.needed, reached, read.recorded, read.total_size, trace, observed, producer_ready, gpu_ready));
	}
	if (trace != 0) {
		NoteSlowReadback(ReadbackTracePath::Queue, read.needed, read.recorded, submitted, read.total_size,
		                 {trace, gpu_ready, priority_ready, invalidated, SteadyNs()});
	}
}

uint64_t BufferCache::InFlightReadbackTick(uint64_t begin, uint64_t end) const {
	uint64_t tick = 0;
	for (const auto& readback: m_inflight_readbacks) {
		if (readback.begin < end && begin < readback.end) {
			tick = std::max(tick, readback.tick);
		}
	}
	return tick;
}

[[gnu::noinline]] void BufferCache::QueueEagerWrites() {
	if (!m_eager) {
		return;
	}
	auto&                    eager = *m_eager;
	const EagerReadbackTimer timer(g_eager_stats.scan_ns);
	for (const auto& [vaddr, size]: m_pending_writes) {
		eager.windows.ForEachActiveIn(vaddr, size > UINT64_MAX - vaddr ? UINT64_MAX : vaddr + size,
		                              [&](size_t index) { eager.Queue(index); });
	}
}

void BufferCache::NoteEagerFault(uint64_t vaddr, uint64_t size, bool guest_fault, bool command_processor) {
	using Windows = EagerReadbackWindows;
	auto&      eager = *m_eager;
	auto&      stats = g_eager_stats;
	const auto frame = m_scheduler.Context().FrameNumber();
	ApplyEagerReadbacks(true);
	if (command_processor) {
		const auto begin = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
		const auto end   = std::min(Common::AlignUp(vaddr + size, TRACKER_PAGE_SIZE) + ReadAheadLimit,
		                            begin + Windows::Slots / Windows::Probes * Windows::WindowSize);
		Count(stats.blocked, eager.windows.Block(begin, end, frame));
		eager.ReclaimWindows(*this, begin, end);
		stats.hot.store(eager.windows.ActiveCount(), std::memory_order_relaxed);
		return;
	}
	if (!guest_fault) {
		return;
	}
	size_t     index  = Windows::None;
	const auto result = eager.windows.NoteFault(vaddr, frame, index);
	Count(stats.faults);
	if (result == Windows::Fault::Dropped) {
		Count(stats.dropped);
		if (eager.windows.Full(frame)) {
			Count(stats.dropped_full);
		}
		return;
	}
	if (result == Windows::Fault::Asleep) {
		Count(stats.asleep);
	}
	if (result == Windows::Fault::Woken) {
		Count(stats.woken);
	}
	if (result == Windows::Fault::Hot || result == Windows::Fault::Woken) {
		eager.Queue(index);
		stats.hot.store(eager.windows.ActiveCount(), std::memory_order_relaxed);
	}
}

[[gnu::noinline]] void BufferCache::ReclaimEagerReadbacks() {
	if (!m_eager) {
		return;
	}
	m_eager->device_seen  = true;
	m_eager->device_frame = m_scheduler.Context().FrameNumber();
	m_eager->ReclaimAll(*this);
}

[[gnu::noinline]] void BufferCache::RunEagerReadbacks() {
	if (!m_eager) {
		return;
	}
	ApplyEagerReadbacks(false);
	if (!m_eager->queued.empty()) {
		IssueEagerReadbacks();
	}
}

void BufferCache::ApplyEagerReadbacks(bool all) {
	auto& eager = *m_eager;
	if (eager.ready.exchange(0, std::memory_order_acquire) == 0 && (!all || eager.batches.empty())) {
		return;
	}
	const EagerReadbackTimer timer(GuestGpu::IsGpuThread() ? g_eager_stats.apply_ns : g_eager_stats.apply_other_ns);
	const auto               frame = m_scheduler.Context().FrameNumber();
	bool                     any   = false;
	for (size_t i = 0; i < eager.batches.size();) {
		auto& batch = eager.batches[i];
		if (!batch.done->load(std::memory_order_acquire)) {
			i++;
			continue;
		}
		const bool device = m_device_address_pending || m_device_address_uses != batch.device_uses;
		for (auto& entry: batch.entries) {
			eager.Finish(*this, entry, device, frame);
		}
		if (i + 1 != eager.batches.size()) {
			batch = std::move(eager.batches.back());
		}
		eager.batches.pop_back();
		any = true;
	}
	if (any) {
		g_eager_stats.hot.store(eager.windows.ActiveCount(), std::memory_order_relaxed);
	}
}

void BufferCache::SettleEagerReadbacks(uint64_t begin, uint64_t end) {
	auto& eager = *m_eager;
	if (eager.batches.empty()) {
		return;
	}
	const EagerReadbackTimer timer(GuestGpu::IsGpuThread() ? g_eager_stats.apply_ns : g_eager_stats.apply_other_ns);
	const auto               frame = m_scheduler.Context().FrameNumber();
	for (size_t i = 0; i < eager.batches.size();) {
		auto& batch = eager.batches[i];
		if (batch.done->load(std::memory_order_acquire)) {
			for (size_t j = 0; j < batch.entries.size();) {
				auto& entry = batch.entries[j];
				if (entry.span_begin >= end || begin >= entry.span_end) {
					j++;
					continue;
				}
				eager.Finish(*this, entry, true, frame);
				Count(g_eager_stats.settled);
				if (j + 1 != batch.entries.size()) {
					entry = std::move(batch.entries.back());
				}
				batch.entries.pop_back();
			}
			if (batch.entries.empty()) {
				if (i + 1 != eager.batches.size()) {
					batch = std::move(eager.batches.back());
				}
				eager.batches.pop_back();
				continue;
			}
		}
		i++;
	}
}

void BufferCache::IssueEagerReadbacks() {
	using Eager = EagerReadback;
	auto&                    eager = *m_eager;
	auto&                    stats = g_eager_stats;
	const EagerReadbackTimer timer(stats.issue_ns);
	if (!m_scheduler.Active() || m_device_address_pending || !m_pending_writes.empty()) {
		return;
	}
	if (eager.device_seen && m_scheduler.Context().FrameNumber() - eager.device_frame < BufferCacheEagerDeviceFrames) {
		for (const auto index: eager.queued) {
			eager.windows.At(index).queued = false;
		}
		Count(stats.skipped_device, eager.queued.size());
		eager.queued.clear();
		return;
	}
	struct Piece {
		vk::Buffer buffer = nullptr;
		uint64_t   size   = 0;
		size_t     first  = 0;
		size_t     count  = 0;
	};
	Eager::Batch                               batch;
	std::vector<Eager::Part>                   parts;
	std::vector<uint64_t>                      offsets;
	std::vector<std::pair<uint64_t, uint64_t>> ranges;
	std::vector<std::pair<uint64_t, uint64_t>> runs;
	std::vector<vk::BufferCopy>                copies;
	std::vector<Piece>                         pieces;
	std::vector<uint64_t>                      taken;
	bool                                       recording = false;
	const auto                                 tick      = m_scheduler.CurrentTick();
	for (const auto index: eager.queued) {
		auto& window  = eager.windows.At(index);
		window.queued = false;
		if (!eager.windows.Active(index) || window.in_flight) {
			continue;
		}
		const auto begin = eager.windows.Begin(index);
		const auto end   = begin + Eager::SlotSize;
		if (!m_gpu_modified_ranges.Intersects(begin, Eager::SlotSize)) {
			continue;
		}
		if (m_memory_tracker.IsCommandBlock(begin) || m_memory_tracker.IsSegmentBlock(begin)) {
			Count(stats.skipped_command);
			continue;
		}
		if (InFlightReadbackTick(begin, end) != 0) {
			Count(stats.skipped_busy);
			continue;
		}
		if (eager.free_slots.empty()) {
			Count(stats.skipped_slots);
			continue;
		}
		const uint32_t slot        = eager.free_slots.back();
		const uint64_t slot_offset = uint64_t {slot} * Eager::SlotSize;
		Eager::Entry   entry;
		uint64_t       total = 0;
		copies.clear();
		pieces.clear();
		taken.clear();
		auto it = m_buffers.upper_bound(begin);
		if (it != m_buffers.begin()) {
			--it;
		}
		for (; it != m_buffers.end() && it->first < end; ++it) {
			const auto& buffer  = m_slot_buffers[it->second];
			const auto  address = buffer.CpuAddress();
			const auto  first   = Common::AlignUp(std::max(address, begin), TRACKER_PAGE_SIZE);
			const auto  last    = Common::AlignDown(std::min(address + buffer.Size(), end), TRACKER_PAGE_SIZE);
			if (first >= last) {
				continue;
			}
			runs.clear();
			m_memory_tracker.ForEachDownloadRange<false>(
			    first, last - first, [&](uint64_t from, uint64_t bytes) noexcept { runs.emplace_back(from, bytes); });
			const auto first_copy = copies.size();
			for (const auto& [from, bytes]: runs) {
				const bool images = m_texture_cache.IsRegionRegistered(from, bytes);
				for (auto page = from; page < from + bytes; page += TRACKER_PAGE_SIZE) {
					if (images && m_texture_cache.IsRegionRegistered(page, TRACKER_PAGE_SIZE)) {
						Count(stats.skipped_image_pages);
						continue;
					}
					bool any = false;
					m_gpu_modified_ranges.ForEachInRange(page, TRACKER_PAGE_SIZE, [&](uint64_t start, uint64_t stop) {
						any    = true;
						total += stop - start;
						if (!entry.bytes.empty() && entry.bytes.back().second == start) {
							entry.bytes.back().second = stop;
						} else {
							entry.bytes.emplace_back(start, stop);
						}
						if (copies.size() > first_copy && copies.back().srcOffset + copies.back().size == start - address) {
							copies.back().size += stop - start;
						} else {
							copies.emplace_back(start - address, slot_offset + (start - begin), stop - start);
						}
					});
					if (any) {
						entry.pages |= 1u << ((page - begin) / TRACKER_PAGE_SIZE);
						taken.push_back(page);
					}
				}
			}
			if (copies.size() != first_copy) {
				pieces.push_back({buffer.Handle(), buffer.Size(), first_copy, copies.size() - first_copy});
			}
		}
		if (copies.empty()) {
			continue;
		}
		if (!eager.staging) {
			const auto atom = m_graphics.physical_device_properties.limits.nonCoherentAtomSize;
			EXIT_IF(atom == 0 || Eager::SlotSize % atom != 0);
			eager.staging = std::make_unique<Buffer>(m_graphics, m_scheduler, MemoryUsage::Download, 0,
			                                         vk::BufferUsageFlagBits::eTransferDst,
			                                         Eager::SlotCount * Eager::SlotSize);
		}
		if (!std::exchange(recording, true)) {
			auto& executor = m_scheduler.Context().GetRenderExecutor();
			executor.InvalidateRenderTargetMemo();
			executor.FlushDeferredDispatchBarrier();
		}
		auto& command = m_scheduler.Current();
		command.EndRendering();
		const auto native = command.Handle();
		for (const auto& piece: pieces) {
			vk::BufferMemoryBarrier before {};
			before.srcAccessMask       = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
			before.dstAccessMask       = vk::AccessFlagBits::eTransferRead;
			before.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			before.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			before.buffer              = piece.buffer;
			before.offset              = 0;
			before.size                = piece.size;
			native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eTransfer, {}, 0,
			                       nullptr, 1, &before, 0, nullptr);
			native.copyBuffer(piece.buffer, eager.staging->Handle(), static_cast<uint32_t>(piece.count),
			                  copies.data() + piece.first);
		}
		vk::BufferMemoryBarrier after {};
		after.srcAccessMask       = vk::AccessFlagBits::eTransferWrite;
		after.dstAccessMask       = vk::AccessFlagBits::eHostRead;
		after.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		after.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		after.buffer              = eager.staging->Handle();
		after.offset              = slot_offset;
		after.size                = Eager::SlotSize;
		native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
		                       vk::PipelineStageFlagBits::eAllCommands | vk::PipelineStageFlagBits::eHost, {}, 0, nullptr,
		                       1, &after, 0, nullptr);
		for (size_t i = 0; i < taken.size();) {
			auto next = i + 1;
			while (next < taken.size() && taken[next] == taken[next - 1] + TRACKER_PAGE_SIZE) {
				next++;
			}
			const auto bytes = (next - i) * TRACKER_PAGE_SIZE;
			if (m_gpu_modified_ranges.Subtract(taken[i], bytes)) {
				NoteGpuModifiedChange(taken[i], bytes, false);
			}
			ForgetColorMetadataChecks(taken[i], bytes);
			i = next;
		}
		Common::DebugCounters::Add(Common::DebugCounters::Counter::BufferDownloadBytes, total);
		eager.free_slots.pop_back();
		entry.window     = index;
		entry.slot       = slot;
		entry.begin      = begin;
		entry.span_begin = taken.front();
		entry.span_end   = taken.back() + TRACKER_PAGE_SIZE;
		entry.tick       = tick;
		window.in_flight = true;
		window.again     = false;
		for (const auto& [from, to]: entry.bytes) {
			parts.push_back({from, to - from, slot_offset + (from - begin)});
		}
		offsets.push_back(slot_offset);
		ranges.emplace_back(entry.span_begin, entry.span_end - entry.span_begin);
		Count(stats.issued);
		if (window.last_idle) {
			Count(stats.issued_idle);
		}
		Count(stats.bytes, total);
		Count(stats.pages, taken.size());
		if (entry.bytes.size() <= Eager::MaxInFlightRuns) {
			for (const auto& [from, to]: entry.bytes) {
				m_inflight_readbacks.push_back({from, to, tick, true});
			}
		} else {
			m_inflight_readbacks.push_back({entry.span_begin, entry.span_end, tick, true});
		}
		batch.entries.push_back(std::move(entry));
	}
	eager.queued.clear();
	if (batch.entries.empty()) {
		return;
	}
	batch.device_uses = m_device_address_uses;
	batch.done        = std::make_shared<std::atomic<bool>>(false);
	m_scheduler.DeferPriorityOperation(
	    [staging = eager.staging.get(), parts = std::move(parts), offsets = std::move(offsets), done = batch.done,
	     ready = &eager.ready] {
		    const EagerReadbackTimer timer(g_eager_stats.write_ns);
		    for (const auto offset: offsets) {
			    staging->Invalidate(offset, Eager::SlotSize);
		    }
		    const auto* mapped = staging->Mapped().data();
		    for (const auto& part: parts) {
			    Libs::LibKernel::Memory::WriteBacking(part.address, mapped + part.offset, part.size);
		    }
		    done->store(true, std::memory_order_release);
		    ready->fetch_add(1, std::memory_order_release);
	    },
	    ranges);
	eager.batches.push_back(std::move(batch));
}

struct BufferCache::CopyFeedback {
	static constexpr uint64_t SlotSize  = 64 * 1024;
	static constexpr size_t   SlotCount = 512;
	struct Slot {
		uint64_t   address = 0, size = 0, tick = 0, mapping_epoch = 0;
		vk::Buffer owner   = nullptr;
	};
	Buffer                      download;
	std::array<Slot, SlotCount> slots {};
	std::vector<std::pair<uint64_t, size_t>> index;
	size_t                                   cursor = 0;
	[[nodiscard]] auto UpperBound(uint64_t address) {
		return std::upper_bound(index.begin(), index.end(), address,
		                        [](uint64_t value, const auto& entry) { return value < entry.first; });
	}
	[[nodiscard]] auto LowerBound(uint64_t address) {
		return std::lower_bound(index.begin(), index.end(), address,
		                        [](const auto& entry, uint64_t value) { return entry.first < value; });
	}
	bool Erase(uint64_t address) {
		const auto it = LowerBound(address);
		if (it == index.end() || it->first != address) return false;
		index.erase(it);
		return true;
	}
	bool Insert(uint64_t address, size_t slot) {
		const auto it = LowerBound(address);
		if (it != index.end() && it->first == address) return false;
		index.insert(it, {address, slot});
		return true;
	}
	std::array<uint16_t, 4096> granules {};
	void                       Count(const Slot& slot, int delta) {
		for (uint64_t g = slot.address >> 24u; g <= (slot.address + slot.size - 1) >> 24u; ++g)
			granules[g & 4095u] = static_cast<uint16_t>(granules[g & 4095u] + delta);
	}
	[[nodiscard]] bool MayOverlap(uint64_t vaddr, uint64_t size) const {
		const uint64_t first = vaddr >> 24u, last = (vaddr + size - 1) >> 24u;
		if (size == 0 || last - first >= granules.size()) return true;
		for (uint64_t g = first; g <= last; ++g)
			if (granules[g & 4095u] != 0) return true;
		return false;
	}
	CopyFeedback(GraphicContext& graphics, CommandScheduler& scheduler)
	    : download(graphics, scheduler, MemoryUsage::Download, 0, vk::BufferUsageFlagBits::eTransferDst,
	               SlotCount * SlotSize) {
		const auto atom = graphics.physical_device_properties.limits.nonCoherentAtomSize;
		EXIT_IF(atom == 0 || SlotSize % atom != 0);
	}
};

void BufferCache::InvalidateCopyFeedback(uint64_t vaddr, uint64_t size) noexcept {
	if (!m_copy_feedback || m_copy_feedback->index.empty()) return;
	auto& feedback = *m_copy_feedback;
	if (!feedback.MayOverlap(vaddr, size)) return;
	auto it = feedback.LowerBound(vaddr);
	if (it != feedback.index.begin()) {
		const auto  prior = std::prev(it);
		const auto& slot  = feedback.slots[prior->second];
		if (slot.address + slot.size > vaddr) it = prior;
	}
	auto last = it;
	for (; last != feedback.index.end() && last->first < vaddr + size; ++last) {
		feedback.Count(feedback.slots[last->second], -1);
		feedback.slots[last->second].address = 0;
	}
	feedback.index.erase(it, last);
	m_copy_feedback_entries = feedback.index.size();
}

void BufferCache::ScheduleCopyFeedback(uint64_t vaddr, uint64_t size) {
	if (m_resources == nullptr) return;
	const auto mapping_epoch = m_resources->MappingEpoch();
	if (size == 0 || !GuestRange {vaddr, size}.Valid() || ((vaddr | size) & 3u) != 0 ||
	    size > CopyFeedback::SlotSize || !m_gpu_modified_ranges.Contains(vaddr, size) ||
	    m_texture_cache.IsRegionRegistered(vaddr, size) || !m_resources->IsMapped(vaddr, size)) {
		return;
	}
	const auto* owner_id = m_page_table.Find(vaddr >> PageTable::kPageBits);
	auto*       owner    = owner_id != nullptr && *owner_id ? GetBufferIfLive(*owner_id) : nullptr;
	if (owner == nullptr || !owner->IsInBounds(vaddr, size)) {
		return;
	}
	if (!m_copy_feedback) m_copy_feedback = std::make_unique<CopyFeedback>(m_graphics, m_scheduler);
	auto&  feedback = *m_copy_feedback;
	auto&  master   = m_scheduler.GetMasterSemaphore();
	size_t selected = CopyFeedback::SlotCount;
	for (unsigned refresh = 0; refresh < 2 && selected == CopyFeedback::SlotCount; ++refresh) {
		if (refresh != 0) master.Refresh();
		const auto completed = master.KnownGpuTick();
		for (unsigned evict = 0; evict < 2 && selected == CopyFeedback::SlotCount; ++evict) {
			for (size_t n = 0; n < CopyFeedback::SlotCount; ++n) {
				const auto  i    = (feedback.cursor + n) % CopyFeedback::SlotCount;
				const auto& slot = feedback.slots[i];
				if (slot.tick <= completed && (evict != 0 || slot.address == 0)) {
					selected = i;
					break;
				}
			}
		}
	}
	if (selected == CopyFeedback::SlotCount) {
		return;
	}
	if (m_resources->MappingEpoch() != mapping_epoch) return;
	auto& slot = feedback.slots[selected];
	if (slot.address != 0 && feedback.Erase(slot.address)) {
		feedback.Count(slot, -1);
	}
	InvalidateCopyFeedback(vaddr, size);
	auto& command = m_scheduler.Current();
	command.EndRendering();
	const auto              native = command.Handle();
	vk::BufferMemoryBarrier before {};
	before.srcAccessMask       = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	before.dstAccessMask       = vk::AccessFlagBits::eTransferRead;
	before.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	before.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	before.buffer              = owner->Handle();
	before.offset              = owner->Offset(vaddr);
	before.size                = size;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eTransfer, {}, 0,
	                       nullptr, 1, &before, 0, nullptr);
	const vk::BufferCopy copy {owner->Offset(vaddr), selected * CopyFeedback::SlotSize, size};
	native.copyBuffer(owner->Handle(), feedback.download.Handle(), 1, &copy);
	auto after          = before;
	after.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
	after.dstAccessMask = vk::AccessFlagBits::eHostRead;
	after.buffer        = feedback.download.Handle();
	after.offset        = selected * CopyFeedback::SlotSize;
	after.size          = size;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
	                       vk::PipelineStageFlagBits::eAllCommands | vk::PipelineStageFlagBits::eHost, {}, 0, nullptr,
	                       1, &after, 0, nullptr);
	slot = {vaddr, size, m_scheduler.CurrentTick(), mapping_epoch, owner->Handle()};
	if (feedback.Insert(vaddr, selected)) feedback.Count(slot, 1);
	m_copy_feedback_entries = feedback.index.size();
	feedback.cursor         = (selected + 1) % CopyFeedback::SlotCount;
}

bool BufferCache::TryReadCopyFeedback(Buffer& buffer, uint64_t vaddr, uint64_t size) {
	if (!m_copy_feedback || m_resources == nullptr) return false;
	const auto begin = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
	const auto end   = Common::AlignUp(vaddr + size, TRACKER_PAGE_SIZE);
	if (!buffer.IsInBounds(begin, end - begin) || end - begin > CopyFeedback::SlotSize ||
	    m_texture_cache.IsRegionRegistered(begin, end - begin)) {
		return false;
	}
	std::vector<std::pair<uint64_t, uint64_t>> copies;
	m_memory_tracker.ForEachDownloadRange<false>(begin, end - begin, [&](uint64_t address, uint64_t bytes) noexcept {
		m_memory_tracker.ValidateGpuDirtyPages(m_gpu_modified_ranges, address, bytes, "copy feedback");
		m_gpu_modified_ranges.ForEachInRange(address, bytes,
		                                     [&](uint64_t first, uint64_t last) { copies.emplace_back(first, last - first); });
	});
	if (copies.empty()) return false;
	struct Part {
		uint64_t address, size, offset;
	};
	std::vector<Part> parts;
	auto&             feedback      = *m_copy_feedback;
	const auto        mapping_epoch = m_resources->MappingEpoch();
	uint64_t          latest_tick   = 0;
	for (const auto& [address, bytes_in]: copies) {
		auto cursor = address;
		while (cursor < address + bytes_in) {
			auto it = feedback.UpperBound(cursor);
			if (it == feedback.index.begin()) return false;
			--it;
			const auto& slot = feedback.slots[it->second];
			if (cursor >= slot.address + slot.size) return false;
			if (slot.owner != buffer.Handle() || m_resources->UnmappedSince(slot.mapping_epoch, slot.address, slot.size) ||
			    !m_resources->IsMapped(slot.address, slot.size)) {
				return false;
			}
			const auto bytes = std::min(address + bytes_in, slot.address + slot.size) - cursor;
			parts.push_back({cursor, bytes, it->second * CopyFeedback::SlotSize + cursor - slot.address});
			latest_tick = std::max(latest_tick, slot.tick);
			cursor += bytes;
		}
	}
	if (!m_scheduler.IsFree(latest_tick)) return false;
	m_scheduler.WaitPriorityOperations(latest_tick);
	if (m_resources->MappingEpoch() != mapping_epoch) return false;
	for (const auto& part: parts) feedback.download.Invalidate(part.offset, part.size);
	for (const auto& part: parts) {
		LibKernel::Memory::WriteBacking(part.address, feedback.download.Mapped().data() + part.offset, part.size);
	}
	for (const auto& [address, bytes]: copies) {
		if (m_gpu_modified_ranges.Subtract(address, bytes)) {
			NoteGpuModifiedChange(address, bytes, false);
		}
		ForgetColorMetadataChecks(address, bytes);
	}
	UnmarkGpuModified(begin, end - begin);
	return true;
}

bool BufferCache::TryGuestReadFromFeedback(uint64_t vaddr, uint64_t size, bool is_write) {
	if (m_copy_feedback_entries == 0 || !m_copy_feedback) return false;
	auto& feedback = *m_copy_feedback;
	if (!feedback.MayOverlap(vaddr, size) || !IsRegionRegistered(vaddr, size)) return false;
	auto first = vaddr, last = vaddr + size;
	if (auto it = feedback.UpperBound(vaddr); it != feedback.index.begin()) {
		const auto& slot = feedback.slots[std::prev(it)->second];
		if (slot.address <= vaddr && vaddr < slot.address + slot.size) {
			first = std::min(first, slot.address);
			last  = std::max(last, slot.address + slot.size);
		}
	}
	if (InFlightReadbackTick(Common::AlignDown(first, TRACKER_PAGE_SIZE), Common::AlignUp(last, TRACKER_PAGE_SIZE)) != 0)
		return false;
	auto& buffer = m_slot_buffers[FindBuffer(vaddr, size)];
	if (last - first == size || !buffer.IsInBounds(first, last - first) ||
	    !TryReadCopyFeedback(buffer, first, last - first)) {
		if (!TryReadCopyFeedback(buffer, vaddr, size)) return false;
	}
	if (is_write) m_memory_tracker.MarkRegionAsCpuModified(vaddr, size);
	return true;
}

void BufferCache::ReleaseReadback(uint64_t vaddr, uint64_t size, uint64_t pages_begin,
                                  uint64_t pages_end, uint64_t tick, bool is_write) {
	std::erase_if(m_inflight_readbacks,
	              [tick](const InFlightReadback& readback) { return readback.tick <= tick && !readback.eager; });
	if (m_eager) {
		ApplyEagerReadbacks(true);
	}
	if (InFlightReadbackTick(pages_begin, pages_end) != 0 ||
	    m_gpu_modified_ranges.Intersects(pages_begin, pages_end - pages_begin)) {
		return;
	}
	UnmarkGpuModified(pages_begin, pages_end - pages_begin);
	if (is_write) {
		m_memory_tracker.MarkRegionAsCpuModified(vaddr, size);
	}
}

uint64_t BufferCache::ReadAheadSize(const Buffer& buffer, uint64_t vaddr, uint64_t size) const {
	static constexpr uint64_t MaxReadAhead = ReadAheadLimit;
	const auto                faulting_begin = Common::AlignDown(vaddr, TRACKER_PAGE_SIZE);
	const auto                faulting_end   = Common::AlignUp(vaddr + size, TRACKER_PAGE_SIZE);
	const auto                limit =
	    std::min(buffer.CpuAddress() + buffer.Size(), faulting_end + MaxReadAhead);
	const auto latest_write = [&](uint64_t begin, uint64_t end) {
		uint64_t latest = 0;
		m_gpu_modified_ranges.ForEachInRange(begin, end - begin, [&](uint64_t first, uint64_t last) {
			latest = std::max(latest, m_write_ticks.Latest(first, last));
			for (const auto& [pending, bytes]: m_pending_writes) {
				if (pending < last && first < pending + bytes) {
					latest = UINT64_MAX;
				}
			}
		});
		return latest;
	};
	const auto needed = latest_write(faulting_begin, faulting_end);
	if (needed == 0) {
		return size;
	}
	const auto current = m_scheduler.CurrentTick();
	const auto bound   = needed >= current ? UINT64_MAX : current - 1;
	auto end    = faulting_end;
	auto cursor = faulting_end;
	while (cursor + TRACKER_PAGE_SIZE <= limit &&
	       !m_texture_cache.IsRegionGpuModified(cursor, TRACKER_PAGE_SIZE)) {
		if (!m_gpu_modified_ranges.Intersects(cursor, TRACKER_PAGE_SIZE)) {
			cursor += TRACKER_PAGE_SIZE;
			continue;
		}
		const auto tick = latest_write(cursor, cursor + TRACKER_PAGE_SIZE);
		if (tick == 0 || tick > bound) {
			break;
		}
		cursor += TRACKER_PAGE_SIZE;
		end = cursor;
	}
	return end > faulting_end ? end - vaddr : size;
}

BufferId BufferCache::FindBuffer(uint64_t vaddr, uint64_t size) {
	if (vaddr == 0) {
		return NULL_BUFFER_ID;
	}
	if (!GuestRange {vaddr, size}.Valid()) {
		EXIT("BufferCache: invalid buffer discovery request\n");
	}
	const auto* owner = m_page_table.Find(vaddr >> PageTable::kPageBits);
	if (owner != nullptr && *owner) {
		auto& buffer = m_slot_buffers[*owner];
		if (buffer.IsInBounds(vaddr, size)) {
			return *owner;
		}
	}
	return CreateBuffer(vaddr, size);
}

void BufferCache::CacheFaultedMemory(uint64_t vaddr, uint64_t size) {
	for (size_t i = 0; i < StaleRingSize; i++) {
		const auto address = m_stale_ring[i * 2].load(std::memory_order_relaxed);
		const auto length  = m_stale_ring[i * 2 + 1].load(std::memory_order_relaxed);
		if (length != 0 && address < vaddr + size && vaddr < address + length) {
			Common::HackNotice::Report(
			    "buffer released by age reached again by a device-address fault",
			    "BufferCache::CacheFaultedMemory", 0, 0,
			    "a shader read that memory before the buffer existed again (first read may be zero)");
			break;
		}
	}
	if (const auto id = FindBuffer(vaddr, size)) {
		m_slot_buffers[id].device_address_pinned = true;
	}
}

BufferCache::OverlapResult BufferCache::ResolveOverlaps(uint64_t vaddr, uint64_t size) {
	static constexpr int      StreamLeapThreshold = 16;
	static constexpr uint64_t StreamLeapSize      = CACHING_PAGESIZE * 128;

	auto       begin      = vaddr;
	auto       end        = vaddr + size;
	const auto find_first = [&](uint64_t address) {
		auto first = m_buffers.lower_bound(address);
		if (first != m_buffers.begin()) {
			const auto  previous = std::prev(first);
			const auto& buffer   = m_slot_buffers[previous->second];
			if (buffer.CpuAddress() + buffer.Size() > address) {
				first = previous;
			}
		}
		return first;
	};
	auto first           = find_first(begin);
	auto last            = first;
	int  stream_score    = 0;
	bool has_stream_leap = false;
	for (; last != m_buffers.end() && last->first < end; ++last) {
		const auto& buffer        = m_slot_buffers[last->second];
		const auto  buffer_begin  = buffer.CpuAddress();
		const auto  buffer_end    = buffer_begin + buffer.Size();
		bool reserve_right = buffer_begin < begin || (buffer_begin == begin && buffer_end < end);
		bool reserve_left  = buffer_end > end || (buffer_end == end && buffer_begin > begin);
		begin                     = std::min(begin, buffer_begin);
		end                       = std::max(end, buffer_end);
		if (!has_stream_leap && (stream_score += buffer.StreamScore()) > StreamLeapThreshold) {
			has_stream_leap = true;
			const auto request_end = vaddr + size;
			const auto tail = std::prev(m_buffers.lower_bound(request_end));
			if (first != tail && size <= StreamLeapSize) {
				const auto& left = m_slot_buffers[first->second];
				const auto& right = m_slot_buffers[tail->second];
				if (left.Size() >= StreamLeapSize && right.Size() < StreamLeapSize &&
				    left.CpuAddress() < vaddr && left.CpuAddress() + left.Size() > vaddr) {
					reserve_right = true;
					reserve_left = false;
				} else if (right.Size() >= StreamLeapSize && left.Size() < StreamLeapSize &&
				           right.CpuAddress() < request_end && right.CpuAddress() + right.Size() > request_end) {
					reserve_right = false;
					reserve_left = true;
				}
			}
			if (reserve_right) {
				end += std::min(StreamLeapSize, (vaddr < LOWER_ADDRESS_SIZE ? LOWER_ADDRESS_SIZE
				                                       : LibKernel::Memory::kExtendedMemoryBase +
				                                             LibKernel::Memory::kExtendedMemorySize) - end);
			}
			if (reserve_left) {
				const auto minimum = vaddr < LOWER_ADDRESS_SIZE
				                         ? CACHING_PAGESIZE * 2
				                         : LibKernel::Memory::kExtendedMemoryBase;
				if (begin > minimum) {
					begin -= std::min(StreamLeapSize, begin - minimum);
				}
				first = find_first(begin);
				begin = std::min(begin, first->first);
			}
		}
	}
	if (!has_stream_leap && stream_score >= 2 && size <= StreamLeapSize && first != last &&
	    std::next(first) == last) {
		const auto& old = m_slot_buffers[first->second];
		if (old.Size() >= StreamLeapSize * StreamLeapThreshold) {
			if (end > old.CpuAddress() + old.Size() && begin == old.CpuAddress()) {
				uint64_t limit = vaddr < LOWER_ADDRESS_SIZE ? LOWER_ADDRESS_SIZE
				    : LibKernel::Memory::kExtendedMemoryBase + LibKernel::Memory::kExtendedMemorySize;
				if (last != m_buffers.end()) {
					limit = std::min(limit, last->first);
				}
				if (end < limit) {
					end += std::min(StreamLeapSize, limit - end);
					has_stream_leap = true;
				}
			} else if (begin < old.CpuAddress() && end == old.CpuAddress() + old.Size()) {
				uint64_t limit = vaddr < LOWER_ADDRESS_SIZE ? CACHING_PAGESIZE * 2
				                                           : LibKernel::Memory::kExtendedMemoryBase;
				if (first != m_buffers.begin()) {
					const auto& previous = m_slot_buffers[std::prev(first)->second];
					limit = std::max(limit, previous.CpuAddress() + previous.Size());
				}
				if (begin > limit) {
					begin -= std::min(StreamLeapSize, begin - limit);
					has_stream_leap = true;
				}
			}
		}
	}
	return {first, last, begin, end, has_stream_leap};
}

void BufferCache::JoinOverlap(BufferId new_id, BufferId overlap_id, bool accumulate_stream_score) {
	auto& new_buffer = m_slot_buffers[new_id];
	auto& overlap    = m_slot_buffers[overlap_id];
	if (accumulate_stream_score) {
		new_buffer.IncreaseStreamScore(overlap.StreamScore() + 1);
	}
	new_buffer.device_address_pinned |= overlap.device_address_pinned;
	if (!new_buffer.InPlace()) {
		new_buffer.CopyFrom(m_scheduler.Current(), overlap, 0,
		                    overlap.CpuAddress() - new_buffer.CpuAddress(), overlap.Size());
		NoteWrite(overlap.CpuAddress(), overlap.Size());
	}
	DeleteBuffer(overlap_id);
}

BufferId BufferCache::CreateBuffer(uint64_t vaddr, uint64_t size) {
	const auto end = Common::AlignUp(vaddr + size, CACHING_PAGESIZE);
	vaddr = Common::AlignDown(vaddr, CACHING_PAGESIZE);
	size               = end - vaddr;
	const auto overlap = ResolveOverlaps(vaddr, size);

	constexpr auto flags = AllFlags | vk::BufferUsageFlagBits::eShaderDeviceAddress;
	const auto     bytes = overlap.end - overlap.begin;
	std::optional<InPlaceMemory::Imported> imported;
	if (m_in_place && m_memory_tracker.TouchesCommandMemory(overlap.begin, bytes)) {
		if (m_gpu_modified_ranges.Intersects(overlap.begin, bytes) || m_memory_tracker.EverGpuWritten(overlap.begin, bytes)) {
			InPlaceMemory::NoteGpuWrittenRefusal();
		} else {
			imported = m_in_place->Import(m_graphics, overlap.begin, bytes, flags);
		}
	}
	static const bool trace_ranges = [] {
		const char* value = std::getenv("KYTY_BUFFER_RANGE_TRACE");
		return value != nullptr && std::strcmp(value, "1") == 0;
	}();
	const auto alloc_begin = trace_ranges ? SteadyNs() : 0;
	const auto id = imported.has_value()
	                    ? m_slot_buffers.insert(m_graphics, m_scheduler, overlap.begin, bytes, imported->buffer,
	                                            imported->address)
	                    : m_slot_buffers.insert(m_graphics, m_scheduler, MemoryUsage::DeviceLocal, overlap.begin, flags,
	                                            bytes);
	const auto alloc_end = trace_ranges ? SteadyNs() : 0;
	static thread_local uint64_t leap_count = 0;
	if (trace_ranges && overlap.has_stream_leap) {
		++leap_count;
	}
	if (trace_ranges && (alloc_end - alloc_begin >= 20'000'000 ||
	                     (overlap.has_stream_leap && (leap_count <= 32 || std::has_single_bit(leap_count))))) {
		uint64_t largest_begin = 0, largest_bytes = 0, old_bytes = 0;
		size_t count = 0, same_begin = 0, same_end = 0;
		int max_score = 0;
		for (auto it = overlap.first; it != overlap.last; ++it) {
			const auto& old = m_slot_buffers[it->second];
			++count;
			same_begin += old.CpuAddress() == vaddr && old.Size() < size;
			same_end += old.CpuAddress() + old.Size() == end && old.Size() < size;
			max_score = std::max(max_score, old.StreamScore());
			old_bytes += old.Size();
			if (old.Size() > largest_bytes) {
				largest_bytes = old.Size();
				largest_begin = old.CpuAddress();
			}
		}
		::Log::WriteToConsoleAndLog(fmt::format(
		    "[kyty-buffer-range] begin_ns={} end_ns={} request={:x} size={} merged={:x} bytes={} "
		    "old={} old_bytes={} largest={:x} largest_bytes={} same_begin={} same_end={} score={} leap={} leaps={} imported={}\n",
		    alloc_begin, alloc_end, vaddr, size, overlap.begin, bytes, count, old_bytes, largest_begin,
		    largest_bytes, same_begin, same_end, max_score, overlap.has_stream_leap, leap_count, imported.has_value()));
	}
	const auto& buffer = m_slot_buffers[id];
	SetVulkanObjectNameF(m_graphics.device, buffer.Handle(),
	                     "Kyty.GameBuffer[guest=0x{:016x} size=0x{:x}]", overlap.begin,
	                     overlap.end - overlap.begin);
	for (auto it = overlap.first; it != overlap.last;) {
		const auto old_id = (it++)->second;
		JoinOverlap(id, old_id, !overlap.has_stream_leap);
	}
	Register(id);
	return id;
}

bool BufferCache::NoImageStartsAt(uint64_t vaddr) const noexcept {
	TextureCache::ImagePageTable::PageRange pages {};
	return TextureCache::ImagePageTable::TryGetPageRange(vaddr, 1, pages) &&
	       !m_texture_cache.m_registered_pages.Any(pages.first, pages.last_exclusive);
}

bool BufferCache::SynchronizeBuffer(Buffer& buffer, uint64_t vaddr, uint64_t size, bool is_written,
                                    bool is_texel_buffer) {
	if (buffer.InPlace()) {
		if (is_texel_buffer && !is_written && !NoImageStartsAt(vaddr)) {
			NoteInPlaceGpuWrite(vaddr, size);
			return SynchronizeBufferFromImage(buffer, vaddr, size);
		}
		return false;
	}
	if (!is_written && !m_memory_tracker.IsRegionCpuModified(vaddr, size)) {
		if (is_texel_buffer && !NoImageStartsAt(vaddr)) {
			return SynchronizeBufferFromImage(buffer, vaddr, size);
		}
		return false;
	}
	std::vector<vk::BufferCopy> copies;
	uint64_t                    total_size = 0;
	const MemoryTracker::UploadScope upload_scope;
	m_memory_tracker.ForEachUploadRange(
	    vaddr, size, is_written,
	    [&](uint64_t address, uint64_t bytes) noexcept {
		    copies.emplace_back(total_size, buffer.Offset(address), bytes);
		    total_size += bytes;
		    NoteUpload(address, bytes);
	    },
	    [&]() noexcept {
		    RecordBufferUpload(buffer, copies, UploadCopies(buffer, copies, total_size));
		    copies.clear();
		    total_size = 0;
	    },
	    m_device_sync_pass);
	if (is_texel_buffer && !is_written && !NoImageStartsAt(vaddr)) {
		return SynchronizeBufferFromImage(buffer, vaddr, size);
	}
	return false;
}

void BufferCache::RecordBufferUpload(Buffer& buffer, std::span<const vk::BufferCopy> copies,
                                     vk::Buffer source) {
	if (source && m_upload_batching && source == m_staging_buffer.Handle()) {
		m_upload_batch_buffers.push_back(
		    {buffer.Handle(), buffer.BufferDeviceAddress(), static_cast<uint32_t>(copies.size())});
		m_upload_batch_copies.insert(m_upload_batch_copies.end(), copies.begin(), copies.end());
	} else if (source) {
		auto& command = m_scheduler.Current();
		command.EndRendering();
		const auto native = command.Handle();
		vk::BufferMemoryBarrier before {};
		before.srcAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite |
		                       vk::AccessFlagBits::eTransferRead |
		                       vk::AccessFlagBits::eTransferWrite;
		before.dstAccessMask       = vk::AccessFlagBits::eTransferWrite;
		before.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		before.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		before.buffer              = buffer.Handle();
		before.offset              = 0;
		before.size                = buffer.Size();
		native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
		                       vk::PipelineStageFlagBits::eTransfer,
		                       vk::DependencyFlagBits::eByRegion, 0, nullptr, 1, &before, 0, nullptr);
		native.copyBuffer(source, buffer.Handle(), static_cast<uint32_t>(copies.size()),
		                  copies.data());
		auto after          = before;
		after.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
		after.dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
		native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
		                       vk::PipelineStageFlagBits::eAllCommands,
		                       vk::DependencyFlagBits::eByRegion, 0, nullptr, 1, &after, 0, nullptr);
	}
}

void BufferCache::SynchronizeBuffers(std::span<Buffer* const>                       buffers,
                                     std::span<const std::pair<uint64_t, uint64_t>> ranges) {
	if (m_span_copies.size() < buffers.size()) {
		m_span_copies.resize(buffers.size());
	}
	m_span_sizes.assign(buffers.size(), 0);
	for (size_t index = 0; index < buffers.size(); index++) {
		m_span_copies[index].clear();
	}
	const MemoryTracker::UploadScope upload_scope;
	m_memory_tracker.ForEachUploadRanges(
	    ranges,
	    [&](size_t index, uint64_t address, uint64_t bytes) noexcept {
		    m_span_copies[index].emplace_back(m_span_sizes[index], buffers[index]->Offset(address),
		                                      bytes);
		    m_span_sizes[index] += bytes;
		    NoteUpload(address, bytes);
	    },
	    [&]() noexcept {
		    for (size_t index = 0; index < buffers.size(); index++) {
			    const auto source =
			        UploadCopies(*buffers[index], m_span_copies[index], m_span_sizes[index]);
			    RecordBufferUpload(*buffers[index], m_span_copies[index], source);
		    }
	    },
	    m_device_sync_pass);
}

vk::Buffer BufferCache::UploadCopies(Buffer& buffer, std::span<vk::BufferCopy> copies,
                                     uint64_t total_size) {
	if (copies.empty()) {
		return nullptr;
	}
	Common::DebugCounters::Add(Common::DebugCounters::Counter::BufferUploadBytes, total_size);
	g_write_block_stats.uploaded.fetch_add(total_size, std::memory_order_relaxed);

	auto*      host_copies = m_scheduler.HostCopies();
	const auto ring        = m_staging_buffer.Mapped();
	const bool hand_over   = host_copies != nullptr && m_staging_buffer.IsCoherent() &&
	                         GuestGpu::IsGpuThread();
	const auto source = UploadMemory(m_graphics, m_scheduler, m_staging_buffer, total_size, 16,
	    vk::BufferUsageFlagBits::eTransferSrc, [&](uint8_t* mapped, uint64_t base_offset) {
		const bool in_ring =
		    hand_over && mapped >= ring.data() && mapped < ring.data() + ring.size();
		if (auto& deferred = MemoryTracker::DeferredProtects(); !deferred.empty()) {
			bool queued = in_ring;
			for (const auto& copy: copies) {
				queued = queued && LibKernel::Memory::FindBackingPointer(buffer.CpuAddress() + copy.dstOffset, copy.size) != nullptr;
			}
			for (const auto& item: deferred) {
				if (queued) {
					host_copies->Call(
					    [](void* manager, uint64_t address, uint64_t size) {
						    static_cast<RegionManager*>(manager)->ApplyDeferredProtection(address, size);
					    },
					    item.manager, item.address, item.size);
				} else {
					item.manager->ApplyDeferredProtection(item.address, item.size);
				}
			}
			deferred.clear();
			if (queued) m_protect_jobs = host_copies->Flush();
		}
		for (auto& copy: copies) {
			const auto  address = buffer.CpuAddress() + copy.dstOffset;
			const void* backing =
			    in_ring ? LibKernel::Memory::FindBackingPointer(address, copy.size) : nullptr;
			if (backing != nullptr) {
				host_copies->Copy(mapped + copy.srcOffset, backing, copy.size);
			} else {
				if (m_protect_jobs != 0 && host_copies != nullptr) {
					host_copies->WaitFor(m_protect_jobs);
					m_protect_jobs = 0;
				}
				if (!LibKernel::Memory::CopySparseMemory(address, mapped + copy.srcOffset, copy.size)) {
					EXIT("BufferCache: failed to read sparse guest buffer memory\n");
				}
			}
			copy.srcOffset += base_offset;
		}
	}, !m_upload_batching);
	return source.first->Handle();
}

void BufferCache::StreamGuestData(uint8_t* destination, uint64_t vaddr, uint64_t size) {
	auto* copies = m_scheduler.HostCopies();
	if (copies != nullptr && m_stream_buffer.IsCoherent() && GuestGpu::IsGpuThread()) {
		if (const void* source = Libs::LibKernel::Memory::FindBackingPointer(vaddr, size)) {
			if (m_stream_in_place) {
				copies->CopyInline(destination, source, size);
			} else {
				copies->Copy(destination, source, size);
			}
			return;
		}
	}
	if (!LibKernel::Memory::TryReadBacking(vaddr, destination, size) &&
	    !LibKernel::Memory::CopySparseMemory(vaddr, destination, size)) {
		EXIT("BufferCache: failed to read sparse guest buffer memory at 0x%" PRIx64 " size 0x%" PRIx64
		     "\n",
		     vaddr, size);
	}
}

std::optional<uint64_t> BufferCache::StreamGuestRange(uint64_t vaddr, uint64_t size) {
	if (size == 0 || m_memory_tracker.IsRegionGpuModified(vaddr, size)) {
		return std::nullopt;
	}
	const uint64_t base   = vaddr & ~uint64_t {255};
	const uint64_t bytes  = vaddr + size - base;
	const void*    source = Libs::LibKernel::Memory::FindBackingPointer(base, bytes);
	if (source == nullptr) {
		return std::nullopt;
	}
	auto [mapped, offset] = m_stream_buffer.Map(bytes, 256, false);
	if (mapped == nullptr) {
		return std::nullopt;
	}
	auto* copies = m_scheduler.HostCopies();
	if (copies != nullptr && m_stream_buffer.IsCoherent() && GuestGpu::IsGpuThread()) {
		if (m_stream_in_place) {
			copies->CopyInline(mapped, source, bytes);
		} else {
			copies->Copy(mapped, source, bytes);
		}
	} else {
		std::memcpy(mapped, source, bytes);
	}
	m_stream_buffer.Commit();
	return offset + (vaddr - base);
}

std::optional<uint64_t> BufferCache::FindStreamCopy(uint64_t vaddr, uint64_t size) {
	if (m_memory_tracker.IsRegionGpuModified(vaddr, size)) {
		return std::nullopt;
	}
	const auto& stream = (*m_stream_memo)[((vaddr ^ (size << 40u)) * 0x9e3779b97f4a7c15ull >> 32u) % StreamMemoSlots];
	if (stream.vaddr == vaddr && stream.size == size &&
	    stream.window == m_scheduler.Context().GetRenderExecutor().DrawWindow() &&
	    stream.lap == m_stream_buffer.Lap() && stream.write_generation == m_gpu_write_generation) {
		return stream.offset;
	}
	return std::nullopt;
}

void BufferCache::NoteStreamCopy(uint64_t vaddr, uint64_t size, uint64_t offset) {
	(*m_stream_memo)[((vaddr ^ (size << 40u)) * 0x9e3779b97f4a7c15ull >> 32u) % StreamMemoSlots] = {
	    .vaddr            = vaddr,
	    .size             = size,
	    .window           = m_scheduler.Context().GetRenderExecutor().DrawWindow(),
	    .lap              = m_stream_buffer.Lap(),
	    .write_generation = m_gpu_write_generation,
	    .offset           = offset};
}

StreamBuffer& BufferCache::GetTableUploadBuffer() {
	if (!m_table_upload) {
		m_table_upload = std::make_unique<StreamBuffer>(m_graphics, m_scheduler, MemoryUsage::Stream, 32 * MiB);
	}
	return *m_table_upload;
}

vk::DeviceAddress BufferCache::TableUpload(const void* data, uint64_t size) {
	if (!m_table_upload) {
		m_table_upload = std::make_unique<StreamBuffer>(m_graphics, m_scheduler, MemoryUsage::Stream, 32 * MiB);
	}
	return m_table_upload->BufferDeviceAddress() + m_table_upload->Copy(data, size, 16);
}

uint64_t BufferCache::StreamUpload(const void* data, uint64_t size, uint64_t alignment) {
	auto* copies = m_scheduler.HostCopies();
	if (copies == nullptr || !m_stream_buffer.IsCoherent() || !GuestGpu::IsGpuThread()) {
		return m_stream_buffer.Copy(data, size, alignment);
	}
	const auto [mapped, offset] = m_stream_buffer.Map(size, alignment);
	EXIT_IF(mapped == nullptr);
	copies->CopyInline(mapped, data, size);
	m_stream_buffer.Commit();
	return offset;
}

std::pair<Buffer*, uint64_t> BufferCache::ObtainBuffer(uint64_t vaddr, uint64_t size,
                                                       bool is_written, bool is_texel_buffer,
                                                       BufferId id) {
	EXIT_IF(!(GuestRange {vaddr, size}.Valid()));
	if (is_written) {
		m_scheduler.Context().CollectHotPageWrites(vaddr, size);
	}
	if (m_in_place && !is_texel_buffer) {
		const auto* owner = m_page_table.Find(vaddr >> PageTable::kPageBits);
		if (owner != nullptr && *owner && m_slot_buffers[*owner].InPlace() &&
		    m_slot_buffers[*owner].IsInBounds(vaddr, size)) {
			auto& buffer = m_slot_buffers[*owner];
			TouchBuffer(buffer);
			if (is_written) {
				m_gpu_write_generation++;
				NoteInPlaceGpuWrite(vaddr, size);
			}
			return {&buffer, buffer.Offset(vaddr)};
		}
	}

	const bool  small_read = !is_written && size <= CACHING_PAGESIZE;
	StreamMemo* stream     = nullptr;
	uint64_t    window     = 0;
	if (small_read && !m_memory_tracker.IsRegionGpuModified(vaddr, size)) {
		window = m_scheduler.Context().GetRenderExecutor().DrawWindow();
		stream = &(*m_stream_memo)[((vaddr ^ (size << 40u)) * 0x9e3779b97f4a7c15ull >> 32u) %
		                           StreamMemoSlots];
		if (stream->vaddr == vaddr && stream->size == size && stream->window == window &&
		    stream->lap == m_stream_buffer.Lap() &&
		    stream->write_generation == m_gpu_write_generation) {
			return {&m_stream_buffer, stream->offset};
		}
	}

	const bool  plain_read = !is_written;
	ObtainMemo* memo       = nullptr;
	uint64_t    cpu_epoch  = 0;
	const auto  page       = vaddr >> CACHING_PAGEBITS;
	const bool  in_page    = plain_read && size != 0 &&
	                         ((vaddr + size - 1) >> CACHING_PAGEBITS) == page;
	PageMemo*   page_memo  = nullptr;
	uint32_t    page_bits  = 0;
	if (plain_read) {
		cpu_epoch = CpuDirtyEpoch(vaddr, size);
		if (in_page) {
			page_memo = &(*m_page_memo)[(page * 0x9e3779b97f4a7c15ull >> 32u) % PageMemoSlots];
			const auto first = (vaddr & (CACHING_PAGESIZE - 1)) / TRACKER_PAGE_SIZE;
			const auto last  = ((vaddr + size - 1) & (CACHING_PAGESIZE - 1)) / TRACKER_PAGE_SIZE;
			page_bits        = ((2u << last) - 1u) & ~((1u << first) - 1u);
			if (page_memo->page == page && page_memo->buffer_epoch == m_buffer_set_epoch &&
			    page_memo->cpu_epoch == cpu_epoch && (page_memo->clean & page_bits) == page_bits &&
			    (!is_texel_buffer || NoImageStartsAt(vaddr))) {
				auto& buffer = m_slot_buffers[page_memo->id];
				TouchBuffer(buffer);
				return {&buffer, vaddr - page_memo->buffer_address};
			}
		} else {
			const auto hash = (vaddr ^ (size << 40u)) * 0x9e3779b97f4a7c15ull;
			memo            = &(*m_obtain_memo)[(hash >> 32u) % ObtainMemoSlots];
			if (memo->vaddr == vaddr && memo->size == size && memo->texel == is_texel_buffer &&
			    memo->buffer_epoch == m_buffer_set_epoch && memo->cpu_epoch == cpu_epoch &&
			    (!is_texel_buffer || NoImageStartsAt(vaddr))) {
				auto& buffer = m_slot_buffers[memo->id];
				TouchBuffer(buffer);
				return {&buffer, memo->offset};
			}
		}
	}

	if (stream != nullptr && m_memory_tracker.IsRegionCpuModified(vaddr, size)) {
		const auto alignment = std::max<uint64_t>(
		    m_graphics.physical_device_properties.limits.minUniformBufferOffsetAlignment, 1);
		auto [mapped, offset] = m_stream_buffer.Map(size, alignment, false);
		if (mapped != nullptr) {
			StreamGuestData(mapped, vaddr, size);
			m_stream_buffer.Commit();
			*stream = {.vaddr            = vaddr,
			           .size             = size,
			           .window           = window,
			           .lap              = m_stream_buffer.Lap(),
			           .write_generation = m_gpu_write_generation,
			           .offset           = offset};
			return {&m_stream_buffer, offset};
		}
	}

	if (IsBufferInvalid(id) || !m_slot_buffers[id].IsInBounds(vaddr, size)) {
		id = FindBuffer(vaddr, size);
	}
	if (m_slot_buffers[id].InPlace()) {
		auto& buffer = m_slot_buffers[id];
		TouchBuffer(buffer);
		(void)SynchronizeBuffer(buffer, vaddr, size, is_written, is_texel_buffer);
		if (is_written) {
			m_gpu_write_generation++;
			NoteInPlaceGpuWrite(vaddr, size);
		}
		return {&buffer, buffer.Offset(vaddr)};
	}
	WrittenMemo* written = nullptr;
	uint64_t     written_cpu_epoch = 0;
	uint64_t     written_gpu_epoch = 0;
	if (is_written) {
		const auto hash   = (vaddr ^ (size << 40u)) * 0x9e3779b97f4a7c15ull;
		written           = &(*m_written_memo)[(hash >> 32u) % WrittenMemoSlots];
		written_cpu_epoch = RegionManager::CpuDirtyEpoch();
		written_gpu_epoch = RegionManager::GpuCleanEpoch();
		if (written->vaddr == vaddr && written->size == size &&
		    written->buffer_epoch == m_buffer_set_epoch && written->cpu_epoch == written_cpu_epoch &&
		    written->gpu_epoch == written_gpu_epoch &&
		    (IsBufferInvalid(id) || id == written->id)) {
			auto& buffer = m_slot_buffers[written->id];
			TouchBuffer(buffer);
			m_gpu_write_generation++;
			if (m_gpu_modified_ranges.Add(vaddr, size)) {
				NoteGpuModifiedChange(vaddr, size, true);
			}
			ForgetColorMetadataChecks(vaddr, size);
			NoteWrite(vaddr, size);
			return {&buffer, buffer.Offset(vaddr)};
		}
	}

	auto& buffer = m_slot_buffers[id];
	TouchBuffer(buffer);
	(void)SynchronizeBuffer(buffer, vaddr, size, is_written, is_texel_buffer);
	if (written != nullptr) {
		*written = {.vaddr        = vaddr,
		            .size         = size,
		            .buffer_epoch = m_buffer_set_epoch,
		            .cpu_epoch    = written_cpu_epoch,
		            .gpu_epoch    = written_gpu_epoch,
		            .id           = id};
	}
	if (page_memo != nullptr && (!is_texel_buffer || NoImageStartsAt(vaddr))) {
		const auto page_address = page << CACHING_PAGEBITS;
		if (page_memo->page == page && page_memo->buffer_epoch == m_buffer_set_epoch &&
		    page_memo->cpu_epoch == cpu_epoch && page_memo->id == id) {
			page_memo->clean |= page_bits;
		} else if (buffer.IsInBounds(page_address, CACHING_PAGESIZE)) {
			const bool all_clean =
			    !m_memory_tracker.IsRegionCpuModified(page_address, CACHING_PAGESIZE);
			*page_memo = {.page           = page,
			              .buffer_epoch   = m_buffer_set_epoch,
			              .cpu_epoch      = cpu_epoch,
			              .buffer_address = buffer.CpuAddress(),
			              .id             = id,
			              .clean          = all_clean ? AllPageBits : page_bits};
		}
	} else if (memo != nullptr && (!is_texel_buffer || NoImageStartsAt(vaddr))) {
		*memo = {.vaddr        = vaddr,
		         .size         = size,
		         .buffer_epoch = m_buffer_set_epoch,
		         .cpu_epoch    = cpu_epoch,
		         .offset       = buffer.Offset(vaddr),
		         .id           = id,
		         .texel        = is_texel_buffer};
	}
	if (is_written) {
		m_gpu_write_generation++;
		if (m_gpu_modified_ranges.Add(vaddr, size)) {
			NoteGpuModifiedChange(vaddr, size, true);
		}
		ForgetColorMetadataChecks(vaddr, size);
		NoteWrite(vaddr, size);
	}
	return {&buffer, buffer.Offset(vaddr)};
}

bool BufferCache::PrepareDeviceAddressRead(uint64_t vaddr, uint64_t size) {
	if (size == 0) {
		return true;
	}
	if (!GuestRange {vaddr, size}.Valid()) {
		Common::HackNotice::Report("device address read outside guest memory skipped with the ray tracing data that "
		                           "needed it",
		                           "BufferCache::PrepareDeviceAddressRead", 0, 0,
		                           fmt::format("0x{:x}, {} bytes", vaddr, size));
		return false;
	}
	auto& buffer = m_slot_buffers[FindBuffer(vaddr, size)];
	TouchBuffer(buffer);
	(void)SynchronizeBuffer(buffer, vaddr, size, false, false);
	return true;
}

std::pair<Buffer*, uint64_t> BufferCache::ObtainBufferForImage(uint64_t vaddr, uint64_t size) {
	const auto* owner = m_page_table.Find(vaddr >> PageTable::kPageBits);
	if (owner != nullptr && *owner) {
		auto& buffer = m_slot_buffers[*owner];
		if (buffer.IsInBounds(vaddr, size)) {
			TouchBuffer(buffer);
			(void)SynchronizeBuffer(buffer, vaddr, size, false, false);
			return {&buffer, buffer.Offset(vaddr)};
		}
	}
	if (IsRegionGpuModified(vaddr, size)) {
		return ObtainBuffer(vaddr, size, false, false);
	}
	return UploadMemory(m_graphics, m_scheduler, m_staging_buffer, size, 16,
	    vk::BufferUsageFlagBits::eTransferSrc | vk::BufferUsageFlagBits::eStorageBuffer,
	    [&](uint8_t* mapped, uint64_t) {
		if (!Libs::LibKernel::Memory::TryReadSparseBacking(vaddr, mapped, size) &&
		    !Libs::LibKernel::Memory::CopySparseMemory(vaddr, mapped, size)) {
			EXIT("BufferCache: failed to read mapped guest image backing\n");
		}
	});
}

void BufferCache::DrainHostCopies() {
	if (auto* copies = m_scheduler.HostCopies(); copies != nullptr && GuestGpu::IsGpuThread()) {
		copies->Drain();
	}
}

void BufferCache::FillBuffer(uint64_t vaddr, uint64_t size, uint32_t value, bool is_gds) {
	m_gpu_write_generation++;
	if ((vaddr & 3u) != 0 || size == 0 || (size & 3u) != 0 || size > UINT64_MAX - vaddr) {
		EXIT("BufferCache: fill range must be dword aligned\n");
	}
	if (is_gds) {
		if (vaddr > m_gds_buffer.Size() || size > m_gds_buffer.Size() - vaddr) {
			EXIT("BufferCache: GDS fill range is out of bounds\n");
		}
		m_gds_buffer.Fill(vaddr, size, value);
		return;
	}
	if (vaddr == 0) {
		EXIT("BufferCache: invalid fill memory address\n");
	}
	(void)m_texture_cache.ClearMeta(vaddr);
	if (!IsRegionGpuModified(vaddr, size) && !ServesInPlace(vaddr, size)) {
		InvalidateMemory(vaddr, size);
		m_texture_cache.InvalidateMemory(vaddr, size);
		DrainHostCopies();
		auto* destination = reinterpret_cast<uint32_t*>(vaddr);
		std::fill(destination, destination + size / sizeof(uint32_t), value);
		LibKernel::Memory::NoteEmulatorWrite(vaddr, size);
		return;
	}

	m_texture_cache.InvalidateMemoryFromGPU(vaddr, size);
	auto [dst, dst_offset] = ObtainBuffer(vaddr, size, true, true);
	dst->Fill(dst_offset, size, value);
}

bool BufferCache::ReplicateBuffer(uint64_t destination, uint64_t count, uint64_t source,
                                  uint64_t pattern) {
	const auto size = count * sizeof(uint32_t);
	const auto from = pattern * sizeof(uint32_t);
	if (destination == 0 || source == 0 || ((destination | source) & 3u) != 0 || count == 0 ||
	    pattern == 0 || (destination < source + from && source < destination + size) ||
	    IsRegionGpuModified(destination, size) || IsRegionGpuModified(source, from) ||
	    m_texture_cache.FindImageFromRange(source, from) || ServesInPlace(destination, size)) {
		return false;
	}
	m_gpu_write_generation++;
	(void)m_texture_cache.ClearMeta(destination);
	InvalidateMemory(destination, size);
	m_texture_cache.InvalidateMemory(destination, size);
	DrainHostCopies();
	auto*      target = reinterpret_cast<uint8_t*>(destination);
	const auto first  = std::min(size, from);
	std::memcpy(target, reinterpret_cast<const void*>(source), first);
	for (uint64_t written = first; written < size;) {
		const auto chunk = std::min(written, size - written);
		std::memcpy(target + written, target, chunk);
		written += chunk;
	}
	LibKernel::Memory::NoteEmulatorWrite(destination, size);
	return true;
}

void BufferCache::CopyBuffer(uint64_t dst_vaddr, uint64_t src_vaddr, uint64_t size, bool dst_gds,
                             bool src_gds) {
	m_gpu_write_generation++;
	const bool dst_memory = !dst_gds;
	const bool src_memory = !src_gds;
	if ((dst_memory && dst_vaddr == 0) || (src_memory && src_vaddr == 0) || size == 0 ||
	    ((dst_gds || src_gds) && ((dst_vaddr | src_vaddr | size) & 3u) != 0) ||
	    size > UINT64_MAX - dst_vaddr || size > UINT64_MAX - src_vaddr || (dst_gds && src_gds) ||
	    (dst_gds && (dst_vaddr > m_gds_buffer.Size() || size > m_gds_buffer.Size() - dst_vaddr)) ||
	    (src_gds && (src_vaddr > m_gds_buffer.Size() || size > m_gds_buffer.Size() - src_vaddr))) {
		EXIT("BufferCache: invalid copy range, src=0x%016" PRIx64 " dst=0x%016" PRIx64
		     " size=0x%016" PRIx64 " src_gds=%d dst_gds=%d\n",
		     src_vaddr, dst_vaddr, size, static_cast<int>(src_gds), static_cast<int>(dst_gds));
	}
	if (src_memory && dst_memory && !IsRegionRegistered(dst_vaddr, size) &&
	    m_texture_cache.CopyToImage(dst_vaddr, src_vaddr, size)) {
		return;
	}
	if (src_memory && dst_memory && !IsRegionGpuModified(dst_vaddr, size) &&
	    !IsRegionGpuModified(src_vaddr, size) && !m_texture_cache.FindImageFromRange(src_vaddr, size) &&
	    !ServesInPlace(dst_vaddr, size)) {
		DrainHostCopies();
		std::memcpy(reinterpret_cast<void*>(dst_vaddr), reinterpret_cast<const void*>(src_vaddr),
		            size);
		LibKernel::Memory::NoteEmulatorWrite(dst_vaddr, size);
		return;
	}

	auto& command = m_scheduler.Current();
	if (dst_memory) {
		m_texture_cache.InvalidateMemoryFromGPU(dst_vaddr, size);
	}
	const auto src_id      = src_memory ? FindBuffer(src_vaddr, size) : BufferId {};
	const auto dst_id      = dst_memory ? FindBuffer(dst_vaddr, size) : BufferId {};
	auto [src, src_offset] = src_memory ? ObtainBuffer(src_vaddr, size, false, true, src_id)
	                                    : std::pair {&m_gds_buffer, src_vaddr};
	auto [dst, dst_offset] = dst_memory ? ObtainBuffer(dst_vaddr, size, true, true, dst_id)
	                                    : std::pair {&m_gds_buffer, dst_vaddr};
	dst->CopyFrom(command, *src, src_offset, dst_offset, size);
}

void BufferCache::WriteTicks::Assign(uint64_t begin, uint64_t end, uint64_t tick) {
	if (begin >= end) {
		return;
	}
	auto& recent = m_recent[((begin ^ (end << 24u)) * 0x9e3779b97f4a7c15ull) >> 56u];
	if (recent.begin == begin && recent.end == end && recent.tick == tick) {
		return;
	}
	recent = {begin, end, tick};
	auto it = m_ranges.lower_bound(begin);
	if (it != m_ranges.end() && it->first == begin && it->second.end == end) {
		it->second.tick = tick;
		return;
	}
	if (it != m_ranges.begin()) {
		const auto previous = std::prev(it);
		if (previous->second.end > begin) {
			const auto right       = previous->second;
			previous->second.end = begin;
			it                     = m_ranges.emplace_hint(it, begin, right);
		}
	}
	while (it != m_ranges.end() && it->first < end) {
		if (it->second.end > end) {
			const auto tail = it->second;
			m_ranges.erase(it);
			m_ranges.emplace(end, tail);
			break;
		}
		it = m_ranges.erase(it);
	}
	m_ranges.emplace(begin, Range {end, tick});
}

uint64_t BufferCache::WriteTicks::Latest(uint64_t begin, uint64_t end) const {
	auto it = m_ranges.upper_bound(begin);
	if (it != m_ranges.begin()) {
		--it;
	}
	uint64_t latest = 0;
	uint64_t cursor = begin;
	for (; it != m_ranges.end() && it->first < end && cursor < end; ++it) {
		if (it->second.end <= cursor) {
			continue;
		}
		if (it->first > cursor) {
			return UINT64_MAX;
		}
		latest = std::max(latest, it->second.tick);
		cursor = it->second.end;
	}
	return cursor >= end ? latest : UINT64_MAX;
}

void BufferCache::NoteReadbackWait(uint64_t begin, uint64_t end, bool device_address,
                                   bool drained) {
	const auto count = ++m_readback_count;
	if (device_address && (drained || m_device_address_hot != 0)) {
		m_device_address_hot = count;
	}
	std::erase_if(m_readback_hot, [count](const HotReadback& hot) {
		return count - hot.last_hit >= HotReadbackLifetime;
	});
	begin = Common::AlignDown(begin, TRACKER_PAGE_SIZE);
	end   = Common::AlignUp(end, TRACKER_PAGE_SIZE);
	for (auto& hot: m_readback_hot) {
		if (begin < hot.end && hot.begin < end) {
			hot.begin    = std::min(hot.begin, begin);
			hot.end      = std::max(hot.end, end);
			hot.last_hit = count;
			return;
		}
	}
	if (drained && !device_address) {
		if (m_readback_hot.size() == MaxHotReadbacks) {
			m_readback_hot.erase(std::ranges::min_element(m_readback_hot, {}, &HotReadback::last_hit));
		}
		m_readback_hot.push_back({begin, end, count});
	}
}

bool BufferCache::TakeFlushRequest() {
	if (!m_flush_requested) {
		return false;
	}
	if (m_flush_deferred_tick != 0 && m_scheduler.CurrentTick() != m_flush_deferred_tick) {
		m_flush_requested     = false;
		m_flush_deferred_tick = 0;
		return false;
	}
	const auto now = std::chrono::steady_clock::now();
	if (now - m_last_requested_flush < MinRequestedFlushInterval) {
		m_flush_deferred_tick = m_scheduler.CurrentTick();
		return false;
	}
	m_last_requested_flush = now;
	m_flush_requested      = false;
	m_flush_deferred_tick  = 0;
	return true;
}

bool BufferCache::CommitWriteTicks() {
	if (m_pending_writes.empty() && !m_device_address_pending) {
		RunEagerReadbacks();
		return TakeFlushRequest();
	}
	const auto tick = m_scheduler.CurrentTick();
	for (const auto& [vaddr, size]: m_pending_writes) {
		m_write_ticks.Assign(vaddr, vaddr + size, tick);
	}
	if (!m_mirror_lines.empty()) {
		for (const auto& [vaddr, size]: m_pending_writes) {
			MarkMirrorLinesWritten(vaddr, size, tick);
		}
	}
	QueueEagerWrites();
	m_pending_writes.clear();
	if (m_device_address_pending) {
		m_device_address_pending = false;
		m_device_address_tick    = tick;
	}
	RunEagerReadbacks();
	return TakeFlushRequest();
}

void BufferCache::MarkMirrorLinesWritten(uint64_t vaddr, uint64_t size, uint64_t tick) {
	const auto end = size > UINT64_MAX - vaddr ? UINT64_MAX : vaddr + size;
	for (auto it = m_mirror_lines.lower_bound(Common::AlignDown(vaddr, MirrorLineSize));
	     it != m_mirror_lines.end() && it->first < end; ++it) {
		auto& line = it->second;
		line.tick  = 0;
		if (m_mirror_uses - line.last_use < MirrorFlushLifetime) {
			m_flush_requested = true;
		}
		if (line.dirty_tick != tick) {
			line.dirty_tick = tick;
			m_mirror_dirty.push_back(it->first);
		}
	}
}

void BufferCache::AddMirrorLine(uint64_t line) {
	if (m_mirror_free_slots.empty()) {
		if (m_mirror_lines.size() < MaxMirrorLines) {
			m_mirror_free_slots.push_back(static_cast<uint32_t>(m_mirror_lines.size()));
		} else {
			std::vector<uint64_t> uses;
			uses.reserve(m_mirror_lines.size());
			for (const auto& [address, entry]: m_mirror_lines) {
				uses.push_back(entry.last_use);
			}
			std::nth_element(uses.begin(), uses.begin() + uses.size() / 2, uses.end());
			const auto oldest = uses[uses.size() / 2];
			for (auto it = m_mirror_lines.begin(); it != m_mirror_lines.end();) {
				if (it->second.last_use <= oldest) {
					m_mirror_free_slots.push_back(it->second.slot);
					it = m_mirror_lines.erase(it);
				} else {
					++it;
				}
			}
		}
	}
	MirrorLine entry;
	entry.slot = m_mirror_free_slots.back();
	m_mirror_free_slots.pop_back();
	entry.last_use = ++m_mirror_uses;
	entry.dirty_tick = m_scheduler.CurrentTick();
	m_mirror_lines.emplace(line, entry);
	m_mirror_dirty.push_back(line);
}

bool BufferCache::TryReadMirroredGpuWrites(uint64_t vaddr, void* data, uint64_t size) {
	if (size == 0 || size > MirrorMaxRead || m_device_address_pending ||
	    !GuestGpu::IsGpuThread()) {
		return false;
	}
	if (InFlightReadbackTick(vaddr, vaddr + size) != 0) {
		return false;
	}
	for (const auto& [address, bytes]: m_pending_writes) {
		if (address < vaddr + size && vaddr < address + bytes) {
			return false;
		}
	}
	uint64_t needed  = m_device_address_tick;
	bool     unknown = false;
	m_gpu_modified_ranges.ForEachInRange(vaddr, size, [&](uint64_t start, uint64_t end) {
		const auto latest = m_write_ticks.Latest(start, end);
		unknown |= latest == UINT64_MAX;
		needed = std::max(needed, latest);
	});
	if (unknown) {
		return false;
	}
	const auto first = Common::AlignDown(vaddr, MirrorLineSize);
	const auto last  = Common::AlignUp(vaddr + size, MirrorLineSize);
	uint64_t   wait  = 0;
	bool       held  = true;
	std::array<uint32_t, MirrorMaxRead / MirrorLineSize + 1> slots {};
	for (auto line = first; line < last; line += MirrorLineSize) {
		const auto it = m_mirror_lines.find(line);
		if (it == m_mirror_lines.end()) {
			AddMirrorLine(line);
			held = false;
			continue;
		}
		auto& entry    = it->second;
		entry.last_use = ++m_mirror_uses;
		slots[(line - first) / MirrorLineSize] = entry.slot;
		if (entry.tick == 0 || entry.tick < needed) {
			held = false;
			if (entry.dirty_tick != m_scheduler.CurrentTick()) {
				entry.dirty_tick = m_scheduler.CurrentTick();
				m_mirror_dirty.push_back(line);
			}
		}
		wait = std::max(wait, entry.tick);
	}
	if (!held || wait >= m_scheduler.CurrentTick()) {
		return false;
	}
	m_scheduler.GetMasterSemaphore().Wait(wait);
	m_mirror_flush_use = m_mirror_uses;
	m_scheduler.WaitPriorityOperations(needed);
	if (!Libs::LibKernel::Memory::TryReadBacking(vaddr, data, size)) {
		return false;
	}
	const auto* mapped = m_mirror->Mapped().data();
	m_gpu_modified_ranges.ForEachInRange(vaddr, size, [&](uint64_t start, uint64_t end) {
		while (start < end) {
			const auto line   = Common::AlignDown(start, MirrorLineSize);
			const auto chunk  = std::min(end, line + MirrorLineSize) - start;
			const auto slot   = slots[(line - first) / MirrorLineSize];
			const auto offset = uint64_t {slot} * MirrorLineSize + (start - line);
			m_mirror->Invalidate(offset, chunk);
			std::memcpy(static_cast<uint8_t*>(data) + (start - vaddr), mapped + offset, chunk);
			Libs::LibKernel::Memory::WriteBacking(start, mapped + offset, chunk);
			start += chunk;
		}
	});
	if (m_gpu_modified_ranges.Subtract(vaddr, size)) {
		NoteGpuModifiedChange(vaddr, size, false);
	}
	return true;
}

void BufferCache::RecordMirrorCopies(CommandBuffer& command) {
	if (m_mirror_dirty.empty() || !GuestGpu::IsGpuThread()) {
		return;
	}
	if (!m_mirror) {
		m_mirror = std::make_unique<Buffer>(m_graphics, m_scheduler, MemoryUsage::Download, 0,
		                                    vk::BufferUsageFlagBits::eTransferDst,
		                                    uint64_t {MaxMirrorLines} * MirrorLineSize);
	}
	std::sort(m_mirror_dirty.begin(), m_mirror_dirty.end());
	m_mirror_dirty.erase(std::unique(m_mirror_dirty.begin(), m_mirror_dirty.end()),
	                     m_mirror_dirty.end());
	const auto tick = m_scheduler.CurrentTick();
	command.EndRendering();
	const auto native = command.Handle();
	vk::MemoryBarrier before {};
	before.srcAccessMask = vk::AccessFlagBits::eMemoryWrite;
	before.dstAccessMask = vk::AccessFlagBits::eTransferRead | vk::AccessFlagBits::eTransferWrite;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
	                       vk::PipelineStageFlagBits::eTransfer, {}, 1, &before, 0, nullptr, 0,
	                       nullptr);
	std::vector<vk::BufferCopy> copies;
	const Buffer*               source = nullptr;
	const auto                  flush  = [&] {
		if (!copies.empty()) {
			native.copyBuffer(source->Handle(), m_mirror->Handle(),
			                  static_cast<uint32_t>(copies.size()), copies.data());
			copies.clear();
		}
	};
	for (const auto line: m_mirror_dirty) {
		const auto it = m_mirror_lines.find(line);
		if (it == m_mirror_lines.end()) {
			continue;
		}
		const auto* owner = m_page_table.Find(line >> PageTable::kPageBits);
		if (owner == nullptr || !*owner) {
			continue;
		}
		const auto& buffer = m_slot_buffers[*owner];
		if (buffer.is_deleted || !buffer.IsInBounds(line, MirrorLineSize)) {
			continue;
		}
		if (&buffer != source) {
			flush();
			source = &buffer;
		}
		copies.push_back({buffer.Offset(line), uint64_t {it->second.slot} * MirrorLineSize,
		                  MirrorLineSize});
		it->second.tick = tick;
	}
	flush();
	m_mirror_dirty.clear();
	vk::MemoryBarrier after {};
	after.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
	after.dstAccessMask = vk::AccessFlagBits::eHostRead;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost,
	                       {}, 1, &after, 0, nullptr, 0, nullptr);
}

bool BufferCache::DownloadOnReadbackQueue(Buffer& buffer, std::span<const vk::BufferCopy> copies,
                                          uint64_t total_size) {
	if (!m_graphics.readback_queue || m_device_address_pending) {
		return false;
	}
	const auto buffer_address = buffer.CpuAddress();
	uint64_t needed = m_device_address_tick;
	const auto readback_begin = buffer_address + copies.front().srcOffset;
	const auto readback_end   = buffer_address + copies.back().srcOffset + copies.back().size;
	for (const auto& copy: copies) {
		const auto begin = buffer_address + copy.srcOffset;
		const auto end   = begin + copy.size;
		for (const auto& [vaddr, size]: m_pending_writes) {
			if (vaddr < end && begin < vaddr + size) {
				NoteReadbackWait(readback_begin, readback_end, false, true);
#if defined(ANYPS5_KYTY)
				Common::LeverStats::MarkFault(Common::LeverStats::MarkPendingWrite);
#endif
				return false;
			}
		}
		needed = std::max(needed, m_write_ticks.Latest(begin, end));
	}
	const bool device_address = needed != 0 && needed == m_device_address_tick;
	if (needed >= m_scheduler.CurrentTick()) {
		NoteReadbackWait(readback_begin, readback_end, device_address, true);
#if defined(ANYPS5_KYTY)
		Common::LeverStats::MarkFault(Common::LeverStats::MarkOpenWrite);
#endif
		return false;
	}
	NoteReadbackWait(readback_begin, readback_end, device_address, false);
	while (m_scheduler.SubmittedTick() < needed) {
		Common::SpinPause();
	}
	auto& device = m_graphics.device;
	if (!m_readback.pool) {
		vk::CommandPoolCreateInfo pool_info {};
		pool_info.flags            = vk::CommandPoolCreateFlagBits::eResetCommandBuffer |
		                             vk::CommandPoolCreateFlagBits::eTransient;
		pool_info.queueFamilyIndex = m_graphics.readback_family;
		vk::CommandBufferAllocateInfo allocate {};
		allocate.level              = vk::CommandBufferLevel::ePrimary;
		allocate.commandBufferCount = 1;
		const vk::FenceCreateInfo fence_info {};
		if (device.createCommandPool(&pool_info, nullptr, &m_readback.pool) != vk::Result::eSuccess ||
		    (allocate.commandPool = m_readback.pool,
		     device.allocateCommandBuffers(&allocate, &m_readback.command) != vk::Result::eSuccess) ||
		    device.createFence(&fence_info, nullptr, &m_readback.fence) != vk::Result::eSuccess) {
			EXIT("BufferCache: could not create the readback queue resources\n");
		}
	}
	if (!m_readback.staging || m_readback.staging->Size() < total_size) {
		m_readback.staging = std::make_unique<Buffer>(
		    m_graphics, m_scheduler, MemoryUsage::Download, 0,
		    vk::BufferUsageFlagBits::eTransferDst,
		    std::max<uint64_t>(Common::AlignUp(total_size, 1024 * 1024), 4 * MiB));
	}
	auto&                       staging = *m_readback.staging;
	const auto command = m_readback.command;
	(void)command.reset({});
	vk::CommandBufferBeginInfo begin_info {};
	begin_info.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit;
	(void)command.begin(&begin_info);
#if defined(ANYPS5_KYTY)
	QueueCheckpoints::Mark(m_graphics.device, command, 0, m_scheduler.CurrentTick(), "readback-begin", 0, needed);
#endif
	command.copyBuffer(buffer.Handle(), staging.Handle(), static_cast<uint32_t>(copies.size()),
	                   copies.data());
	vk::BufferMemoryBarrier after {};
	after.srcAccessMask       = vk::AccessFlagBits::eTransferWrite;
	after.dstAccessMask       = vk::AccessFlagBits::eHostRead;
	after.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	after.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	after.buffer              = staging.Handle();
	after.offset              = 0;
	after.size                = total_size;
	command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost,
	                        {}, 0, nullptr, 1, &after, 0, nullptr);
	#if defined(ANYPS5_KYTY)
	QueueCheckpoints::Mark(m_graphics.device, command, 0, m_scheduler.CurrentTick(), "readback-end", 0, needed);
#endif
	(void)command.end();
	const auto                      semaphore = m_scheduler.GetMasterSemaphore().Handle();
	const vk::PipelineStageFlags    wait_stage = vk::PipelineStageFlagBits::eTransfer;
	vk::TimelineSemaphoreSubmitInfo timeline {};
	timeline.waitSemaphoreValueCount = 1;
	timeline.pWaitSemaphoreValues    = &needed;
	vk::SubmitInfo submit {};
	submit.pNext              = &timeline;
	submit.waitSemaphoreCount = 1;
	submit.pWaitSemaphores    = &semaphore;
	submit.pWaitDstStageMask  = &wait_stage;
	submit.commandBufferCount = 1;
	submit.pCommandBuffers    = &command;
	if (m_graphics.readback_queue.submit(1, &submit, m_readback.fence) != vk::Result::eSuccess) {
		EXIT("BufferCache: readback queue submission failed\n");
	}
	const auto status = device.waitForFences(1, &m_readback.fence, VK_TRUE, UINT64_MAX);
	if (status != vk::Result::eSuccess) {
#if defined(ANYPS5_KYTY)
		DeviceFault::Report(device, status);
#endif
		EXIT("BufferCache: readback queue wait failed: %s\n", vk::to_string(status).c_str());
	}
	(void)device.resetFences(1, &m_readback.fence);
	m_scheduler.WaitPriorityOperations(needed);
	staging.Invalidate(0, total_size);
	const auto* mapped = staging.Mapped().data();
	for (const auto& copy: copies) {
		Libs::LibKernel::Memory::WriteBacking(buffer_address + copy.srcOffset,
		                                      mapped + copy.dstOffset, copy.size);
	}
	return true;
}

bool BufferCache::IsRegionRegistered(uint64_t vaddr, uint64_t size) {
	if (!GuestRange {vaddr, size}.Valid()) {
		EXIT("BufferCache: invalid registered-region query\n");
	}
	const auto candidate = m_buffers.lower_bound(vaddr + size);
	if (candidate == m_buffers.begin()) {
		return false;
	}
	const auto& [address, id] = *std::prev(candidate);
	return address + m_slot_buffers[id].Size() > vaddr;
}

void BufferCache::MarkColorMetadataChecked(uint64_t vaddr, uint64_t size, uint32_t keys) {
	for (uint32_t slot = 0; slot < m_checked_color_metadata.size(); slot++) {
		if ((keys & (1u << slot)) != 0) {
			m_checked_color_metadata[slot].Add(vaddr, size);
		}
	}
}

bool BufferCache::IsColorMetadataChecked(uint64_t vaddr, uint64_t size, uint32_t keys) const {
	for (uint32_t slot = 0; slot < m_checked_color_metadata.size(); slot++) {
		if ((keys & (1u << slot)) != 0 && !m_checked_color_metadata[slot].Contains(vaddr, size)) {
			return false;
		}
	}
	return true;
}

void BufferCache::ForgetColorMetadataChecks(uint64_t vaddr, uint64_t size) {
	for (auto& checked: m_checked_color_metadata) {
		checked.Subtract(vaddr, size);
	}
	m_texture_cache.NoteMetadataWrite(vaddr, size);
}

bool BufferCache::IsRegionGpuModified(uint64_t vaddr, uint64_t size) {
	return m_memory_tracker.IsRegionGpuModified(vaddr, size) || InPlaceGpuWriteTick(vaddr, size) != 0;
}

bool BufferCache::ServesInPlace(uint64_t vaddr, uint64_t size) {
	if (!m_in_place || vaddr == 0 || size == 0 || !GuestRange {vaddr, size}.Valid() ||
	    !m_memory_tracker.TouchesCommandMemory(vaddr, size)) {
		return false;
	}
	return m_slot_buffers[FindBuffer(vaddr, size)].InPlace();
}

uint64_t BufferCache::InPlaceGpuWriteTick(uint64_t vaddr, uint64_t size) const {
	if (!m_in_place) {
		return 0;
	}
	return m_in_place->PendingGpuWrite(vaddr, size, m_scheduler.GetMasterSemaphore().KnownGpuTick());
}

void BufferCache::NoteInPlaceGpuWrite(uint64_t vaddr, uint64_t size) {
	m_in_place->NoteGpuWrite(vaddr, size, m_scheduler.CurrentTick());
}

void BufferCache::ServeInPlaceConversions() {
	if (!m_in_place) {
		return;
	}
	std::vector<uint64_t> pages;
	m_in_place->TakeConversions([&](uint64_t page) { pages.push_back(page); });
	for (const auto page: pages) {
		const auto* owner = m_page_table.Find(page >> PageTable::kPageBits);
		if (owner == nullptr || !*owner) {
			continue;
		}
		auto& buffer = m_slot_buffers[*owner];
		if (buffer.InPlace() || buffer.in_place_refused) {
			continue;
		}
		const auto begin = buffer.CpuAddress();
		const auto bytes = buffer.Size();
		if (m_gpu_modified_ranges.Intersects(begin, bytes) || m_memory_tracker.EverGpuWritten(begin, bytes)) {
			InPlaceMemory::NoteGpuWrittenRefusal();
			buffer.in_place_refused = true;
			continue;
		}
		if (!m_in_place->CanImport(m_graphics, begin, bytes)) {
			buffer.in_place_refused = true;
			continue;
		}
		const auto id = CreateBuffer(begin, bytes);
		if (m_slot_buffers[id].InPlace()) {
			InPlaceMemory::NoteConversion();
		} else {
			m_slot_buffers[id].in_place_refused = true;
		}
	}
}

bool BufferCache::WriteAroundGpuWrites(uint64_t vaddr, const void* data, uint64_t size) {
	constexpr uint64_t MaxBytes = 4096;
	if (m_in_place && size != 0 && size <= MaxBytes && (vaddr & 3u) == 0 && (size & 3u) == 0 &&
	    GuestRange {vaddr, size}.Valid() && ServesInPlace(vaddr, size)) {
		auto&      target  = m_slot_buffers[FindBuffer(vaddr, size)];
		auto&      stream  = GetUtilityBuffer(MemoryUsage::Stream);
		const auto offset  = StreamUpload(data, size, 4);
		auto&      command = m_scheduler.Current();
		command.EndRendering();
		const auto        native = command.Handle();
		vk::MemoryBarrier before {};
		before.srcAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
		before.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
		native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eTransfer, {}, 1,
		                       &before, 0, nullptr, 0, nullptr);
		const vk::BufferCopy copy {offset, target.Offset(vaddr), size};
		native.copyBuffer(stream.Handle(), target.Handle(), 1, &copy);
		vk::MemoryBarrier after {};
		after.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
		after.dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
		native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eAllCommands, {}, 1,
		                       &after, 0, nullptr, 0, nullptr);
		NoteInPlaceGpuWrite(vaddr, size);
		m_gpu_write_generation++;
		return true;
	}
	if (size == 0 || size > MaxBytes || (vaddr & 3u) != 0 || (size & 3u) != 0 ||
	    !GuestRange {vaddr, size}.Valid() || !m_memory_tracker.IsRegionGpuModified(vaddr, size)) {
		return false;
	}
	Buffer*    buffer = nullptr;
	const auto* owner = m_page_table.Find(vaddr >> PageTable::kPageBits);
	if (owner != nullptr && *owner && m_slot_buffers[*owner].IsInBounds(vaddr, size)) {
		buffer = &m_slot_buffers[*owner];
	} else if (IsRegionRegistered(vaddr, size)) {
		return false;
	}
	if (buffer == nullptr && HasGpuDirtyBytes(vaddr, size)) {
		return false;
	}
	if (m_eager && m_eager->CopyPending(vaddr, vaddr + size, true)) {
		Count(g_eager_stats.around);
		return false;
	}
	if (!Libs::LibKernel::Memory::TryWriteBacking(vaddr, data, size)) {
		return false;
	}
	if (buffer == nullptr) {
		return true;
	}
	auto&      stream  = GetUtilityBuffer(MemoryUsage::Stream);
	const auto offset  = StreamUpload(data, size, 4);
	auto&      command = m_scheduler.Current();
	command.EndRendering();
	const auto native = command.Handle();
	vk::BufferMemoryBarrier before {};
	before.srcAccessMask       = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	before.dstAccessMask       = vk::AccessFlagBits::eTransferWrite;
	before.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	before.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	before.buffer              = buffer->Handle();
	before.offset              = buffer->Offset(vaddr);
	before.size                = size;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
	                       vk::PipelineStageFlagBits::eTransfer, vk::DependencyFlagBits::eByRegion,
	                       0, nullptr, 1, &before, 0, nullptr);
	const vk::BufferCopy copy {offset, buffer->Offset(vaddr), size};
	native.copyBuffer(stream.Handle(), buffer->Handle(), 1, &copy);
	NoteWrite(vaddr, size);
	auto after          = before;
	after.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
	after.dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
	                       vk::PipelineStageFlagBits::eAllCommands,
	                       vk::DependencyFlagBits::eByRegion, 0, nullptr, 1, &after, 0, nullptr);
	m_gpu_write_generation++;
	if (m_inflight_readbacks.empty() || InFlightReadbackTick(vaddr, vaddr + size) == 0) {
		if (m_gpu_modified_ranges.Subtract(vaddr, size)) {
			NoteGpuModifiedChange(vaddr, size, false);
		}
	}
	return true;
}

bool BufferCache::HasGpuDirtyBytes(uint64_t vaddr, uint64_t size) {
	if (InPlaceGpuWriteTick(vaddr, size) != 0) {
		return true;
	}
	constexpr uint64_t PageSize = 4096;
	const auto         page     = vaddr / PageSize;
	if (!m_inflight_readbacks.empty() && size != 0 &&
	    InFlightReadbackTick(vaddr, vaddr + size) != 0) {
		return true;
	}
	if (size == 0 || (vaddr + size - 1) / PageSize != page) {
		return m_gpu_modified_ranges.Intersects(vaddr, size);
	}
	auto& mask = m_dirty_masks[page % m_dirty_masks.size()];
	if (mask.page != page) {
		mask.page = page;
		mask.bits.fill(0);
		const auto base = page * PageSize;
		m_gpu_modified_ranges.ForEachInRange(base, PageSize, [&](uint64_t start, uint64_t end) {
			const auto low  = std::max(start, base) - base;
			const auto high = std::min(end, base + PageSize) - base - 1;
			for (auto word = low / 64; word <= high / 64; word++) {
				const auto from = word == low / 64 ? low % 64 : 0;
				const auto to   = word == high / 64 ? high % 64 : 63;
				mask.bits[word] |= (~uint64_t {0} >> (63 - to)) & (~uint64_t {0} << from);
			}
		});
	}
	const auto first = vaddr % PageSize;
	const auto last  = first + size - 1;
	for (auto word = first / 64; word <= last / 64; word++) {
		const auto low  = word == first / 64 ? first % 64 : 0;
		const auto high = word == last / 64 ? last % 64 : 63;
		const auto bits = (~uint64_t {0} >> (63 - high)) & (~uint64_t {0} << low);
		if ((mask.bits[word] & bits) != 0) {
			return true;
		}
	}
	return false;
}

namespace {

constexpr uint64_t GpuLinePageBits = 12;
constexpr uint64_t GpuLineBits     = 6;
constexpr uint64_t GpuLineMaxPages = uint64_t {1} << 16u;
constexpr uint64_t GpuLineMemoPages = 256;
constexpr uint64_t GpuLineChunk     = 512;

uint64_t GpuLineMask(uint64_t page, uint64_t vaddr, uint64_t size) {
	const auto base  = page << GpuLinePageBits;
	const auto low   = (std::max(vaddr, base) - base) >> GpuLineBits;
	const auto high  = (std::min(vaddr + size, base + (uint64_t {1} << GpuLinePageBits)) - base - 1) >> GpuLineBits;
	return (~uint64_t {0} >> (63 - high)) & (~uint64_t {0} << low);
}

size_t GpuLineHash(uint64_t page) {
	return static_cast<size_t>((page * 0x9e3779b97f4a7c15ull) >> 40u);
}

}

void BufferCache::NoteGpuLines(uint64_t vaddr, uint64_t size) noexcept {
	const auto first = vaddr >> GpuLinePageBits;
	const auto last  = (vaddr + size - 1) >> GpuLinePageBits;
	if (last - first >= GpuLineMaxPages) {
		const auto end = vaddr + size;
		for (auto* list: {&m_gpu_line_current_ranges, &m_gpu_line_ever_ranges}) {
			bool kept = false;
			for (auto& range: *list) {
				if (range.begin.load(std::memory_order_relaxed) <= vaddr && end <= range.end.load(std::memory_order_relaxed)) {
					kept = true;
					break;
				}
			}
			for (auto& range: *list) {
				if (kept) {
					break;
				}
				if (range.end.load(std::memory_order_relaxed) == 0) {
					range.begin.store(vaddr, std::memory_order_relaxed);
					range.end.store(end, std::memory_order_release);
					kept = true;
				}
			}
			if (!kept) {
				m_gpu_line_overflow.store(true, std::memory_order_release);
				g_readback_stats.line_overflow.store(true, std::memory_order_relaxed);
			}
		}
		return;
	}
	const bool memo = last - first >= GpuLineMemoPages;
	if (memo) {
		for (const auto& range: m_gpu_line_memo) {
			if (range.begin.load(std::memory_order_relaxed) <= vaddr && vaddr + size <= range.end.load(std::memory_order_relaxed)) {
				return;
			}
		}
	}
	for (auto page = first; page <= last; page++) {
		const auto mask   = GpuLineMask(page, vaddr, size);
		const auto key    = page + 1;
		bool       stored = false;
		for (size_t probe = 0; probe < GpuLineProbes && !stored; probe++) {
			auto&    slot    = m_gpu_line_slots[(GpuLineHash(page) + probe) % GpuLineSlots];
			uint64_t current = slot.page.load(std::memory_order_acquire);
			if (current == 0 && slot.page.compare_exchange_strong(current, key, std::memory_order_acq_rel)) {
				current = key;
			}
			if (current == key) {
				slot.ever.fetch_or(mask, std::memory_order_release);
				slot.current.fetch_or(mask, std::memory_order_release);
				stored = true;
			}
		}
		if (!stored) {
			m_gpu_line_overflow.store(true, std::memory_order_release);
			g_readback_stats.line_overflow.store(true, std::memory_order_relaxed);
			return;
		}
	}
	if (memo) {
		auto& range = m_gpu_line_memo[m_gpu_line_memo_next++ % GpuLineMemo];
		range.end.store(0, std::memory_order_relaxed);
		range.begin.store(vaddr, std::memory_order_relaxed);
		range.end.store(vaddr + size, std::memory_order_release);
	}
}

void BufferCache::ForgetCurrentGpuLines(uint64_t vaddr, uint64_t size) noexcept {
	if (size == 0) {
		return;
	}
	const auto end = vaddr + size;
	for (auto& range: m_gpu_line_memo) {
		if (vaddr < range.end.load(std::memory_order_relaxed) && range.begin.load(std::memory_order_relaxed) < end) {
			range.end.store(0, std::memory_order_release);
		}
	}
	for (auto& range: m_gpu_line_current_ranges) {
		const auto range_end   = range.end.load(std::memory_order_relaxed);
		const auto range_begin = range.begin.load(std::memory_order_relaxed);
		if (range_end != 0 && vaddr <= range_begin && range_end <= end &&
		    !m_gpu_modified_ranges.Intersects(range_begin, range_end - range_begin)) {
			range.end.store(0, std::memory_order_release);
		}
	}
	const auto first = vaddr >> GpuLinePageBits;
	const auto last  = (end - 1) >> GpuLinePageBits;
	if (last - first >= GpuLineMaxPages) {
		return;
	}
	std::array<GpuLineSlot*, GpuLineChunk> slots {};
	std::array<uint64_t, GpuLineChunk>     kept {};
	for (auto chunk = first; chunk <= last; chunk += GpuLineChunk) {
		const auto chunk_last = std::min(last, chunk + GpuLineChunk - 1);
		bool       any        = false;
		for (auto page = chunk; page <= chunk_last; page++) {
			auto&      found = slots[page - chunk];
			const auto key   = page + 1;
			found            = nullptr;
			for (size_t probe = 0; probe < GpuLineProbes; probe++) {
				auto&      slot    = m_gpu_line_slots[(GpuLineHash(page) + probe) % GpuLineSlots];
				const auto current = slot.page.load(std::memory_order_acquire);
				if (current == key) {
					if (slot.current.load(std::memory_order_relaxed) != 0) {
						found = &slot;
						any   = true;
					}
					break;
				}
				if (current == 0) {
					break;
				}
			}
		}
		if (!any) {
			continue;
		}
		std::fill_n(kept.begin(), chunk_last - chunk + 1, 0);
		const auto base = chunk << GpuLinePageBits;
		m_gpu_modified_ranges.ForEachInRange(base, (chunk_last - chunk + 1) << GpuLinePageBits, [&](uint64_t from, uint64_t to) {
			const auto from_page = std::max(from >> GpuLinePageBits, chunk);
			const auto to_page   = std::min((to - 1) >> GpuLinePageBits, chunk_last);
			for (auto page = from_page; page <= to_page; page++) {
				kept[page - chunk] |= GpuLineMask(page, from, to - from);
			}
		});
		for (auto page = chunk; page <= chunk_last; page++) {
			if (auto* slot = slots[page - chunk]; slot != nullptr) {
				slot->current.store(kept[page - chunk], std::memory_order_release);
			}
		}
	}
}

void BufferCache::UnmarkGpuModified(uint64_t vaddr, uint64_t size) {
	m_memory_tracker.UnmarkRegionAsGpuModified(vaddr, size);
	ForgetCurrentGpuLines(Common::AlignDown(vaddr, TRACKER_PAGE_SIZE),
	                      Common::AlignUp(vaddr + size, TRACKER_PAGE_SIZE) - Common::AlignDown(vaddr, TRACKER_PAGE_SIZE));
}

bool BufferCache::GpuLinesClean(uint64_t vaddr, uint64_t size, bool ever) const noexcept {
	if (size == 0 || m_gpu_line_overflow.load(std::memory_order_acquire)) {
		return false;
	}
	const auto end = vaddr + size;
	for (const auto& range: ever ? m_gpu_line_ever_ranges : m_gpu_line_current_ranges) {
		const auto range_end = range.end.load(std::memory_order_acquire);
		if (range_end != 0 && vaddr < range_end && range.begin.load(std::memory_order_relaxed) < end) {
			return false;
		}
	}
	const auto first = vaddr >> GpuLinePageBits;
	const auto last  = (end - 1) >> GpuLinePageBits;
	if (last - first >= GpuLineMaxPages) {
		return false;
	}
	for (auto page = first; page <= last; page++) {
		const auto key   = page + 1;
		bool       found = false;
		for (size_t probe = 0; probe < GpuLineProbes; probe++) {
			const auto& slot    = m_gpu_line_slots[(GpuLineHash(page) + probe) % GpuLineSlots];
			const auto  current = slot.page.load(std::memory_order_acquire);
			if (current == key) {
				const auto lines = (ever ? slot.ever : slot.current).load(std::memory_order_acquire);
				if ((lines & GpuLineMask(page, vaddr, size)) != 0) {
					return false;
				}
				found = true;
				break;
			}
			if (current == 0) {
				found = true;
				break;
			}
		}
		if (!found) {
			return false;
		}
	}
	return true;
}

bool BufferCache::NeverGpuWritten(uint64_t vaddr, uint64_t size) const noexcept {
	return GpuLinesClean(vaddr, size, true) && InPlaceGpuWriteTick(vaddr, size) == 0;
}

bool BufferCache::NoGpuBytesNow(uint64_t vaddr, uint64_t size) const noexcept {
	return GpuLinesClean(vaddr, size, false) && InPlaceGpuWriteTick(vaddr, size) == 0;
}

void BufferCache::NoteGpuModifiedChange(uint64_t vaddr, uint64_t size, bool dirty) {
	constexpr uint64_t PageSize = 4096;
	if (size == 0) {
		return;
	}
	if (dirty) {
		NoteGpuLines(vaddr, size);
	}
	const auto first = vaddr / PageSize;
	const auto last  = (vaddr + size - 1) / PageSize;
	const auto apply = [&](DirtyPageMask& mask) {
		const auto base = mask.page * PageSize;
		const auto low  = std::max(vaddr, base) - base;
		const auto high = std::min(vaddr + size, base + PageSize) - base - 1;
		for (auto word = low / 64; word <= high / 64; word++) {
			const auto from = word == low / 64 ? low % 64 : 0;
			const auto to   = word == high / 64 ? high % 64 : 63;
			const auto bits = (~uint64_t {0} >> (63 - to)) & (~uint64_t {0} << from);
			mask.bits[word] = dirty ? mask.bits[word] | bits : mask.bits[word] & ~bits;
		}
	};
	if (last - first >= m_dirty_masks.size()) {
		for (auto& mask: m_dirty_masks) {
			if (mask.page >= first && mask.page <= last) {
				apply(mask);
			}
		}
		return;
	}
	for (auto page = first; page <= last; page++) {
		auto& mask = m_dirty_masks[page % m_dirty_masks.size()];
		if (mask.page == page) {
			apply(mask);
		}
	}
}

bool BufferCache::IsRegionCpuModified(uint64_t vaddr, uint64_t size) {
	return m_memory_tracker.IsRegionCpuModified(vaddr, size);
}

void BufferCache::CollectStaleBuffers(uint64_t tick) {
	static constexpr uint64_t StaleAge      = 2048;
	static constexpr uint64_t StalePeriod   = 8;
	static constexpr size_t   StaleVisitMax = 64;
	static constexpr size_t   StaleFreeMax  = 16;
	if (tick < StaleAge || tick % StalePeriod != 0) {
		return;
	}
	std::vector<BufferId> stale;
	std::vector<BufferId> kept;
	m_lru_cache.ForEachItemBelow(tick - StaleAge, [&](BufferId id) {
		const auto& buffer = m_slot_buffers[id];
		const bool  keep   = buffer.device_address_pinned ||
		                  m_gpu_modified_ranges.Intersects(buffer.CpuAddress(), buffer.Size()) ||
		                  m_memory_tracker.IsRegionGpuModified(buffer.CpuAddress(), buffer.Size());
		(keep ? kept : stale).push_back(id);
		return stale.size() == StaleFreeMax || stale.size() + kept.size() == StaleVisitMax;
	});
	for (const auto id: kept) {
		m_lru_cache.Touch(m_slot_buffers[id].lru_id, tick);
	}
	for (const auto id: stale) {
		const auto& buffer = m_slot_buffers[id];
		const auto slot =
		    (m_stale_ring_next.fetch_add(1, std::memory_order_relaxed) % StaleRingSize) * 2;
		m_stale_ring[slot].store(buffer.CpuAddress(), std::memory_order_relaxed);
		m_stale_ring[slot + 1].store(buffer.Size(), std::memory_order_relaxed);
		m_memory_tracker.MarkRegionAsCpuModified(buffer.CpuAddress(), buffer.Size());
		if (m_record_released) {
			m_released_ranges.Add(buffer.CpuAddress(), buffer.Size());
		}
		DeleteBuffer(id);
	}
}

uint64_t BufferCache::DeleteUnmappedBuffers(uint64_t vaddr, uint64_t size) {
	if (size == 0 || UINT64_MAX - vaddr < size) return 0;
	const auto            end = vaddr + size;
	std::vector<BufferId> ids;
	uint64_t              bytes = 0;
	for (auto it = m_buffers.lower_bound(vaddr); it != m_buffers.end() && it->first < end; ++it) {
		const auto& buffer = m_slot_buffers[it->second];
		if (buffer.is_deleted || buffer.CpuAddress() + buffer.Size() > end ||
		    m_memory_tracker.IsRegionGpuModified(buffer.CpuAddress(), buffer.Size()))
			continue;
		ids.push_back(it->second);
	}
	for (const auto id: ids) {
		auto& buffer = m_slot_buffers[id];
		bytes += buffer.Size();
		m_memory_tracker.MarkRegionAsCpuModified(buffer.CpuAddress(), buffer.Size());
		DeleteBuffer(id);
	}
	return bytes;
}

uint64_t BufferCache::SplitUnmappedBuffers(uint64_t vaddr, uint64_t size, FreeBlocksQuery free_blocks,
                                           FreeBlockSplits* splits) {
	if (m_resources == nullptr || size == 0 || UINT64_MAX - vaddr < size) return 0;
	const auto            end = vaddr + size;
	std::vector<BufferId> candidates;
	uint64_t              cut = 0, lowest = vaddr, highest = end;
	auto                  it = m_buffers.lower_bound(vaddr);
	if (it != m_buffers.begin()) {
		const auto& buffer = m_slot_buffers[std::prev(it)->second];
		if (buffer.CpuAddress() + buffer.Size() > vaddr) candidates.push_back(std::prev(it)->second);
	}
	for (; it != m_buffers.end() && it->first < end; ++it) {
		const auto& buffer = m_slot_buffers[it->second];
		if (buffer.CpuAddress() + buffer.Size() > end) candidates.push_back(it->second);
	}
	for (const auto id: candidates) {
		lowest  = std::min(lowest, m_slot_buffers[id].CpuAddress());
		highest = std::max(highest, m_slot_buffers[id].CpuAddress() + m_slot_buffers[id].Size());
	}
	constexpr uint64_t Gap = CACHING_PAGESIZE * 4;
	constexpr uint64_t                         MinFreeBlockSplit = uint64_t {1} << 20u;
	std::vector<std::pair<uint64_t, uint64_t>> free_list;
	bool                                       listed = false, have_list = false;
	for (const auto id: candidates) {
		const auto& old = m_slot_buffers[id];
		if (old.is_deleted) continue;
		const auto begin = old.CpuAddress(), stop = begin + old.Size();
		RangeSet   mapped;
		m_resources->MappedRanges(begin, stop - begin, mapped);
		mapped.Subtract(vaddr, size);
		std::vector<std::pair<uint64_t, uint64_t>> pieces;
		uint64_t                                   kept = 0;
		const auto                                 cut_pieces = [&] {
			pieces.clear();
			mapped.ForEach([&](uint64_t from, uint64_t to) {
				from = std::max(begin, from & ~(CACHING_PAGESIZE - 1));
				to   = std::min(stop, (to + CACHING_PAGESIZE - 1) & ~(CACHING_PAGESIZE - 1));
				if (!pieces.empty() && from <= pieces.back().second + Gap) {
					pieces.back().second = std::max(pieces.back().second, to);
				} else if (from < to) {
					pieces.emplace_back(from, to);
				}
			});
			kept = 0;
			for (const auto& [from, to]: pieces) kept += to - from;
		};
		cut_pieces();
		bool over_free_blocks = false;
		if (kept * 2 > stop - begin) {
			if (free_blocks == nullptr || stop - begin < MinFreeBlockSplit) continue;
			if (!std::exchange(listed, true)) {
				have_list = free_blocks(lowest, highest, &free_list);
				if (splits != nullptr) splits->lists++;
			}
			if (!have_list) continue;
			std::vector<std::pair<uint64_t, uint64_t>> over;
			for (const auto& [address, bytes]: free_list) {
				const auto from = std::max(begin, address), to = std::min(stop, address + bytes);
				if (from < to) over.emplace_back(from, to - from);
			}
			if (over.empty()) continue;
			for (const auto& [address, bytes]: over) mapped.Subtract(address, bytes);
			cut_pieces();
			if (kept * 2 > stop - begin) continue;
			for (const auto& [address, bytes]: over) InvalidateMemory(address, bytes);
			if (m_slot_buffers[id].is_deleted) continue;
			over_free_blocks = true;
		}
		bool     owned_outside = false;
		uint64_t at            = begin;
		for (const auto& [from, to]: pieces) {
			owned_outside = owned_outside || (from > at && m_gpu_modified_ranges.Intersects(at, from - at));
			at            = to;
		}
		if (owned_outside || (stop > at && m_gpu_modified_ranges.Intersects(at, stop - at))) continue;
		if (m_eager && m_eager->InFlight(begin, stop)) continue;
		std::vector<BufferId> ids;
		for (const auto& [from, to]: pieces) {
			ids.push_back(m_slot_buffers.insert(m_graphics, m_scheduler, MemoryUsage::DeviceLocal, from,
			                                    AllFlags | vk::BufferUsageFlagBits::eShaderDeviceAddress, to - from));
		}
		const auto& source = m_slot_buffers[id];
		for (size_t i = 0; i < ids.size(); ++i) {
			auto&      piece      = m_slot_buffers[ids[i]];
			const auto [from, to] = pieces[i];
			piece.device_address_pinned |= source.device_address_pinned;
			SetVulkanObjectNameF(m_graphics.device, piece.Handle(), "Kyty.GameBuffer[guest=0x{:016x} size=0x{:x}]", from,
			                     to - from);
			piece.CopyFrom(m_scheduler.Current(), source, from - begin, 0, to - from);
			NoteWrite(from, to - from);
		}
		cut += stop - begin - kept;
		if (over_free_blocks && splits != nullptr) splits->cut += stop - begin - kept;
		DeleteBuffer(id);
		for (const auto piece: ids) Register(piece);
	}
	return cut;
}

uint64_t BufferCache::DropFreedRange(uint64_t vaddr, uint64_t size, FreeBlocksQuery free_blocks,
                                     FreeBlockSplits* splits) {
	if (size == 0 || UINT64_MAX - vaddr < size) return 0;
	ForgetCommandBuffers(vaddr, size);
	if (!IsRegionRegistered(vaddr, size)) return 0;
	InvalidateMemory(vaddr, size);
	const auto deleted = DeleteUnmappedBuffers(vaddr, size);
	return deleted + SplitUnmappedBuffers(vaddr, size, free_blocks, splits);
}

void BufferCache::RunGarbageCollector() {
	ServeInPlaceConversions();
	if (m_eager) {
		ApplyEagerReadbacks(true);
	}
	const auto tick = m_gc_tick++;
	CollectStaleBuffers(tick);
	if (m_graphics.CanReportMemoryUsage()) {
		m_total_used_memory = m_graphics.GetDeviceMemoryUsage();
	}
	if (m_total_used_memory < m_trigger_gc_memory) {
		return;
	}

	const bool     aggressive = m_total_used_memory >= m_critical_gc_memory;
	const uint64_t age        = std::min<uint64_t>(aggressive ? 80 : 160, tick);
	const size_t   limit      = aggressive ? 64 : 32;

	std::vector<BufferId> dirty_buffers;
	size_t                retire_count = 0;
	m_lru_cache.ForEachItemBelow(tick - age, [&](BufferId id) {
		auto& buffer = m_slot_buffers[id];
		m_memory_tracker.ValidateGpuDirtyOwnership(m_gpu_modified_ranges, buffer.CpuAddress(),
		                                           buffer.Size(), "garbage collection");
		const bool dirty = m_memory_tracker.IsRegionGpuModified(buffer.CpuAddress(), buffer.Size());
		if (dirty && !aggressive) {
			return false;
		}
		if (dirty && m_eager && m_eager->InFlight(buffer.CpuAddress(), buffer.CpuAddress() + buffer.Size())) {
			return false;
		}
		if (dirty) {
			EXIT_NOT_IMPLEMENTED(
			    !DownloadBufferMemory<true>(buffer, buffer.CpuAddress(), buffer.Size()) &&
			    InFlightReadbackTick(buffer.CpuAddress(), buffer.CpuAddress() + buffer.Size()) == 0);
			dirty_buffers.push_back(id);
		} else {
			m_memory_tracker.MarkRegionAsCpuModified(buffer.CpuAddress(), buffer.Size());
			if (m_record_released) {
				m_released_ranges.Add(buffer.CpuAddress(), buffer.Size());
			}
			DeleteBuffer(id);
			Common::DebugCounters::Add(Common::DebugCounters::Counter::BufferEvictions);
		}
		return ++retire_count == limit;
	});
	if (dirty_buffers.empty()) {
		return;
	}

	const auto completion_tick = m_scheduler.CurrentTick();
	m_scheduler.Wait(completion_tick);
	m_scheduler.WaitPriorityOperations(completion_tick);
	for (const auto id: dirty_buffers) {
		auto& buffer = m_slot_buffers[id];
		UnmarkGpuModified(buffer.CpuAddress(), buffer.Size());
		m_memory_tracker.MarkRegionAsCpuModified(buffer.CpuAddress(), buffer.Size());
		if (m_record_released) {
			m_released_ranges.Add(buffer.CpuAddress(), buffer.Size());
		}
		Unregister(id);
		m_slot_buffers.erase(id);
	}
}

void BufferCache::ProcessFaultBuffer() {
	m_fault_manager.ProcessFaultBuffer();
}

void BufferCache::ProcessUseBuffer() {
	m_fault_manager.ProcessUseBuffer([this](std::span<const uint64_t> pages) {
		for (const auto page: pages) {
			const auto* owner = m_page_table.Find(page >> PageTable::kPageBits);
			if (owner != nullptr && *owner) {
				TouchBuffer(m_slot_buffers[*owner]);
			}
		}
	});
}

void BufferCache::NoteGpuWrites(uint64_t vaddr, uint64_t size) {
	m_gpu_write_generation++;
	if (!GuestRange {vaddr, size}.Valid()) {
		EXIT("BufferCache: invalid GPU write range\n");
	}
	m_scheduler.Context().CollectHotPageWrites(vaddr, size);
	const auto end = vaddr + size;
	auto       it  = m_buffers.upper_bound(vaddr);
	if (it != m_buffers.begin()) {
		--it;
	}
	for (; it != m_buffers.end() && it->first < end; ++it) {
		const auto& buffer = m_slot_buffers[it->second];
		const auto  start  = std::max(buffer.CpuAddress(), vaddr);
		const auto  finish = std::min(buffer.CpuAddress() + buffer.Size(), end);
		if (start >= finish) {
			continue;
		}
		TouchBuffer(buffer);
		NoteWrite(start, finish - start);
		m_memory_tracker.MarkRegionAsGpuModifiedUnlessCpuDirty(
		    start, finish - start, [&](uint64_t page, uint64_t bytes) {
			    const auto first = std::max(page, start);
			    const auto last  = std::min(page + bytes, finish);
			    if (m_gpu_modified_ranges.Add(first, last - first)) {
				    NoteGpuModifiedChange(first, last - first, true);
			    }
		    });
	}
}

void BufferCache::FlushUploadBatch() {
	m_upload_batching = false;
	if (m_upload_batch_buffers.empty()) {
		return;
	}
	EXIT_IF(m_scheduler.CurrentTick() != m_upload_batch_tick);
	auto& command = m_scheduler.Current();
	command.EndRendering();
	const auto native = command.Handle();
	if (m_upload_batch_buffers.size() > 1 && ScatterUploadBatch(native)) {
		m_upload_batch_buffers.clear();
		m_upload_batch_copies.clear();
		return;
	}
	vk::MemoryBarrier before {};
	before.srcAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite |
	                       vk::AccessFlagBits::eTransferRead | vk::AccessFlagBits::eTransferWrite;
	before.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
	                       vk::PipelineStageFlagBits::eTransfer, vk::DependencyFlagBits::eByRegion, 1,
	                       &before, 0, nullptr, 0, nullptr);
	const auto staging = m_staging_buffer.Handle();
	size_t     first   = 0;
	for (const auto& batch: m_upload_batch_buffers) {
		native.copyBuffer(staging, batch.buffer, batch.count, m_upload_batch_copies.data() + first);
		first += batch.count;
	}
	vk::MemoryBarrier after {};
	after.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
	after.dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
	                       vk::PipelineStageFlagBits::eAllCommands, vk::DependencyFlagBits::eByRegion,
	                       1, &after, 0, nullptr, 0, nullptr);
	m_upload_batch_buffers.clear();
	m_upload_batch_copies.clear();
}

bool BufferCache::ScatterUploadBatch(const CommandRecorder& native) {
	struct Job {
		uint64_t source;
		uint64_t destination;
		uint32_t size;
		uint32_t pad0;
		uint64_t pad1;
	};
	static_assert(sizeof(Job) == 32);
	constexpr uint64_t ScatterJobBytes = 4 * 1024;
	constexpr uint32_t MaxJobs         = 65535;
	const auto         staging         = m_staging_buffer.BufferDeviceAddress();
	uint64_t           job_count = 0;
	size_t             first     = 0;
	for (const auto& batch: m_upload_batch_buffers) {
		if (batch.address == 0 || staging == 0) {
			return false;
		}
		for (uint32_t i = 0; i < batch.count; i++) {
			const auto& copy = m_upload_batch_copies[first + i];
			if (((copy.srcOffset | copy.dstOffset | copy.size) & 3u) != 0) {
				return false;
			}
			job_count += (copy.size + ScatterJobBytes - 1) / ScatterJobBytes;
		}
		first += batch.count;
	}
	if (job_count == 0 || job_count > MaxJobs) {
		return false;
	}
	const auto bytes            = job_count * sizeof(Job);
	const auto [mapped, offset] = m_staging_buffer.Map(bytes, 16, false);
	if (mapped == nullptr) {
		return false;
	}
	uint8_t* job = mapped;
	first        = 0;
	for (const auto& batch: m_upload_batch_buffers) {
		for (uint32_t i = 0; i < batch.count; i++) {
			const auto& copy = m_upload_batch_copies[first + i];
			for (uint64_t done = 0; done < copy.size; done += ScatterJobBytes) {
				const Job value {staging + copy.srcOffset + done, batch.address + copy.dstOffset + done,
				                 static_cast<uint32_t>(std::min(ScatterJobBytes, copy.size - done)), 0, 0};
				std::memcpy(job, &value, sizeof(value));
				job += sizeof(value);
			}
		}
		first += batch.count;
	}
	m_staging_buffer.Commit();
	if (!m_scatter_pipeline) {
		const auto                   device = m_graphics.device;
		const vk::PushConstantRange  push {vk::ShaderStageFlagBits::eCompute, 0, 16};
		vk::PipelineLayoutCreateInfo layout_info {};
		layout_info.pushConstantRangeCount = 1;
		layout_info.pPushConstantRanges    = &push;
		RequireVulkanSuccess(device.createPipelineLayout(&layout_info, nullptr, &m_scatter_layout),
		                     "create buffer scatter pipeline layout");
		const auto                        module = CompileSPV(BUFFER_SCATTER_SPV, device);
		vk::PipelineShaderStageCreateInfo stage {};
		stage.stage  = vk::ShaderStageFlagBits::eCompute;
		stage.module = module;
		stage.pName  = "main";
		vk::ComputePipelineCreateInfo pipeline_info {};
		pipeline_info.stage  = stage;
		pipeline_info.layout = m_scatter_layout;
		const auto result    = device.createComputePipelines(nullptr, 1, &pipeline_info, nullptr, &m_scatter_pipeline);
		device.destroyShaderModule(module, nullptr);
		RequireVulkanSuccess(result, "create buffer scatter pipeline");
		SetVulkanObjectNameF(device, m_scatter_pipeline, "Kyty.BufferScatter");
	}
	vk::MemoryBarrier before {};
	before.srcAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	before.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
	                       vk::PipelineStageFlagBits::eComputeShader, vk::DependencyFlagBits::eByRegion, 1,
	                       &before, 0, nullptr, 0, nullptr);
	struct Push {
		uint64_t jobs;
		uint32_t job_count;
		uint32_t pad;
	} push {staging + offset, static_cast<uint32_t>(job_count), 0};
	native.bindPipeline(vk::PipelineBindPoint::eCompute, m_scatter_pipeline);
	native.pushConstants(m_scatter_layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push);
	native.dispatch(push.job_count, 1, 1);
	vk::MemoryBarrier after {};
	after.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
	after.dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	native.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
	                       vk::PipelineStageFlagBits::eAllCommands, vk::DependencyFlagBits::eByRegion,
	                       1, &after, 0, nullptr, 0, nullptr);
	return true;
}

struct BufferCache::UploadBatch {
	BufferCache& cache;
	explicit UploadBatch(BufferCache& owner): cache(owner) {
		cache.m_upload_batching   = true;
		cache.m_upload_batch_tick = cache.m_scheduler.CurrentTick();
	}
	~UploadBatch() { cache.FlushUploadBatch(); }
	UploadBatch(const UploadBatch&)            = delete;
	UploadBatch& operator=(const UploadBatch&) = delete;
};

void BufferCache::SynchronizeBuffersInSpans(std::span<const std::pair<uint64_t, uint64_t>> spans) {
	const UploadBatch batch {*this};
	m_sync_spans.assign(spans.begin(), spans.end());
	std::ranges::sort(m_sync_spans);
	size_t merged = 0;
	for (const auto& span: m_sync_spans) {
		if (merged != 0 && span.first <= m_sync_spans[merged - 1].second) {
			m_sync_spans[merged - 1].second = std::max(m_sync_spans[merged - 1].second, span.second);
		} else {
			m_sync_spans[merged++] = span;
		}
	}
	m_sync_spans.resize(merged);
	m_span_buffers.clear();
	m_span_ranges.clear();
	RegionBits dirty;
	uint64_t   dirty_region = UINT64_MAX;
	bool       region_dirty = false;
	for (const auto& [first, last]: m_sync_spans) {
		for (auto at = first; at < last;) {
			const auto index = at / TRACKER_REGION_SIZE;
			const auto base  = index * TRACKER_REGION_SIZE;
			const auto end   = std::min(last, base + TRACKER_REGION_SIZE);
			if (index != dirty_region) {
				dirty_region = index;
				region_dirty = m_memory_tracker.CopyRegionCpuDirty(index, dirty);
			}
			const auto end_page = (end - base + TRACKER_PAGE_SIZE - 1) / TRACKER_PAGE_SIZE;
			for (auto page = (at - base) / TRACKER_PAGE_SIZE; region_dirty && page < end_page;) {
				const auto [run, after] = dirty.FirstRangeFrom(page);
				if (run >= end_page) {
					break;
				}
				const auto begin  = std::max(base + run * TRACKER_PAGE_SIZE, at);
				const auto finish = std::min(base + std::min<uint64_t>(after, end_page) * TRACKER_PAGE_SIZE, end);
				CollectSpanBuffers(begin, finish - begin, m_span_buffers, m_span_ranges);
				page = after;
			}
			at = end;
		}
	}
	if (!m_span_buffers.empty()) {
		SynchronizeBuffers(m_span_buffers, m_span_ranges);
	}
}

void BufferCache::GrowRegionTables(uint64_t region) {
	if (region < m_region_buffer_count.size()) {
		return;
	}
	const auto words = region / 64 + 1;
	m_region_buffer_count.resize(words * 64, 0);
	m_synced_region_epochs.resize(words * 64, 0);
	m_buffer_region_bits.resize(words, 0);
	m_forced_region_bits.resize(words, 0);
	m_region_forces.resize(words * 64, 0);
}

void BufferCache::NoteBufferRegions(const Buffer& buffer, bool insert) {
	const auto first = buffer.CpuAddress() / TRACKER_REGION_SIZE;
	const auto last  = (buffer.CpuAddress() + buffer.Size() - 1) / TRACKER_REGION_SIZE;
	GrowRegionTables(last);
	for (auto index = first; index <= last; index++) {
		const auto bit = uint64_t {1} << (index % 64);
		if (insert) {
			m_region_buffer_count[index]++;
			m_buffer_region_bits[index / 64] |= bit;
			m_forced_region_bits[index / 64] |= bit;
			m_region_forces[index]++;
		} else {
			EXIT_IF(m_region_buffer_count[index] == 0);
			if (--m_region_buffer_count[index] == 0) {
				m_buffer_region_bits[index / 64] &= ~bit;
			}
		}
	}
}

void BufferCache::ForceSynchronization(uint64_t vaddr, uint64_t size) {
	if (size == 0 || m_buffer_region_bits.empty()) {
		return;
	}
	const auto first = vaddr / TRACKER_REGION_SIZE;
	const auto last  = std::min<uint64_t>((vaddr + size - 1) / TRACKER_REGION_SIZE, m_region_buffer_count.size() - 1);
	for (auto index = first; index <= last; index++) {
		m_forced_region_bits[index / 64] |= uint64_t {1} << (index % 64);
		m_region_forces[index]++;
	}
}

void BufferCache::AddToSet(RangeSet& set, SetRegions& state, uint64_t address, uint64_t size) {
	const bool covered = state.version == set.Version();
	if (!set.Add(address, size)) {
		return;
	}
	const auto end = address + size;
	for (auto index = address / TRACKER_REGION_SIZE; index <= (end - 1) / TRACKER_REGION_SIZE; index++) {
		if (index < state.regions.size()) {
			state.regions[index] = {};
		}
	}
	if (!covered) {
		return;
	}
	for (auto at = address; at < end;) {
		const auto index    = at / TRACKER_REGION_SIZE;
		const auto base     = index * TRACKER_REGION_SIZE;
		const auto stop     = std::min(end, base + TRACKER_REGION_SIZE);
		const auto found    = std::ranges::lower_bound(state.covered, index);
		const auto position = static_cast<size_t>(found - state.covered.begin());
		if (found == state.covered.end()) {
			state.covered.push_back(index);
			state.covered_pages.emplace_back();
		} else if (*found != index) {
			return;
		}
		state.covered_pages[position].SetRange((at - base) / TRACKER_PAGE_SIZE,
		                                       (stop - base + TRACKER_PAGE_SIZE - 1) / TRACKER_PAGE_SIZE);
		at = stop;
	}
	state.version = set.Version();
}

void BufferCache::SynchronizeBuffersInSet(const RangeSet& set, SetRegions& state) {
	const UploadBatch batch {*this};
	const auto sync = ++m_device_syncs;
	m_device_sync_pass = sync;
	struct EndPass {
		BufferCache& cache;
		~EndPass() {
			cache.m_device_sync_pass = 0;
			cache.m_kept_pages       = cache.m_memory_tracker.TakeKeptPages() || cache.m_kept_pages;
		}
	} end_pass {*this};
	auto& regions = state.regions;
	if (regions.size() < m_region_buffer_count.size()) {
		regions.resize(m_region_buffer_count.size());
	}
	if (state.version != set.Version()) {
		state.version = set.Version();
		state.covered.clear();
		state.covered_pages.clear();
		set.ForEach([&](uint64_t begin, uint64_t end) {
			for (auto at = begin; at < end;) {
				const auto index = at / TRACKER_REGION_SIZE;
				const auto base  = index * TRACKER_REGION_SIZE;
				const auto stop  = std::min(end, base + TRACKER_REGION_SIZE);
				if (state.covered.empty() || state.covered.back() != index) {
					state.covered.push_back(index);
					state.covered_pages.emplace_back();
				}
				state.covered_pages.back().SetRange((at - base) / TRACKER_PAGE_SIZE,
				                                    (stop - base + TRACKER_PAGE_SIZE - 1) / TRACKER_PAGE_SIZE);
				at = stop;
			}
		});
	}
	m_set_visits.clear();
	size_t covered = 0;
	for (size_t word = 0; word < m_buffer_region_bits.size(); word++) {
		for (auto bits = m_buffer_region_bits[word]; bits != 0; bits &= bits - 1) {
			const auto index = word * 64 + static_cast<uint64_t>(std::countr_zero(bits));
			while (covered < state.covered.size() && state.covered[covered] < index) {
				covered++;
			}
			if (covered != state.covered.size() && state.covered[covered] == index) {
				m_set_visits.emplace_back(index, covered);
			}
		}
	}
	const auto visit = [&](const std::pair<uint64_t, size_t>& region, SetChunk& chunk) {
		const auto index = region.first;
		const auto epoch  = m_memory_tracker.RegionCpuDirtyEpoch(index);
		const auto forces = m_region_forces[index] + 1;
		auto&      synced = regions[index];
		const auto kept   = m_memory_tracker.RegionKeptSync(index);
		if (synced.second == forces && (epoch == 0 || synced.first == epoch) &&
		    (kept == 0 || kept < state.pass)) {
			return;
		}
		RegionBits dirty;
		if (m_memory_tracker.CopyRegionCpuDirty(index, dirty)) {
			dirty &= state.covered_pages[region.second];
			const auto base = index * TRACKER_REGION_SIZE;
			for (size_t page = 0; page < TRACKER_REGION_PAGES;) {
				const auto [first, after] = dirty.FirstRangeFrom(page);
				if (first >= TRACKER_REGION_PAGES) {
					break;
				}
				set.ForEachInRange(base + first * TRACKER_PAGE_SIZE, (after - first) * TRACKER_PAGE_SIZE,
				                   [&](uint64_t start, uint64_t end) {
					                   CollectSpanBuffers(start, end - start, chunk.buffers, chunk.ranges);
				                   });
				page = after;
			}
		}
		synced = {epoch, forces};
	};
	constexpr uint32_t Grain  = 8;
	const auto         count  = static_cast<uint32_t>(m_set_visits.size());
	const auto         chunks = (count + Grain - 1) / Grain;
	if (m_set_chunks.size() < chunks) {
		m_set_chunks.resize(chunks);
	}
	GetExecHelpers().ParallelFor(count, Grain, [&](uint32_t begin, uint32_t end) {
		auto& chunk = m_set_chunks[begin / Grain];
		chunk.buffers.clear();
		chunk.ranges.clear();
		for (auto visited = begin; visited < end; visited++) {
			visit(m_set_visits[visited], chunk);
		}
	});
	m_span_buffers.clear();
	m_span_ranges.clear();
	for (uint32_t chunk = 0; chunk < chunks; chunk++) {
		const auto& collected = m_set_chunks[chunk];
		m_span_buffers.insert(m_span_buffers.end(), collected.buffers.begin(), collected.buffers.end());
		m_span_ranges.insert(m_span_ranges.end(), collected.ranges.begin(), collected.ranges.end());
	}
	if (!m_span_buffers.empty()) {
		SynchronizeBuffers(m_span_buffers, m_span_ranges);
	}
	state.pass = sync;
}

void BufferCache::SynchronizeBuffersInRanges(const RangeSet& ranges, bool all) {
	const UploadBatch batch {*this};
	const auto sync    = ++m_device_syncs;
	m_device_sync_pass = sync;
	(void)m_memory_tracker.TakeKeptPages();
	struct EndPass {
		BufferCache& cache;
		~EndPass() {
			cache.m_device_sync_pass = 0;
			cache.m_kept_pages       = cache.m_memory_tracker.TakeKeptPages();
		}
	} end_pass {*this};
	m_sync_regions.clear();
	for (size_t word = 0; word < m_buffer_region_bits.size(); word++) {
		const auto forced = m_forced_region_bits[word];
		m_forced_region_bits[word] = 0;
		for (auto bits = m_buffer_region_bits[word]; bits != 0; bits &= bits - 1) {
			const auto index = word * 64 + static_cast<uint64_t>(std::countr_zero(bits));
			const auto epoch = m_memory_tracker.RegionCpuDirtyEpoch(index);
			const auto kept = m_memory_tracker.RegionKeptSync(index);
			if (!all && (forced & (uint64_t {1} << (index % 64))) == 0 &&
			    (epoch == 0 || m_synced_region_epochs[index] == epoch) &&
			    (kept == 0 || kept < m_device_full_pass)) {
				continue;
			}
			m_sync_regions.emplace_back(index, epoch);
		}
	}
	for (const auto& [index, epoch]: m_sync_regions) {
		ranges.ForEachInRange(index * TRACKER_REGION_SIZE, TRACKER_REGION_SIZE,
		                      [this](uint64_t start, uint64_t end) {
			                      SynchronizeBuffersInRange(start, end - start);
		                      });
		m_synced_region_epochs[index] = epoch;
	}
	m_device_full_pass = sync;
}

void BufferCache::SynchronizeBuffersInRange(uint64_t vaddr, uint64_t size) {
	constexpr uint64_t MaxGap = 32 * TRACKER_PAGE_SIZE;
	m_memory_tracker.ForEachCpuDirtySpan(vaddr, size, MaxGap, [&](uint64_t span, uint64_t bytes) {
		m_span_buffers.clear();
		m_span_ranges.clear();
		CollectSpanBuffers(span, bytes, m_span_buffers, m_span_ranges);
		if (m_span_buffers.size() == 1) {
			(void)SynchronizeBuffer(*m_span_buffers[0], m_span_ranges[0].first,
			                        m_span_ranges[0].second, false, false);
		} else if (!m_span_buffers.empty()) {
			SynchronizeBuffers(m_span_buffers, m_span_ranges);
		}
	});
}

void BufferCache::CollectSpanBuffers(uint64_t span, uint64_t bytes, std::vector<Buffer*>& buffers,
                                     std::vector<std::pair<uint64_t, uint64_t>>& ranges) {
	const auto end = span + bytes;
	auto       it  = m_buffers.upper_bound(span);
	if (it != m_buffers.begin()) {
		--it;
	}
	for (; it != m_buffers.end() && it->first < end; ++it) {
		auto&      buffer = m_slot_buffers[it->second];
		const auto start  = std::max(buffer.CpuAddress(), span);
		const auto finish = std::min(buffer.CpuAddress() + buffer.Size(), end);
		if (start < finish) {
			buffers.push_back(&buffer);
			ranges.emplace_back(start, finish - start);
		}
	}
}

}
