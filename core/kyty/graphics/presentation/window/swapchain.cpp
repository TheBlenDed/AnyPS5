#include "graphics/host_gpu/renderer/gpuBreadcrumbs.h"

#include "common/assert.h"
#include "common/common.h"
#include "common/debugCounters.h"
#include "common/emulatorConfig.h"
#include "common/logging/log.h"
#include "common/profiler.h"
#include "common/threads.h"
#include "gpu_blit_shaders/gpu_blit_fs_triangle_spv.h"
#include "gpu_blit_shaders/gpu_fsr_easu_spv.h"
#include "gpu_blit_shaders/gpu_fsr_rcas_spv.h"
#include "gpu_blit_shaders/gpu_cmaa2_spv.h"
#include "gpu_blit_shaders/gpu_video_out_overlay_spv.h"
#include "graphics/host_gpu/graphicContext.h"
#include "prx/libSceAgcDriver/Execution/include/UpscaleMode.hpp"
#include "graphics/host_gpu/renderer/render.h"
#include "graphics/host_gpu/renderer/renderContext.h"
#include "graphics/host_gpu/renderer/stallSnapshot.h"
#include "graphics/host_gpu/vulkanCommon.h"
#include "graphics/presentation/openxrHeadset.h"
#include "graphics/presentation/performanceOverlay.h"
#include "graphics/presentation/precompileNotice.h"
#include "graphics/presentation/presenter.h"
#include "graphics/presentation/systemOverlay.h"
#include "graphics/presentation/videoOut.h"
#include "graphics/presentation/window/surfaceCopy.h"
#include "graphics/presentation/window/windowInternal.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>
#include <vulkan/vk_platform.h>

namespace Libs::Graphics {

struct Presenter::Frame {
	VulkanImage   image;
	vk::ImageView view         = nullptr;
	uint64_t      present_tick = 0;
	bool          busy         = false;
	uint32_t      source_flags = 0;
	bool          blank        = false;

	void Configure(GraphicContext& graphics, vk::Extent2D extent, vk::Format format);
	void Transit(CommandRecorder command, vk::ImageLayout layout, vk::AccessFlags2 access);
	void CopyFrom(CommandBuffer& command, Image& source, const vk::ImageCopy& copy);
	void Clear(CommandBuffer& command, const vk::ClearColorValue& color);
};

class FramePool final {
public:
	FramePool(WindowContext& window, CommandScheduler& scheduler)
	    : m_window(window), m_scheduler(scheduler) {}
	~FramePool() {
		m_scheduler.Wait(m_scheduler.CurrentTick() - 1);
		for (auto& frame: m_frames) {
			m_window.graphic_ctx.device.destroyImageView(frame->view, nullptr);
			if (frame->image.image != nullptr) {
				m_window.graphic_ctx.DeleteImage(frame->image);
			}
		}
	}
	KYTY_CLASS_NO_COPY(FramePool);

	void Initialize(uint32_t count, vk::Format format) {
		Common::LockGuard lock(m_mutex);
		m_format = format;
		m_frames.reserve(count);
		m_free.reserve(count);
		for (uint32_t i = 0; i < count; i++) {
			auto frame = std::make_unique<Presenter::Frame>();
			m_free.push_back(frame.get());
			m_frames.push_back(std::move(frame));
		}
	}

	void SetFormat(vk::Format format) {
		Common::LockGuard lock(m_mutex);
		m_format = format;
	}

	vk::Format GetFormat() {
		Common::LockGuard lock(m_mutex);
		return m_format;
	}

	Presenter::Frame* Acquire(vk::Extent2D extent, vk::Format format) {
		m_mutex.Lock();
		if (m_free.empty()) {
			auto frame = std::make_unique<Presenter::Frame>();
			m_free.push_back(frame.get());
			m_frames.push_back(std::move(frame));
		}
		const auto compatible = std::ranges::find_if(m_free, [&](const auto* frame) {
			return frame->image.extent.width == extent.width &&
			       frame->image.extent.height == extent.height && frame->image.format == format;
		});
		auto*      frame      = compatible == m_free.end() ? m_free.back() : *compatible;
		if (compatible != m_free.end()) {
			*compatible = m_free.back();
		}
		m_free.pop_back();
		frame->busy = true;
		m_mutex.Unlock();

		m_scheduler.Wait(frame->present_tick);
		return frame;
	}

	void Release(Presenter::Frame* frame) {
		Common::LockGuard lock(m_mutex);
		if (!frame->busy) {
			EXIT("prepared frame was released twice\n");
		}
		frame->busy = false;
		m_free.push_back(frame);
	}

private:
	WindowContext&                                 m_window;
	CommandScheduler&                              m_scheduler;
	Common::Mutex                                  m_mutex;
	std::vector<std::unique_ptr<Presenter::Frame>> m_frames;
	std::vector<Presenter::Frame*>                 m_free;
	vk::Format                                     m_format = vk::Format::eUndefined;
};

void Presenter::Frame::Configure(GraphicContext& graphics, vk::Extent2D extent, vk::Format format) {
	if (extent.width == 0 || extent.height == 0 || format == vk::Format::eUndefined) {
		EXIT("unsupported prepared frame, extent=%ux%u format=%d\n", extent.width, extent.height,
		     static_cast<int>(format));
	}
	auto&      dst        = image;
	const bool compatible = dst.image != nullptr && dst.extent.width == extent.width &&
	                        dst.extent.height == extent.height && dst.format == format;
	if (compatible) {
		return;
	}

	const auto features = graphics.GetFormatProperties(format).optimalTilingFeatures;
	const auto required =
	    vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eSampledImageFilterLinear |
	    vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eTransferSrc |
	    vk::FormatFeatureFlagBits::eTransferDst;
	if ((features & required) != required) {
		EXIT("prepared presentation format lacks optimal blit support: format=%d features=0x%x\n",
		     static_cast<int>(format), static_cast<vk::FormatFeatureFlags::MaskType>(features));
	}

	if (dst.image != nullptr) {
		graphics.device.destroyImageView(view, nullptr);
		view = nullptr;
		graphics.DeleteImage(dst);
	}

	vk::ImageCreateInfo create {};
	create.sType         = vk::StructureType::eImageCreateInfo;
	create.imageType     = vk::ImageType::e2D;
	create.extent        = {extent.width, extent.height, 1};
	create.mipLevels     = 1;
	create.arrayLayers   = 1;
	create.format        = format;
	create.tiling        = vk::ImageTiling::eOptimal;
	create.initialLayout = vk::ImageLayout::eUndefined;
	create.usage = vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst |
	               vk::ImageUsageFlagBits::eSampled;
	create.sharingMode = vk::SharingMode::eExclusive;
	create.samples     = vk::SampleCountFlagBits::e1;
	if (!graphics.CreateImage(create, dst)) {
		EXIT("failed to allocate prepared presentation image, extent=%ux%u format=%d\n",
		     extent.width, extent.height, static_cast<int>(format));
	}
	dst.charge.Reclassify(MemoryTelemetry::Kind::Color);
}

void Presenter::Frame::Transit(CommandRecorder command, vk::ImageLayout layout,
                               vk::AccessFlags2 access) {
	const auto     stage  = access == vk::AccessFlagBits2::eTransferRead ||
	                                access == vk::AccessFlagBits2::eTransferWrite
	                            ? vk::PipelineStageFlagBits2::eTransfer
	                            : vk::PipelineStageFlagBits2::eAllCommands;
	constexpr auto writes = vk::AccessFlagBits2::eTransferWrite |
	                        vk::AccessFlagBits2::eShaderWrite | vk::AccessFlagBits2::eMemoryWrite;
	if (image.state.layout == layout && image.state.access_mask == access &&
	    !static_cast<bool>(image.state.access_mask & writes)) {
		return;
	}
	vk::ImageMemoryBarrier2 barrier {};
	barrier.srcStageMask                    = image.state.pl_stage;
	barrier.srcAccessMask                   = image.state.access_mask;
	barrier.dstStageMask                    = stage;
	barrier.dstAccessMask                   = access;
	barrier.oldLayout                       = image.state.layout;
	barrier.newLayout                       = layout;
	barrier.srcQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
	barrier.image                           = image.image;
	barrier.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
	barrier.subresourceRange.baseMipLevel   = 0;
	barrier.subresourceRange.levelCount     = VK_REMAINING_MIP_LEVELS;
	barrier.subresourceRange.baseArrayLayer = 0;
	barrier.subresourceRange.layerCount     = VK_REMAINING_ARRAY_LAYERS;
	vk::DependencyInfo dependency {};
	dependency.imageMemoryBarrierCount = 1;
	dependency.pImageMemoryBarriers    = &barrier;
	command.pipelineBarrier2(dependency);
	image.state = {stage, access, layout};
}

void Presenter::Frame::CopyFrom(CommandBuffer& command_buffer, Image& source, const vk::ImageCopy& copy) {
	command_buffer.EndRendering();
	auto command = command_buffer.Handle();
	const ImageSubresourceRange range {copy.srcSubresource.mipLevel, 1,
	                                   copy.srcSubresource.baseArrayLayer, 1};
	source.Transit(source.TransferSrcLayout(), vk::AccessFlagBits2::eTransferRead, range,
	               command);
	Transit(command, vk::ImageLayout::eTransferDstOptimal, vk::AccessFlagBits2::eTransferWrite);
	command.copyImage(source.backing.image, source.TransferSrcLayout(), image.image,
	                  vk::ImageLayout::eTransferDstOptimal, copy);
}

void Presenter::Frame::Clear(CommandBuffer& command_buffer, const vk::ClearColorValue& color) {
	command_buffer.EndRendering();
	auto command = command_buffer.Handle();
	Transit(command, vk::ImageLayout::eTransferDstOptimal, vk::AccessFlagBits2::eTransferWrite);
	const vk::ImageSubresourceRange range {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
	command.clearColorImage(image.image, vk::ImageLayout::eTransferDstOptimal, &color, 1, &range);
}

namespace {

class PresentCapture final {
public:
	explicit PresentCapture(GraphicContext& graphics): m_graphics(graphics) {
		const auto* directory = std::getenv("KYTY_PRESENT_CAPTURE_DIR");
		if (directory == nullptr || *directory == '\0') return;
		m_directory = directory;
		std::error_code error;
		std::filesystem::create_directories(m_directory, error);
		if (error) {
			Log::WriteToConsoleAndLog("[kyty-present-capture] cannot create the capture directory\n");
			m_directory.clear();
		}
	}

	~PresentCapture() { ResetBuffer(); }
	KYTY_CLASS_NO_COPY(PresentCapture);

	bool Enabled() const { return !m_directory.empty(); }

	bool Record(CommandRecorder command, vk::Image image, vk::Format format, vk::Extent2D extent,
	            bool transfer_supported, uint64_t frame) {
		if (!Enabled() || frame == 0) return false;
		ReadRequest(frame);
		if (m_remaining == 0 || frame < m_next_frame) return false;
		const bool bgra = format == vk::Format::eB8G8R8A8Unorm || format == vk::Format::eB8G8R8A8Srgb;
		const bool rgba = format == vk::Format::eR8G8B8A8Unorm || format == vk::Format::eR8G8B8A8Srgb;
		if (!transfer_supported || (!bgra && !rgba)) {
			Cancel("the surface does not support SDR swapchain readback");
			return false;
		}
		const uint64_t pixels = uint64_t {extent.width} * extent.height;
		if (pixels == 0 || pixels > (128ull << 20u) / 4 || !EnsureBuffer(pixels * 4)) {
			Cancel("the host-visible frame buffer could not be allocated");
			return false;
		}
		m_bgra = bgra;
		m_extent = extent;
		m_bytes = pixels * 4;

		vk::ImageMemoryBarrier2 to_copy {};
		to_copy.srcStageMask = vk::PipelineStageFlagBits2::eAllCommands;
		to_copy.srcAccessMask = vk::AccessFlagBits2::eMemoryWrite;
		to_copy.dstStageMask = vk::PipelineStageFlagBits2::eTransfer;
		to_copy.dstAccessMask = vk::AccessFlagBits2::eTransferRead;
		to_copy.oldLayout = vk::ImageLayout::ePresentSrcKHR;
		to_copy.newLayout = vk::ImageLayout::eTransferSrcOptimal;
		to_copy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		to_copy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		to_copy.image = image;
		to_copy.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
		vk::DependencyInfo dependency {};
		dependency.imageMemoryBarrierCount = 1;
		dependency.pImageMemoryBarriers = &to_copy;
		command.pipelineBarrier2(dependency);

		vk::BufferImageCopy region {};
		region.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
		region.imageExtent = {extent.width, extent.height, 1};
		command.copyImageToBuffer(image, vk::ImageLayout::eTransferSrcOptimal, vk::Buffer(m_buffer), 1, &region);

		auto to_present = to_copy;
		to_present.srcStageMask = vk::PipelineStageFlagBits2::eTransfer;
		to_present.srcAccessMask = vk::AccessFlagBits2::eTransferRead;
		to_present.dstStageMask = vk::PipelineStageFlagBits2::eAllCommands;
		to_present.dstAccessMask = vk::AccessFlagBits2::eMemoryRead;
		to_present.oldLayout = vk::ImageLayout::eTransferSrcOptimal;
		to_present.newLayout = vk::ImageLayout::ePresentSrcKHR;
		vk::BufferMemoryBarrier2 to_host {};
		to_host.srcStageMask = vk::PipelineStageFlagBits2::eTransfer;
		to_host.srcAccessMask = vk::AccessFlagBits2::eTransferWrite;
		to_host.dstStageMask = vk::PipelineStageFlagBits2::eHost;
		to_host.dstAccessMask = vk::AccessFlagBits2::eHostRead;
		to_host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		to_host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		to_host.buffer = vk::Buffer(m_buffer);
		to_host.size = m_bytes;
		dependency.pImageMemoryBarriers = &to_present;
		dependency.bufferMemoryBarrierCount = 1;
		dependency.pBufferMemoryBarriers = &to_host;
		command.pipelineBarrier2(dependency);
		return true;
	}

	void Finish(CommandScheduler& scheduler, uint64_t tick, uint64_t frame, bool presented) {
		const auto time = std::chrono::steady_clock::now().time_since_epoch();
		scheduler.Wait(tick);
		if (!presented) return;
		--m_remaining;
		m_next_frame = frame + std::min<uint64_t>(m_stride, UINT64_MAX - frame);
		if (vmaInvalidateAllocation(m_graphics.allocator, m_allocation, 0, m_bytes) != VK_SUCCESS) {
			Cancel("the frame buffer could not be read");
			return;
		}
		const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(time).count();
		if (!WriteFrame(frame, ns)) Cancel("the captured frame could not be written");
	}

private:
	void ReadRequest(uint64_t frame) {
		const auto path = m_directory / "capture.request";
		std::ifstream request(path);
		if (!request.is_open()) return;
		int64_t count = 0;
		int64_t stride = 1;
		const bool has_count = static_cast<bool>(request >> count);
		request >> std::ws;
		const bool has_stride = request.eof() || static_cast<bool>(request >> stride);
		request >> std::ws;
		const bool valid = has_count && has_stride && request.eof() && count > 0 && count <= 32 &&
		                   stride > 0 && stride <= UINT32_MAX;
		request.close();
		std::error_code error;
		if (!std::filesystem::remove(path, error)) return;
		if (!valid) {
			Log::WriteToConsoleAndLog(
			    "[kyty-present-capture] capture.request must contain a frame count from 1 to 32 and an optional positive stride\n");
			return;
		}
		m_remaining = static_cast<uint32_t>(count);
		m_stride = static_cast<uint32_t>(stride);
		m_next_frame = frame;
	}

	void Cancel(const char* reason) {
		m_remaining = 0;
		Log::WriteToConsoleAndLog(fmt::format("[kyty-present-capture] {}\n", reason));
	}

	bool EnsureBuffer(uint64_t bytes) {
		if (m_buffer != VK_NULL_HANDLE && m_capacity >= bytes) return true;
		ResetBuffer();
		VkBufferCreateInfo buffer {};
		buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
		buffer.size = bytes;
		buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		VmaAllocationCreateInfo allocation {};
		allocation.usage = VMA_MEMORY_USAGE_AUTO;
		allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
		VmaAllocationInfo info {};
		if (vmaCreateBuffer(m_graphics.allocator, &buffer, &allocation, &m_buffer, &m_allocation, &info) != VK_SUCCESS) {
			return false;
		}
		m_pixels = static_cast<const uint8_t*>(info.pMappedData);
		if (m_pixels == nullptr) {
			ResetBuffer();
			return false;
		}
		m_capacity = bytes;
		return true;
	}

	void ResetBuffer() {
		if (m_buffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_graphics.allocator, m_buffer, m_allocation);
		m_buffer = VK_NULL_HANDLE;
		m_allocation = nullptr;
		m_pixels = nullptr;
		m_capacity = 0;
	}

	bool WriteFrame(uint64_t frame, int64_t time_ns) const {
		const auto name = fmt::format("frame-{:08}.ppm", frame);
		const auto output = m_directory / name;
		const auto temporary = m_directory / (name + ".part");
		std::error_code error;
		if (std::filesystem::exists(output, error) || error || std::filesystem::exists(temporary, error) || error) return false;
		std::ofstream image(temporary, std::ios::binary);
		if (!image) return false;
		image << "P6\n" << m_extent.width << ' ' << m_extent.height << "\n255\n";
		const auto width = static_cast<size_t>(m_extent.width);
		std::vector<char> row(width * 3);
		for (uint32_t y = 0; y < m_extent.height && image; ++y) {
			const auto* pixels = m_pixels + y * width * 4;
			for (size_t x = 0; x < width; ++x) {
				row[x * 3] = static_cast<char>(pixels[x * 4 + (m_bgra ? 2 : 0)]);
				row[x * 3 + 1] = static_cast<char>(pixels[x * 4 + 1]);
				row[x * 3 + 2] = static_cast<char>(pixels[x * 4 + (m_bgra ? 0 : 2)]);
			}
			image.write(row.data(), static_cast<std::streamsize>(row.size()));
		}
		image.close();
		if (image) std::filesystem::rename(temporary, output, error);
		if (!image || error) {
			std::filesystem::remove(temporary, error);
			return false;
		}
		std::ofstream metadata(m_directory / "present-capture.jsonl", std::ios::app);
		metadata << fmt::format("{{\"frame\":{},\"t_ns\":{},\"width\":{},\"height\":{},\"image\":\"{}\"}}\n",
		                        frame, time_ns, m_extent.width, m_extent.height, name);
		metadata.close();
		return static_cast<bool>(metadata);
	}

	GraphicContext& m_graphics;
	std::filesystem::path m_directory;
	VkBuffer m_buffer = VK_NULL_HANDLE;
	VmaAllocation m_allocation = nullptr;
	const uint8_t* m_pixels = nullptr;
	uint64_t m_capacity = 0;
	uint64_t m_bytes = 0;
	uint64_t m_next_frame = 0;
	uint32_t m_remaining = 0;
	uint32_t m_stride = 1;
	vk::Extent2D m_extent {};
	bool m_bgra = false;
};

}

// A numbered, non-repeat VideoOut request. The clock records the Vulkan return,
// not the later flip callback or a physical display scanout.
struct PresentWitness {
	uint64_t frame;
	bool blank;

	static bool Enabled() {
#if defined(ANYPS5_KYTY)
		static const bool enabled = [] {
			const auto* option = std::getenv("ANYPS5_PRESENT_DIMENSIONS");
			return option != nullptr && option[0] == '1' && option[1] == '\0';
		}();
		return enabled;
#else
		return false;
#endif
	}

	void Mark(const char* status) const {
		if (frame == 0 || !Enabled()) return;
		static std::atomic<uint64_t> sequence {0};
		const auto qpc_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
		    std::chrono::steady_clock::now().time_since_epoch()).count();
		const auto id = sequence.fetch_add(1, std::memory_order_relaxed) + 1;
		std::fprintf(stderr, "[kyty-present-result] qpc_ns=%lld event=%llu frame=%llu status=%s\n",
		             static_cast<long long>(qpc_ns), static_cast<unsigned long long>(id),
		             static_cast<unsigned long long>(frame), status);
	}
};

class Swapchain final {
public:
	enum class Status : uint8_t { Success, Busy, Recreate, SurfaceLost };

