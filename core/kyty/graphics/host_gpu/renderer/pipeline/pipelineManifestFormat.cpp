#include "graphics/host_gpu/renderer/pipeline/pipelineManifest.h"
#include "common/parallelFor.h"
#include "graphics/guest_gpu/hardwareContext.h"
#include "graphics/host_gpu/renderer/pipeline/descriptorHeap.h"
#include "graphics/host_gpu/renderer/pipeline/manifestStartup.h"
#include "graphics/host_gpu/renderer/pipeline/pipelineLibrary.h"
#include "graphics/shader/recompiler/ShaderRecompiler.h"
#include "graphics/shader/recompiler/ir/Serialize.h"
#include "graphics/shader/recompiler/ir/passes/ResourceMaterialization.h"
#include "graphics/shader/shaderCompiler.h"

#include <algorithm>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <locale>
#include <magic_enum.hpp>
#include <optional>
#include <ranges>
#include <sstream>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <xxhash.h>

template <>
struct magic_enum::customize::enum_range<Libs::Graphics::Prospero::BufferFormat> {
	static constexpr int min = 0;
	static constexpr int max = 255;
};

namespace Libs::Graphics {

namespace {

using ShaderRecompiler::IR::IoAll;
using ShaderRecompiler::IR::ResourceSpecialization;
using ShaderRecompiler::IR::Writer;

using ManifestText::ParseNumber;
using ManifestText::Split;

constexpr std::string_view ManifestHeader = "# kyty pipeline manifest v";

static_assert(sizeof(ShaderMeshInputInfo) == 60, "name the new field");
static_assert(sizeof(ShaderComputeInputInfo) == 104, "name the new field");
static_assert(sizeof(PipelineRenderingState) == 44, "name the new field");
static_assert(sizeof(PipelineVertexInputState) == 322, "name the new field");
#if defined(ANYPS5_KYTY)
static_assert(sizeof(PipelineStaticParameters) == 130, "name the new field");
#else
static_assert(sizeof(PipelineStaticParameters) == 126, "name the new field");
#endif

std::string_view TrimPrefix(std::string_view name, std::string_view prefix) {
	return name.starts_with(prefix) && name.size() > prefix.size() ? name.substr(prefix.size())
	                                                               : name;
}

template <class E>
std::string VkName(E value) {
	auto name = vk::to_string(value);
	if (name.empty() || name.find_first_of(" (") != std::string::npos) {
		return std::to_string(static_cast<int64_t>(value));
	}
	return name;
}

template <class E>
const std::unordered_map<std::string_view, E>& VkNames() {
	static const auto storage = [] {
		std::vector<std::pair<std::string, E>> entries;
		const auto                             add = [&](int64_t value) {
			const auto name = vk::to_string(static_cast<E>(value));
			if (!name.empty() && name.find_first_of(" (") == std::string::npos) {
				entries.emplace_back(name, static_cast<E>(value));
			}
		};
		for (int64_t value = 0; value < 512; value++) {
			add(value);
		}
		for (const int64_t extension: {54, 66, 153, 156, 330, 340, 460, 464, 470, 609}) {
			for (int64_t offset = 0; offset < 100; offset++) {
				add(1000000000 + extension * 1000 + offset);
			}
		}
		return entries;
	}();
	static const auto names = [] {
		std::unordered_map<std::string_view, E> map;
		map.reserve(storage.size());
		for (const auto& [name, value]: storage) {
			map.emplace(name, value);
		}
		return map;
	}();
	return names;
}

bool ParseSigned(std::string_view text, int64_t& value) {
	if (text.empty()) return false;
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
	return error == std::errc() && end == text.data() + text.size();
}

bool ParseFloat(std::string_view text, float& value) {
	if (text.empty()) return false;
#if defined(__cpp_lib_to_chars) && !defined(__APPLE__)
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
	return error == std::errc() && end == text.data() + text.size();
#else
	std::istringstream stream {std::string(text)};
	stream.imbue(std::locale::classic());
	stream >> value;
	return !stream.fail() && stream.eof();
#endif
}

template <class E>
bool ParseVk(std::string_view text, E& value) {
	int64_t number = 0;
	if (ParseSigned(text, number)) {
		value = static_cast<E>(number);
		return true;
	}
	const auto& names = VkNames<E>();
	const auto  found = names.find(text);
	if (found == names.end()) return false;
	value = found->second;
	return true;
}

std::string BufferFormatName(Prospero::BufferFormat format) {
	const auto name = magic_enum::enum_name(format);
	return name.empty() ? std::to_string(static_cast<uint32_t>(format))
	                    : std::string(TrimPrefix(name, "k"));
}

bool ParseBufferFormat(std::string_view text, Prospero::BufferFormat& format) {
	uint64_t number = 0;
	if (ParseNumber(text, number)) {
		format = static_cast<Prospero::BufferFormat>(number);
		return true;
	}
	static const auto names = [] {
		std::unordered_map<std::string_view, Prospero::BufferFormat> map;
		for (const auto value: magic_enum::enum_values<Prospero::BufferFormat>()) {
			const auto name = magic_enum::enum_name(value);
			if (!name.empty()) map.emplace(TrimPrefix(name, "k"), value);
		}
		return map;
	}();
	const auto found = names.find(text);
	if (found == names.end()) return false;
	format = found->second;
	return true;
}

std::string DimensionName(ShaderRecompiler::Decoder::ImageDimension dimension) {
	const auto name = magic_enum::enum_name(dimension);
	return name.empty() ? std::to_string(static_cast<uint32_t>(dimension))
	                    : std::string(TrimPrefix(name, "Dim"));
}

bool ParseDimension(std::string_view text, ShaderRecompiler::Decoder::ImageDimension& dimension) {
	static const auto names = [] {
		std::unordered_map<std::string_view, ShaderRecompiler::Decoder::ImageDimension> map;
		for (const auto value: magic_enum::enum_values<ShaderRecompiler::Decoder::ImageDimension>()) {
			const auto name = magic_enum::enum_name(value);
			if (!name.empty()) map.emplace(TrimPrefix(name, "Dim"), value);
		}
		return map;
	}();
	const auto found = names.find(text);
	if (found == names.end()) return false;
	dimension = found->second;
	return true;
}

template <class E>
std::string GuestName(E value) {
	const auto name = magic_enum::enum_name(value);
	return name.empty() ? std::to_string(static_cast<int64_t>(value)) : std::string(name);
}

template <class E>
bool ParseGuest(std::string_view text, E& value) {
	int64_t number = 0;
	if (ParseSigned(text, number)) {
		value = static_cast<E>(number);
		return true;
	}
	const auto parsed = magic_enum::enum_cast<E>(text);
	if (!parsed) return false;
	value = *parsed;
	return true;
}

constexpr std::array<std::pair<ShaderType, std::string_view>, 7> StageNames {{
    {ShaderType::Vertex, "vs"},
    {ShaderType::Pixel, "ps"},
    {ShaderType::Compute, "cs"},
    {ShaderType::Mesh, "mesh"},
    {ShaderType::Local, "ls"},
    {ShaderType::TessellationControl, "hs"},
    {ShaderType::TessellationEvaluation, "tes"},
}};

std::string_view StageName(ShaderType stage) {
	const auto found =
	    std::ranges::find(StageNames, stage, &std::pair<ShaderType, std::string_view>::first);
	return found == StageNames.end() ? std::string_view {} : found->second;
}

bool ParseStage(std::string_view text, ShaderType& stage) {
	const auto found =
	    std::ranges::find(StageNames, text, &std::pair<ShaderType, std::string_view>::second);
	if (found == StageNames.end()) return false;
	stage = found->first;
	return true;
}

class TextWriter {
public:
	static constexpr bool Reading = false;
	explicit TextWriter(std::string& text): m_text(text) {}

	void Value(std::string_view key, std::string_view value) {
		m_text += ' ';
		m_text += key;
		m_text += '=';
		m_text += value;
	}
	template <class T>
	void Dec(std::string_view key, T& value, T def) {
		if (value != def)
			Value(key, std::to_string(
			               static_cast<std::conditional_t<std::is_signed_v<T>, int64_t, uint64_t>>(
			                   value)));
	}
	template <class T>
	void Hex(std::string_view key, T& value, T def) {
		if (value != def)
			Value(key, fmt::format("{:x}", static_cast<uint64_t>(
			                                   static_cast<std::make_unsigned_t<T>>(value))));
	}
	void Flag(std::string_view key, bool& value, bool def = false) {
		if (value != def) {
			m_text += ' ';
			m_text += key;
		}
	}
	template <class T, size_t N>
	void DecList(std::string_view key, T (&values)[N], const T (&defs)[N]) {
		size_t used = N;
		while (used > 0 && values[used - 1] == defs[used - 1])
			used--;
		if (used > 0) {
			Value(key, fmt::format("{}", fmt::join(std::span(values).first(used), ",")));
		}
	}
	void FloatList(std::string_view key, float (&values)[2], const float (&defs)[2]) {
		if (std::memcmp(values, defs, sizeof(values)) != 0) {
			std::string text;
			for (const float value: values) {
				char       buffer[32];
				const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value).ptr;
				text += text.empty() ? "" : ",";
				text.append(buffer, end);
			}
			Value(key, text);
		}
	}
	template <class E>
	void Guest(std::string_view key, E& value, E def) {
		if (value != def) Value(key, GuestName(value));
	}

private:
	std::string& m_text;
};

class TextReader {
public:
	static constexpr bool Reading = true;
	bool                  ok      = true;

