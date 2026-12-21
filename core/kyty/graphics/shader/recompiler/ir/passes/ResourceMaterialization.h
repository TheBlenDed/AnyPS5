#ifndef EMULATOR_INCLUDE_EMULATOR_GRAPHICS_SHADER_RECOMPILER_RESOURCEMATERIALIZATION_H_
#define EMULATOR_INCLUDE_EMULATOR_GRAPHICS_SHADER_RECOMPILER_RESOURCEMATERIALIZATION_H_

#include "graphics/shader/recompiler/ir/passes/SrtWalker.h"

#include <array>
#include <optional>
#include <span>
#include <utility>

#if defined(ANYPS5_KYTY)
#include <functional>
#include <optional>
#include <string>
#endif

namespace Libs::Graphics::ShaderRecompiler::IR {

inline constexpr size_t StableSrtWords = 4096u;

struct ResourceSpecialization {
	struct Buffer {
		uint32_t               packed_stride                   = 0;
		Prospero::BufferFormat descriptor_format               = Prospero::BufferFormat::kInvalid;
		uint32_t               descriptor_swizzle              = DstSel(4, 5, 6, 7);
		bool                   zero_stride_oob                 = false;
		bool                   scalar_empty                    = false;
		uint32_t               indirect_root                   = BufferResource::NoIndirectBuffer;
		uint32_t               indirect_mapping_offset         = 0;
		uint32_t               indirect_search_iterations      = 0;
		uint32_t               indirect_group_offset           = UINT32_MAX;
		bool                   operator==(const Buffer&) const = default;
	};

	struct Image {
		Prospero::TextureNumericClass numeric_class = Prospero::TextureNumericClass::Unsupported;
		Decoder::ImageDimension       dimension     = Decoder::ImageDimension::Unknown;
		uint32_t                      mip_count     = 1;
		Prospero::BufferFormat        conversion_format          = Prospero::BufferFormat::kInvalid;
		uint32_t                      shader_swizzle             = ShaderImageIdentitySwizzle;
		Prospero::BufferFormat        srgb_decode                = Prospero::BufferFormat::kInvalid;
		uint32_t                      indirect_root              = ImageResource::NoIndirectImage;
		uint32_t                      indirect_mapping_offset    = 0;
		uint32_t                      indirect_search_iterations = 0;
		uint32_t                      table                      = ImageResource::NoImageTable;
		uint32_t                      table_capacity             = 0;
		uint32_t                      table_mapping_offset       = 0;
		uint32_t                      table_entry_mask           = 0;
		bool                          cube                       = false;
		bool                          skip_degamma               = false;
		bool                          fmask                      = false;
		bool                          heap                       = false;
		bool                          operator==(const Image&) const = default;
	};

	struct Sampler {
		uint32_t indirect_root = SamplerResource::NoIndirectSampler;
		uint32_t indirect_mapping_offset = 0;
		uint32_t indirect_search_iterations = 0;
		bool operator==(const Sampler&) const = default;
	};

	std::vector<Buffer> buffers;
	std::vector<Image>  images;
	std::vector<Sampler> samplers;

	bool operator==(const ResourceSpecialization&) const = default;
};

ResourcePlan ExtractResourcePlan(const Program& program);

struct EncodeFailure {
	enum class Reason : uint8_t { None, ValueType, UnknownInstruction, PhiBlock };

	Reason      reason         = Reason::None;
	uint32_t    type           = 0;
	bool        in_instruction = false;
	ValueOpcode opcode         = ValueOpcode::Void;