	explicit Swapchain(WindowContext& window): m_window(window), m_capture(window.graphic_ctx) {}
	~Swapchain();
	KYTY_CLASS_NO_COPY(Swapchain);

	void                 Create();
	bool                 Recreate(CommandScheduler& scheduler, bool surface_lost, bool repeat);
	[[nodiscard]] Status CheckExtent() const;
	[[nodiscard]] Status AcquireNextImage(CommandScheduler& scheduler, bool repeat, const PresentWitness& witness);
	[[nodiscard]] bool   PrepareSystemOverlay();
	void     RecordPresentCommands(CommandBuffer& command, Presenter::Frame* source,
	                               const Presenter::Layer& overlay, bool draw_system_overlay);
	uint64_t Submit(CommandScheduler& scheduler);
	[[nodiscard]] Status Present(bool repeat, const PresentWitness& witness);
	bool RecordCapture(CommandBuffer& command, uint64_t frame) {
		return m_capture.Record(command.Handle(), m_images[m_image_index], m_format, m_extent,
		                        m_capture_transfer_supported, frame);
	}
	void FinishCapture(CommandScheduler& scheduler, uint64_t tick, uint64_t frame, bool presented) {
		m_capture.Finish(scheduler, tick, frame, presented);
	}

	[[nodiscard]] uint32_t ImageCount() const noexcept {
		return static_cast<uint32_t>(m_images.size());
	}
	[[nodiscard]] vk::Format Format() const noexcept { return m_format; }
	[[nodiscard]] bool IsHdrSupported() const noexcept { return m_hdr_supported.load(); }
	[[nodiscard]] bool Suboptimal() const { return m_suboptimal; }
	bool SetHdr(bool hdr) {
		const bool changed = m_hdr_active != (hdr && IsHdrSupported());
		m_hdr_requested = hdr;
		return changed;
	}

private:
	vk::SurfaceFormatKHR SelectFormat();
	void Destroy(bool wait_queue = true);
	void ReleaseRetired();
	void EnsureFsrPipelines();
	void DrawFsr(vk::CommandBuffer command, Presenter::Frame* source,
	             const vk::Rect2D& game_rect);
	void DrawRcasNative(vk::CommandBuffer command, Presenter::Frame* source,
	                    const vk::Rect2D& game_rect);
	void DrawCmaa2(vk::CommandBuffer command, Presenter::Frame* source,
	               const vk::Rect2D& game_rect);
	void DrawLayer(vk::CommandBuffer command, const Presenter::Layer& layer,
	               const vk::Rect2D& rect);

	WindowContext&   m_window;
	PresentCapture   m_capture;
	bool             m_capture_transfer_supported = false;
	vk::SwapchainKHR m_handle = nullptr;
	vk::Format       m_format = vk::Format::eUndefined;
	std::atomic_bool m_hdr_supported {false};
	bool             m_hdr_requested = false;
	bool             m_hdr_active    = false;
	vk::Extent2D     m_extent {};
	vk::Extent2D                   m_window_extent {};
#if defined(ANYPS5_KYTY)
	struct PresentDimensions {
		vk::Extent2D source;
		vk::Extent2D drawable;
		vk::Extent2D swapchain;
		vk::Rect2D visible;
		bool operator==(const PresentDimensions&) const = default;
	};
	PresentDimensions m_pending_dimensions {};
	PresentDimensions m_reported_dimensions {};
#endif
	std::vector<vk::Image>         m_images;
	std::vector<vk::ImageView>     m_image_views;
	std::vector<vk::Semaphore>     m_image_acquired;
	std::vector<uint64_t>          m_image_acquired_ticks;
	std::vector<vk::Semaphore>     m_render_complete;
	struct Retired {
		vk::SwapchainKHR handle;
		std::vector<vk::Semaphore> semaphores;
		vk::SurfaceKHR surface;
	};
	std::vector<Retired>           m_retired;
	vk::SwapchainKHR               m_old_handle = nullptr;
	std::optional<uint32_t>        m_first_present;
	uint64_t                       m_retire_tick = 0;
	std::vector<vk::Fence>         m_present_fences;
	bool                           m_suboptimal = false;
	std::unique_ptr<SystemOverlay> m_system_overlay;
	struct UpscaleSlot {
		VulkanImage   image {};
		vk::ImageView view = nullptr;
	};

	vk::DescriptorSetLayout        m_overlay_descriptors = nullptr;
	vk::PipelineLayout             m_overlay_layout      = nullptr;
	vk::Pipeline                   m_overlay_pipeline    = nullptr;
	vk::Sampler                    m_overlay_sampler     = nullptr;
	AgcDriver::UpscaleMode                    m_upscale_mode {};
	std::vector<std::unique_ptr<UpscaleSlot>> m_upscale_slots;
	vk::DescriptorSetLayout        m_fsr_descriptors     = nullptr;
	vk::PipelineLayout             m_easu_layout         = nullptr;
	vk::Pipeline                   m_easu_pipeline       = nullptr;
	vk::PipelineLayout             m_rcas_layout         = nullptr;
	vk::Pipeline                   m_rcas_pipeline       = nullptr;
	vk::PipelineLayout             m_cmaa2_layout        = nullptr;
	vk::Pipeline                   m_cmaa2_pipeline      = nullptr;
	vk::Sampler                    m_fsr_sampler         = nullptr;
	uint32_t                       m_image_index         = 0;
	uint32_t                       m_frame_index         = 0;
};

struct Presenter::Impl {
	explicit Impl(WindowContext& owner)
	    : renderer(*owner.render_context), window(owner), swapchain(owner),
	      present_scheduler(renderer, owner.graphic_ctx, false, "presentation"), frames(owner, present_scheduler) {
#if defined(ANYPS5_KYTY)
		if (owner.surface == nullptr) {
			return;
		}
#endif
		swapchain.Create();
		frames.Initialize(swapchain.ImageCount(), swapchain.Format());
	}