	explicit TextReader(std::span<const std::string_view> tokens) {
		for (const auto token: tokens) {
			const auto equals = token.find('=');
			m_fields.emplace_back(token.substr(0, equals), equals == std::string_view::npos
			                                                   ? std::optional<std::string_view> {}
			                                                   : token.substr(equals + 1));
		}
	}
	[[nodiscard]] std::optional<std::string_view> Find(std::string_view key) const {
		for (const auto& [name, value]: m_fields) {
			if (name == key) return value.value_or(std::string_view {});
		}
		return {};
	}
	template <class T>
	void Dec(std::string_view key, T& value, T ) {
		if (const auto text = Find(key)) {
			int64_t number = 0;
			ok             = ok && ParseSigned(*text, number);
			value          = static_cast<T>(number);
		}
	}
	template <class T>
	void Hex(std::string_view key, T& value, T ) {
		if (const auto text = Find(key)) {
			uint64_t number = 0;
			ok              = ok && ParseNumber(*text, number, 16);
			value           = static_cast<T>(number);
		}
	}
	void Flag(std::string_view key, bool& value, bool def = false) {
		value = Find(key) ? !def : def;
	}
	template <class T, size_t N>
	void DecList(std::string_view key, T (&values)[N], const T (& )[N]) {
		if (const auto text = Find(key)) {
			const auto parts = Split(*text, ',');
			ok               = ok && parts.size() <= N;
			for (size_t i = 0; ok && i < parts.size(); i++) {
				int64_t number = 0;
				ok             = ParseSigned(parts[i], number);
				values[i]      = static_cast<T>(number);
			}
		}
	}
	void FloatList(std::string_view key, float (&values)[2], const float (& )[2]) {
		if (const auto text = Find(key)) {
			const auto parts = Split(*text, ',');
			ok               = ok && parts.size() == 2;
			for (size_t i = 0; ok && i < 2; i++) {
				ok = ParseFloat(parts[i], values[i]);
			}
		}
	}
	template <class E>
	void Guest(std::string_view key, E& value, E ) {
		if (const auto text = Find(key)) {
			ok = ok && ParseGuest(*text, value);
		}
	}

private:
	std::vector<std::pair<std::string_view, std::optional<std::string_view>>> m_fields;
};

template <class V>
void VisitWorkgroup(V& v, std::string_view prefix, ShaderWorkgroupInputInfo& info,
                    const ShaderWorkgroupInputInfo& base) {
	auto& [threads_num, lds_size_dwords, scratch_size_dwords, host_subgroup_size, wave_size] = info;
	const auto key = [&](std::string_view name) { return std::string(prefix) + std::string(name); };
	v.DecList(key("t"), threads_num, base.threads_num);
	v.Dec(key("lds"), lds_size_dwords, base.lds_size_dwords);
	v.Dec(key("scratch"), scratch_size_dwords, base.scratch_size_dwords);
	v.Dec(key("sub"), host_subgroup_size, base.host_subgroup_size);
	v.Dec(key("wave"), wave_size, base.wave_size);
}

template <class V>
void VisitVertexInput(V& v, ShaderVertexInputInfo& info, const ShaderVertexInputInfo& base) {
	auto& [resources, resources_dst, buffers, stage, logical_stage, resources_num, fetch_attrib_reg,
	       fetch_buffer_reg, buffers_num, wave_size, scratch_size_dwords, lds_size_dwords,
	       pa_cl_vs_out_cntl, user_clip_planes, clip_space, mesh, tess, indirect_offsets,
	       indirect_draw, has_dynamic_vertex_fetch] = info;
	v.Dec("wave", wave_size, base.wave_size);
	v.Dec("scratch", scratch_size_dwords, base.scratch_size_dwords);
	v.Dec("lds", lds_size_dwords, base.lds_size_dwords);
	v.Hex("vsout", pa_cl_vs_out_cntl, base.pa_cl_vs_out_cntl);
	v.Hex("ucp", user_clip_planes, base.user_clip_planes);
	v.Dec("fa", fetch_attrib_reg, base.fetch_attrib_reg);
	v.Dec("fb", fetch_buffer_reg, base.fetch_buffer_reg);
	v.Flag("dyn", has_dynamic_vertex_fetch, base.has_dynamic_vertex_fetch);
	auto& [vertex_offset, instance_offset] = indirect_offsets;
	v.Dec("iv", vertex_offset, base.indirect_offsets.vertex);
	v.Dec("ii", instance_offset, base.indirect_offsets.instance);
	v.Flag("idraw", indirect_draw, base.indirect_draw);
	auto& [scale, offset, half_extent, enabled] = clip_space;
	v.Flag("clip", enabled, base.clip_space.enabled);
	v.FloatList("cscale", scale, base.clip_space.scale);
	v.FloatList("coffset", offset, base.clip_space.offset);
	VisitWorkgroup(v, "m", mesh, base.mesh);
	v.Dec("mprim", mesh.input_primitive, base.mesh.input_primitive);
	v.Dec("mops", mesh.output_primitive_size, base.mesh.output_primitive_size);
	v.Dec("mppg", mesh.primitives_per_group, base.mesh.primitives_per_group);
	v.Dec("mvpg", mesh.vertices_per_group, base.mesh.vertices_per_group);
	v.Dec("mmaxv", mesh.max_vertices, base.mesh.max_vertices);
	v.Dec("mmaxp", mesh.max_primitives, base.mesh.max_primitives);
	v.Dec("mprov", mesh.provoking_vertex, base.mesh.provoking_vertex);
	v.Flag("mfast", mesh.fast_launch, base.mesh.fast_launch);
#if defined(ANYPS5_KYTY)
	auto& [input_control_points, output_control_points, ls_stride, hs_stride, patch_base,
	       patch_size, domain, partitioning, output_topology, merged_hull] = tess;
	v.Dec("tmh", merged_hull, base.tess.merged_hull);
#else
	auto& [input_control_points, output_control_points, ls_stride, hs_stride, patch_base,
	       patch_size, domain, partitioning, output_topology] = tess;
#endif
	v.Dec("ticp", input_control_points, base.tess.input_control_points);
	v.Dec("tocp", output_control_points, base.tess.output_control_points);
	v.Dec("tls", ls_stride, base.tess.ls_stride);
	v.Dec("ths", hs_stride, base.tess.hs_stride);
	v.Dec("tpb", patch_base, base.tess.patch_base);
	v.Dec("tps", patch_size, base.tess.patch_size);
	v.Dec("tdom", domain, base.tess.domain);
	v.Dec("tpart", partitioning, base.tess.partitioning);
	v.Dec("ttopo", output_topology, base.tess.output_topology);
}

template <class V>
void VisitPixelInput(V& v, ShaderPixelInputInfo& info, const ShaderPixelInputInfo& base) {
#if defined(ANYPS5_KYTY)
	auto& [interpolator_settings, input_num, wave_size, ps_system_input_base,
	       custom_interpolation_mask, ps_perspective_center_vgpr, ps_perspective_sample_vgpr,
	       ps_perspective_centroid_vgpr, target_output_mode, target_shader_mask,
	       target_export_mapping, target_packed_unorm_mask, target_uint_mask, target_sint_mask,
	       target_round_mode, target_packed_blend_mask, target_packed_blend_tests,
	       target_packed_blend, scratch_size_dwords, lds_size_dwords, ps_pos_x, ps_pos_y, ps_pos_z,
	       ps_pos_w, ps_front_face, ps_front_face_all_bits, ps_ancillary, ps_no_perspective,
	       parameter_mode, ps_pixel_kill_enable, ps_depth_export_enable,
	       ps_sample_mask_export_enable, ps_sample_shading, dual_source_blending,
	       object_primitive_id, alpha_blend_source, ps_early_z, stage] = info;
	v.Hex("pbmask", target_packed_blend_mask, base.target_packed_blend_mask);
	v.Flag("pbtests", target_packed_blend_tests, base.target_packed_blend_tests);
	if constexpr (!V::Reading) {
		if (target_packed_blend != base.target_packed_blend) {
			v.Value("pblend", fmt::format("{:x}", fmt::join(target_packed_blend, ",")));
		}
	} else {
		if (const auto text = v.Find("pblend")) {
			const auto parts = Split(*text, ',');
			v.ok             = v.ok && parts.size() == target_packed_blend.size();
			for (size_t i = 0; v.ok && i < parts.size(); i++) {
				uint64_t value         = 0;
				v.ok                   = ParseNumber(parts[i], value, 16) && value <= UINT32_MAX;
				target_packed_blend[i] = static_cast<uint32_t>(value);
			}
		}
	}
#else
	auto& [interpolator_settings, input_num, wave_size, ps_system_input_base,
	       custom_interpolation_mask, ps_perspective_center_vgpr, ps_perspective_sample_vgpr,
	       ps_perspective_centroid_vgpr, target_output_mode, target_shader_mask,
	       target_export_mapping, target_packed_unorm_mask, target_uint_mask, target_sint_mask,
	       target_round_mode, scratch_size_dwords, lds_size_dwords, ps_pos_x, ps_pos_y, ps_pos_z,
	       ps_pos_w, ps_front_face, ps_front_face_all_bits, ps_ancillary, ps_no_perspective,
	       parameter_mode, ps_pixel_kill_enable, ps_depth_export_enable,
	       ps_sample_mask_export_enable, ps_sample_shading, dual_source_blending,
	       object_primitive_id, alpha_blend_source, ps_early_z, stage] = info;
#endif
	v.Dec("wave", wave_size, base.wave_size);
	v.Dec("scratch", scratch_size_dwords, base.scratch_size_dwords);
	v.Dec("lds", lds_size_dwords, base.lds_size_dwords);
	v.Dec("sysbase", ps_system_input_base, base.ps_system_input_base);
	v.Hex("custom", custom_interpolation_mask, base.custom_interpolation_mask);
	v.Dec("center", ps_perspective_center_vgpr, base.ps_perspective_center_vgpr);
	v.Dec("sample", ps_perspective_sample_vgpr, base.ps_perspective_sample_vgpr);
	v.Dec("centroid", ps_perspective_centroid_vgpr, base.ps_perspective_centroid_vgpr);
	v.Hex("smask", target_shader_mask, base.target_shader_mask);
	v.Hex("unorm", target_packed_unorm_mask, base.target_packed_unorm_mask);
	v.Hex("uint", target_uint_mask, base.target_uint_mask);
	v.Hex("sint", target_sint_mask, base.target_sint_mask);
	v.Hex("round", target_round_mode, base.target_round_mode);
	v.DecList("omode", target_output_mode, base.target_output_mode);
	v.Flag("posx", ps_pos_x, base.ps_pos_x);
	v.Flag("posy", ps_pos_y, base.ps_pos_y);
	v.Flag("posz", ps_pos_z, base.ps_pos_z);
	v.Flag("posw", ps_pos_w, base.ps_pos_w);
	v.Flag("face", ps_front_face, base.ps_front_face);
	v.Flag("faceall", ps_front_face_all_bits, base.ps_front_face_all_bits);
	v.Flag("anc", ps_ancillary, base.ps_ancillary);
	v.Flag("noper", ps_no_perspective, base.ps_no_perspective);
	v.Guest("param", parameter_mode, base.parameter_mode);
	v.Flag("kill", ps_pixel_kill_enable, base.ps_pixel_kill_enable);
	v.Flag("zexp", ps_depth_export_enable, base.ps_depth_export_enable);
	v.Flag("mexp", ps_sample_mask_export_enable, base.ps_sample_mask_export_enable);
	v.Flag("sshade", ps_sample_shading, base.ps_sample_shading);
	v.Flag("dual", dual_source_blending, base.dual_source_blending);
	v.Flag("primid", object_primitive_id, base.object_primitive_id);
	v.Guest("asrc", alpha_blend_source, base.alpha_blend_source);
	v.Flag("early", ps_early_z, base.ps_early_z);
	if constexpr (!V::Reading) {
		if (!std::ranges::equal(target_export_mapping, base.target_export_mapping)) {
			std::string text;
			for (const auto& mapping: target_export_mapping) {
				text += fmt::format("{}{:x}", text.empty() ? "" : ",", mapping.packed);
			}
			v.Value("emap", text);
		}
		if (input_num > 0) {
			v.Value("in",
			        fmt::format("{:x}",
			                    fmt::join(std::span(interpolator_settings).first(input_num), ",")));
		}
	} else {
		if (const auto text = v.Find("emap")) {
			const auto parts = Split(*text, ',');
			v.ok             = v.ok && parts.size() == target_export_mapping.size();
			for (size_t i = 0; v.ok && i < parts.size(); i++) {
				uint64_t packed = 0;
				v.ok            = ParseNumber(parts[i], packed, 16) && packed <= 0xff;
				target_export_mapping[i].packed = static_cast<uint8_t>(packed);
			}
		}
		if (const auto text = v.Find("in")) {
			const auto parts = Split(*text, ',');
			v.ok             = v.ok && parts.size() <= std::size(interpolator_settings);
			input_num        = static_cast<uint32_t>(parts.size());
			for (size_t i = 0; v.ok && i < parts.size(); i++) {
				uint64_t value           = 0;
				v.ok                     = ParseNumber(parts[i], value, 16);
				interpolator_settings[i] = static_cast<uint32_t>(value);
			}
		}
	}
}

template <class V>
void VisitComputeInput(V& v, ShaderComputeInputInfo& info, const ShaderComputeInputInfo& base) {
	VisitWorkgroup(v, "", info, base);
	v.Hex("fm", info.float_mode, base.float_mode);
	v.Dec("tid", info.thread_ids_num, base.thread_ids_num);
	v.Dec("wgr", info.workgroup_register, base.workgroup_register);
	v.Flag("async", info.async_compute, base.async_compute);
	v.Flag("dims", info.dispatch_thread_dimensions, base.dispatch_thread_dimensions);
	v.Flag("ldsbuf", info.lds_storage, base.lds_storage);
	v.Flag("ithreads", info.dispatch_indirect_threads, base.dispatch_indirect_threads);
	v.Flag("tgsize", info.tg_size_en, base.tg_size_en);
	v.Flag("gx", info.group_id[0], base.group_id[0]);
	v.Flag("gy", info.group_id[1], base.group_id[1]);
	v.Flag("gz", info.group_id[2], base.group_id[2]);
}

class ElementWriter {
public:
	std::string           text;

