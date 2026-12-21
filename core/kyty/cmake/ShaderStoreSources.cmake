function(kyty_shader_store_sources result kyty_dir)
    set(pipeline "${kyty_dir}/graphics/host_gpu/renderer/pipeline")
    set(pipeline_sources
        pipelineLinkedStore.h
        pipelineProgramHash.cpp
        pipelineShaderModule.cpp
        pipelineShaderOptions.cpp
        pipelineShaderOptions.h
        pipelineStoreFormat.h
        pipelineStoreRecord.cpp
        pipelineStoreTypes.h
        storedSpirv.cpp
        storedSpirv.h)
    list(TRANSFORM pipeline_sources PREPEND "${pipeline}/")
    if(CMAKE_SCRIPT_MODE_FILE)
        file(GLOB_RECURSE sources
            "${kyty_dir}/graphics/shader/*.cpp" "${kyty_dir}/graphics/shader/*.h" "${kyty_dir}/graphics/shader/*.inc")
    else()
        file(GLOB_RECURSE sources CONFIGURE_DEPENDS
            "${kyty_dir}/graphics/shader/*.cpp" "${kyty_dir}/graphics/shader/*.h" "${kyty_dir}/graphics/shader/*.inc")
    endif()
    list(REMOVE_ITEM sources "${kyty_dir}/graphics/shader/recompiler/ir/passes/SrtWalker.cpp")
    list(APPEND sources ${pipeline_sources}
        "${kyty_dir}/graphics/guest_gpu/gpu_defs.h" "${kyty_dir}/graphics/guest_gpu/gpu_format.cpp"
        "${kyty_dir}/graphics/guest_gpu/gpu_format.h" "${kyty_dir}/graphics/host_gpu/renderer/renderTargetLimits.h"
        "${kyty_dir}/graphics/host_gpu/shaders/gpu_mesh_indirect.task")
    set(proof_dir "${kyty_dir}/../shader/recompiler")
    file(GLOB_RECURSE proof_sources "${proof_dir}/*.hpp" "${proof_dir}/*.cpp" "${proof_dir}/*.inc" "${proof_dir}/*.h")
    list(APPEND sources ${proof_sources})
    list(SORT sources)
    set(${result} "${sources}" PARENT_SCOPE)
endfunction()