	bool RecoverSwapchain(bool repeat) {
		if (!swapchain.Recreate(present_scheduler, recovery == Swapchain::Status::SurfaceLost, repeat)) {
			return false;
		}
		Common::DebugCounters::Add(Common::DebugCounters::Counter::SwapchainRecreations);
		frames.SetFormat(swapchain.Format());
		recovery = Swapchain::Status::Success;
		return true;
	}

	Image& ResolveSurface(const ImageInfo& info, vk::ImageCopy& copy) {
		TextureCache::ImageDesc desc {};
		desc.info                  = info;
		desc.view_info.format      = info.pixel_format;
		desc.view_info.type        = vk::ImageViewType::e2D;
		desc.view_info.aspect      = vk::ImageAspectFlagBits::eColor;
		desc.view_info.base_level  = 0;
		desc.view_info.level_count = 1;
		desc.view_info.base_layer  = 0;
		desc.view_info.layer_count = 1;
		desc.view_info.usage       = vk::ImageUsageFlagBits::eTransferSrc;
		desc.type                  = TextureCache::BindingType::VideoOut;

		auto&      cache      = renderer.GetTextureCache();
		const auto image_id   = cache.FindImage(desc);
		auto&      image      = cache.GetImage(image_id);
		image.usage.video_out = true;
		cache.UpdateImage(image_id);
		const auto& backing = image.backing;
		const auto& view = desc.view_info;
		if (view.base_level >= backing.mip_levels || view.base_layer >= backing.layers ||
		    (backing.image_type != vk::ImageType::e2D && backing.image_type != vk::ImageType::e3D) ||
		    (backing.image_type == vk::ImageType::e3D && view.base_layer != 0) || backing.samples != 1) {
			EXIT("unsupported presentation subresource: type=%d mip=%u/%u layer=%u/%u samples=%u\n",
			     static_cast<int>(backing.image_type), view.base_level, backing.mip_levels,
			     view.base_layer, backing.layers, backing.samples);
		}
		copy = PresentationCopy({info.extent.width, info.extent.height}, backing.extent,
		                        view.base_level, view.base_layer);
		return image;
	}
	bool Present(bool (*flip_ready)(void*) = nullptr, void* context = nullptr, uint64_t frame_number = 0);