	void Value(std::string_view key, std::string_view value) {
		text += text.empty() ? "" : "/";
		text += key;
		text += ':';
		text += value;
	}
	template <class T>
	void Dec(std::string_view key, T& value, T def) {
		if (value != def) Value(key, std::to_string(value));
	}
	template <class T>
	void Hex(std::string_view key, T& value, T def) {
		if (value != def) Value(key, fmt::format("{:x}", value));
	}
	void Flag(std::string_view key, bool& value, bool def = false) {
		if (value != def) {
			text += text.empty() ? "" : "/";
			text += key;
		}
	}
	void Format(std::string_view key, Prospero::BufferFormat& value, Prospero::BufferFormat def) {
		if (value != def) Value(key, BufferFormatName(value));
	}
	void Dimension(std::string_view key, ShaderRecompiler::Decoder::ImageDimension& value,
	               ShaderRecompiler::Decoder::ImageDimension def) {
		if (value != def) Value(key, DimensionName(value));
	}
	template <class E>
	void Guest(std::string_view key, E& value, E def) {
		if (value != def) Value(key, GuestName(value));
	}
};

class ElementReader {
public:
	bool                  ok      = true;

	explicit ElementReader(std::string_view text) {
		if (text == "-") return;
		for (const auto field: Split(text, '/')) {
			const auto colon = field.find(':');
			m_fields.emplace_back(field.substr(0, colon), colon == std::string_view::npos
			                                                  ? std::string_view {}
			                                                  : field.substr(colon + 1));
		}
	}
	[[nodiscard]] std::optional<std::string_view> Find(std::string_view key) const {
		for (const auto& [name, value]: m_fields) {
			if (name == key) return value;
		}
		return {};
	}
	template <class T>
	void Dec(std::string_view key, T& value, T) {
		if (const auto text = Find(key)) {
			uint64_t number = 0;
			ok              = ok && ParseNumber(*text, number);
			value           = static_cast<T>(number);
		}
	}
	template <class T>
	void Hex(std::string_view key, T& value, T) {
		if (const auto text = Find(key)) {
			uint64_t number = 0;
			ok              = ok && ParseNumber(*text, number, 16);
			value           = static_cast<T>(number);
		}
	}
	void Flag(std::string_view key, bool& value, bool def = false) {
		value = Find(key) ? !def : def;
	}
	void Format(std::string_view key, Prospero::BufferFormat& value, Prospero::BufferFormat) {
		if (const auto text = Find(key)) ok = ok && ParseBufferFormat(*text, value);
	}
	void Dimension(std::string_view key, ShaderRecompiler::Decoder::ImageDimension& value,
	               ShaderRecompiler::Decoder::ImageDimension) {
		if (const auto text = Find(key)) ok = ok && ParseDimension(*text, value);
	}
	template <class E>
	void Guest(std::string_view key, E& value, E) {
		if (const auto text = Find(key)) ok = ok && ParseGuest(*text, value);
	}

private:
	std::vector<std::pair<std::string_view, std::string_view>> m_fields;
};

template <class V>
void VisitElement(V& v, ResourceSpecialization::Buffer& buffer) {
	const ResourceSpecialization::Buffer base;
	auto& [packed_stride, descriptor_format, descriptor_swizzle, zero_stride_oob, scalar_empty,
	       indirect_root, indirect_mapping_offset, indirect_search_iterations, indirect_group_offset] = buffer;
	v.Dec("st", packed_stride, base.packed_stride);
	v.Format("f", descriptor_format, base.descriptor_format);
	v.Hex("sw", descriptor_swizzle, base.descriptor_swizzle);
	v.Flag("oob", zero_stride_oob, base.zero_stride_oob);
	v.Flag("empty", scalar_empty, base.scalar_empty);
	v.Dec("ir", indirect_root, base.indirect_root);
	v.Dec("im", indirect_mapping_offset, base.indirect_mapping_offset);
	v.Dec("is", indirect_search_iterations, base.indirect_search_iterations);
	v.Dec("igo", indirect_group_offset, base.indirect_group_offset);
}

template <class V>
void VisitElement(V& v, ResourceSpecialization::Image& image) {
	const ResourceSpecialization::Image base;
	auto& [numeric_class, dimension, mip_count, conversion_format, shader_swizzle, srgb_decode,
	       indirect_root, indirect_mapping_offset, indirect_search_iterations, table,
	       table_capacity, table_mapping_offset, table_entry_mask, cube, skip_degamma, fmask,
	       heap] = image;
	v.Guest("n", numeric_class, base.numeric_class);
	v.Dimension("d", dimension, base.dimension);
	v.Dec("m", mip_count, base.mip_count);
	v.Format("cf", conversion_format, base.conversion_format);
	v.Hex("sw", shader_swizzle, base.shader_swizzle);
	v.Format("sd", srgb_decode, base.srgb_decode);
	v.Dec("ir", indirect_root, base.indirect_root);
	v.Dec("im", indirect_mapping_offset, base.indirect_mapping_offset);
	v.Dec("is", indirect_search_iterations, base.indirect_search_iterations);
	v.Dec("t", table, base.table);
	v.Dec("tc", table_capacity, base.table_capacity);
	v.Dec("tm", table_mapping_offset, base.table_mapping_offset);
	v.Hex("te", table_entry_mask, base.table_entry_mask);
	v.Flag("cube", cube, base.cube);
	v.Flag("dg", skip_degamma, base.skip_degamma);
	v.Flag("fmask", fmask, base.fmask);
	v.Flag("heap", heap, base.heap);
}

template <class V>
void VisitElement(V& v, ResourceSpecialization::Sampler& sampler) {
	const ResourceSpecialization::Sampler base;
	auto& [indirect_root, indirect_mapping_offset, indirect_search_iterations] = sampler;
	v.Dec("ir", indirect_root, base.indirect_root);
	v.Dec("im", indirect_mapping_offset, base.indirect_mapping_offset);
	v.Dec("is", indirect_search_iterations, base.indirect_search_iterations);
}

template <class Element>
void WriteElements(TextWriter& w, std::string_view key, std::vector<Element>& elements) {
	if (elements.empty()) return;
	std::string text;
	for (auto& element: elements) {
		ElementWriter writer;
		VisitElement(writer, element);
		text += text.empty() ? "" : ",";
		text += writer.text.empty() ? "-" : writer.text;
	}
	w.Value(key, text);
}

template <class Element>
void ReadElements(TextReader& r, std::string_view key, std::vector<Element>& elements) {
	const auto text = r.Find(key);
	if (!text) return;
#if defined(ANYPS5_KYTY)
	constexpr size_t limit = std::is_same_v<Element, ResourceSpecialization::Image>
	                             ? DescriptorHeap::MaxSampledImages : 16384;
#else
	constexpr size_t limit = 4096;
#endif
	if (!r.ok || std::ranges::count(*text, ',') >= static_cast<ptrdiff_t>(limit)) {
		r.ok = false;
		return;
	}
	const auto parts = Split(*text, ',');
	elements.assign(parts.size(), Element {});
	for (size_t i = 0; r.ok && i < parts.size(); i++) {
		ElementReader reader(parts[i]);
		VisitElement(reader, elements[i]);
		r.ok = reader.ok;
	}
}

constexpr size_t MaxFunctionCodeWords = 1u << 16u;

ManifestModule DefaultModule(ShaderType stage) {
	ManifestModule module {.stage = stage};
	if (stage == ShaderType::Pixel) {
		module.input.emplace<ShaderPixelInputInfo>();
	} else if (stage == ShaderType::Compute) {
		module.input.emplace<ShaderComputeInputInfo>();
	} else {
		module.input.emplace<ShaderVertexInputInfo>().logical_stage = stage;
	}
	NormalizeManifestInput(module);
	return module;
}

std::string ModuleText(ManifestModule& module) {
	auto        base = DefaultModule(module.stage);
	std::string text(StageName(module.stage));
	TextWriter  w(text);
	w.Value("code", fmt::format("{:016x}", module.code_hash));
	if (module.back_hash != 0) w.Value("back", fmt::format("{:016x}", module.back_hash));
	w.Dec("ud", module.user_data_count, 0u);
	w.Dec("cur", module.push_data_cursor, 0u);
	w.Flag("rb", module.runtime_buffers);
	w.Flag("rs", module.runtime_samplers);
	w.Flag("gg", module.generic_graphics);
	if (auto* vertex = std::get_if<ShaderVertexInputInfo>(&module.input)) {
		VisitVertexInput(w, *vertex, std::get<ShaderVertexInputInfo>(base.input));
	} else if (auto* pixel = std::get_if<ShaderPixelInputInfo>(&module.input)) {
		VisitPixelInput(w, *pixel, std::get<ShaderPixelInputInfo>(base.input));
	} else {
		VisitComputeInput(w, std::get<ShaderComputeInputInfo>(module.input),
		                  std::get<ShaderComputeInputInfo>(base.input));
	}
	auto& [buffers, images, samplers] = module.specialization;
	WriteElements(w, "sb", buffers);
	WriteElements(w, "si", images);
	WriteElements(w, "ss", samplers);
	if (!module.function_code.empty()) {
		std::string words;
		words.reserve(module.function_code.size() * 8u);
		for (const auto word: module.function_code) fmt::format_to(std::back_inserter(words), "{:08x}", word);
		w.Value("fn", words);
	}
	return text;
}

std::string ModuleId(std::string_view text) {
	return fmt::format("{:012x}", XXH3_64bits(text.data(), text.size()) >> 16u);
}

bool ReadModule(std::span<const std::string_view> tokens, ManifestModule& module) {
	ShaderType stage = ShaderType::Unknown;
	if (tokens.empty() || !ParseStage(tokens[0], stage)) return false;
	module = DefaultModule(stage);
	TextReader r(tokens.subspan(1));
	const auto code = r.Find("code");
	r.ok            = code && ParseNumber(*code, module.code_hash, 16) && module.code_hash != 0;
	if (const auto back = r.Find("back")) r.ok = r.ok && ParseNumber(*back, module.back_hash, 16);
	r.Dec("ud", module.user_data_count, 0u);
	uint32_t cursor = 0;
	r.Dec("cur", cursor, 0u);
	if (stage == ShaderType::Compute) module.push_data_cursor = cursor;
	r.Flag("rb", module.runtime_buffers);
	r.Flag("rs", module.runtime_samplers);
	r.Flag("gg", module.generic_graphics);
	if (module.generic_graphics && (module.runtime_buffers || (module.runtime_samplers && stage != ShaderType::Pixel) ||
	    (stage != ShaderType::Vertex && stage != ShaderType::Pixel && stage != ShaderType::Mesh))) return false;
	if (auto* vertex = std::get_if<ShaderVertexInputInfo>(&module.input)) {
		VisitVertexInput(r, *vertex, *vertex);
	} else if (auto* pixel = std::get_if<ShaderPixelInputInfo>(&module.input)) {
		VisitPixelInput(r, *pixel, *pixel);
	} else {
		auto& compute = std::get<ShaderComputeInputInfo>(module.input);
		VisitComputeInput(r, compute, compute);
		compute.async_compute = false;
	}
	auto& [buffers, images, samplers] = module.specialization;
	ReadElements(r, "sb", buffers);
	for (auto& buffer: buffers) {
		if (ShaderRecompiler::IR::HasRuntimeStride(buffer.packed_stride) &&
		    buffer.indirect_root == ResourceSpecialization::Buffer {}.indirect_root) {
			buffer.packed_stride = ShaderRecompiler::IR::RuntimeStrideKey(buffer.packed_stride);
		}
	}
	ReadElements(r, "si", images);
	ShaderRecompiler::IR::OrderDenseCandidates(module.specialization);
	if (stage == ShaderType::Compute) {
		ShaderRecompiler::IR::NormalizeComputeTableMappings(module.specialization);
	}
	ReadElements(r, "ss", samplers);
	if (module.generic_graphics && (!buffers.empty() || !images.empty() || !samplers.empty())) return false;
	if (const auto words = r.Find("fn")) {
		if (stage != ShaderType::Compute || words->empty() || words->size() % 8u != 0 ||
		    words->size() / 8u > MaxFunctionCodeWords) return false;
		module.function_code.resize(words->size() / 8u);
		for (size_t i = 0; i < module.function_code.size(); i++) {
			uint64_t word = 0;
			if (!ParseNumber(words->substr(i * 8u, 8u), word, 16)) return false;
			module.function_code[i] = static_cast<uint32_t>(word);
		}
	}
	return r.ok && module.user_data_count <= ShaderParams {}.user_data.size();
}

constexpr std::array<std::string_view, 4> PipelineStageKeys {"v", "h", "d", "p"};

std::string FloatModeKey(size_t stage) {
	return fmt::format("f{}", PipelineStageKeys[stage]);
}

std::string PipelineText(const ManifestPipeline&      pipeline,
                         std::span<const std::string> module_ids) {
	[[maybe_unused]] const auto& [rendering_fields_a, rendering_fields_b, rendering_fields_c,
	                              rendering_fields_d] = pipeline.key.rendering;
	[[maybe_unused]] const auto& [input_fields_a, input_fields_b, input_fields_c, input_fields_d] =
	    pipeline.key.vertex_input;
#if defined(ANYPS5_KYTY)
	[[maybe_unused]] const auto& [s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15,
	                              s16, s17, s18, s19, s20, s21, s22] = pipeline.key.static_params;
#else
	[[maybe_unused]] const auto& [s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15,
	                              s16, s17, s18, s19, s20, s21] = pipeline.key.static_params;
#endif
	std::string text                                  = "P";
	TextWriter  w(text);
	for (size_t i = 0; i < PipelineStageKeys.size(); i++) {
		if (pipeline.stages[i] != ManifestPipeline::NoStage) {
			w.Value(PipelineStageKeys[i], module_ids[pipeline.stages[i]]);
		}
	}
	for (size_t i = 0; i < PipelineStageKeys.size(); i++) {
		const auto& mode = pipeline.float_modes[i];
		if (pipeline.stages[i] != ManifestPipeline::NoStage && mode.recorded) {
			w.Value(FloatModeKey(i), fmt::format("{:x}.{:d}.{:d}", mode.float_mode, mode.ieee,
			                                     mode.dx10_clamp));
		}
	}
	bool plain = pipeline.plain_pixel;
	w.Flag("plain", plain);
	bool pre_rasterization_library = pipeline.pre_rasterization_library;
	w.Flag("prlib", pre_rasterization_library);
	const auto& rendering = pipeline.key.rendering;
	uint32_t    count     = rendering.color_count;
	w.Dec("cc", count, 0u);
	for (uint32_t i = 0; i < RENDER_COLOR_ATTACHMENTS_MAX; i++) {
		if (rendering.color_formats[i] != vk::Format::eUndefined) {
			w.Value(fmt::format("c{}", i), VkName(rendering.color_formats[i]));
		}
	}
	if (rendering.depth_format != vk::Format::eUndefined)
		w.Value("depth", VkName(rendering.depth_format));
	if (rendering.stencil_format == rendering.depth_format &&
	    rendering.depth_format != vk::Format::eUndefined) {
		text += " stencil";
	} else if (rendering.stencil_format != vk::Format::eUndefined) {
		w.Value("stencil", VkName(rendering.stencil_format));
	}
	const auto& s = pipeline.key.static_params;
	for (uint32_t i = 0; i < RENDER_COLOR_ATTACHMENTS_MAX; i++) {
		uint32_t mask = s.color_mask[i];
		w.Hex(fmt::format("m{}", i), mask, 0u);
		const uint32_t blend[] = {s.blend_enable[i] ? 1u : 0u,
		                          s.color_srcblend[i],
		                          s.color_comb_fcn[i],
		                          s.color_destblend[i],
		                          s.separate_alpha_blend[i] ? 1u : 0u,
		                          s.alpha_srcblend[i],
		                          s.alpha_comb_fcn[i],
		                          s.alpha_destblend[i]};
		auto           used    = std::size(blend);
		while (used > 0 && blend[used - 1] == 0)
			used--;
		if (used > 0) {
			w.Value(fmt::format("b{}", i),
			        fmt::format("{}", fmt::join(std::span(blend).first(used), ".")));
		}
	}
	bool negative_one_to_one = s.negative_one_to_one;
	bool depth_clip          = s.depth_clip_enable;
	bool restart             = s.primitive_restart_enable;
	bool sample_shading      = s.sample_shading_enable;
	bool alpha_to_coverage   = s.alpha_to_coverage_enable;
	bool provoking_last      = s.provoking_vtx_last;
	w.Flag("neg", negative_one_to_one);
	w.Flag("noclip", depth_clip, true);
	w.Flag("restart", restart);
	w.Flag("sshade", sample_shading);
	w.Flag("a2c", alpha_to_coverage);
	w.Flag("pvlast", provoking_last);
#if defined(ANYPS5_KYTY)
	bool merged_hull = s.merged_hull != 0;
	w.Flag("mhull", merged_hull);
#endif
	if (s.topology != PipelineStaticParameters {}.topology) w.Value("topo", VkName(s.topology));
	uint32_t control_points = s.patch_control_points;
	uint32_t samples        = s.samples;
	uint32_t mesh_layer_base  = s.mesh_layer_base;
	uint32_t mesh_layer_count = s.mesh_layer_count;
	w.Dec("pcp", control_points, 0u);
	w.Dec("ms", samples, 1u);
	w.Dec("mlb", mesh_layer_base, 0u);
	w.Dec("mlc", mesh_layer_count, 0u);
	if (s.polygon_mode != vk::PolygonMode::eFill) w.Value("poly", VkName(s.polygon_mode));
	return text;
}

bool ReadPipeline(std::span<const std::string_view>                     tokens,
                  const std::unordered_map<std::string_view, uint32_t>& modules,
                  ManifestPipeline&                                     pipeline) {
	pipeline = {};
	TextReader r(tokens);
	for (size_t i = 0; i < PipelineStageKeys.size(); i++) {
		if (const auto id = r.Find(PipelineStageKeys[i])) {
			const auto found = modules.find(*id);
			if (found == modules.end()) return false;
			pipeline.stages[i] = found->second;
		}
	}
	for (size_t i = 0; i < PipelineStageKeys.size(); i++) {
		const auto text = r.Find(FloatModeKey(i));
		if (!text) continue;
		const auto parts = Split(*text, '.');
		uint64_t   values[3] {};
		r.ok = r.ok && pipeline.stages[i] != ManifestPipeline::NoStage && parts.size() == 3 &&
		       ParseNumber(parts[0], values[0], 16) && values[0] <= UINT8_MAX &&
		       ParseNumber(parts[1], values[1]) && values[1] <= 1 &&
		       ParseNumber(parts[2], values[2]) && values[2] <= 1;
		pipeline.float_modes[i] = {.float_mode = static_cast<uint8_t>(values[0]),
		                           .ieee       = values[1] != 0,
		                           .dx10_clamp = values[2] != 0,
		                           .recorded   = true};
	}
	r.Flag("plain", pipeline.plain_pixel);
	r.Flag("prlib", pipeline.pre_rasterization_library);
	auto&    rendering = pipeline.key.rendering;
	uint32_t count     = 0;
	r.Dec("cc", count, 0u);
	r.ok                  = r.ok && count <= RENDER_COLOR_ATTACHMENTS_MAX;
	rendering.color_count = count;
	const auto format     = [&](std::string_view key, vk::Format& value) {
		if (const auto text = r.Find(key)) {
			vk::Format parsed = vk::Format::eUndefined;
			r.ok              = r.ok && ParseVk(*text, parsed);
			value             = parsed;
		}
	};
	auto& s = pipeline.key.static_params;
	for (uint32_t i = 0; i < RENDER_COLOR_ATTACHMENTS_MAX; i++) {
		vk::Format color = vk::Format::eUndefined;
		format(fmt::format("c{}", i), color);
		rendering.color_formats[i] = color;
		uint32_t mask              = 0;
		r.Hex(fmt::format("m{}", i), mask, 0u);
		s.color_mask[i] = mask;
		if (const auto text = r.Find(fmt::format("b{}", i))) {
			const auto parts = Split(*text, '.');
			uint64_t   blend[8] {};
			r.ok = r.ok && parts.size() <= 8;
			for (size_t j = 0; r.ok && j < parts.size(); j++) {
				r.ok = ParseNumber(parts[j], blend[j]);
			}
			s.blend_enable[i]         = blend[0] != 0;
			s.color_srcblend[i]       = static_cast<uint8_t>(blend[1]);
			s.color_comb_fcn[i]       = static_cast<uint8_t>(blend[2]);
			s.color_destblend[i]      = static_cast<uint8_t>(blend[3]);
			s.separate_alpha_blend[i] = blend[4] != 0;
			s.alpha_srcblend[i]       = static_cast<uint8_t>(blend[5]);
			s.alpha_comb_fcn[i]       = static_cast<uint8_t>(blend[6]);
			s.alpha_destblend[i]      = static_cast<uint8_t>(blend[7]);
		}
	}
	vk::Format depth   = vk::Format::eUndefined;
	vk::Format stencil = vk::Format::eUndefined;
	format("depth", depth);
	if (const auto text = r.Find("stencil"); text && text->empty()) {
		stencil = depth;
	} else {
		format("stencil", stencil);
	}
	rendering.depth_format   = depth;
	rendering.stencil_format = stencil;
	bool flag                = false;
	r.Flag("neg", flag);
	s.negative_one_to_one = flag;
	r.Flag("noclip", flag, true);
#if defined(ANYPS5_KYTY)
	s.depth_clip_enable = flag || DynamicDepthClip();
#else
	s.depth_clip_enable = flag;
#endif
	r.Flag("restart", flag);
	s.primitive_restart_enable = flag;
	r.Flag("sshade", flag);
	s.sample_shading_enable = flag;
	r.Flag("a2c", flag);
	s.alpha_to_coverage_enable = flag;
	r.Flag("pvlast", flag);
	s.provoking_vtx_last = flag;
#if defined(ANYPS5_KYTY)
	r.Flag("mhull", flag);
	s.merged_hull = flag ? 1u : 0u;
#endif
	if (const auto text = r.Find("topo")) {
		vk::PrimitiveTopology topology {};
		r.ok       = r.ok && ParseVk(*text, topology);
		s.topology = topology;
	}
	uint32_t control_points   = 0;
	uint32_t samples          = 1;
	uint32_t mesh_layer_base  = 0;
	uint32_t mesh_layer_count = 0;
	r.Dec("pcp", control_points, 0u);
	r.Dec("ms", samples, 1u);
	r.Dec("mlb", mesh_layer_base, 0u);
	r.Dec("mlc", mesh_layer_count, 0u);
	s.patch_control_points = control_points;
	s.samples              = samples;
	s.mesh_layer_base      = mesh_layer_base;
	s.mesh_layer_count     = mesh_layer_count;
	if (const auto text = r.Find("poly")) {
		vk::PolygonMode mode {};
		r.ok           = r.ok && ParseVk(*text, mode);
		s.polygon_mode = mode;
	}
	return r.ok;
}

std::string PipelineLinkError(const ManifestPipeline&         pipeline,
                              std::span<const ManifestModule> modules) {
	std::array<ShaderType, 4> stages {};
	for (size_t i = 0; i < stages.size(); i++) {
		stages[i] = pipeline.stages[i] == ManifestPipeline::NoStage
		                ? ShaderType::Unknown
		                : modules[pipeline.stages[i]].stage;
	}
	const bool tessellation = stages[0] == ShaderType::Local;
	const bool mesh         = stages[0] == ShaderType::Mesh;
	const bool linked       = tessellation ? stages[1] == ShaderType::TessellationControl &&
	                                       stages[2] == ShaderType::TessellationEvaluation
	                                       : (stages[0] == ShaderType::Vertex || mesh) &&
	                                       stages[1] == ShaderType::Unknown &&
	                                       stages[2] == ShaderType::Unknown;
	if (!linked || (stages[3] != ShaderType::Unknown && stages[3] != ShaderType::Pixel)) {
		std::string names;
		for (const auto stage: stages) {
			const auto name = StageName(stage);
			names += fmt::format("{}{}", names.empty() ? "" : ",", name.empty() ? "-" : name);
		}
		return fmt::format("stages {}", names);
	}
	const auto&    vertex     = std::get<ShaderVertexInputInfo>(modules[pipeline.stages[0]].input);
	const auto&    input      = pipeline.key.vertex_input;
	const uint32_t attributes = input.attribute_count;
	const uint32_t bindings   = input.binding_count;
	const uint32_t expected   = mesh ? 0u : static_cast<uint32_t>(vertex.resources_num);
	if (attributes != expected || (mesh && bindings != 0)) {
		return fmt::format("{} vertex attributes for a {} stage that reads {}", attributes,
		                   StageName(stages[0]), expected);
	}
	for (uint32_t i = 0; i < attributes; i++) {
		const uint32_t binding = input.attributes[i].binding;
		if (binding >= bindings) {
			return fmt::format("vertex attribute {} reads binding {} of {}", i, binding, bindings);
		}
	}
	const auto&    s        = pipeline.key.static_params;
	const auto     topology = s.topology;
	const uint32_t points   = s.patch_control_points;
	const uint32_t drawn    = tessellation ? vertex.tess.input_control_points
	                          : !mesh && topology == vk::PrimitiveTopology::ePatchList ? 3u
	                                                                                   : 0u;
	if (points != drawn ||
	    (tessellation && (points == 0 || topology != vk::PrimitiveTopology::ePatchList))) {
		return fmt::format("patches of {} points where its draws have {}", points, drawn);
	}
#if defined(ANYPS5_KYTY)
	if (const uint32_t merged = s.merged_hull; merged != (tessellation ? vertex.tess.merged_hull : 0u)) {
		return fmt::format("a {} hull key where its stages are {}", merged != 0 ? "merged" : "split",
		                   merged != 0 ? "split" : "merged");
	}
#endif
	if ((s.mesh_layer_base != 0u || s.mesh_layer_count != 0u) && (!mesh || s.mesh_layer_count == 0u)) {
		return fmt::format("mesh layer window {}+{} on a {} pipeline", s.mesh_layer_base,
		                   s.mesh_layer_count, StageName(stages[0]));
	}
	return {};
}

std::string LayoutText(uint64_t key, ShaderTessellationInputInfo layout) {
	std::string text = fmt::format("T {:016x}", key);
	TextWriter  w(text);
#if defined(ANYPS5_KYTY)
	auto& [input_control_points, output_control_points, ls_stride, hs_stride, patch_base,
	       patch_size, domain, partitioning, output_topology, merged_hull] = layout;
	w.Dec("mh", merged_hull, 0u);
#else
	auto& [input_control_points, output_control_points, ls_stride, hs_stride, patch_base,
	       patch_size, domain, partitioning, output_topology] = layout;
#endif
	w.Dec("icp", input_control_points, 0u);
	w.Dec("ocp", output_control_points, 0u);
	w.Dec("ls", ls_stride, 0u);
	w.Dec("hs", hs_stride, 0u);
	w.Dec("pb", patch_base, 0u);
	w.Dec("psize", patch_size, 0u);
	w.Dec("domain", domain, 0u);
	w.Dec("part", partitioning, 0u);
	w.Dec("topo", output_topology, 0u);
	return text;
}

bool ReadLayout(std::span<const std::string_view>                 tokens,
                std::pair<uint64_t, ShaderTessellationInputInfo>& entry) {
	if (tokens.empty() || !ParseNumber(tokens[0], entry.first, 16)) return false;
	TextReader r(tokens.subspan(1));
#if defined(ANYPS5_KYTY)
	auto& [input_control_points, output_control_points, ls_stride, hs_stride, patch_base,
	       patch_size, domain, partitioning, output_topology, merged_hull] = entry.second;
	r.Dec("mh", merged_hull, 0u);
#else
	auto& [input_control_points, output_control_points, ls_stride, hs_stride, patch_base,
	       patch_size, domain, partitioning, output_topology] = entry.second;
#endif
	r.Dec("icp", input_control_points, 0u);
	r.Dec("ocp", output_control_points, 0u);
	r.Dec("ls", ls_stride, 0u);
	r.Dec("hs", hs_stride, 0u);
	r.Dec("pb", patch_base, 0u);
	r.Dec("psize", patch_size, 0u);
	r.Dec("domain", domain, 0u);
	r.Dec("part", partitioning, 0u);
	r.Dec("topo", output_topology, 0u);
	return r.ok;
}

}