	[[nodiscard]] bool Failed() const { return reason != Reason::None; }
};

bool SaveResourcePlan(const ResourcePlan& plan, std::vector<uint8_t>& bytes, EncodeFailure& failure);
bool DecodeResourcePlan(std::span<const uint8_t> bytes, ResourcePlan& plan);
bool LoadResourcePlan(std::span<const uint8_t> bytes, ResourcePlan& plan);

void SetComputeIndirectFloors(size_t keys, size_t images);
void ConfigureRecompiler();
void     SetRuntimeImageTableLimit(uint32_t descriptors);
uint32_t RuntimeImageTableLimit();
void NormalizeComputeTableMappings(ResourceSpecialization& shape, ResourceSnapshot* snapshot = nullptr);
void OrderDenseCandidates(ResourceSpecialization& specialization);

bool HasIndirectBuffers(const ResourcePlan& program);
bool HasIndirectSamplers(const ResourcePlan& program);
bool IndirectBufferMaterializationFailed();
bool IndirectSamplerMaterializationFailed();
bool GenericSamplerMaterializationFailed();
bool MaterializeResources(const ResourcePlan& program, const SrtRuntime& runtime,
                          ResourceSnapshot& snapshot, ResourceSpecialization& specialization);
bool MaterializeFallbackResources(const ResourcePlan& program, const SrtRuntime& runtime,
                                  ResourceSnapshot& snapshot, ResourceSpecialization& specialization,
                                  std::span<const ResourceSpecialization* const> known = {});

bool GenericGraphicsShape(const ResourcePlan& plan, ResourceSpecialization& shape, const char** refusal = nullptr);
bool MaterializeGenericGraphics(const ResourcePlan& plan, const SrtRuntime& runtime, ResourceSnapshot& snapshot,
                                ResourceSpecialization& live, const ResourceSpecialization& generic);
[[nodiscard]] std::string TakeGenericGraphicsRefusal();
bool BindGenericGraphics(const ResourcePlan& plan, ResourceSnapshot& snapshot,
                         const ResourceSpecialization& live, const ResourceSpecialization& generic);

bool ReadsStrideAtRunTime(const ResourcePlan& program, uint32_t index,
                          const ResourceSpecialization::Buffer& buffer);
void ReadStridesAtRunTime(const ResourcePlan& program, ResourceSpecialization& specialization);
void ReadComputeBufferAddressesAtRunTime(const ResourcePlan& program, ResourceSpecialization& specialization);
void ReadComputeImagesAtRunTime(const ResourcePlan& plan, ResourceSpecialization& specialization,
                                uint32_t call_words = 0);
void ReadComputeMipCountsAtRunTime(const ResourcePlan& plan, ResourceSpecialization& specialization);
void NormalizeComputeRecipe(const ResourcePlan& plan, ResourceSpecialization& specialization, uint32_t call_words = 0);
void AddComputeSelectionForms(const ResourcePlan& plan, ResourceSpecialization& specialization, uint32_t call_words = 0);
void PadComputeSelections(const ResourcePlan& plan, ResourceSpecialization& specialization);
[[nodiscard]] uint32_t RuntimeStrideData(const ShaderBufferResource& descriptor);
struct BufferReachDispatch {
	std::array<uint32_t, 3> groups {};
	std::array<uint32_t, 3> threads {};
};
[[nodiscard]] std::optional<std::pair<uint64_t, uint64_t>> BufferReachBytes(std::span<const BufferReachTerm> reach, uint64_t stride,
                                                                           const BufferReachDispatch& dispatch,
                                                                           std::span<const uint32_t> user_data,
                                                                           uint32_t user_data_base);
uint32_t FormattedReadComponents(const ResourcePlan& program, uint32_t index);
enum class FormattedBufferDefect : uint8_t { None, UndecodableFormat, ReservedDstSel };
[[nodiscard]] FormattedBufferDefect FindFormattedBufferDefect(const ResourcePlan* plan, const BufferResource& resource,
                                                               uint32_t index, const ShaderBufferResource& descriptor);
#if defined(ANYPS5_KYTY)
bool SharesEmptyBuffers();
void ShareNullBufferVariants(const ResourcePlan& program, ResourceSpecialization& specialization,
                             bool runtime_stride);
std::optional<uint32_t> EmptyBufferReadBits(const ResourceSpecialization::Buffer& buffer, uint32_t component);
bool SpecializedBuffersValid(const ResourceSpecialization& specialization, bool compute);
bool EmptyBufferServes(const ResourcePlan& program, const ResourceSnapshot& snapshot, uint32_t index,
                       const ResourceSpecialization::Buffer& requested,
                       const ResourceSpecialization::Buffer& candidate);
bool EmptyBuffersServe(const ResourcePlan& program, const ResourceSnapshot& snapshot,
                       const ResourceSpecialization& requested, const ResourceSpecialization& candidate);
bool SharesModuleCode(const ResourcePlan& program, const ResourceSnapshot& snapshot,
                      const ResourceSpecialization& requested, const ResourceSpecialization& candidate);
bool PopulatedBuffersCoverEmptySpecialization(const ResourcePlan& program, const ResourceSpecialization& empty,
                                              const ResourceSpecialization& populated);
bool SameModuleCode(const ResourcePlan& program, const ResourceSpecialization& requested,
                    const ResourceSpecialization& candidate);
bool GenericComputeVariants();
struct ServeRefusal {
	enum class Step : uint8_t {
		None,
		Disabled,
		Calls,
		NoCandidate,
		PushLayout,
		PipelineNotReady,
		ResourceCount,
		Buffer,
		Sampler,
		ImageView,
		ImageAddressing,
		TableConversion,
		HeapKinds,
		HeapUnavailable,
		SameAddressing,
		TableView,
		TableViewCount,
		UnstableLayout,
		RootShapes,
		Layout,
		Placement,
		Rematerialize,
	};
	Step     step    = Step::None;
	uint32_t index   = UINT32_MAX;
	bool     rebound = false;
};
void ClearServeRefusal();
void NoteServeRefusal(ServeRefusal::Step step);
[[nodiscard]] ServeRefusal ClosestServeRefusal();
[[nodiscard]] const char*  ServeRefusalName(ServeRefusal::Step step);
bool AlignResources(const ResourcePlan& program, const ResourceSnapshot& snapshot,
                    const ResourceSpecialization& specialization, const ResourceSpecialization& target,
                    ResourceSnapshot* aligned);
bool CanRebindComputeImages(const ResourcePlan& program, const ResourceSpecialization& specialization,
                            const ResourceSpecialization& target, const ResourceSnapshot* snapshot = nullptr);
bool RebindComputeImages(const ResourcePlan& program, const SrtRuntime& runtime, const ResourceSnapshot& snapshot,
                         const ResourceSpecialization& specialization, const ResourceSpecialization& target,
                         ResourceSnapshot& aligned);
struct ComputeVariantCandidate {
	const ResourceSpecialization* specialization = nullptr;
	bool                          usable         = false;
};
struct ComputeServeChoice {
	size_t       index = SIZE_MAX;
	ServeRefusal align;
	ServeRefusal rebind;
};
size_t FindComputeVariant(const ResourcePlan& program, std::span<const ComputeVariantCandidate> candidates, size_t served,
                          ResourceSnapshot& resources, const ResourceSpecialization& specialization, bool rematerialize,
                          const SrtRuntime* runtime, const std::function<bool(size_t)>& ready);
ComputeServeChoice ChooseComputeVariant(const ResourcePlan& program, std::span<const ComputeVariantCandidate> candidates,
                                        size_t served, ResourceSnapshot& resources,
                                        const ResourceSpecialization& specialization, const SrtRuntime& runtime,
                                        const std::function<bool(size_t)>& ready);
struct ComputeModuleState {
	const ResourceSpecialization* specialization = nullptr;
	bool                          built          = true;
	bool                          shared         = false;
	uint32_t                      push_start     = 0;
	uint32_t                      data_dwords    = 0;
	bool                          pipeline_ready = true;
};
struct ComputeModuleProbe {
	std::function<bool(size_t)> built;
	std::function<bool(size_t)> pipeline_ready;
};
size_t FindReadyComputeModule(const ResourcePlan& program, std::span<const ComputeModuleState> modules, size_t exact,
                              size_t served, bool calls, ResourceSnapshot& resources,
                              const ResourceSpecialization& specialization, uint32_t push_data_cursor,
                              bool rematerialize, const SrtRuntime* runtime, const ComputeModuleProbe* probe = nullptr);
ComputeServeChoice ServeComputeDispatch(const ResourcePlan& program, std::span<const ComputeModuleState> modules,
                                        size_t exact, size_t served, bool calls, ResourceSnapshot& resources,
                                        const ResourceSpecialization& specialization, const SrtRuntime& runtime,
                                        uint32_t push_data_cursor, const ComputeModuleProbe* probe = nullptr);
bool NeedsComputeFallback(const ResourcePlan& program, const ResourceSpecialization& specialization);
bool ComputeFallbackFirst(const ResourcePlan& program, const ResourceSpecialization& specialization);
std::vector<uint32_t> GenericHeapKinds(const ImageResource& image);
bool ComputeHeapImage(const ResourcePlan& plan, uint32_t index);
bool ComputeBankImage(const ResourcePlan& plan, uint32_t index);
bool ComputeImageViewHeapable(const ResourcePlan& plan, uint32_t index, const ResourceSpecialization::Image& view);
std::vector<uint8_t> ComputeDataImages(const ResourcePlan& plan, const ResourceSpecialization& specialization);
bool WriteSnapshotWords(const Bindings& layout, std::span<const BufferResource> buffers, const ResourceSnapshot& snapshot,
                        std::span<uint32_t> shader_data);

struct RuntimeTableRange {
	uint32_t root  = 0;
	uint32_t table = 0;
	uint32_t base  = 0;
	uint32_t count = 0;
	bool     first = false;
};
uint32_t RuntimeTableRanges(std::span<const ImageResource> images, const ResourceSnapshot& snapshot,
                            std::vector<RuntimeTableRange>& ranges);
bool WidenSpecialization(const ResourcePlan& program, const ResourceSnapshot& snapshot,
                         const ResourceSpecialization&                       specialization,
                         std::span<const ResourceSpecialization* const>      known,
                         ResourceSpecialization&                             widened);
#endif
bool SpecializeDirectResources(const ResourcePlan& program, ResourceSnapshot& snapshot,
                               ResourceSpecialization& specialization);
bool MaterializeDirectResources(const ResourcePlan& program, const SrtRuntime& runtime,
                                ResourceSnapshot& snapshot, ResourceSpecialization& specialization);

bool ImageTableSlotCompatible(const ImageResource& root, const DescriptorValue& descriptor);

DescriptorValue RuntimeSamplerCandidate(const SamplerResource& sampler);
uint64_t ApplyResourceSpecialization(Program& program, const ResourceSpecialization& specialization,
                                 uint32_t sampler_limit = UINT32_MAX);

bool ResourceSpecializationFits(const Program& program, const ResourceSpecialization& specialization);
bool ResourceSpecializationFits(const ShaderInfo& info, const ResourceSpecialization& specialization);

bool     ImageDescriptorIsNull(const DescriptorValue& descriptor);
bool     BoundedTableDropsImage(const ImageResource& root, const DescriptorValue& descriptor);
uint32_t ImageHeapKind(const ImageResource& root, DescriptorValue& value);
uint32_t ComputeHeapKind(const ImageResource& root, DescriptorValue& value);
void     SetHostSrgbViews(bool r8, bool r8g8);
ImageResource ImageTableHeapProfile(const ImageResource& root, bool skip_degamma);
uint32_t ImageTableHeapKind(const ImageResource& profile, DescriptorValue& value);
bool ImageTableHeapExemplar(const ImageResource& profile, const DescriptorValue& value);
ImageResource ImageTableHeapResource(const ImageResource& profile, const DescriptorValue& value);
ImageResource ImageHeapResource(const ImageResource& root, uint32_t kind);

}

#endif