	RenderContext&        renderer;
	WindowContext&        window;
	Swapchain             swapchain;
	CommandScheduler      present_scheduler;
	FramePool             frames;
	std::mutex            present_mutex;
	Swapchain::Status     recovery = Swapchain::Status::Success;
	std::array<Layer, 2>  layers {};
	std::atomic<uint64_t> presented_overlay_revision {0};
};

vk::SurfaceFormatKHR Swapchain::SelectFormat() {
	const auto& formats    = m_window.surface_capabilities.formats;
	auto&       graphics   = m_window.graphic_ctx;
	const auto  hdr_format = std::ranges::find_if(formats, [&](const auto& candidate) {
		return candidate.colorSpace == vk::ColorSpaceKHR::eHdr10St2084EXT &&
		       IsHdrSwapchainFormat(candidate.format) &&
		       static_cast<bool>(
		           graphics.GetFormatProperties(candidate.format).optimalTilingFeatures &
		           vk::FormatFeatureFlagBits::eBlitDst);
	});
	m_hdr_supported        = Config::HdrEnabled() && hdr_format != formats.end();
	m_hdr_active           = m_hdr_requested && IsHdrSupported();
	if (m_hdr_active) {
		return *hdr_format;
	}
	if (Config::HdrEnabled() && !IsHdrSupported()) {
		LOGF("HDR10 surface unavailable; using SDR output\n");
	}
	if (formats.size() == 1 && formats.front().format == vk::Format::eUndefined) {
		return {vk::Format::eR8G8B8A8Unorm, vk::ColorSpaceKHR::eSrgbNonlinear};
	}
	for (const auto& candidate: formats) {
		if (candidate.colorSpace != vk::ColorSpaceKHR::eSrgbNonlinear) {
			continue;
		}
		switch (candidate.format) {
			case vk::Format::eB8G8R8A8Unorm:
			case vk::Format::eR8G8B8A8Unorm: return candidate;
			default: break;
		}
	}
	EXIT("no supported UNORM swapchain format\n");
}

void Swapchain::Create() {
	auto& graphics = m_window.graphic_ctx;
	EXIT_IF(graphics.device == nullptr);
	EXIT_IF(m_window.surface == nullptr);

	{
		Common::LockGuard lock(m_window.mutex);
		m_window_extent = {graphics.screen_width, graphics.screen_height};
	}
	m_window.RefreshSurfaceCapabilities();
	const auto& surface = m_window.surface_capabilities;
	EXIT_NOT_IMPLEMENTED(surface.formats.empty());

	m_extent = surface.capabilities.currentExtent;
	if (m_extent.width == std::numeric_limits<uint32_t>::max()) {
		m_extent.width =
		    std::clamp(m_window_extent.width, surface.capabilities.minImageExtent.width,
		               surface.capabilities.maxImageExtent.width);
		m_extent.height =
		    std::clamp(m_window_extent.height, surface.capabilities.minImageExtent.height,
		               surface.capabilities.maxImageExtent.height);
	}
	uint32_t image_count = surface.capabilities.minImageCount + 1;
	if (surface.capabilities.maxImageCount != 0) {
		image_count = std::min(image_count, surface.capabilities.maxImageCount);
	}
	const auto transform =
	    surface.capabilities.supportedTransforms & vk::SurfaceTransformFlagBitsKHR::eIdentity
	        ? vk::SurfaceTransformFlagBitsKHR::eIdentity
	        : surface.capabilities.currentTransform;
	const auto composite =
	    surface.capabilities.supportedCompositeAlpha & vk::CompositeAlphaFlagBitsKHR::eOpaque
	        ? vk::CompositeAlphaFlagBitsKHR::eOpaque
	        : vk::CompositeAlphaFlagBitsKHR::eInherit;

	const auto format = SelectFormat();
	m_format                      = format.format;
	const auto swapchain_features = graphics.GetFormatProperties(m_format).optimalTilingFeatures;
	if (!static_cast<bool>(swapchain_features & vk::FormatFeatureFlagBits::eBlitDst)) {
		EXIT("swapchain format cannot be a blit destination: format=%d\n",
		     static_cast<int>(m_format));
	}
	if (m_extent.width == 0 || m_extent.height == 0 || m_window_extent.width == 0 || m_window_extent.height == 0) {
		return;
	}

	vk::SwapchainCreateInfoKHR create_info {};
	create_info.sType            = vk::StructureType::eSwapchainCreateInfoKHR;
	create_info.surface          = m_window.surface;
	create_info.minImageCount    = image_count;
	create_info.imageFormat      = format.format;
	create_info.imageColorSpace  = format.colorSpace;
	create_info.imageExtent      = m_extent;
	create_info.imageArrayLayers = 1;
	create_info.imageUsage =
	    vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferDst;
	m_capture_transfer_supported =
	    m_capture.Enabled() &&
	    static_cast<bool>(surface.capabilities.supportedUsageFlags & vk::ImageUsageFlagBits::eTransferSrc) &&
	    static_cast<bool>(swapchain_features & vk::FormatFeatureFlagBits::eTransferSrc);
	if (m_capture_transfer_supported) create_info.imageUsage |= vk::ImageUsageFlagBits::eTransferSrc;
	create_info.imageSharingMode = vk::SharingMode::eExclusive;
	create_info.preTransform     = transform;
	create_info.compositeAlpha   = composite;
	switch (Config::GetPresentMode()) {
		case Config::PresentMode::Mailbox:
			create_info.presentMode = vk::PresentModeKHR::eMailbox;
			break;
		case Config::PresentMode::Immediate:
			create_info.presentMode = vk::PresentModeKHR::eImmediate;
			break;
		case Config::PresentMode::Fifo:
		default: create_info.presentMode = vk::PresentModeKHR::eFifo; break;
	}
	if (std::find(surface.present_modes.begin(), surface.present_modes.end(),
	              create_info.presentMode) == surface.present_modes.end()) {
		LOGF("warning: requested present mode is unavailable; falling back to Fifo\n");
		create_info.presentMode = vk::PresentModeKHR::eFifo;
	}
	create_info.oldSwapchain = std::exchange(m_old_handle, nullptr);
	create_info.clipped = VK_TRUE;
	RequireVulkanSuccess(graphics.device.createSwapchainKHR(&create_info, nullptr, &m_handle),
	                     "vkCreateSwapchainKHR");
	EXIT_IF(m_handle == nullptr);
	LOGF("Vulkan presentation: %s\n", m_hdr_active ? "HDR10 (PQ)" : "SDR");
	m_upscale_mode = AgcDriver::SelectUpscaleMode(std::getenv("ANYPS5_UPSCALE"),
	                                              std::getenv("ANYPS5_FSR_SHARPNESS"));
	if (m_upscale_mode.fsr) {
		LOGF("[present] ANYPS5_UPSCALE=fsr: FSR 1 EASU and RCAS when the window is larger than the "
		     "display buffer, the normal scaler otherwise; RCAS sharpness %.2f\n",
		     static_cast<double>(m_upscale_mode.sharpness));
	} else if (m_upscale_mode.cmaa2) {
		LOGF("[present] ANYPS5_UPSCALE=cmaa2: Intel CMAA2 conservative morphological anti-aliasing "
		     "at native 1:1 resolution\n");
	} else if (m_upscale_mode.rcas) {
		LOGF("[present] ANYPS5_UPSCALE=rcas: 1:1 native RCAS contrast-adaptive sharpening; "
		     "RCAS sharpness %.2f\n",
		     static_cast<double>(m_upscale_mode.sharpness));
	}

	m_images = EnumerateVulkan<vk::Image>(
	    "vkGetSwapchainImagesKHR", [&](uint32_t* count, vk::Image* images) {
		    return graphics.device.getSwapchainImagesKHR(m_handle, count, images);
	    });
	EXIT_NOT_IMPLEMENTED(m_images.empty());

	m_image_views.resize(m_images.size());
	for (size_t i = 0; i < m_images.size(); i++) {
		vk::ImageViewCreateInfo view {};
		view.sType                           = vk::StructureType::eImageViewCreateInfo;
		view.image                           = m_images[i];
		view.viewType                        = vk::ImageViewType::e2D;
		view.format                          = m_format;
		view.components                      = {};
		view.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
		view.subresourceRange.baseArrayLayer = 0;
		view.subresourceRange.baseMipLevel   = 0;
		view.subresourceRange.layerCount     = 1;
		view.subresourceRange.levelCount     = 1;
		RequireVulkanSuccess(graphics.device.createImageView(&view, nullptr, &m_image_views[i]),
		                     "vkCreateImageView");
		EXIT_IF(m_image_views[i] == nullptr);
	}

	vk::SemaphoreCreateInfo semaphore_info {};
	semaphore_info.sType = vk::StructureType::eSemaphoreCreateInfo;
	m_image_acquired.resize(m_images.size());
	m_image_acquired_ticks.assign(m_images.size(), 0);
	m_render_complete.resize(m_images.size());
	m_upscale_slots.resize(m_images.size());
	if (graphics.present_fences_enabled) {
		m_present_fences.resize(m_images.size());
		const vk::FenceCreateInfo info {.flags = vk::FenceCreateFlagBits::eSignaled};
		for (auto& fence: m_present_fences) {
			RequireVulkanSuccess(graphics.device.createFence(&info, nullptr, &fence), "create presentation fence");
		}
	}
	for (size_t i = 0; i < m_images.size(); i++) {
		RequireVulkanSuccess(
		    graphics.device.createSemaphore(&semaphore_info, nullptr, &m_image_acquired[i]),
		    "create swapchain image-acquired semaphore");
		StallSnapshot::Name(m_image_acquired[i], "the acquisition of swapchain slot " + std::to_string(i), false);
		RequireVulkanSuccess(
		    graphics.device.createSemaphore(&semaphore_info, nullptr, &m_render_complete[i]),
		    "create swapchain render-complete semaphore");
	}
}

Swapchain::~Swapchain() {
	Destroy();
	ReleaseRetired();
}

void Swapchain::ReleaseRetired() {
	auto& graphics = m_window.graphic_ctx;
	for (const auto& old: m_retired) {
		for (auto semaphore: old.semaphores) graphics.device.destroySemaphore(semaphore, nullptr);
		graphics.device.destroySwapchainKHR(old.handle, nullptr);
	}
	for (const auto& old: m_retired) {
		if (old.surface) graphics.instance.destroySurfaceKHR(old.surface, nullptr);
	}
	m_retired.clear();
	m_retire_tick = 0;
}

void Swapchain::Destroy(bool wait_queue) {
	if (m_handle == nullptr && m_image_acquired.empty() && m_render_complete.empty() &&
	    m_image_views.empty()) {
		return;
	}
	auto& graphics = m_window.graphic_ctx;

	if (wait_queue) {
		Common::LockGuard queue_lock(graphics.queue_mutex);
		RequireVulkanSuccess(graphics.queue.waitIdle(), "wait for swapchain queue");
	}
	for (auto fence: m_present_fences) {
		if (wait_queue) RequireVulkanSuccess(graphics.device.waitForFences(1, &fence, VK_TRUE, UINT64_MAX), "wait for presentation");
		graphics.device.destroyFence(fence, nullptr);
	}
	m_present_fences.clear();
	if (m_system_overlay != nullptr) {
		m_system_overlay->ReleaseVulkan();
	}
	MemoryTelemetry::Destroy(graphics.device, m_overlay_pipeline);
	graphics.device.destroyPipelineLayout(m_overlay_layout, nullptr);
	graphics.device.destroyDescriptorSetLayout(m_overlay_descriptors, nullptr);
	graphics.device.destroySampler(m_overlay_sampler, nullptr);
	MemoryTelemetry::Destroy(graphics.device, m_easu_pipeline);
	graphics.device.destroyPipelineLayout(m_easu_layout, nullptr);
	MemoryTelemetry::Destroy(graphics.device, m_rcas_pipeline);
	graphics.device.destroyPipelineLayout(m_rcas_layout, nullptr);
	MemoryTelemetry::Destroy(graphics.device, m_cmaa2_pipeline);
	graphics.device.destroyPipelineLayout(m_cmaa2_layout, nullptr);
	graphics.device.destroyDescriptorSetLayout(m_fsr_descriptors, nullptr);
	graphics.device.destroySampler(m_fsr_sampler, nullptr);
	for (auto& slot: m_upscale_slots) {
		if (slot != nullptr) {
			if (slot->view != nullptr) {
				graphics.device.destroyImageView(slot->view, nullptr);
				slot->view = nullptr;
			}
			if (slot->image.image != nullptr) {
				graphics.DeleteImage(slot->image);
			}
		}
	}
	m_upscale_slots.clear();
	m_overlay_pipeline    = nullptr;
	m_overlay_layout      = nullptr;
	m_overlay_descriptors = nullptr;
	m_overlay_sampler     = nullptr;
	m_easu_pipeline       = nullptr;
	m_easu_layout         = nullptr;
	m_rcas_pipeline       = nullptr;
	m_rcas_layout         = nullptr;
	m_cmaa2_pipeline      = nullptr;
	m_cmaa2_layout        = nullptr;
	m_fsr_descriptors     = nullptr;
	m_fsr_sampler         = nullptr;

	for (const auto semaphore: m_image_acquired) {
		if (semaphore != nullptr) {
			StallSnapshot::Forget(semaphore);
			graphics.device.destroySemaphore(semaphore, nullptr);
		}
	}
	for (const auto semaphore: m_render_complete) {
		if (semaphore != nullptr) {
			graphics.device.destroySemaphore(semaphore, nullptr);
		}
	}
	for (const auto view: m_image_views) {
		if (view != nullptr) {
			graphics.device.destroyImageView(view, nullptr);
		}
	}
	if (m_handle != nullptr) {
		graphics.device.destroySwapchainKHR(m_handle, nullptr);
	}

	m_handle        = nullptr;
	m_format        = vk::Format::eUndefined;
	m_extent        = {};
	m_window_extent = {};
	m_frame_index   = 0;
	m_images.clear();
	m_image_views.clear();
	m_image_acquired.clear();
	m_image_acquired_ticks.clear();
	m_render_complete.clear();
}

bool Swapchain::Recreate(CommandScheduler& scheduler, bool surface_lost, bool repeat) {
	if (!m_image_acquired_ticks.empty()) {
		const auto last = *std::max_element(m_image_acquired_ticks.begin(), m_image_acquired_ticks.end());
		if (repeat && !scheduler.IsFree(last)) return false;
		scheduler.Wait(last);
	}
	auto device = m_window.graphic_ctx.device;
	for (auto fence: m_present_fences) {
		const auto result = device.waitForFences(1, &fence, VK_TRUE, repeat ? 0 : UINT64_MAX);
		if (result == vk::Result::eTimeout) return false;
		if (result == vk::Result::eErrorDeviceLost) GpuBreadcrumbs::ReportDeviceLost(m_window.graphic_ctx, result, "vkWaitForFences", "presentation", scheduler.CurrentTick());
		RequireVulkanSuccess(result, "wait for retired presentation");
	}
	if (m_handle && m_present_fences.empty()) {
		m_old_handle = m_handle;
		m_retired.push_back({std::exchange(m_handle, nullptr), std::move(m_render_complete), nullptr});
	}
	m_first_present.reset();
	m_retire_tick = 0;
	m_suboptimal = false;
	Destroy(false);
	if (surface_lost) {
		if (m_old_handle) {
			m_retired.back().surface = std::exchange(m_window.surface, nullptr);
		}
#if defined(__APPLE__)
		EXIT_IF(!SDL_RunOnMainThread(
		    [](void* window) { static_cast<WindowContext*>(window)->RecreateSurface(); }, &m_window,
		    true));
#else
		m_window.RecreateSurface();
#endif
	}
	Create();
	return true;
}

Swapchain::Status Swapchain::CheckExtent() const {
	Common::LockGuard lock(m_window.mutex);
	const vk::Extent2D extent {m_window.graphic_ctx.screen_width, m_window.graphic_ctx.screen_height};
	if (extent.width == 0 || extent.height == 0) return Status::Busy;
	return !m_handle || m_window_extent != extent ? Status::Recreate : Status::Success;
}

Swapchain::Status Swapchain::AcquireNextImage(CommandScheduler& scheduler, bool repeat, const PresentWitness& witness) {
	if (m_retire_tick != 0 && scheduler.IsFree(m_retire_tick)) {
		ReleaseRetired();
		m_first_present.reset();
	}
	const auto tick = m_image_acquired_ticks[m_frame_index];
	if (repeat && !scheduler.IsFree(tick)) return Status::Busy;
	scheduler.Wait(tick);
	if (!m_present_fences.empty()) {
		const auto fence = m_present_fences[m_frame_index];
		const auto result = m_window.graphic_ctx.device.waitForFences(1, &fence, VK_TRUE, repeat ? 0 : UINT64_MAX);
		if (result == vk::Result::eTimeout) return Status::Busy;
		if (result == vk::Result::eErrorDeviceLost) GpuBreadcrumbs::ReportDeviceLost(m_window.graphic_ctx, result, "vkWaitForFences", "presentation", tick);
		RequireVulkanSuccess(result, "wait for presentation slot");
	}
	const auto result = m_window.graphic_ctx.device.acquireNextImageKHR(
	    m_handle, repeat ? 0 : UINT64_MAX, m_image_acquired[m_frame_index], nullptr,
	    &m_image_index);
	switch (result) {
		case vk::Result::eSuccess: break;
		case vk::Result::eSuboptimalKHR:
			m_suboptimal = true;
			break;
		case vk::Result::eTimeout:
		case vk::Result::eNotReady: return Status::Busy;
		case vk::Result::eErrorOutOfDateKHR:
			LOGF("vkAcquireNextImageKHR returned vk::Result::eErrorOutOfDateKHR\n");
			return Status::Recreate;
		case vk::Result::eErrorUnknown:
			LOGF("vkAcquireNextImageKHR returned vk::Result::eErrorUnknown\n");
			return Status::Recreate;
		case vk::Result::eErrorSurfaceLostKHR:
			LOGF("vkAcquireNextImageKHR returned vk::Result::eErrorSurfaceLostKHR\n");
			return Status::SurfaceLost;
		default:
			witness.Mark("fatal_acquire");
			GpuBreadcrumbs::ReportDeviceLost(m_window.graphic_ctx, result, "vkAcquireNextImageKHR", "presentation", tick);
			EXIT("vkAcquireNextImageKHR failed: %s\n", vk::to_string(result).c_str());
	}
	return Status::Success;
}

bool Swapchain::PrepareSystemOverlay() {
	if (m_system_overlay == nullptr) {
		m_system_overlay = std::make_unique<SystemOverlay>(m_window.graphic_ctx);
	}
	return m_system_overlay->PrepareFrame(m_extent, m_format, ImageCount());
}

static vk::Rect2D FitAspect(const vk::Extent3D& source, const vk::Extent2D& target) {
	const uint64_t src_w = std::max(source.width, 1u);
	const uint64_t src_h = std::max(source.height, 1u);
	uint32_t       w     = target.width;
	uint32_t       h     = target.height;
	if (src_w * h > src_h * w) {
		h = std::max<uint32_t>(1, static_cast<uint32_t>(src_h * w / src_w));
	} else {
		w = std::max<uint32_t>(1, static_cast<uint32_t>(src_w * h / src_h));
	}
	return {{static_cast<int32_t>((target.width - w) / 2),
	         static_cast<int32_t>((target.height - h) / 2)},
	        {w, h}};
}

void Swapchain::EnsureFsrPipelines() {
	auto device = m_window.graphic_ctx.device;
	if (m_easu_pipeline != nullptr) {
		return;
	}
	vk::SamplerCreateInfo sampler {};
	sampler.magFilter    = vk::Filter::eNearest;
	sampler.minFilter    = vk::Filter::eNearest;
	sampler.mipmapMode   = vk::SamplerMipmapMode::eNearest;
	sampler.addressModeU = vk::SamplerAddressMode::eClampToEdge;
	sampler.addressModeV = vk::SamplerAddressMode::eClampToEdge;
	sampler.addressModeW = vk::SamplerAddressMode::eClampToEdge;
	RequireVulkanSuccess(device.createSampler(&sampler, nullptr, &m_fsr_sampler),
	                     "create FSR sampler");

	const vk::DescriptorSetLayoutBinding binding {0, vk::DescriptorType::eCombinedImageSampler,
	                                              1, vk::ShaderStageFlagBits::eFragment};
	vk::DescriptorSetLayoutCreateInfo    descriptors {};
	descriptors.flags        = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR;
	descriptors.bindingCount = 1;
	descriptors.pBindings    = &binding;
	RequireVulkanSuccess(
	    device.createDescriptorSetLayout(&descriptors, nullptr, &m_fsr_descriptors),
	    "create FSR descriptor layout");

	struct EasuParameters {
		float source_w;
		float source_h;
		float output_w;
		float output_h;
	};
	struct RcasParameters {
		int32_t x;
		int32_t y;
		int32_t width;
		int32_t height;
		float   sharpness;
	};

	const vk::PushConstantRange easu_push {vk::ShaderStageFlagBits::eFragment, 0,
	                                       sizeof(EasuParameters)};
	vk::PipelineLayoutCreateInfo easu_layout {};
	easu_layout.setLayoutCount         = 1;
	easu_layout.pSetLayouts            = &m_fsr_descriptors;
	easu_layout.pushConstantRangeCount = 1;
	easu_layout.pPushConstantRanges    = &easu_push;
	RequireVulkanSuccess(device.createPipelineLayout(&easu_layout, nullptr, &m_easu_layout),
	                     "create FSR EASU pipeline layout");

	const vk::PushConstantRange rcas_push {vk::ShaderStageFlagBits::eFragment, 0,
	                                       sizeof(RcasParameters)};
	vk::PipelineLayoutCreateInfo rcas_layout {};
	rcas_layout.setLayoutCount         = 1;
	rcas_layout.pSetLayouts            = &m_fsr_descriptors;
	rcas_layout.pushConstantRangeCount = 1;
	rcas_layout.pPushConstantRanges    = &rcas_push;
	RequireVulkanSuccess(device.createPipelineLayout(&rcas_layout, nullptr, &m_rcas_layout),
	                     "create FSR RCAS pipeline layout");

	struct Cmaa2Parameters {
		int32_t x;
		int32_t y;
		int32_t width;
		int32_t height;
	};

	const vk::PushConstantRange cmaa2_push {vk::ShaderStageFlagBits::eFragment, 0,
	                                        sizeof(Cmaa2Parameters)};
	vk::PipelineLayoutCreateInfo cmaa2_layout {};
	cmaa2_layout.setLayoutCount         = 1;
	cmaa2_layout.pSetLayouts            = &m_fsr_descriptors;
	cmaa2_layout.pushConstantRangeCount = 1;
	cmaa2_layout.pPushConstantRanges    = &cmaa2_push;
	RequireVulkanSuccess(device.createPipelineLayout(&cmaa2_layout, nullptr, &m_cmaa2_layout),
	                     "create CMAA2 pipeline layout");

	const auto vertex         = CompileSPV(GPU_BLIT_FS_TRIANGLE_SPV, device);
	const auto easu_fragment  = CompileSPV(GPU_FSR_EASU_SPV, device);
	const auto rcas_fragment  = CompileSPV(GPU_FSR_RCAS_SPV, device);
	const auto cmaa2_fragment = CompileSPV(GPU_CMAA2_SPV, device);

	vk::PipelineVertexInputStateCreateInfo   vertex_input {};
	vk::PipelineInputAssemblyStateCreateInfo assembly {};
	assembly.topology = vk::PrimitiveTopology::eTriangleList;
	vk::PipelineViewportStateCreateInfo viewport {};
	viewport.viewportCount = 1;
	viewport.scissorCount  = 1;
	vk::PipelineRasterizationStateCreateInfo rasterization {};
	rasterization.lineWidth = 1.0f;
	vk::PipelineMultisampleStateCreateInfo multisample {};
	multisample.rasterizationSamples = vk::SampleCountFlagBits::e1;
	vk::PipelineColorBlendAttachmentState attachment {};
	attachment.blendEnable    = VK_FALSE;
	attachment.colorWriteMask = vk::ColorComponentFlagBits::eR |
	                            vk::ColorComponentFlagBits::eG |
	                            vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
	vk::PipelineColorBlendStateCreateInfo blend {};
	blend.attachmentCount = 1;
	blend.pAttachments    = &attachment;
	const std::array dynamic_states {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
	vk::PipelineDynamicStateCreateInfo dynamic {};
	dynamic.dynamicStateCount = static_cast<uint32_t>(dynamic_states.size());
	dynamic.pDynamicStates    = dynamic_states.data();
	vk::PipelineRenderingCreateInfo rendering {};
	rendering.colorAttachmentCount    = 1;
	rendering.pColorAttachmentFormats = &m_format;

	vk::GraphicsPipelineCreateInfo create {};
	create.pNext               = &rendering;
	create.pVertexInputState   = &vertex_input;
	create.pInputAssemblyState = &assembly;
	create.pViewportState      = &viewport;
	create.pRasterizationState = &rasterization;
	create.pMultisampleState   = &multisample;
	create.pColorBlendState    = &blend;
	create.pDynamicState       = &dynamic;

	std::array<vk::PipelineShaderStageCreateInfo, 2> easu_stages {};
	easu_stages[0].stage  = vk::ShaderStageFlagBits::eVertex;
	easu_stages[0].module = vertex;
	easu_stages[0].pName  = "main";
	easu_stages[1].stage  = vk::ShaderStageFlagBits::eFragment;
	easu_stages[1].module = easu_fragment;
	easu_stages[1].pName  = "main";
	create.stageCount     = static_cast<uint32_t>(easu_stages.size());
	create.pStages        = easu_stages.data();
	create.layout         = m_easu_layout;
	RequireVulkanSuccess(
	    MemoryTelemetry::Create(device, nullptr, create, m_easu_pipeline),
	    "create FSR EASU pipeline");

	std::array<vk::PipelineShaderStageCreateInfo, 2> rcas_stages {};
	rcas_stages[0].stage  = vk::ShaderStageFlagBits::eVertex;
	rcas_stages[0].module = vertex;
	rcas_stages[0].pName  = "main";
	rcas_stages[1].stage  = vk::ShaderStageFlagBits::eFragment;
	rcas_stages[1].module = rcas_fragment;
	rcas_stages[1].pName  = "main";
	create.stageCount     = static_cast<uint32_t>(rcas_stages.size());
	create.pStages        = rcas_stages.data();
	create.layout         = m_rcas_layout;
	RequireVulkanSuccess(
	    MemoryTelemetry::Create(device, nullptr, create, m_rcas_pipeline),
	    "create FSR RCAS pipeline");

	std::array<vk::PipelineShaderStageCreateInfo, 2> cmaa2_stages {};
	cmaa2_stages[0].stage  = vk::ShaderStageFlagBits::eVertex;
	cmaa2_stages[0].module = vertex;
	cmaa2_stages[0].pName  = "main";
	cmaa2_stages[1].stage  = vk::ShaderStageFlagBits::eFragment;
	cmaa2_stages[1].module = cmaa2_fragment;
	cmaa2_stages[1].pName  = "main";
	create.stageCount      = static_cast<uint32_t>(cmaa2_stages.size());
	create.pStages         = cmaa2_stages.data();
	create.layout          = m_cmaa2_layout;
	RequireVulkanSuccess(
	    MemoryTelemetry::Create(device, nullptr, create, m_cmaa2_pipeline),
	    "create CMAA2 pipeline");

	device.destroyShaderModule(cmaa2_fragment, nullptr);
	device.destroyShaderModule(rcas_fragment, nullptr);
	device.destroyShaderModule(easu_fragment, nullptr);
	device.destroyShaderModule(vertex, nullptr);
}

void Swapchain::DrawFsr(vk::CommandBuffer command, Presenter::Frame* source,
                        const vk::Rect2D& game_rect) {
	auto& graphics = m_window.graphic_ctx;
	auto  device   = graphics.device;
	EnsureFsrPipelines();

	if (source->view == nullptr) {
		vk::ImageViewCreateInfo view_info {};
		view_info.image            = source->image.image;
		view_info.viewType         = vk::ImageViewType::e2D;
		view_info.format           = source->image.format;
		view_info.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
		RequireVulkanSuccess(device.createImageView(&view_info, nullptr, &source->view),
		                     "create video-out source image view for FSR");
	}

	if (m_upscale_slots.size() <= m_frame_index) {
		m_upscale_slots.resize(std::max<size_t>(m_images.size(), m_frame_index + 1));
	}
	if (m_upscale_slots[m_frame_index] == nullptr) {
		m_upscale_slots[m_frame_index] = std::make_unique<UpscaleSlot>();
	}
	auto& slot = *m_upscale_slots[m_frame_index];

	if (slot.image.image != nullptr &&
	    (slot.image.extent.width != game_rect.extent.width ||
	     slot.image.extent.height != game_rect.extent.height ||
	     slot.image.format != m_format)) {
		device.destroyImageView(slot.view, nullptr);
		slot.view = nullptr;
		graphics.DeleteImage(slot.image);
	}
	if (slot.image.image == nullptr) {
		vk::ImageCreateInfo create {};
		create.sType         = vk::StructureType::eImageCreateInfo;
		create.imageType     = vk::ImageType::e2D;
		create.extent        = {game_rect.extent.width, game_rect.extent.height, 1};
		create.mipLevels     = 1;
		create.arrayLayers   = 1;
		create.format        = m_format;
		create.tiling        = vk::ImageTiling::eOptimal;
		create.initialLayout = vk::ImageLayout::eUndefined;
		create.usage =
		    vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled;
		create.sharingMode   = vk::SharingMode::eExclusive;
		create.samples       = vk::SampleCountFlagBits::e1;
		if (!graphics.CreateImage(create, slot.image)) {
			EXIT("failed to allocate FSR upscale intermediate image\n");
		}
		slot.image.charge.Reclassify(MemoryTelemetry::Kind::Color);
		vk::ImageViewCreateInfo view_info {};
		view_info.image            = slot.image.image;
		view_info.viewType         = vk::ImageViewType::e2D;
		view_info.format           = m_format;
		view_info.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
		RequireVulkanSuccess(device.createImageView(&view_info, nullptr, &slot.view),
		                     "create FSR upscale intermediate image view");
	}

	vk::ImageMemoryBarrier to_upscale_color {};
	to_upscale_color.sType               = vk::StructureType::eImageMemoryBarrier;
	to_upscale_color.dstAccessMask       = vk::AccessFlagBits::eColorAttachmentWrite;
	to_upscale_color.oldLayout           = vk::ImageLayout::eUndefined;
	to_upscale_color.newLayout           = vk::ImageLayout::eColorAttachmentOptimal;
	to_upscale_color.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	to_upscale_color.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	to_upscale_color.image               = slot.image.image;
	to_upscale_color.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
	to_upscale_color.subresourceRange.baseMipLevel   = 0;
	to_upscale_color.subresourceRange.levelCount     = 1;
	to_upscale_color.subresourceRange.baseArrayLayer = 0;
	to_upscale_color.subresourceRange.layerCount     = 1;
	command.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
	                        vk::PipelineStageFlagBits::eColorAttachmentOutput,
	                        vk::DependencyFlagBits::eByRegion, 0, nullptr, 0, nullptr, 1,
	                        &to_upscale_color);

	vk::RenderingAttachmentInfo easu_attachment {};
	easu_attachment.imageView   = slot.view;
	easu_attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
	easu_attachment.loadOp      = vk::AttachmentLoadOp::eDontCare;
	easu_attachment.storeOp     = vk::AttachmentStoreOp::eStore;

	vk::RenderingInfo easu_rendering {};
	easu_rendering.renderArea.extent    = game_rect.extent;
	easu_rendering.layerCount           = 1;
	easu_rendering.colorAttachmentCount = 1;
	easu_rendering.pColorAttachments    = &easu_attachment;
	command.beginRendering(&easu_rendering);

	const vk::Viewport easu_viewport {0.0f, 0.0f,
	                                  static_cast<float>(game_rect.extent.width),
	                                  static_cast<float>(game_rect.extent.height),
	                                  0.0f, 1.0f};
	const vk::Rect2D easu_scissor {{0, 0}, game_rect.extent};
	command.setViewport(0, 1, &easu_viewport);
	command.setScissor(0, 1, &easu_scissor);
	command.bindPipeline(vk::PipelineBindPoint::eGraphics, m_easu_pipeline);

	const vk::DescriptorImageInfo easu_source_desc {
	    m_fsr_sampler, source->view, vk::ImageLayout::eShaderReadOnlyOptimal};
	vk::WriteDescriptorSet easu_write {};
	easu_write.dstBinding      = 0;
	easu_write.descriptorCount = 1;
	easu_write.descriptorType  = vk::DescriptorType::eCombinedImageSampler;
	easu_write.pImageInfo      = &easu_source_desc;
	command.pushDescriptorSetKHR(vk::PipelineBindPoint::eGraphics, m_easu_layout, 0, 1,
	                             &easu_write);

	const struct {
		float source_w;
		float source_h;
		float output_w;
		float output_h;
	} easu_params {
		static_cast<float>(source->image.extent.width),
		static_cast<float>(source->image.extent.height),
		static_cast<float>(game_rect.extent.width),
		static_cast<float>(game_rect.extent.height)
	};
	command.pushConstants(m_easu_layout, vk::ShaderStageFlagBits::eFragment, 0,
	                      sizeof(easu_params), &easu_params);
	command.draw(3, 1, 0, 0);
	command.endRendering();

	vk::ImageMemoryBarrier to_upscale_read {};
	to_upscale_read.sType               = vk::StructureType::eImageMemoryBarrier;
	to_upscale_read.srcAccessMask       = vk::AccessFlagBits::eColorAttachmentWrite;
	to_upscale_read.dstAccessMask       = vk::AccessFlagBits::eShaderRead;
	to_upscale_read.oldLayout           = vk::ImageLayout::eColorAttachmentOptimal;
	to_upscale_read.newLayout           = vk::ImageLayout::eShaderReadOnlyOptimal;
	to_upscale_read.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	to_upscale_read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	to_upscale_read.image               = slot.image.image;
	to_upscale_read.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
	to_upscale_read.subresourceRange.baseMipLevel   = 0;
	to_upscale_read.subresourceRange.levelCount     = 1;
	to_upscale_read.subresourceRange.baseArrayLayer = 0;
	to_upscale_read.subresourceRange.layerCount     = 1;
	command.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
	                        vk::PipelineStageFlagBits::eFragmentShader,
	                        vk::DependencyFlagBits::eByRegion, 0, nullptr, 0, nullptr, 1,
	                        &to_upscale_read);