void NormalizeManifestInput(ManifestModule& module) {
	if (module.stage != ShaderType::Compute) {
		module.push_data_cursor = ShaderRecompiler::IR::PushData::GraphicsStageCursor(module.stage);
	}
	if (auto* vertex = std::get_if<ShaderVertexInputInfo>(&module.input)) {
		for (int i = 0; i < vertex->resources_num; i++) {
			vertex->resources[i].UpdateAddress48(0);
		}
		for (int i = 0; i < vertex->buffers_num; i++) {
			vertex->buffers[i].addr = 0;
		}
		if (module.stage == ShaderType::Mesh) {
			vertex->mesh.host_subgroup_size = 0;
		}
		std::ranges::fill(vertex->clip_space.half_extent, 0.0f);
		if (module.stage == ShaderType::Vertex) vertex->indirect_draw = false;
		vertex->stage = {};
	} else if (auto* pixel = std::get_if<ShaderPixelInputInfo>(&module.input)) {
		pixel->parameter_mode = ShaderPixelParameterKeyMode(*pixel);
		for (uint32_t index = 0; index < pixel->target_export_mapping.size(); index++) {
			if (ShaderPixelExportMappingIsData(*pixel, index)) pixel->target_export_mapping[index] = {};
		}
		pixel->stage = {};
	} else {
		auto& compute                      = std::get<ShaderComputeInputInfo>(module.input);
		compute.host_subgroup_size         = 0;
		compute.async_compute              = false;
		compute.lds_storage                = false;
		compute.dispatch_thread_dimensions = false;
		compute.dispatch_indirect_threads  = false;
		module.push_data_cursor            = 0;
		std::ranges::fill(compute.dispatch_threads_num, 0u);
		std::ranges::fill(compute.workgroup_counts, 0u);
		compute.indirect_args_address = 0;
		compute.stage                 = {};
	}
}

