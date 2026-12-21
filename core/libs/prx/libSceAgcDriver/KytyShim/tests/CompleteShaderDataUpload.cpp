#include "graphics/host_gpu/renderer/render.h"
#include "graphics/shader/shader.h"

#include <array>
#include <cstdint>
#include <cstdio>

extern "C" int RunKytyCompleteShaderDataUploadTest(int argc, char** argv) {
	(void)argc;
	(void)argv;
	using namespace Libs::Graphics;
	using BindingKind = ShaderRecompiler::IR::DescriptorBindingKind;

	int failures = 0;
	const auto check = [&](bool ok, const char* name) {
		if (!ok) {
			std::printf("FAILED: %s\n", name);
			++failures;
		}
	};

	ShaderModule module {};
	module.info.bindings.clip_plane_dwords = 4u;
	module.info.bindings.draw_word_count   = 2u;
	module.info.bindings.descriptor_counts[static_cast<size_t>(BindingKind::ShaderData)] = 1u;

	ShaderRecompiler::IR::ResourceSnapshot snapshot {};
	ShaderStageRuntime                     runtime {.module = &module, .resources = &snapshot};
	PreparedBindings                       prepared {};
	prepared.runtime = &runtime;
	prepared.shader_data.assign(module.info.bindings.ShaderDataDwords(), 0u);

	const std::array<uint32_t, 4> clip_planes {0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
	const std::array<uint32_t, 2> draw_words {0xaaaa5555u, 0x5555aaaau};

	RenderExecutor::CompleteShaderData(prepared, clip_planes, draw_words);

	const auto& layout = module.info.bindings;
	for (uint32_t i = 0; i < clip_planes.size(); ++i) {
		check(prepared.shader_data[layout.ClipPlaneDword() + i] == clip_planes[i], "clip plane word copied");
	}
	for (uint32_t i = 0; i < draw_words.size(); ++i) {
		check(prepared.shader_data[layout.DrawWordDword() + i] == draw_words[i], "draw word copied");
	}
	check(prepared.shader_data_buffer.buffer == nullptr, "no premature ShaderData buffer upload");

	ShaderModule empty_module {};
	empty_module.info.bindings.descriptor_counts[static_cast<size_t>(BindingKind::ShaderData)] = 1u;
	ShaderStageRuntime empty_runtime {.module = &empty_module, .resources = &snapshot};
	PreparedBindings   empty_prepared {};
	empty_prepared.runtime = &empty_runtime;
	empty_prepared.shader_data.assign(4u, 0xdeadbeefu);

	RenderExecutor::CompleteShaderData(empty_prepared, {}, {});
	check(empty_prepared.shader_data[0] == 0xdeadbeefu, "early return preserves shader_data");
	check(empty_prepared.shader_data_buffer.buffer == nullptr, "early return leaves shader_data_buffer null");

	if (failures != 0) {
		std::printf("kyty_shim_complete_shader_data_upload: %d failed\n", failures);
		return failures;
	}
	std::printf("kyty_shim_complete_shader_data_upload: ok\n");
	return 0;
}