	vk::RenderingAttachmentInfo rcas_attachment {};
	rcas_attachment.imageView   = m_image_views[m_image_index];
	rcas_attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
	rcas_attachment.loadOp      = (game_rect.extent == m_extent)
	                                  ? vk::AttachmentLoadOp::eDontCare
	                                  : vk::AttachmentLoadOp::eLoad;
	rcas_attachment.storeOp     = vk::AttachmentStoreOp::eStore;

	vk::RenderingInfo rcas_rendering {};
	rcas_rendering.renderArea.extent    = m_extent;
	rcas_rendering.layerCount           = 1;
	rcas_rendering.colorAttachmentCount = 1;
	rcas_rendering.pColorAttachments    = &rcas_attachment;
	command.beginRendering(&rcas_rendering);

	const vk::Viewport rcas_viewport {0.0f, 0.0f,
	                                  static_cast<float>(m_extent.width),
	                                  static_cast<float>(m_extent.height),
	                                  0.0f, 1.0f};
	command.setViewport(0, 1, &rcas_viewport);
	command.setScissor(0, 1, &game_rect);
	command.bindPipeline(vk::PipelineBindPoint::eGraphics, m_rcas_pipeline);

	const vk::DescriptorImageInfo rcas_source_desc {
	    m_fsr_sampler, slot.view, vk::ImageLayout::eShaderReadOnlyOptimal};
	vk::WriteDescriptorSet rcas_write {};
	rcas_write.dstBinding      = 0;
	rcas_write.descriptorCount = 1;
	rcas_write.descriptorType  = vk::DescriptorType::eCombinedImageSampler;
	rcas_write.pImageInfo      = &rcas_source_desc;
	command.pushDescriptorSetKHR(vk::PipelineBindPoint::eGraphics, m_rcas_layout, 0, 1,
	                             &rcas_write);