uint64_t ManifestModuleIdentity(const ManifestModule&     module,
                                std::span<const uint32_t> static_state) {
	Writer writer;
	auto   stage = static_cast<uint8_t>(module.stage);
	IoAll(writer, stage, module.code_hash, module.back_hash, module.user_data_count,
	      module.push_data_cursor, module.specialization);
	auto modes = static_cast<uint8_t>(uint32_t(module.runtime_samplers) | (uint32_t(module.runtime_buffers) << 1u) |
	                                  (uint32_t(module.generic_graphics) << 2u));
	if (modes != 0) Io(writer, modes);
	writer.Raw(static_state.data(), static_state.size_bytes());
	if (!module.function_code.empty()) {
		auto linked = XXH3_64bits(module.function_code.data(), module.function_code.size() * sizeof(uint32_t));
		Io(writer, linked);
	}
	return XXH3_64bits(writer.bytes.data(), writer.bytes.size());
}

ManifestFloatModes ReadManifestFloatModes(const HW::Shader&             shaders,
                                          const std::array<uint64_t, 4>& stage_ids) {
	const auto read = [](const auto& rsrc1) {
		return ManifestFloatMode {.float_mode = rsrc1.float_mode,
		                          .ieee       = rsrc1.ieee_mode,
		                          .dx10_clamp = rsrc1.dx10_clamp,
		                          .recorded   = true};
	};
	const auto&              vs           = shaders.GetVs();
	const bool               tessellation = stage_ids[1] != 0;
	const ManifestFloatModes registers {
	    tessellation ? read(vs.hs_regs.rsrc1) : read(vs.gs_regs.rsrc1), read(vs.hs_regs.rsrc1),
	    read(vs.gs_regs.rsrc1), read(shaders.GetPs().ps_regs.rsrc1)};
	ManifestFloatModes modes {};
	for (size_t i = 0; i < modes.size(); i++) {
		if (stage_ids[i] != 0) {
			modes[i] = registers[i];
		}
	}
	return modes;
}