	const struct {
		int32_t x;
		int32_t y;
		int32_t width;
		int32_t height;
		float   sharpness;
	} rcas_params {
		game_rect.offset.x,
		game_rect.offset.y,
		static_cast<int32_t>(game_rect.extent.width),
		static_cast<int32_t>(game_rect.extent.height),
		m_upscale_mode.sharpness
	};
	command.pushConstants(m_rcas_layout, vk::ShaderStageFlagBits::eFragment, 0,
	                      sizeof(rcas_params), &rcas_params);
	command.draw(3, 1, 0, 0);
	command.endRendering();
}

void Swapchain::DrawRcasNative(vk::CommandBuffer command, Presenter::Frame* source,
                               const vk::Rect2D& game_rect) {
	auto& graphics = m_window.graphic_ctx;
	auto  device   = graphics.device;
	EnsureFsrPipelines();

	if (source->view == nullptr) {
		vk::ImageViewCreateInfo view_info {};
		view_info.image            = source->image.image;
		view_info.viewType         = vk::ImageViewType::e2D;
		view_info.format           = source->image.format;
		view_info.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
		RequireVulkanSuccess(device.createImageView(&view_info, nullptr, &source->view),
		                     "create video-out source image view for native RCAS");
	}

	vk::RenderingAttachmentInfo rcas_attachment {};
	rcas_attachment.imageView   = m_image_views[m_image_index];
	rcas_attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
	rcas_attachment.loadOp      = (game_rect.extent == m_extent)
	                                  ? vk::AttachmentLoadOp::eDontCare
	                                  : vk::AttachmentLoadOp::eLoad;
	rcas_attachment.storeOp     = vk::AttachmentStoreOp::eStore;

	vk::RenderingInfo rcas_rendering {};
	rcas_rendering.renderArea.extent    = m_extent;
	rcas_rendering.layerCount           = 1;
	rcas_rendering.colorAttachmentCount = 1;
	rcas_rendering.pColorAttachments    = &rcas_attachment;
	command.beginRendering(&rcas_rendering);

	const vk::Viewport rcas_viewport {0.0f, 0.0f,
	                                  static_cast<float>(m_extent.width),
	                                  static_cast<float>(m_extent.height),
	                                  0.0f, 1.0f};
	command.setViewport(0, 1, &rcas_viewport);
	command.setScissor(0, 1, &game_rect);
	command.bindPipeline(vk::PipelineBindPoint::eGraphics, m_rcas_pipeline);

	const vk::DescriptorImageInfo rcas_source_desc {
	    m_fsr_sampler, source->view, vk::ImageLayout::eShaderReadOnlyOptimal};
	vk::WriteDescriptorSet rcas_write {};
	rcas_write.dstBinding      = 0;
	rcas_write.descriptorCount = 1;
	rcas_write.descriptorType  = vk::DescriptorType::eCombinedImageSampler;
	rcas_write.pImageInfo      = &rcas_source_desc;
	command.pushDescriptorSetKHR(vk::PipelineBindPoint::eGraphics, m_rcas_layout, 0, 1,
	                             &rcas_write);

	const struct {
		int32_t x;
		int32_t y;
		int32_t width;
		int32_t height;
		float   sharpness;
	} rcas_params {
		game_rect.offset.x,
		game_rect.offset.y,
		static_cast<int32_t>(game_rect.extent.width),
		static_cast<int32_t>(game_rect.extent.height),
		m_upscale_mode.sharpness
	};
	command.pushConstants(m_rcas_layout, vk::ShaderStageFlagBits::eFragment, 0,
	                      sizeof(rcas_params), &rcas_params);
	command.draw(3, 1, 0, 0);
	command.endRendering();
}

void Swapchain::DrawCmaa2(vk::CommandBuffer command, Presenter::Frame* source,
                          const vk::Rect2D& game_rect) {
	auto& graphics = m_window.graphic_ctx;
	auto  device   = graphics.device;
	EnsureFsrPipelines();

	if (source->view == nullptr) {
		vk::ImageViewCreateInfo view_info {};
		view_info.image            = source->image.image;
		view_info.viewType         = vk::ImageViewType::e2D;
		view_info.format           = source->image.format;
		view_info.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
		RequireVulkanSuccess(device.createImageView(&view_info, nullptr, &source->view),
		                     "create video-out source image view for CMAA2");
	}

	vk::RenderingAttachmentInfo cmaa2_attachment {};
	cmaa2_attachment.imageView   = m_image_views[m_image_index];
	cmaa2_attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
	cmaa2_attachment.loadOp      = (game_rect.extent == m_extent)
	                                   ? vk::AttachmentLoadOp::eDontCare
	                                   : vk::AttachmentLoadOp::eLoad;
	cmaa2_attachment.storeOp     = vk::AttachmentStoreOp::eStore;

	vk::RenderingInfo cmaa2_rendering {};
	cmaa2_rendering.renderArea.extent    = m_extent;
	cmaa2_rendering.layerCount           = 1;
	cmaa2_rendering.colorAttachmentCount = 1;
	cmaa2_rendering.pColorAttachments    = &cmaa2_attachment;
	command.beginRendering(&cmaa2_rendering);

	const vk::Viewport cmaa2_viewport {0.0f, 0.0f,
	                                   static_cast<float>(m_extent.width),
	                                   static_cast<float>(m_extent.height),
	                                   0.0f, 1.0f};
	command.setViewport(0, 1, &cmaa2_viewport);
	command.setScissor(0, 1, &game_rect);
	command.bindPipeline(vk::PipelineBindPoint::eGraphics, m_cmaa2_pipeline);

	const vk::DescriptorImageInfo cmaa2_source_desc {
	    m_fsr_sampler, source->view, vk::ImageLayout::eShaderReadOnlyOptimal};
	vk::WriteDescriptorSet cmaa2_write {};
	cmaa2_write.dstBinding      = 0;
	cmaa2_write.descriptorCount = 1;
	cmaa2_write.descriptorType  = vk::DescriptorType::eCombinedImageSampler;
	cmaa2_write.pImageInfo      = &cmaa2_source_desc;
	command.pushDescriptorSetKHR(vk::PipelineBindPoint::eGraphics, m_cmaa2_layout, 0, 1,
	                             &cmaa2_write);

	const struct {
		int32_t x;
		int32_t y;
		int32_t width;
		int32_t height;
	} cmaa2_params {
		game_rect.offset.x,
		game_rect.offset.y,
		static_cast<int32_t>(game_rect.extent.width),
		static_cast<int32_t>(game_rect.extent.height)
	};
	command.pushConstants(m_cmaa2_layout, vk::ShaderStageFlagBits::eFragment, 0,
	                      sizeof(cmaa2_params), &cmaa2_params);
	command.draw(3, 1, 0, 0);
	command.endRendering();
}

void Swapchain::DrawLayer(vk::CommandBuffer command, const Presenter::Layer& layer,
                          const vk::Rect2D& rect) {
	auto device = m_window.graphic_ctx.device;
	if (m_overlay_pipeline == nullptr) {
		vk::SamplerCreateInfo sampler {};
		sampler.magFilter    = vk::Filter::eLinear;
		sampler.minFilter    = vk::Filter::eLinear;
		sampler.addressModeU = vk::SamplerAddressMode::eClampToEdge;
		sampler.addressModeV = vk::SamplerAddressMode::eClampToEdge;
		sampler.addressModeW = vk::SamplerAddressMode::eClampToEdge;
		RequireVulkanSuccess(device.createSampler(&sampler, nullptr, &m_overlay_sampler),
		                     "create video-out overlay sampler");
		const vk::DescriptorSetLayoutBinding binding {0, vk::DescriptorType::eCombinedImageSampler,
		                                              1, vk::ShaderStageFlagBits::eFragment};
		vk::DescriptorSetLayoutCreateInfo    descriptors {};
		descriptors.flags        = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR;
		descriptors.bindingCount = 1;
		descriptors.pBindings    = &binding;
		RequireVulkanSuccess(
		    device.createDescriptorSetLayout(&descriptors, nullptr, &m_overlay_descriptors),
		    "create video-out overlay descriptor layout");
		const vk::PushConstantRange alpha {vk::ShaderStageFlagBits::eFragment, 0, sizeof(uint32_t)};
		vk::PipelineLayoutCreateInfo layout {};
		layout.setLayoutCount         = 1;
		layout.pSetLayouts            = &m_overlay_descriptors;
		layout.pushConstantRangeCount = 1;
		layout.pPushConstantRanges    = &alpha;
		RequireVulkanSuccess(device.createPipelineLayout(&layout, nullptr, &m_overlay_layout),
		                     "create video-out overlay pipeline layout");
		const auto vertex   = CompileSPV(GPU_BLIT_FS_TRIANGLE_SPV, device);
		const auto fragment = CompileSPV(GPU_VIDEO_OUT_OVERLAY_SPV, device);
		std::array<vk::PipelineShaderStageCreateInfo, 2> stages {};
		stages[0].stage  = vk::ShaderStageFlagBits::eVertex;
		stages[0].module = vertex;
		stages[0].pName  = "main";
		stages[1].stage  = vk::ShaderStageFlagBits::eFragment;
		stages[1].module = fragment;
		stages[1].pName  = "main";
		vk::PipelineVertexInputStateCreateInfo   vertex_input {};
		vk::PipelineInputAssemblyStateCreateInfo assembly {};
		assembly.topology = vk::PrimitiveTopology::eTriangleList;
		vk::PipelineViewportStateCreateInfo viewport {};
		viewport.viewportCount = 1;
		viewport.scissorCount  = 1;
		vk::PipelineRasterizationStateCreateInfo rasterization {};
		rasterization.lineWidth = 1.0f;
		vk::PipelineMultisampleStateCreateInfo multisample {};
		multisample.rasterizationSamples = vk::SampleCountFlagBits::e1;
		vk::PipelineColorBlendAttachmentState attachment {};
		attachment.blendEnable         = VK_TRUE;
		attachment.srcColorBlendFactor = vk::BlendFactor::eOne;
		attachment.dstColorBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
		attachment.srcAlphaBlendFactor = vk::BlendFactor::eOne;
		attachment.dstAlphaBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
		attachment.colorWriteMask = vk::ColorComponentFlagBits::eR |
		                            vk::ColorComponentFlagBits::eG |
		                            vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
		vk::PipelineColorBlendStateCreateInfo blend {};
		blend.attachmentCount = 1;
		blend.pAttachments    = &attachment;
		const std::array dynamic_states {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
		vk::PipelineDynamicStateCreateInfo dynamic {};
		dynamic.dynamicStateCount = static_cast<uint32_t>(dynamic_states.size());
		dynamic.pDynamicStates    = dynamic_states.data();
		vk::PipelineRenderingCreateInfo rendering {};
		rendering.colorAttachmentCount    = 1;
		rendering.pColorAttachmentFormats = &m_format;
		vk::GraphicsPipelineCreateInfo create {};
		create.pNext               = &rendering;
		create.stageCount          = static_cast<uint32_t>(stages.size());
		create.pStages             = stages.data();
		create.pVertexInputState   = &vertex_input;
		create.pInputAssemblyState = &assembly;
		create.pViewportState      = &viewport;
		create.pRasterizationState = &rasterization;
		create.pMultisampleState   = &multisample;
		create.pColorBlendState    = &blend;
		create.pDynamicState       = &dynamic;
		create.layout              = m_overlay_layout;
		RequireVulkanSuccess(
		    MemoryTelemetry::Create(device, nullptr, create, m_overlay_pipeline),
		    "create video-out overlay pipeline");
		device.destroyShaderModule(fragment, nullptr);
		device.destroyShaderModule(vertex, nullptr);
	}
	auto& frame = *layer.frame;
	if (frame.view == nullptr) {
		vk::ImageViewCreateInfo view {};
		view.image            = frame.image.image;
		view.viewType         = vk::ImageViewType::e2D;
		view.format           = frame.image.format;
		view.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
		RequireVulkanSuccess(device.createImageView(&view, nullptr, &frame.view),
		                     "create video-out overlay image view");
	}
	const vk::DescriptorImageInfo image {m_overlay_sampler, frame.view,
	                                     vk::ImageLayout::eShaderReadOnlyOptimal};
	vk::WriteDescriptorSet        write {};
	write.dstBinding      = 0;
	write.descriptorCount = 1;
	write.descriptorType  = vk::DescriptorType::eCombinedImageSampler;
	write.pImageInfo      = &image;
	command.pushDescriptorSetKHR(vk::PipelineBindPoint::eGraphics, m_overlay_layout, 0, 1, &write);
	const uint32_t flags = (layer.premultiplied_alpha ? 1u : 0u) | (m_hdr_active ? 2u : 0u) |
	                       frame.source_flags | (layer.bus == 0 ? 16u : 0u);
	command.pushConstants(m_overlay_layout, vk::ShaderStageFlagBits::eFragment, 0,
	                      sizeof(flags), &flags);
	command.bindPipeline(vk::PipelineBindPoint::eGraphics, m_overlay_pipeline);
	vk::RenderingAttachmentInfo attachment {};
	attachment.imageView   = m_image_views[m_image_index];
	attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
	attachment.loadOp      = vk::AttachmentLoadOp::eLoad;
	attachment.storeOp     = vk::AttachmentStoreOp::eStore;
	vk::RenderingInfo rendering {};
	rendering.renderArea.extent    = m_extent;
	rendering.layerCount           = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments    = &attachment;
	command.beginRendering(&rendering);
	const vk::Viewport viewport {static_cast<float>(rect.offset.x),
	                             static_cast<float>(rect.offset.y),
	                             static_cast<float>(rect.extent.width),
	                             static_cast<float>(rect.extent.height),
	                             0.0f,
	                             1.0f};
	command.setViewport(0, 1, &viewport);
	command.setScissor(0, 1, &rect);
	command.draw(3, 1, 0, 0);
	command.endRendering();
}

void Swapchain::RecordPresentCommands(CommandBuffer& command, Presenter::Frame* source,
                                      const Presenter::Layer& overlay, bool draw_system_overlay) {
	command.InvalidateDynamicState();
	auto       vk_command      = command.Handle();
	const bool convert_source =
	    source != nullptr && VideoOutSourceNeedsDraw(source->source_flags, m_hdr_active);
	const auto* aspect_source = source != nullptr ? source : overlay.frame;
	const auto  game_rect     = !Config::StretchEnabled() && aspect_source != nullptr
	                               ? FitAspect(aspect_source->image.extent, m_extent)
	                               : vk::Rect2D {{0, 0}, m_extent};
#if defined(ANYPS5_KYTY)
	if (PresentWitness::Enabled()) {
		const auto source_extent = source == nullptr
		    ? vk::Extent2D {} : vk::Extent2D {source->image.extent.width, source->image.extent.height};
		m_pending_dimensions = {source_extent, m_window_extent, m_extent,
		                        source == nullptr ? vk::Rect2D {} : game_rect};
	}
#endif
	const bool  upscaled      = m_upscale_mode.fsr && source != nullptr && !convert_source &&
	                            (game_rect.extent.width > source->image.extent.width ||
	                             game_rect.extent.height > source->image.extent.height);
	const bool native_1_1 = source != nullptr && !convert_source &&
	                        game_rect.extent.width == source->image.extent.width &&
	                        game_rect.extent.height == source->image.extent.height;
	const bool native_rcas     = m_upscale_mode.rcas && native_1_1;
	const bool native_cmaa2    = m_upscale_mode.cmaa2 && native_1_1;
	const bool filter_source   = upscaled || native_rcas || native_cmaa2;
	const bool blit_source     = source != nullptr && !convert_source && !filter_source;
	const bool draw_overlay    = overlay.frame != nullptr;
	const bool draw_attachment =
	    convert_source || draw_overlay || draw_system_overlay || filter_source;
	if (blit_source) {
		source->Transit(vk_command, vk::ImageLayout::eTransferSrcOptimal,
		                vk::AccessFlagBits2::eTransferRead);
	}
	if (convert_source || filter_source) {
		source->Transit(vk_command, vk::ImageLayout::eShaderReadOnlyOptimal,
		                vk::AccessFlagBits2::eShaderRead);
	}
	if (draw_overlay) {
		overlay.frame->Transit(vk_command, vk::ImageLayout::eShaderReadOnlyOptimal,
		                       vk::AccessFlagBits2::eShaderRead);
	}

	vk::ImageMemoryBarrier to_transfer {};
	to_transfer.sType                           = vk::StructureType::eImageMemoryBarrier;
	to_transfer.dstAccessMask                   = vk::AccessFlagBits::eTransferWrite;
	to_transfer.oldLayout                       = vk::ImageLayout::eUndefined;
	to_transfer.newLayout                       = vk::ImageLayout::eTransferDstOptimal;
	to_transfer.srcQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
	to_transfer.dstQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
	to_transfer.image                           = m_images[m_image_index];
	to_transfer.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
	to_transfer.subresourceRange.baseMipLevel   = 0;
	to_transfer.subresourceRange.levelCount     = 1;
	to_transfer.subresourceRange.baseArrayLayer = 0;
	to_transfer.subresourceRange.layerCount     = 1;
	vk_command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
	                           vk::PipelineStageFlagBits::eTransfer, vk::DependencyFlags {}, 0,
	                           nullptr, 0, nullptr, 1, &to_transfer);

	if (source == nullptr || game_rect.extent != m_extent) {
		vk::ClearColorValue black {};
		if (source == nullptr && overlay.frame == nullptr) black.float32[3] = 1.0f;
		vk_command.clearColorImage(m_images[m_image_index], vk::ImageLayout::eTransferDstOptimal,
		                           &black, 1, &to_transfer.subresourceRange);
		if (blit_source) {
			vk::ImageMemoryBarrier after_clear = to_transfer;
			after_clear.srcAccessMask          = vk::AccessFlagBits::eTransferWrite;
			after_clear.oldLayout              = vk::ImageLayout::eTransferDstOptimal;
			vk_command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
			                           vk::PipelineStageFlagBits::eTransfer,
			                           vk::DependencyFlags {}, 0, nullptr, 0, nullptr, 1,
			                           &after_clear);
		}
	}
	if (blit_source) {
		vk::ImageBlit region {};
		region.srcSubresource.aspectMask     = vk::ImageAspectFlagBits::eColor;
		region.srcSubresource.mipLevel       = 0;
		region.srcSubresource.baseArrayLayer = 0;
		region.srcSubresource.layerCount     = 1;
		region.srcOffsets[1].x               = static_cast<int>(source->image.extent.width);
		region.srcOffsets[1].y               = static_cast<int>(source->image.extent.height);
		region.srcOffsets[1].z               = 1;
		region.dstSubresource.aspectMask     = vk::ImageAspectFlagBits::eColor;
		region.dstSubresource.mipLevel       = 0;
		region.dstSubresource.baseArrayLayer = 0;
		region.dstSubresource.layerCount     = 1;
		region.dstOffsets[0].x = game_rect.offset.x;
		region.dstOffsets[0].y = game_rect.offset.y;
		region.dstOffsets[1].x = game_rect.offset.x + static_cast<int>(game_rect.extent.width);
		region.dstOffsets[1].y = game_rect.offset.y + static_cast<int>(game_rect.extent.height);
		region.dstOffsets[1].z               = 1;
		vk_command.blitImage(source->image.image, vk::ImageLayout::eTransferSrcOptimal,
		                     m_images[m_image_index], vk::ImageLayout::eTransferDstOptimal, 1,
		                     &region, vk::Filter::eLinear);
	}

	vk::ImageMemoryBarrier to_present {};
	to_present.sType               = vk::StructureType::eImageMemoryBarrier;
	to_present.srcAccessMask       = vk::AccessFlagBits::eTransferWrite;
	to_present.dstAccessMask       = draw_attachment ? vk::AccessFlagBits::eColorAttachmentRead |
	                                                       vk::AccessFlagBits::eColorAttachmentWrite
	                                                 : vk::AccessFlagBits::eMemoryRead;
	to_present.oldLayout           = vk::ImageLayout::eTransferDstOptimal;
	to_present.newLayout           = draw_attachment ? vk::ImageLayout::eColorAttachmentOptimal
	                                                 : vk::ImageLayout::ePresentSrcKHR;
	to_present.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	to_present.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	to_present.image               = m_images[m_image_index];
	to_present.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
	to_present.subresourceRange.baseMipLevel   = 0;
	to_present.subresourceRange.levelCount     = 1;
	to_present.subresourceRange.baseArrayLayer = 0;
	to_present.subresourceRange.layerCount     = 1;
	vk_command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
	                           draw_attachment ? vk::PipelineStageFlagBits::eColorAttachmentOutput
	                                           : vk::PipelineStageFlagBits::eAllCommands,
	                           vk::DependencyFlagBits::eByRegion, 0, nullptr, 0, nullptr, 1,
	                           &to_present);
	if (draw_attachment) {
		to_present.srcAccessMask      = vk::AccessFlagBits::eColorAttachmentWrite;
		to_present.oldLayout          = vk::ImageLayout::eColorAttachmentOptimal;
		const auto attachment_barrier = [&] {
			vk_command.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
			                           vk::PipelineStageFlagBits::eColorAttachmentOutput,
			                           vk::DependencyFlagBits::eByRegion, 0, nullptr, 0, nullptr, 1,
			                           &to_present);
		};
		if (upscaled) {
			DrawFsr(vk_command.Direct(), source, game_rect);
			if (draw_overlay || draw_system_overlay) {
				attachment_barrier();
			}
		} else if (native_rcas) {
			DrawRcasNative(vk_command.Direct(), source, game_rect);
			if (draw_overlay || draw_system_overlay) {
				attachment_barrier();
			}
		} else if (native_cmaa2) {
			DrawCmaa2(vk_command.Direct(), source, game_rect);
			if (draw_overlay || draw_system_overlay) {
				attachment_barrier();
			}
		}
		if (convert_source) {
			DrawLayer(vk_command.Direct(), {source, 0, false}, game_rect);
			if (draw_overlay || draw_system_overlay) {
				attachment_barrier();
			}
		}
		if (draw_overlay) {
			DrawLayer(vk_command.Direct(), overlay, game_rect);
			if (draw_system_overlay) {
				attachment_barrier();
			}
		}
		if (draw_system_overlay) {
			m_system_overlay->Record(vk_command.Direct(), m_image_views[m_image_index]);
		}
		to_present.dstAccessMask = vk::AccessFlagBits::eMemoryRead;
		to_present.newLayout     = vk::ImageLayout::ePresentSrcKHR;
		vk_command.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
		                           vk::PipelineStageFlagBits::eAllCommands,
		                           vk::DependencyFlagBits::eByRegion, 0, nullptr, 0, nullptr, 1,
		                           &to_present);
	}
}

uint64_t Swapchain::Submit(CommandScheduler& scheduler) {
	SubmitInfo submit;
	submit.AddWait(m_image_acquired[m_frame_index], 1, vk::PipelineStageFlagBits::eTransfer);
	submit.AddSignal(m_render_complete[m_image_index]);
	const auto tick                       = scheduler.Submit(submit);
	m_image_acquired_ticks[m_frame_index] = tick;
	if (m_first_present == m_image_index && m_retire_tick == 0) m_retire_tick = tick;
	return tick;
}