uint64_t ManifestPipelineIdentity(const ManifestPipeline& pipeline) {
	auto key      = pipeline.key;
	key.stage_ids = {};
	Writer writer;
	auto   stages = pipeline.stages;
	auto   plain  = pipeline.plain_pixel;
	IoAll(writer, stages, plain);
	writer.Raw(&key, sizeof(key));
	if (pipeline.pre_rasterization_library) writer.Raw("prlib", 5);
	return XXH3_64bits(writer.bytes.data(), writer.bytes.size());
}

std::vector<uint8_t> SaveManifest(const PipelineManifest& manifest) {
	struct ModuleLine {
		uint64_t    code = 0;
		uint64_t    back = 0;
		std::string id;
		std::string text;
	};
	std::vector<ModuleLine>  modules;
	std::vector<std::string> ids(manifest.modules.size());
	modules.reserve(manifest.modules.size());
	for (size_t i = 0; i < manifest.modules.size(); i++) {
		auto module = manifest.modules[i];
		NormalizeManifestInput(module);
		auto text = ModuleText(module);
		ids[i]    = ModuleId(text);
		modules.push_back({module.code_hash, module.back_hash, ids[i], std::move(text)});
	}
	std::ranges::sort(modules, {}, [](const ModuleLine& line) {
		return std::tie(line.code, line.back, line.id);
	});
	const auto same_modules = std::ranges::unique(modules, {}, &ModuleLine::id);
	modules.erase(same_modules.begin(), same_modules.end());
	std::vector<std::string> pipelines;
	pipelines.reserve(manifest.pipelines.size());
	for (const auto& pipeline: manifest.pipelines) {
		pipelines.push_back(PipelineText(pipeline, ids));
	}
	std::ranges::sort(pipelines);
	const auto same_pipelines = std::ranges::unique(pipelines);
	pipelines.erase(same_pipelines.begin(), same_pipelines.end());
	auto layouts = manifest.tessellation_layouts;
	std::ranges::sort(layouts, {}, &std::pair<uint64_t, ShaderTessellationInputInfo>::first);
	const auto same_layouts =
	    std::ranges::unique(layouts, {}, &std::pair<uint64_t, ShaderTessellationInputInfo>::first);
	layouts.erase(same_layouts.begin(), same_layouts.end());

	std::string out = fmt::format("{}{}\n", ManifestHeader, ManifestFormat);
	for (const auto& module: modules) {
		out += fmt::format("M {} {}\n", module.id, module.text);
	}
	for (const auto& pipeline: pipelines) {
		out += pipeline;
		out += '\n';
	}
	for (const auto& [key, layout]: layouts) {
		out += LayoutText(key, layout);
		out += '\n';
	}
	return {out.begin(), out.end()};
}