[[gnu::noinline]] static void NotePresentGap() {
	static const bool logged_stalls = std::getenv("KYTY_PIPELINE_STALL_LOG_MS") != nullptr;
	if (!logged_stalls) {
		return;
	}
	using Clock = std::chrono::steady_clock;
	static Clock::time_point last;
	static Clock::time_point logged;
	static uint64_t          frames = 0, over_50 = 0, over_250 = 0, over_1000 = 0;
	static double            lost = 0.0, worst = 0.0;
	const auto               now = Clock::now();
	if (last != Clock::time_point {}) {
		const double ms = std::chrono::duration<double, std::milli>(now - last).count();
		frames++;
		if (ms > 50.0) {
			over_50++;
			lost += ms - 50.0;
		}
		over_250 += ms > 250.0 ? 1u : 0u;
		over_1000 += ms > 1000.0 ? 1u : 0u;
		worst = std::max(worst, ms);
		if (ms > 250.0) {
			Log::WriteToConsoleAndLog(fmt::format("[kyty-frames] gap {:.0f} ms @{}\n", ms,
			                                      now.time_since_epoch().count()));
		}
	} else {
		logged = now;
	}
	last = now;
	if (now - logged >= std::chrono::seconds(10)) {
		logged = now;
		Log::WriteToConsoleAndLog(fmt::format("[kyty-frames] presents {} over 50 ms {} (lost {:.3f} s) over 250 ms {} "
		                                      "over 1 s {} worst {:.0f} ms\n",
		                                      frames, over_50, lost / 1000.0, over_250, over_1000, worst));
	}
}

Swapchain::Status Swapchain::Present(bool repeat, const PresentWitness& witness) {
	const auto         ready = m_render_complete[m_image_index];
	vk::PresentInfoKHR present {};
	present.sType              = vk::StructureType::ePresentInfoKHR;
	present.swapchainCount     = 1;
	present.pSwapchains        = &m_handle;
	present.pImageIndices      = &m_image_index;
	present.pWaitSemaphores    = &ready;
	present.waitSemaphoreCount = 1;

	vk::SwapchainPresentFenceInfoKHR fence_info {};
	if (!m_present_fences.empty()) {
		const auto& fence = m_present_fences[m_frame_index];
		RequireVulkanSuccess(m_window.graphic_ctx.device.resetFences(1, &fence), "reset presentation fence");
		fence_info.swapchainCount = 1;
		fence_info.pFences = &fence;
		present.pNext = &fence_info;
	}
	vk::Result result;
	{
		Common::LockGuard lock(m_window.graphic_ctx.queue_mutex);
		result = m_window.graphic_ctx.queue.presentKHR(&present);
	}
	switch (result) {
		case vk::Result::eSuccess: break;
		case vk::Result::eSuboptimalKHR:
			m_suboptimal = true;
			break;
		case vk::Result::eErrorOutOfDateKHR:
			witness.Mark("retry_outdated");
			LOGF("vkQueuePresentKHR returned vk::Result::eErrorOutOfDateKHR\n");
			return Status::Recreate;
		case vk::Result::eErrorSurfaceLostKHR:
			witness.Mark("retry_surface");
			LOGF("vkQueuePresentKHR returned vk::Result::eErrorSurfaceLostKHR\n");
			return Status::SurfaceLost;
		default:
			witness.Mark("fatal_present");
			GpuBreadcrumbs::ReportDeviceLost(m_window.graphic_ctx, result, "vkQueuePresentKHR", "presentation", m_image_acquired_ticks[m_frame_index]);
			EXIT("vkQueuePresentKHR failed: %s\n", vk::to_string(result).c_str());
	}
	witness.Mark(witness.blank ? "blank" : (result == vk::Result::eSuboptimalKHR ? "suboptimal" : "ok"));
#if defined(ANYPS5_KYTY)
	if (m_pending_dimensions.swapchain.width != 0 && m_pending_dimensions != m_reported_dimensions) {
		const auto& dims = m_pending_dimensions;
		const auto qpc_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
		    std::chrono::steady_clock::now().time_since_epoch()).count();
		std::fprintf(stderr, "[kyty-present-dimensions] qpc_ns=%lld source=%ux%u sdl_drawable=%ux%u swapchain=%ux%u "
		             "visible=%d,%d,%u,%u\n",
		             static_cast<long long>(qpc_ns), dims.source.width, dims.source.height,
		             dims.drawable.width, dims.drawable.height, dims.swapchain.width, dims.swapchain.height,
		             dims.visible.offset.x, dims.visible.offset.y, dims.visible.extent.width, dims.visible.extent.height);
		m_reported_dimensions = dims;
	}
#endif
	if (!repeat) {
		NotePresentGap();
	}
	if (!m_retired.empty() && !m_first_present) m_first_present = m_image_index;
	m_frame_index = (m_frame_index + 1u) % static_cast<uint32_t>(m_images.size());
	return Status::Success;
}

Presenter::Presenter(WindowContext& window): m_impl(std::make_unique<Impl>(window)) {}

Presenter::~Presenter() = default;

#if defined(ANYPS5_KYTY)
void Presenter::AttachSurface() {
	std::lock_guard lock(m_impl->present_mutex);
	EXIT_IF(m_impl->window.surface == nullptr || m_impl->swapchain.ImageCount() != 0);
	m_impl->swapchain.Create();
	m_impl->frames.Initialize(m_impl->swapchain.ImageCount(), m_impl->swapchain.Format());
}
#endif

Presenter::Frame& Presenter::PrepareFrame(CommandBuffer& buffer, const ImageInfo& info,
                                          uint64_t video_out_format, bool headset) {
	KYTY_PROFILER_FUNCTION();
	EXIT_IF(buffer.IsInvalid());
	auto frame_format = info.pixel_format;
	switch (frame_format) {
		case vk::Format::eR8G8B8A8Srgb: frame_format = vk::Format::eR8G8B8A8Unorm; break;
		case vk::Format::eB8G8R8A8Srgb: frame_format = vk::Format::eB8G8R8A8Unorm; break;
		default: break;
	}
	auto* frame = m_impl->frames.Acquire({info.extent.width, info.extent.height}, frame_format);
	frame->source_flags = VideoOutSourceFlags(video_out_format);
	frame->blank        = false;
	Common::LockGuard render_lock(m_impl->renderer.GetMutex());
	vk::ImageCopy     copy {};
	auto&             image = m_impl->ResolveSurface(info, copy);
	if (image.backing.format == vk::Format::eUndefined) {
		EXIT("unsupported presentation source, image=%p\n", static_cast<const void*>(&image));
	}
	frame->Configure(m_impl->window.graphic_ctx, {copy.extent.width, copy.extent.height}, frame_format);
	frame->CopyFrom(buffer, image, copy);
	if (headset) {
		frame->Transit(buffer.Handle(), vk::ImageLayout::eTransferSrcOptimal,
		               vk::AccessFlagBits2::eTransferRead);
		Vr::OpenXrQueueEyeSource(buffer, frame->image);
	}
	return *frame;
}

Presenter::Frame& Presenter::PrepareBlankFrame(uint32_t width, uint32_t height, bool opaque,
                                               CommandBuffer* producer) {
	KYTY_PROFILER_FUNCTION();
	auto              format = m_impl->frames.GetFormat();
	auto*             frame  = m_impl->frames.Acquire({width, height}, format);
	frame->source_flags = 0;
	frame->blank        = true;
	frame->Configure(m_impl->window.graphic_ctx, {width, height}, format);
	vk::ClearColorValue clear {};
	clear.float32[3] = opaque ? 1.0f : 0.0f;
	if (producer != nullptr) {
		EXIT_IF(producer->IsInvalid());
		frame->Clear(*producer, clear);
	} else {
		std::lock_guard lock(m_impl->present_mutex);
		auto& command = m_impl->present_scheduler.BeginCommand();
		frame->Clear(command, clear);
		frame->present_tick = m_impl->present_scheduler.Submit();
	}
	return *frame;
}

bool Presenter::PresentLastFrame() {
	std::lock_guard lock(m_impl->present_mutex);
	if (m_impl->layers[0].frame == nullptr && m_impl->layers[1].frame == nullptr) {
		return false;
	}
	m_impl->Present();
	return true;
}

bool Presenter::PresentRepeat(bool (*flip_ready)(void*), void* context) {
	std::unique_lock lock(m_impl->present_mutex, std::try_to_lock);
	return lock.owns_lock() && !flip_ready(context) && m_impl->Present(flip_ready, context);
}

bool Presenter::IsHdrSupported() const noexcept {
	return m_impl->swapchain.IsHdrSupported();
}

bool Presenter::NeedsSystemOverlayRefresh() const noexcept {
	const auto visual = GetSystemOverlayVisualState();
	return visual.active ||
	       visual.revision != m_impl->presented_overlay_revision.load(std::memory_order_acquire);
}

RenderContext& Presenter::Renderer() const noexcept {
	return m_impl->renderer;
}

void Presenter::Present(Frame& frame) {
	const Layer layer {&frame, 0, false};
	Present(std::span(&layer, 1));
}

bool Presenter::Present(std::span<const Layer> layers, uint64_t frame_number) {
	std::lock_guard lock(m_impl->present_mutex);
	for (const auto& layer: layers) {
		EXIT_IF(layer.bus < 0 || layer.bus >= static_cast<int>(m_impl->layers.size()));
		auto& previous = m_impl->layers[layer.bus];
		if (previous.frame != nullptr) {
			m_impl->frames.Release(previous.frame);
		}
		previous = layer;
	}
	return m_impl->Present(nullptr, nullptr, frame_number);
}

void Presenter::ClearLayer(int bus) {
	if (static_cast<size_t>(bus) >= m_impl->layers.size()) {
		return;
	}
	std::lock_guard lock(m_impl->present_mutex);
	auto& layer = m_impl->layers[bus];
	if (layer.frame != nullptr) {
		m_impl->frames.Release(layer.frame);
		layer = {};
	}
}

bool Presenter::Impl::Present(bool (*flip_ready)(void*), void* context, uint64_t frame_number) {
	const bool repeat = flip_ready != nullptr;
	KYTY_PROFILER_FUNCTION();
	using Common::DebugCounters::Counter;
	using Common::DebugCounters::ScopedTimer;
	ScopedTimer present_time(Counter::PresentNs);

	const auto overlay_visual = GetSystemOverlayVisualState();
	const auto* main_frame = layers[0].frame;
	const bool hdr_changed = main_frame != nullptr && !main_frame->blank &&
	                         swapchain.SetHdr((main_frame->source_flags & 4u) != 0);
	const PresentWitness witness {repeat ? 0 : frame_number, main_frame == nullptr || main_frame->blank};
	const auto extent = swapchain.CheckExtent();
	if (extent == Swapchain::Status::Busy) {
		witness.Mark("drop_busy");
		return false;
	}
	if (recovery == Swapchain::Status::Success && (hdr_changed || extent == Swapchain::Status::Recreate || swapchain.Suboptimal())) {
		recovery = Swapchain::Status::Recreate;
	}
	for (uint32_t attempt = 0; attempt < 2; attempt++) {
		if (recovery != Swapchain::Status::Success && !RecoverSwapchain(repeat)) {
			witness.Mark("drop_recovery");
			return false;
		}
		if (swapchain.ImageCount() == 0 || (repeat && flip_ready(context))) {
			witness.Mark("drop_no_image");
			return false;
		}
		auto status = [&] {
			ScopedTimer acquire_time(Counter::PresentAcquireNs);
			return swapchain.AcquireNextImage(present_scheduler, repeat, witness);
		}();
		if (status != Swapchain::Status::Success) {
			if (status == Swapchain::Status::Busy) {
				witness.Mark("drop_acquire");
				return false;
			}
			witness.Mark(status == Swapchain::Status::SurfaceLost ? "retry_acquire_surface" : "retry_acquire");
			recovery = status;
			if (repeat) return false;
			continue;
		}
		auto&      command = present_scheduler.BeginCommand();
		const bool draw_system_overlay = [&] {
			ScopedTimer overlay_time(Counter::OverlayNs);
			return (overlay_visual.active || PerformanceOverlayEnabled()
#if !defined(ANYPS5_KYTY)
			        || ManifestProgressVisible()
#endif
			        ) &&
			       swapchain.PrepareSystemOverlay();
		}();
		swapchain.RecordPresentCommands(command, layers[0].frame, layers[1],
		                                draw_system_overlay);
		const bool capturing = frame_number != 0 && swapchain.RecordCapture(command, frame_number);
		const auto tick = swapchain.Submit(present_scheduler);
		for (const auto& layer: layers) {
			if (layer.frame != nullptr) {
				layer.frame->present_tick = tick;
			}
		}
		status = swapchain.Present(repeat, witness);
		if (capturing) swapchain.FinishCapture(present_scheduler, tick, frame_number, status == Swapchain::Status::Success);
		if (status != Swapchain::Status::Success) {
			recovery = status;
			if (repeat) return false;
			continue;
		}

		presented_overlay_revision.store(overlay_visual.revision, std::memory_order_release);
		if (!repeat) {
			window.loop.presented_frames.fetch_add(1, std::memory_order_relaxed);
		}
		return true;
	}
	witness.Mark("drop_exhausted");
	LOGF("Vulkan presentation retry exhausted; dropping frame\n");
	Common::DebugCounters::Add(Common::DebugCounters::Counter::DroppedPresents);
	return false;
}

void Presenter::Discard(Frame& frame) {
	m_impl->frames.Release(&frame);
}

WindowContext::WindowContext() = default;

}