bool LoadManifest(std::span<const uint8_t> bytes, PipelineManifest& manifest, uint32_t* skipped,
                  std::vector<std::string>* unlinked) {
	manifest               = {};
	uint32_t   bad         = 0;
	const auto set_skipped = [&] {
		if (skipped != nullptr) *skipped = bad;
	};
	const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	std::vector<std::string_view> raw_lines;
	bool header_checked = false;
	for (size_t start = 0; start < text.size();) {
		const auto end = text.find('\n', start);
		if (end == std::string_view::npos) {
			bad++;
			break;
		}
		auto line = text.substr(start, end - start);
		start     = end + 1;
		if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
		if (!header_checked) {
			if (line.empty()) continue;
			uint64_t format = 0;
			if (!line.starts_with(ManifestHeader) ||
			    !ParseNumber(line.substr(ManifestHeader.size()), format) ||
			    format != ManifestFormat) {
				set_skipped();
				return false;
			}
			header_checked = true;
			continue;
		}
		if (!line.empty() && line[0] != '#') raw_lines.push_back(line);
	}
	if (!header_checked) {
		set_skipped();
		return false;
	}
	(void)VkNames<vk::Format>();
	(void)VkNames<vk::PrimitiveTopology>();
	(void)VkNames<vk::PolygonMode>();
	const auto tokenize = [](std::string_view line, std::vector<std::string_view>& out) {
		out.clear();
		for (const auto token: Split(line, ' ')) {
			if (!token.empty()) out.push_back(token);
		}
	};
	std::vector<std::string_view> module_lines;
	std::vector<std::string_view> other_lines;
	for (const auto line: raw_lines) {
		if (line.starts_with("M ")) {
			module_lines.push_back(line);
		} else if (line.starts_with("P ") || line.starts_with("T ")) {
			other_lines.push_back(line);
		}
	}
	struct ParsedModule {
		std::string_view id;
		ManifestModule   module;
		bool             ok = false;
	};
	std::vector<ParsedModule> parsed_modules(module_lines.size());
	Common::ParallelFor(module_lines.size(), [&](size_t i) {
		std::vector<std::string_view> tokens;
		tokenize(module_lines[i], tokens);
		if (tokens.size() < 2 || tokens[0] != "M") return;
		parsed_modules[i].id = tokens[1];
		parsed_modules[i].ok = ReadModule(std::span(tokens).subspan(2), parsed_modules[i].module);
	});
	std::unordered_map<std::string_view, uint32_t> modules;
	modules.reserve(module_lines.size());
	manifest.modules.reserve(module_lines.size());
	for (auto& item: parsed_modules) {
		if (!item.ok || !modules.emplace(item.id, static_cast<uint32_t>(manifest.modules.size())).second) {
			bad++;
			continue;
		}
		manifest.modules.push_back(std::move(item.module));
	}
	struct ParsedOther {
		enum class Kind : uint8_t { Invalid, Pipeline, Layout };
		Kind                                             kind = Kind::Invalid;
		ManifestPipeline                                 pipeline;
		std::pair<uint64_t, ShaderTessellationInputInfo> layout;
		std::string                                      unlinked_note;
	};
	std::vector<ParsedOther> parsed_other(other_lines.size());
	Common::ParallelFor(other_lines.size(), [&](size_t i) {
		std::vector<std::string_view> tokens;
		tokenize(other_lines[i], tokens);
		if (tokens.empty()) return;
		if (tokens[0] == "P") {
			ManifestPipeline pipeline;
			if (!ReadPipeline(std::span(tokens).subspan(1), modules, pipeline) ||
			    pipeline.stages[0] == ManifestPipeline::NoStage ||
			    (pipeline.plain_pixel && pipeline.stages[3] == ManifestPipeline::NoStage)) {
				return;
			}
			if (auto error = PipelineLinkError(pipeline, manifest.modules); !error.empty()) {
				if (unlinked != nullptr) {
					std::string ids;
					for (const auto token: std::span(tokens).subspan(1)) {
						if (std::ranges::any_of(PipelineStageKeys, [&](std::string_view key) {
							    return token.starts_with(key) && token.substr(key.size(), 1) == "=";
						    })) {
							ids += fmt::format("{}{}", ids.empty() ? "" : " ", token);
						}
					}
					parsed_other[i].unlinked_note = fmt::format("{} ({})", ids, error);
				}
				return;
			}
			parsed_other[i].kind     = ParsedOther::Kind::Pipeline;
			parsed_other[i].pipeline = pipeline;
		} else if (tokens[0] == "T") {
			std::pair<uint64_t, ShaderTessellationInputInfo> layout;
			if (ReadLayout(std::span(tokens).subspan(1), layout)) {
				parsed_other[i].kind   = ParsedOther::Kind::Layout;
				parsed_other[i].layout = layout;
			}
		}
	});
	manifest.pipelines.reserve(other_lines.size());
	for (auto& item: parsed_other) {
		if (item.kind == ParsedOther::Kind::Pipeline) {
			manifest.pipelines.push_back(item.pipeline);
		} else if (item.kind == ParsedOther::Kind::Layout) {
			manifest.tessellation_layouts.push_back(item.layout);
		} else {
			bad++;
			if (unlinked != nullptr && !item.unlinked_note.empty()) {
				unlinked->push_back(std::move(item.unlinked_note));
			}
		}
	}
	set_skipped();
	return true;
}

std::vector<ComputeRecipeVariant> SynthesizeComputeVariants(const ShaderComputeInputInfo&             base_input,
                                                            const ShaderRecompiler::IR::Program&      program,
                                                            const ShaderRecompiler::IR::ResourcePlan& plan,
                                                            std::span<const ManifestModule>           recorded) {
	std::vector<ComputeRecipeVariant> variants;
	const auto add_variant = [&](const ShaderComputeInputInfo& input,
	                             ShaderRecompiler::IR::ResourceSpecialization shape, bool selections = false) {
		ShaderRecompiler::IR::NormalizeComputeRecipe(plan, shape);
		ShaderRecompiler::IR::ReadStridesAtRunTime(plan, shape);
		if (selections) ShaderRecompiler::IR::AddComputeSelectionForms(plan, shape);
		ShaderRecompiler::IR::PadComputeSelections(plan, shape);
		const bool duplicate = std::ranges::any_of(variants, [&](const ComputeRecipeVariant& existing) {
			return existing.specialization == shape;
		});
		if (!duplicate) {
			variants.push_back({.input = input, .specialization = std::move(shape)});
		}
	};
	const auto roots_fit = [&](const auto& slots, const auto& resources, uint32_t none, auto fixed) {
		for (size_t i = 0; i < resources.size(); ++i) {
			if (slots[i].indirect_root == none || fixed(static_cast<uint32_t>(i))) continue;
			const auto source = resources[i].source;
			if (slots[i].indirect_root != i || source >= plan.descriptor_sources.size() ||
			    !plan.descriptor_sources[source].indirect_descriptor) {
				return false;
			}
		}
		return true;
	};
	for (const auto& sample: recorded) {
		const auto* sample_input = std::get_if<ShaderComputeInputInfo>(&sample.input);
		if (sample.stage != ShaderType::Compute || sample_input == nullptr ||
		    !ShaderRecompiler::IR::ResourceSpecializationFits(program, sample.specialization)) {
			continue;
		}
		auto shape = sample.specialization;
		ShaderRecompiler::IR::NormalizeComputeRecipe(plan, shape);
		const auto data        = ShaderRecompiler::IR::ComputeDataImages(plan, shape);
		const auto fixed_image = [&](uint32_t root) { return root < data.size() && data[root] != 0u; };
		const auto none = [](uint32_t) { return false; };
		if (!roots_fit(shape.images, plan.info.images, ShaderRecompiler::IR::ImageResource::NoIndirectImage, fixed_image) ||
		    !roots_fit(shape.samplers, plan.info.samplers, ShaderRecompiler::IR::SamplerResource::NoIndirectSampler, none) ||
		    !roots_fit(shape.buffers, plan.info.buffers, ShaderRecompiler::IR::BufferResource::NoIndirectBuffer, none)) {
			continue;
		}
		auto input          = base_input;
		input.async_compute = false;
		add_variant(input, shape);
	}
	if (!variants.empty()) {
		return variants;
	}
	using Numeric   = Prospero::TextureNumericClass;
	using Dimension = ShaderRecompiler::Decoder::ImageDimension;
	ShaderRecompiler::IR::ResourceSpecialization base;
	base.buffers.resize(plan.info.buffers.size());
	for (size_t i = 0; i < base.buffers.size(); ++i) {
		if (plan.info.buffers[i].formatted) base.buffers[i].descriptor_format = Prospero::BufferFormat::k32Float;
	}
	base.samplers.resize(plan.info.samplers.size());
	base.images.resize(plan.info.images.size());
	for (size_t i = 0; i < base.images.size(); ++i) {
		const auto& resource = plan.info.images[i];
		auto&       view     = base.images[i];
		view.dimension       = resource.dimension == Dimension::Unknown ? Dimension::Dim2D : resource.dimension;
		view.numeric_class   = resource.atomic ? Numeric::Uint : Numeric::Float;
		view.cube            = resource.cube;
	}
	auto input          = base_input;
	input.async_compute = false;
	add_variant(input, base);
	add_variant(input, std::move(base), true);
	return variants;
}

bool ManifestHasGenericForm(const ManifestModule& module) {
	const auto stage = module.stage;
	return !module.generic_graphics &&
	       (stage == ShaderType::Vertex || stage == ShaderType::Pixel || stage == ShaderType::Mesh);
}

bool ManifestServedByGenericForm(const ManifestModule& module) {
	return ManifestHasGenericForm(module) && !module.runtime_samplers && !module.runtime_buffers;
}

ManifestModule ManifestGenericForm(const ManifestModule& module) {
	return {.stage            = module.stage,
	        .code_hash        = module.code_hash,
	        .back_hash        = module.back_hash,
	        .user_data_count  = module.user_data_count,
	        .push_data_cursor = ShaderRecompiler::IR::PushData::GraphicsStageCursor(module.stage),
	        .generic_graphics = true,
	        .input            = module.input};
}

void MergeLoadedManifest(PipelineManifest& all, std::unordered_map<uint64_t, uint32_t>& module_index,
                         std::unordered_map<uint64_t, uint32_t>& pipeline_index, std::unordered_set<uint32_t>& mixed_float_modes,
                         PipelineManifest& loaded, bool generic_forms, const std::function<void(ManifestModule&)>& host_input,
                         std::vector<uint32_t>* exact_map, std::vector<uint32_t>* generic_map) {
	const auto static_key = [](const ManifestModule& module) {
		std::vector<uint32_t> key;
		std::visit([&](const auto& input) { BuildStageStaticKey(input, key); }, module.input);
		return key;
	};
	const auto merge_float_modes = [](ManifestFloatModes& known, const ManifestFloatModes& seen) {
		bool mixed = false;
		for (size_t i = 0; i < known.size(); i++) {
			if (!seen[i].recorded) continue;
			if (!known[i].recorded) {
				known[i] = seen[i];
			} else if (known[i] != seen[i]) {
				mixed = true;
			}
		}
		return mixed;
	};
	const auto add_module = [&](ManifestModule&& module) {
		const auto [found, inserted] =
		    module_index.try_emplace(ManifestModuleIdentity(module, static_key(module)), static_cast<uint32_t>(all.modules.size()));
		if (inserted) all.modules.push_back(std::move(module));
		return found->second;
	};
	const auto add_pipeline = [&](const ManifestPipeline& pipeline) {
		const auto [found, inserted] =
		    pipeline_index.try_emplace(ManifestPipelineIdentity(pipeline), static_cast<uint32_t>(all.pipelines.size()));
		if (inserted) {
			all.pipelines.push_back(pipeline);
		} else if (merge_float_modes(all.pipelines[found->second].float_modes, pipeline.float_modes)) {
			mixed_float_modes.insert(found->second);
		}
	};
	std::vector<uint32_t> indices(loaded.modules.size());
	std::vector<uint32_t> generic_indices(loaded.modules.size(), ManifestPipeline::NoStage);
	for (size_t i = 0; i < loaded.modules.size(); i++) {
		auto& module = loaded.modules[i];
		if (host_input) host_input(module);
		if (generic_forms && ManifestHasGenericForm(module)) {
			generic_indices[i] = add_module(ManifestGenericForm(module));
		}
		const bool generic = module.generic_graphics;
		indices[i]         = add_module(std::move(module));
		if (generic) generic_indices[i] = indices[i];
	}
	static_assert(ManifestNoStage == ManifestPipeline::NoStage);
	for (auto& pipeline: loaded.pipelines) {
		const auto projections = GenericStageProjections(pipeline.stages, indices, generic_indices);
		for (auto& stage: pipeline.stages) {
			if (stage != ManifestPipeline::NoStage) stage = indices[stage];
		}
		for (const auto& stages: projections) {
			auto candidate        = pipeline;
			candidate.stages      = stages;
			candidate.from_assets = false;
			add_pipeline(candidate);
		}
		add_pipeline(pipeline);
	}
	if (exact_map != nullptr) *exact_map = std::move(indices);
	if (generic_map != nullptr) *generic_map = std::move(generic_indices);
}

std::optional<ShaderRecompiler::ShaderSource> PrepareManifestShader(
    const ManifestModule& record, std::span<const uint32_t> code,
    const ShaderRecompiler::CompileOptions& options, std::string& refusal) {
	auto source = ShaderRecompiler::PrepareShaderSource(code, options);
	if (source.unsupported_call_pc != UINT32_MAX) {
		refusal = fmt::format("unsupported_call_pc_{:x}", source.unsupported_call_pc);
	} else if (source.calls.empty() != record.function_code.empty()) {
		refusal = source.calls.empty() ? "function_code_without_calls" : fmt::format("calls_{}", source.calls.size());
	} else if (!source.calls.empty() && !ShaderRecompiler::LinkShaderSource(source, record.function_code)) {
		refusal = "function_code_does_not_fit";
	} else {
		return source;
	}
	return {};
}

static void NormalizeManifestRecipe(const ManifestModule& record, const ShaderRecompiler::IR::ResourcePlan& plan,
                                    ShaderRecompiler::IR::ResourceSpecialization& specialization) {
	if (record.stage != ShaderType::Compute || record.generic_graphics) return;
	ShaderRecompiler::IR::NormalizeComputeRecipe(plan, specialization);
	ShaderRecompiler::IR::PadComputeSelections(plan, specialization);
}

bool ResolveManifestSpecialization(const ManifestModule& record, const ShaderRecompiler::IR::Program& program,
                                   const ShaderRecompiler::IR::ResourcePlan& plan,
                                   ShaderRecompiler::IR::ResourceSpecialization& specialization,
                                   std::string& refusal) {
	if (record.generic_graphics) {
		const char* shape_refusal = "shape";
		if (ShaderRecompiler::IR::GenericGraphicsShape(plan, specialization, &shape_refusal)) return true;
		refusal = shape_refusal;
	} else {
		if (ShaderRecompiler::IR::ResourceSpecializationFits(program, specialization)) {
			NormalizeManifestRecipe(record, plan, specialization);
			return true;
		}
		refusal = "specialization_does_not_fit";
	}
	return false;
}

void FinishManifestSpecialization(const ManifestModule& record, const ShaderRecompiler::IR::ResourcePlan& plan,
                                  bool runtime_stride, ShaderRecompiler::IR::ResourceSpecialization& specialization,
                                  ShaderRecompiler::IR::ResourceSpecialization* addressed) {
	if (runtime_stride) ShaderRecompiler::IR::ReadStridesAtRunTime(plan, specialization);
	if (addressed != nullptr) *addressed = specialization;
#if defined(ANYPS5_KYTY)
	if (record.stage == ShaderType::Compute && !record.generic_graphics)
		ShaderRecompiler::IR::ShareNullBufferVariants(plan, specialization, runtime_stride);
#endif
}

void NormalizeManifestSpecialization(const ManifestModule& record, const ShaderRecompiler::IR::ResourcePlan& plan,
                                     bool runtime_stride, ShaderRecompiler::IR::ResourceSpecialization& specialization,
                                     ShaderRecompiler::IR::ResourceSpecialization* addressed) {
	NormalizeManifestRecipe(record, plan, specialization);
	FinishManifestSpecialization(record, plan, runtime_stride, specialization, addressed);
}

}
