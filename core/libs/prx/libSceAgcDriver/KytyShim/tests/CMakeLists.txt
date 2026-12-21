if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    if(WIN32)
    add_test_executable(kyty_shim_pm4_shader_registers_tests
            ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ShaderRegisters.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ShaderRegistersMain.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_pm4_shader_registers_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_pm4_shader_registers_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_pm4_shader_registers_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_pm4_shader_registers_tests PRIVATE
            "$<TARGET_GENEX_EVAL:kyty_shim_pm4_shader_registers_tests,$<TARGET_PROPERTY:Kyty::gpu,INTERFACE_LINK_LIBRARIES>>"
            Kyty::gpu libSceAgcDriver libkernel libc)
    else()
        target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ShaderRegisters.cpp)
        add_test_executable(kyty_shim_pm4_shader_registers_tests ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ShaderRegistersMain.cpp)
        target_link_libraries(kyty_shim_pm4_shader_registers_tests PRIVATE libSceAgcDriver libkernel libc)
    endif()
    add_test(NAME kyty_shim_pm4_shader_registers COMMAND kyty_shim_pm4_shader_registers_tests)
    set_tests_properties(kyty_shim_pm4_shader_registers PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_FALLBACKS=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_pm4_shader_registers: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
add_test_executable(kyty_shim_half_fallback_tests ${CMAKE_CURRENT_SOURCE_DIR}/HalfFallback.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_half_fallback_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_half_fallback_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_half_fallback_tests)
if(MINGW)
    target_link_libraries(kyty_shim_half_fallback_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_half_fallback_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_half_fallback COMMAND kyty_shim_half_fallback_tests)
set_tests_properties(kyty_shim_half_fallback PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_half_fallback: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_table_dynamic_vfetch_ir_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableDynamicVfetchIr.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_table_dynamic_vfetch_ir_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_table_dynamic_vfetch_ir_tests)
if(MINGW)
    target_link_libraries(kyty_shim_table_dynamic_vfetch_ir_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_table_dynamic_vfetch_ir_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_table_dynamic_vfetch_ir COMMAND kyty_shim_table_dynamic_vfetch_ir_tests)
set_tests_properties(kyty_shim_table_dynamic_vfetch_ir PROPERTIES TIMEOUT 30
        PASS_REGULAR_EXPRESSION "kyty_shim_table_dynamic_vfetch_ir: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_thin_execute_tests ${CMAKE_CURRENT_SOURCE_DIR}/ThinExecute.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_thin_execute_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_thin_execute_tests)
if(MINGW)
    target_link_libraries(kyty_shim_thin_execute_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_thin_execute_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_thin_execute COMMAND kyty_shim_thin_execute_tests)
set_tests_properties(kyty_shim_thin_execute PROPERTIES TIMEOUT 30
        PASS_REGULAR_EXPRESSION "kyty_shim_thin_execute: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_frame_profile_tests ${CMAKE_CURRENT_SOURCE_DIR}/FrameProfile.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_frame_profile_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_frame_profile_tests)
if(MINGW)
    target_link_libraries(kyty_shim_frame_profile_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_frame_profile_tests PRIVATE Kyty::gpu libkernel libc)
if(Python3_Interpreter_FOUND)
    add_test(NAME kyty_shim_frame_profile COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/tests/test_frame_profile.py $<TARGET_FILE:kyty_shim_frame_profile_tests>
            $<TARGET_FILE:kyty_shim_frame_profile_report_tests>)
    set_tests_properties(kyty_shim_frame_profile PROPERTIES TIMEOUT 60)
endif()

add_test_executable(kyty_shim_frame_profile_report_tests ${CMAKE_CURRENT_SOURCE_DIR}/FrameProfileReport.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_frame_profile_report_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_frame_profile_report_tests)
if(MINGW)
    target_link_libraries(kyty_shim_frame_profile_report_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_frame_profile_report_tests PRIVATE Kyty::gpu libkernel libc)
foreach(mode unit default off explicit)
    add_test(NAME kyty_shim_frame_profile_report_${mode} COMMAND kyty_shim_frame_profile_report_tests
            ${CMAKE_CURRENT_BINARY_DIR}/frame_profile_report_scratch ${mode})
    set_tests_properties(kyty_shim_frame_profile_report_${mode} PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "kyty_shim_frame_profile_report: ok ${mode}" FAIL_REGULAR_EXPRESSION "FAILED")
endforeach()
endif()

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    if(WIN32)
    add_test_executable(kyty_shim_pm4_write_data_tests ${CMAKE_CURRENT_SOURCE_DIR}/Pm4WriteData.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/Pm4WriteDataMain.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_pm4_write_data_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_pm4_write_data_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_pm4_write_data_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_pm4_write_data_tests PRIVATE
            "$<TARGET_GENEX_EVAL:kyty_shim_pm4_write_data_tests,$<TARGET_PROPERTY:Kyty::gpu,INTERFACE_LINK_LIBRARIES>>"
            Kyty::gpu libSceAgcDriver libkernel libc)
    else()
        target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Pm4WriteData.cpp)
        add_test_executable(kyty_shim_pm4_write_data_tests ${CMAKE_CURRENT_SOURCE_DIR}/Pm4WriteDataMain.cpp)
        target_link_libraries(kyty_shim_pm4_write_data_tests PRIVATE libSceAgcDriver libkernel libc)
    endif()
    add_test(NAME kyty_shim_pm4_write_data COMMAND kyty_shim_pm4_write_data_tests)
    set_tests_properties(kyty_shim_pm4_write_data PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_FALLBACKS=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_pm4_write_data: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Pm4PrimeUtcl2.cpp)
    add_test_executable(kyty_shim_pm4_prime_utcl2_tests ${CMAKE_CURRENT_SOURCE_DIR}/Pm4PrimeUtcl2Main.cpp)
    target_link_libraries(kyty_shim_pm4_prime_utcl2_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_pm4_prime_utcl2 COMMAND kyty_shim_pm4_prime_utcl2_tests)
    set_tests_properties(kyty_shim_pm4_prime_utcl2 PROPERTIES TIMEOUT 30
            PASS_REGULAR_EXPRESSION "kyty_shim_pm4_prime_utcl2: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
add_test_executable(kyty_shim_cfg_dominance_tests ${CMAKE_CURRENT_SOURCE_DIR}/CfgDominance.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_cfg_dominance_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_cfg_dominance_tests)
if(MINGW)
    target_link_libraries(kyty_shim_cfg_dominance_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_cfg_dominance_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_cfg_dominance COMMAND kyty_shim_cfg_dominance_tests)
set_tests_properties(kyty_shim_cfg_dominance PROPERTIES TIMEOUT 30
        PASS_REGULAR_EXPRESSION "kyty_shim_cfg_dominance: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

add_test_executable(kyty_shim_half_profile_tests ${CMAKE_CURRENT_SOURCE_DIR}/HalfProfile.cpp)
configure_host_test_executable(kyty_shim_half_profile_tests)
if(MINGW)
    target_link_libraries(kyty_shim_half_profile_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_half_profile_tests PRIVATE Kyty::gpu libkernel libc)
target_include_directories(kyty_shim_half_profile_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/xxHash ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
add_test(NAME kyty_shim_half_profile COMMAND kyty_shim_half_profile_tests)
set_tests_properties(kyty_shim_half_profile PROPERTIES TIMEOUT 20)

add_test_executable(kyty_shim_image_heap_variant_key_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapVariantKey.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_image_heap_variant_key_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_image_heap_variant_key_tests)
if(MINGW)
    target_link_libraries(kyty_shim_image_heap_variant_key_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_image_heap_variant_key_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_image_heap_variant_key COMMAND kyty_shim_image_heap_variant_key_tests)
set_tests_properties(kyty_shim_image_heap_variant_key PROPERTIES TIMEOUT 20)

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ImageAtomicFormats.cpp)
    add_test_executable(kyty_shim_image_atomic_formats_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageAtomicFormatsMain.cpp)
    configure_host_test_executable(kyty_shim_image_atomic_formats_tests)
    target_link_libraries(kyty_shim_image_atomic_formats_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_image_atomic_formats COMMAND kyty_shim_image_atomic_formats_tests)
    add_test(NAME kyty_shim_image_atomic_bindings COMMAND kyty_shim_image_atomic_formats_tests --bindings)
    set_tests_properties(kyty_shim_image_atomic_formats kyty_shim_image_atomic_bindings PROPERTIES TIMEOUT 20)

    add_test_executable(kyty_shim_image_format_diagnostics_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageFormatDiagnostics.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_image_format_diagnostics_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_image_format_diagnostics_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_image_format_diagnostics_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_image_format_diagnostics_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_image_format_diagnostics COMMAND kyty_shim_image_format_diagnostics_tests)
    set_tests_properties(kyty_shim_image_format_diagnostics PROPERTIES TIMEOUT 20)
endif()

find_package(Threads REQUIRED)
add_test_executable(kyty_shim_readback_publication_tests ${CMAKE_CURRENT_SOURCE_DIR}/ReadbackPublication.cpp)
configure_host_test_executable(kyty_shim_readback_publication_tests)
target_include_directories(kyty_shim_readback_publication_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
target_link_libraries(kyty_shim_readback_publication_tests PRIVATE Threads::Threads)
add_test(NAME kyty_shim_readback_publication COMMAND kyty_shim_readback_publication_tests)
set_tests_properties(kyty_shim_readback_publication PROPERTIES TIMEOUT 20)

add_test_executable(kyty_shim_replay_sampling_tests ${CMAKE_CURRENT_SOURCE_DIR}/ReplaySampling.cpp)
configure_host_test_executable(kyty_shim_replay_sampling_tests)
target_include_directories(kyty_shim_replay_sampling_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../tools)
add_test(NAME kyty_shim_replay_sampling COMMAND kyty_shim_replay_sampling_tests)
set_tests_properties(kyty_shim_replay_sampling PROPERTIES TIMEOUT 20)

add_test_executable(kyty_shim_dll_abi_tests ${CMAKE_CURRENT_SOURCE_DIR}/DllAbi.cpp)
configure_host_test_executable(kyty_shim_dll_abi_tests)
target_include_directories(kyty_shim_dll_abi_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
if(ANYPS5_KYTY_DLL)
    add_dependencies(kyty_shim_dll_abi_tests kyty_gpu)
    add_test(NAME kyty_shim_dll_abi COMMAND kyty_shim_dll_abi_tests "${CMAKE_BINARY_DIR}/core/kyty/kyty_gpu.prx")
else()
    add_test(NAME kyty_shim_dll_abi COMMAND kyty_shim_dll_abi_tests)
endif()
set_tests_properties(kyty_shim_dll_abi PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_dll_abi: ok")
add_test(NAME kyty_shim_dll_escape COMMAND kyty_shim_dll_abi_tests escape)
set_tests_properties(kyty_shim_dll_escape PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_gpu: the test filter let an exception escape towards AnyPS5: the filter failed"
        FAIL_REGULAR_EXPRESSION "swallowed")

if(NOT ANYPS5_KYTY_DLL)
add_test_executable(kyty_shim_events_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/Events.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/Events.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Eq/src/Event.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Eq/src/Query.cpp
)
target_include_directories(kyty_shim_events_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(kyty_shim_events_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_events COMMAND kyty_shim_events_tests)
set_tests_properties(kyty_shim_events PROPERTIES TIMEOUT 20)
endif()

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    if(WIN32)
        add_test_executable(kyty_shim_pm4_context_registers_tests
                ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ContextRegisters.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ContextRegistersMain.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/Pm4SxDownconvert.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
        target_include_directories(kyty_shim_pm4_context_registers_tests PRIVATE ${LIBS_INCLUDE_DIR})
        configure_host_test_executable(kyty_shim_pm4_context_registers_tests)
        if(MINGW)
            target_link_libraries(kyty_shim_pm4_context_registers_tests PRIVATE stdc++ gcc_eh)
        endif()
        target_link_libraries(kyty_shim_pm4_context_registers_tests PRIVATE
                "$<TARGET_GENEX_EVAL:kyty_shim_pm4_context_registers_tests,$<TARGET_PROPERTY:Kyty::gpu,INTERFACE_LINK_LIBRARIES>>"
                Kyty::gpu libSceAgcDriver libkernel libc)
    else()
        target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ContextRegisters.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/Pm4SxDownconvert.cpp)
        add_test_executable(kyty_shim_pm4_context_registers_tests ${CMAKE_CURRENT_SOURCE_DIR}/Pm4ContextRegistersMain.cpp)
        target_link_libraries(kyty_shim_pm4_context_registers_tests PRIVATE libSceAgcDriver libkernel libc)
    endif()
    add_test(NAME kyty_shim_pm4_context_registers COMMAND kyty_shim_pm4_context_registers_tests)
    set_tests_properties(kyty_shim_pm4_context_registers PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_FALLBACKS=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_pm4_context_registers: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_pm4_sx_downconvert COMMAND kyty_shim_pm4_context_registers_tests sx)
    set_tests_properties(kyty_shim_pm4_sx_downconvert PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_FALLBACKS=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_pm4_sx_downconvert: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

add_test_executable(kyty_shim_completion_invalidation_tests ${CMAKE_CURRENT_SOURCE_DIR}/CompletionInvalidation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_completion_invalidation_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(kyty_shim_completion_invalidation_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_completion_invalidation COMMAND kyty_shim_completion_invalidation_tests)
set_tests_properties(kyty_shim_completion_invalidation PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_completion_invalidation: ok" FAIL_REGULAR_EXPRESSION "FAILED")

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/HeadlessLayout.cpp)
    add_test_executable(kyty_shim_headless_layout_tests ${CMAKE_CURRENT_SOURCE_DIR}/HeadlessLayoutMain.cpp)
    configure_host_test_executable(kyty_shim_headless_layout_tests)
    target_link_libraries(kyty_shim_headless_layout_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_headless_layout COMMAND kyty_shim_headless_layout_tests)
    set_tests_properties(kyty_shim_headless_layout PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_headless_layout: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/CompileNoticeBlocking.cpp)
    add_test_executable(kyty_shim_compile_notice_blocking_tests ${CMAKE_CURRENT_SOURCE_DIR}/CompileNoticeBlockingMain.cpp)
    configure_host_test_executable(kyty_shim_compile_notice_blocking_tests)
    target_link_libraries(kyty_shim_compile_notice_blocking_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_compile_notice_blocking COMMAND kyty_shim_compile_notice_blocking_tests)
    set_tests_properties(kyty_shim_compile_notice_blocking PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_compile_notice_blocking: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/CrossQueueLabelOrder.cpp)
    add_test_executable(kyty_shim_cross_queue_label_order_tests ${CMAKE_CURRENT_SOURCE_DIR}/CrossQueueLabelOrderMain.cpp)
    configure_host_test_executable(kyty_shim_cross_queue_label_order_tests)
    target_link_libraries(kyty_shim_cross_queue_label_order_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_cross_queue_label_order COMMAND kyty_shim_cross_queue_label_order_tests)
    set_tests_properties(kyty_shim_cross_queue_label_order PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_cross_queue_label_order: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_buffer_write_coverage COMMAND kyty_shim_cross_queue_label_order_tests buffer-write-coverage)
    set_tests_properties(kyty_shim_buffer_write_coverage PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_buffer_write_coverage: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_cross_queue_cpu_kick COMMAND kyty_shim_cross_queue_label_order_tests cpu-kick)
    set_tests_properties(kyty_shim_cross_queue_cpu_kick PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            LABELS "cross_queue_order"
            PASS_REGULAR_EXPRESSION "kyty_shim_cross_queue_cpu_kick: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_cross_queue_label_guest_cpu_read
             COMMAND kyty_shim_cross_queue_label_order_tests guest-cpu-read)
    set_tests_properties(kyty_shim_cross_queue_label_guest_cpu_read PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            LABELS "cross_queue_order"
            PASS_REGULAR_EXPRESSION "kyty_shim_cross_queue_label_guest_cpu_read: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_renderer_shutdown COMMAND kyty_shim_cross_queue_label_order_tests renderer-shutdown)
    set_tests_properties(kyty_shim_renderer_shutdown PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_renderer_shutdown: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_gpu_ordered_release_mem
             COMMAND kyty_shim_cross_queue_label_order_tests gpu-ordered-release-mem)
    set_tests_properties(kyty_shim_gpu_ordered_release_mem PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            LABELS "cross_queue_order"
            PASS_REGULAR_EXPRESSION "kyty_shim_gpu_ordered_release_mem: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_shader_wait_poll
             COMMAND kyty_shim_cross_queue_label_order_tests shader-wait-poll)
    set_tests_properties(kyty_shim_shader_wait_poll PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            LABELS "cross_queue_order"
            PASS_REGULAR_EXPRESSION "kyty_shim_shader_wait_poll: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/OrderedReadback.cpp)
    add_test_executable(kyty_shim_ordered_readback_tests ${CMAKE_CURRENT_SOURCE_DIR}/OrderedReadbackMain.cpp)
    configure_host_test_executable(kyty_shim_ordered_readback_tests)
    target_link_libraries(kyty_shim_ordered_readback_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_ordered_readback COMMAND kyty_shim_ordered_readback_tests)
    set_tests_properties(kyty_shim_ordered_readback PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=1"
            PASS_REGULAR_EXPRESSION "kyty_shim_ordered_readback: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ExactNonFaultReadback.cpp)
    add_test_executable(kyty_shim_exact_nonfault_readback_tests ${CMAKE_CURRENT_SOURCE_DIR}/ExactNonFaultReadbackMain.cpp)
    configure_host_test_executable(kyty_shim_exact_nonfault_readback_tests)
    target_link_libraries(kyty_shim_exact_nonfault_readback_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_exact_nonfault_readback COMMAND kyty_shim_exact_nonfault_readback_tests)
    set_tests_properties(kyty_shim_exact_nonfault_readback PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=1"
            PASS_REGULAR_EXPRESSION "kyty_shim_exact_nonfault_readback: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/PacedIdleSubmit.cpp)
    add_test_executable(kyty_shim_paced_idle_submit_tests ${CMAKE_CURRENT_SOURCE_DIR}/PacedIdleSubmitMain.cpp)
    configure_host_test_executable(kyty_shim_paced_idle_submit_tests)
    target_link_libraries(kyty_shim_paced_idle_submit_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_paced_idle_submit COMMAND kyty_shim_paced_idle_submit_tests)
    set_tests_properties(kyty_shim_paced_idle_submit PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=1"
            LABELS "cross_queue_order"
            PASS_REGULAR_EXPRESSION "kyty_shim_paced_idle_submit: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_label_order_tests ${CMAKE_CURRENT_SOURCE_DIR}/LabelOrder.cpp)
    configure_host_test_executable(kyty_shim_label_order_tests)
    target_include_directories(kyty_shim_label_order_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
    add_test(NAME kyty_shim_label_order COMMAND kyty_shim_label_order_tests)
    set_tests_properties(kyty_shim_label_order PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_label_order: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    add_test_executable(kyty_shim_settled_metadata_tests ${CMAKE_CURRENT_SOURCE_DIR}/SettledMetadata.cpp)
    configure_host_test_executable(kyty_shim_settled_metadata_tests)
    target_include_directories(kyty_shim_settled_metadata_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
    add_test(NAME kyty_shim_settled_metadata COMMAND kyty_shim_settled_metadata_tests)
    set_tests_properties(kyty_shim_settled_metadata PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_settled_metadata: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    add_test_executable(kyty_shim_gpu_write_epochs_tests ${CMAKE_CURRENT_SOURCE_DIR}/GpuWriteEpochs.cpp)
    configure_host_test_executable(kyty_shim_gpu_write_epochs_tests)
    target_include_directories(kyty_shim_gpu_write_epochs_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
    add_test(NAME kyty_shim_gpu_write_epochs COMMAND kyty_shim_gpu_write_epochs_tests)
    set_tests_properties(kyty_shim_gpu_write_epochs PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_gpu_write_epochs: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    add_test_executable(kyty_shim_signal_safety_tests ${CMAKE_CURRENT_SOURCE_DIR}/SignalSafety.cpp)
    target_include_directories(kyty_shim_signal_safety_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(kyty_shim_signal_safety_tests PRIVATE libkernel libc)
    add_test(NAME kyty_shim_signal_safety COMMAND kyty_shim_signal_safety_tests)
    set_tests_properties(kyty_shim_signal_safety PROPERTIES TIMEOUT 120
            PASS_REGULAR_EXPRESSION "kyty_shim_signal_safety: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/WriteFaultTracking.cpp)
    if(WIN32)
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/WriteFaultTracking.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES COMPILE_OPTIONS "-fno-extern-tls-init")
    endif()
    add_test_executable(kyty_shim_write_fault_tracking_tests ${CMAKE_CURRENT_SOURCE_DIR}/WriteFaultTrackingMain.cpp)
    configure_host_test_executable(kyty_shim_write_fault_tracking_tests)
    target_link_libraries(kyty_shim_write_fault_tracking_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_write_fault_tracking COMMAND kyty_shim_write_fault_tracking_tests)
    set_tests_properties(kyty_shim_write_fault_tracking PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "kyty_shim_write_fault_tracking: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT WIN32 OR NOT ANYPS5_KYTY_DLL)
    if(WIN32)
        add_test_executable(kyty_shim_tracker_transitions_tests ${CMAKE_CURRENT_SOURCE_DIR}/TrackerTransitions.cpp
                ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/pageManager.cpp
                ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/memoryTracker.cpp
                ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/trackerTrace.cpp)
        target_include_directories(kyty_shim_tracker_transitions_tests PRIVATE ${LIBS_INCLUDE_DIR}
                $<TARGET_PROPERTY:Kyty::gpu,INTERFACE_INCLUDE_DIRECTORIES>)
        target_compile_definitions(kyty_shim_tracker_transitions_tests PRIVATE FMT_HEADER_ONLY=1)
        add_dependencies(kyty_shim_tracker_transitions_tests kyty_gpu)
        target_link_libraries(kyty_shim_tracker_transitions_tests PRIVATE synchronization)
        configure_host_test_executable(kyty_shim_tracker_transitions_tests)
    else()
        add_test_executable(kyty_shim_tracker_transitions_tests ${CMAKE_CURRENT_SOURCE_DIR}/TrackerTransitions.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
        target_include_directories(kyty_shim_tracker_transitions_tests PRIVATE ${LIBS_INCLUDE_DIR})
        target_link_libraries(kyty_shim_tracker_transitions_tests PRIVATE Kyty::gpu libkernel libc)
    endif()
    add_test(NAME kyty_shim_tracker_transitions COMMAND kyty_shim_tracker_transitions_tests)
    set_tests_properties(kyty_shim_tracker_transitions PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "kyty_shim_tracker_transitions: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    if(WIN32)
        set_tests_properties(kyty_shim_tracker_transitions PROPERTIES TIMEOUT 30)
    endif()
endif()

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    add_test_executable(kyty_shim_tracker_replay_tests
            ${CMAKE_CURRENT_SOURCE_DIR}/TrackerReplay.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/TrackerReplayStubs.cpp
            ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/pageManager.cpp
            ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/memoryTracker.cpp
            ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/trackerTrace.cpp)
    target_include_directories(kyty_shim_tracker_replay_tests PRIVATE ${LIBS_INCLUDE_DIR}
            ${CMAKE_CURRENT_SOURCE_DIR} $<TARGET_PROPERTY:Kyty::gpu,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(kyty_shim_tracker_replay_tests PRIVATE
            ANYPS5_KYTY_TRACKER_TRACE=1 ANYPS5_KYTY_TRACKER_REPLAY=1 FMT_HEADER_ONLY=1)
    add_dependencies(kyty_shim_tracker_replay_tests kyty_gpu)
    if(WIN32)
        target_link_libraries(kyty_shim_tracker_replay_tests PRIVATE synchronization)
    endif()
    configure_host_test_executable(kyty_shim_tracker_replay_tests)
    add_test(NAME kyty_shim_tracker_replay COMMAND kyty_shim_tracker_replay_tests --self-test)
    set_tests_properties(kyty_shim_tracker_replay PROPERTIES TIMEOUT 30
            PASS_REGULAR_EXPRESSION "kyty_shim_tracker_replay: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(WIN32 AND NOT ANYPS5_KYTY_DLL)
    add_library(kyty_shim_fatal_exit_module SHARED ${CMAKE_CURRENT_SOURCE_DIR}/FatalExitModule.cpp)
    set_target_properties(kyty_shim_fatal_exit_module PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${ANYPS5_TEST_OUTPUT_DIRECTORY}>")
    add_test_executable(kyty_shim_fatal_exit_tests ${CMAKE_CURRENT_SOURCE_DIR}/FatalExit.cpp
            ${CMAKE_SOURCE_DIR}/core/kyty/common/assert.cpp
            ${CMAKE_SOURCE_DIR}/core/kyty/common/subsystems.cpp)
    target_include_directories(kyty_shim_fatal_exit_tests PRIVATE ${LIBS_INCLUDE_DIR}
            $<TARGET_PROPERTY:Kyty::gpu,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(kyty_shim_fatal_exit_tests PRIVATE FMT_HEADER_ONLY=1)
    add_dependencies(kyty_shim_fatal_exit_tests kyty_gpu)
    target_link_libraries(kyty_shim_fatal_exit_tests PRIVATE kyty_shim_fatal_exit_module libc)
    add_test(NAME kyty_shim_fatal_exit COMMAND kyty_shim_fatal_exit_tests)
    set_tests_properties(kyty_shim_fatal_exit PROPERTIES TIMEOUT 30
            PASS_REGULAR_EXPRESSION "kyty_shim_fatal_exit: ok" FAIL_REGULAR_EXPRESSION "FAILED"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/TableWatch.cpp)
    add_test_executable(kyty_shim_table_watch_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableWatchMain.cpp)
    configure_host_test_executable(kyty_shim_table_watch_tests)
    target_link_libraries(kyty_shim_table_watch_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_table_watch COMMAND kyty_shim_table_watch_tests)
    set_tests_properties(kyty_shim_table_watch PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "kyty_shim_table_watch: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/CompleteShaderDataUpload.cpp)
    add_test_executable(kyty_shim_complete_shader_data_upload_tests ${CMAKE_CURRENT_SOURCE_DIR}/CompleteShaderDataUploadMain.cpp)
    configure_host_test_executable(kyty_shim_complete_shader_data_upload_tests)
    target_link_libraries(kyty_shim_complete_shader_data_upload_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_complete_shader_data_upload COMMAND kyty_shim_complete_shader_data_upload_tests)
    set_tests_properties(kyty_shim_complete_shader_data_upload PROPERTIES TIMEOUT 30
            PASS_REGULAR_EXPRESSION "kyty_shim_complete_shader_data_upload: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/TableResolutionCache.cpp)
    add_test_executable(kyty_shim_table_resolution_cache_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableResolutionCacheMain.cpp)
    configure_host_test_executable(kyty_shim_table_resolution_cache_tests)
    target_link_libraries(kyty_shim_table_resolution_cache_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_table_resolution_cache COMMAND kyty_shim_table_resolution_cache_tests)
    set_tests_properties(kyty_shim_table_resolution_cache PROPERTIES TIMEOUT 20
            ENVIRONMENT "KYTY_TABLE_RESOLUTIONS="
            PASS_REGULAR_EXPRESSION "kyty_shim_table_resolution_cache: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_table_resolution_cache_default COMMAND kyty_shim_table_resolution_cache_tests default)
    set_tests_properties(kyty_shim_table_resolution_cache_default PROPERTIES TIMEOUT 20
            ENVIRONMENT "KYTY_TABLE_RESOLUTIONS="
            PASS_REGULAR_EXPRESSION "kyty_shim_table_resolution_cache_settings: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_table_resolution_cache_capacity COMMAND kyty_shim_table_resolution_cache_tests capacity)
    set_tests_properties(kyty_shim_table_resolution_cache_capacity PROPERTIES TIMEOUT 20
            ENVIRONMENT "KYTY_TABLE_RESOLUTIONS=64"
            PASS_REGULAR_EXPRESSION "kyty_shim_table_resolution_cache_settings: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_table_resolution_cache_bad COMMAND kyty_shim_table_resolution_cache_tests bad)
    set_tests_properties(kyty_shim_table_resolution_cache_bad PROPERTIES TIMEOUT 20
            ENVIRONMENT "KYTY_TABLE_RESOLUTIONS=4097"
            PASS_REGULAR_EXPRESSION "invalid KYTY_TABLE_RESOLUTIONS: 4097" FAIL_REGULAR_EXPRESSION "did not stop")
endif()

add_test_executable(kyty_shim_cache_topology_tests ${CMAKE_CURRENT_SOURCE_DIR}/CacheTopology.cpp)
configure_host_test_executable(kyty_shim_cache_topology_tests)
target_include_directories(kyty_shim_cache_topology_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
add_test(NAME kyty_shim_cache_topology COMMAND kyty_shim_cache_topology_tests)
set_tests_properties(kyty_shim_cache_topology PROPERTIES TIMEOUT 20)

add_test_executable(kyty_shim_exact_pipeline_misses_tests ${CMAKE_CURRENT_SOURCE_DIR}/ExactPipelineMisses.cpp)
configure_host_test_executable(kyty_shim_exact_pipeline_misses_tests)
target_include_directories(kyty_shim_exact_pipeline_misses_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
add_test(NAME kyty_shim_exact_pipeline_misses COMMAND kyty_shim_exact_pipeline_misses_tests)
set_tests_properties(kyty_shim_exact_pipeline_misses PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_exact_pipeline_misses: ok")

add_test_executable(kyty_shim_command_blocks_tests ${CMAKE_CURRENT_SOURCE_DIR}/CommandBlocks.cpp)
configure_host_test_executable(kyty_shim_command_blocks_tests)
target_include_directories(kyty_shim_command_blocks_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
add_test(NAME kyty_shim_command_blocks COMMAND kyty_shim_command_blocks_tests)
set_tests_properties(kyty_shim_command_blocks PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_command_blocks: ok")

add_test_executable(kyty_shim_compare_write_back_tests ${CMAKE_CURRENT_SOURCE_DIR}/CompareWriteBack.cpp)
configure_host_test_executable(kyty_shim_compare_write_back_tests)
target_include_directories(kyty_shim_compare_write_back_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
add_test(NAME kyty_shim_compare_write_back COMMAND kyty_shim_compare_write_back_tests)
set_tests_properties(kyty_shim_compare_write_back PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_compare_write_back: ok")

add_test_executable(kyty_shim_cache_gc_history_tests ${CMAKE_CURRENT_SOURCE_DIR}/CacheGcHistory.cpp)
configure_host_test_executable(kyty_shim_cache_gc_history_tests)
target_include_directories(kyty_shim_cache_gc_history_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
add_test(NAME kyty_shim_cache_gc_history COMMAND kyty_shim_cache_gc_history_tests)

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ImageWriteBackAlias.cpp)
    add_test_executable(kyty_shim_image_write_back_alias_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageWriteBackAliasMain.cpp)
    configure_host_test_executable(kyty_shim_image_write_back_alias_tests)
    target_link_libraries(kyty_shim_image_write_back_alias_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_image_write_back_alias COMMAND kyty_shim_image_write_back_alias_tests)
    set_tests_properties(kyty_shim_image_write_back_alias PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_WRITE_BACK_IMAGES=1;KYTY_COMPARE_WRITE_BACK=1"
            PASS_REGULAR_EXPRESSION "kyty_shim_image_write_back_alias: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test_executable(kyty_shim_mirror_admission_tests
            ${CMAKE_CURRENT_SOURCE_DIR}/MirrorAdmission.cpp
            ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/renderer/cache/mirrorWindowTable.cpp)
    target_include_directories(kyty_shim_mirror_admission_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty ${LIBS_INCLUDE_DIR})
    target_compile_definitions(kyty_shim_mirror_admission_tests PRIVATE ANYPS5_KYTY)
    target_link_libraries(kyty_shim_mirror_admission_tests PRIVATE libkernel libc)
    configure_windows_unwind(kyty_shim_mirror_admission_tests)
    add_test(NAME kyty_shim_mirror_admission COMMAND kyty_shim_mirror_admission_tests)
    if(WIN32)
        set_tests_properties(kyty_shim_mirror_admission PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/MirrorWindows.cpp)
    add_test_executable(kyty_shim_mirror_windows_tests ${CMAKE_CURRENT_SOURCE_DIR}/MirrorWindowsMain.cpp)
    configure_host_test_executable(kyty_shim_mirror_windows_tests)
    target_link_libraries(kyty_shim_mirror_windows_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_mirror_windows COMMAND kyty_shim_mirror_windows_tests)
    set_tests_properties(kyty_shim_mirror_windows PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME kyty_shim_guest_host_dma_buf_sparse COMMAND kyty_shim_mirror_windows_tests sparse-import)
        set_tests_properties(kyty_shim_guest_host_dma_buf_sparse PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
                ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_HOST_IMPORT_DMA_BUF=1"
                PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: sparse import ok" FAIL_REGULAR_EXPRESSION "FAILED")
    endif()
    add_test_executable(kyty_shim_guest_host_heap_budget_tests ${CMAKE_CURRENT_SOURCE_DIR}/GuestHostHeapBudgetMain.cpp)
    configure_host_test_executable(kyty_shim_guest_host_heap_budget_tests)
    target_link_libraries(kyty_shim_guest_host_heap_budget_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_guest_host_heap_budget COMMAND kyty_shim_guest_host_heap_budget_tests)
    set_tests_properties(kyty_shim_guest_host_heap_budget PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: heap budget ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_mirror_windows_checked COMMAND kyty_shim_mirror_windows_tests)
    set_tests_properties(kyty_shim_mirror_windows_checked PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_MIRROR_CHECK=1"
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_mirror_gaps_follow_imports COMMAND kyty_shim_mirror_windows_tests gaps-follow-imports)
    set_tests_properties(kyty_shim_mirror_gaps_follow_imports PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: gaps follow imports ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_mirror_gaps_follow_imports_checked COMMAND kyty_shim_mirror_windows_tests gaps-follow-imports)
    set_tests_properties(kyty_shim_mirror_gaps_follow_imports_checked PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_MIRROR_CHECK=1"
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: gaps follow imports ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_guest_host_refreshable_holes COMMAND kyty_shim_mirror_windows_tests refreshable-holes)
    set_tests_properties(kyty_shim_guest_host_refreshable_holes PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: refreshable holes ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_mirror_heap_limit COMMAND kyty_shim_mirror_windows_tests heap-limit)
    set_tests_properties(kyty_shim_mirror_heap_limit PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_windows: heap limit ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapFill.cpp)
    add_test_executable(kyty_shim_image_heap_fill_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapFillMain.cpp)
    configure_host_test_executable(kyty_shim_image_heap_fill_tests)
    target_link_libraries(kyty_shim_image_heap_fill_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_image_heap_fill COMMAND kyty_shim_image_heap_fill_tests)
    set_tests_properties(kyty_shim_image_heap_fill PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_fill: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapBudget.cpp)
    add_test_executable(kyty_shim_image_heap_budget_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapBudgetMain.cpp)
    configure_host_test_executable(kyty_shim_image_heap_budget_tests)
    target_link_libraries(kyty_shim_image_heap_budget_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_image_heap_budget COMMAND kyty_shim_image_heap_budget_tests)
    set_tests_properties(kyty_shim_image_heap_budget PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_budget: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/StoredSpirvRecord.cpp)
    add_test_executable(kyty_shim_stored_spirv_record_tests ${CMAKE_CURRENT_SOURCE_DIR}/StoredSpirvRecordMain.cpp)
    configure_host_test_executable(kyty_shim_stored_spirv_record_tests)
    target_link_libraries(kyty_shim_stored_spirv_record_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_stored_spirv_record COMMAND kyty_shim_stored_spirv_record_tests)
    set_tests_properties(kyty_shim_stored_spirv_record PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_stored_spirv_record: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    if(NOT ANYPS5_KYTY_TRACKER_TRACE)
        add_test(NAME kyty_shim_tracker_trace_off_warning COMMAND kyty_shim_image_write_back_alias_tests --tracker-trace-warning-only)
        set_tests_properties(kyty_shim_tracker_trace_off_warning PROPERTIES TIMEOUT 25
                ENVIRONMENT "KYTY_TRACKER_TRACE=tracker-trace-test.bin"
                PASS_REGULAR_EXPRESSION "KYTY_TRACKER_TRACE requires an instrumented build[^~]*kyty_shim_tracker_trace_off_warning: ok"
                FAIL_REGULAR_EXPRESSION "skipped|terminate called|FAILED")
    endif()
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/BufferCachePages.cpp)
    add_test_executable(kyty_shim_buffer_cache_pages_tests ${CMAKE_CURRENT_SOURCE_DIR}/BufferCachePagesMain.cpp)
    configure_host_test_executable(kyty_shim_buffer_cache_pages_tests)
    target_link_libraries(kyty_shim_buffer_cache_pages_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_buffer_cache_pages COMMAND kyty_shim_buffer_cache_pages_tests)
    set_tests_properties(kyty_shim_buffer_cache_pages PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_buffer_cache_pages: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test_executable(kyty_shim_memory_telemetry_tests ${CMAKE_CURRENT_SOURCE_DIR}/MemoryTelemetry.cpp)
    configure_host_test_executable(kyty_shim_memory_telemetry_tests)
    target_include_directories(kyty_shim_memory_telemetry_tests PRIVATE
            ${CMAKE_SOURCE_DIR}/core/kyty ${CMAKE_SOURCE_DIR}/3rdparty/Vulkan-Headers/include)
    add_test(NAME kyty_shim_memory_telemetry COMMAND kyty_shim_memory_telemetry_tests)
    add_test_executable(kyty_shim_mirror_eviction_tests ${CMAKE_CURRENT_SOURCE_DIR}/MirrorEviction.cpp)
    configure_host_test_executable(kyty_shim_mirror_eviction_tests)
    target_include_directories(kyty_shim_mirror_eviction_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
    add_test(NAME kyty_shim_mirror_eviction COMMAND kyty_shim_mirror_eviction_tests)
    set_tests_properties(kyty_shim_mirror_eviction PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_mirror_eviction: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/UploadBatchFlush.cpp)
    add_test_executable(kyty_shim_upload_batch_flush_tests ${CMAKE_CURRENT_SOURCE_DIR}/UploadBatchFlushMain.cpp)
    configure_host_test_executable(kyty_shim_upload_batch_flush_tests)
    target_link_libraries(kyty_shim_upload_batch_flush_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_upload_batch_flush COMMAND kyty_shim_upload_batch_flush_tests)
    set_tests_properties(kyty_shim_upload_batch_flush PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_upload_batch_flush: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/VramBudget.cpp)
    add_test_executable(kyty_shim_vram_budget_tests ${CMAKE_CURRENT_SOURCE_DIR}/VramBudgetMain.cpp)
    configure_host_test_executable(kyty_shim_vram_budget_tests)
    target_link_libraries(kyty_shim_vram_budget_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_vram_budget COMMAND kyty_shim_vram_budget_tests)
    add_test(NAME kyty_shim_vram_budget_guest_eviction COMMAND kyty_shim_vram_budget_tests guest-eviction)
    add_test(NAME kyty_shim_buffer_budget_preflight COMMAND kyty_shim_vram_budget_tests buffer-budget-preflight)
    set_tests_properties(kyty_shim_buffer_budget_preflight PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0")
    add_test(NAME kyty_shim_texture_spill_content COMMAND kyty_shim_vram_budget_tests spill-content)
    if(WIN32)
        add_test(NAME kyty_shim_depth_attachment_spill COMMAND kyty_shim_vram_budget_tests depth-attachment-spill)
        set_tests_properties(kyty_shim_depth_attachment_spill PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
                PASS_REGULAR_EXPRESSION "kyty_shim_depth_attachment_spill: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    endif()
    set_tests_properties(kyty_shim_vram_budget kyty_shim_vram_budget_guest_eviction kyty_shim_texture_spill_content
            PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77 ENVIRONMENT "KYTY_GPU_PIPELINE=0")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/StaleTextureBinding.cpp)
    add_test_executable(kyty_shim_stale_texture_binding_tests ${CMAKE_CURRENT_SOURCE_DIR}/StaleTextureBindingMain.cpp)
    configure_host_test_executable(kyty_shim_stale_texture_binding_tests)
    target_link_libraries(kyty_shim_stale_texture_binding_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_stale_texture_binding COMMAND kyty_shim_stale_texture_binding_tests)
    set_tests_properties(kyty_shim_stale_texture_binding PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_stale_texture_binding: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    if(NOT ANYPS5_ENABLE_ASAN)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/MaskedMaterialStore.cpp)
            add_test_executable(kyty_shim_masked_material_store_tests ${CMAKE_CURRENT_SOURCE_DIR}/MaskedMaterialStoreMain.cpp)
            configure_host_test_executable(kyty_shim_masked_material_store_tests)
            target_link_libraries(kyty_shim_masked_material_store_tests PRIVATE libSceAgcDriver libkernel libc)
            add_test(NAME kyty_shim_masked_material_store COMMAND kyty_shim_masked_material_store_tests plan)
            add_test(NAME kyty_shim_masked_material_store_gpu COMMAND kyty_shim_masked_material_store_tests gpu)
            set_tests_properties(kyty_shim_masked_material_store_gpu PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
                    ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_FALLBACKS=0")
        endif()
        target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/IndirectDispatchDimensions.cpp)
        add_test_executable(kyty_shim_indirect_dispatch_dimensions_tests ${CMAKE_CURRENT_SOURCE_DIR}/IndirectDispatchDimensionsMain.cpp)
        configure_host_test_executable(kyty_shim_indirect_dispatch_dimensions_tests)
        target_link_libraries(kyty_shim_indirect_dispatch_dimensions_tests PRIVATE libSceAgcDriver libkernel libc)
        add_test(NAME kyty_shim_indirect_dispatch_dimensions COMMAND kyty_shim_indirect_dispatch_dimensions_tests)
        set_tests_properties(kyty_shim_indirect_dispatch_dimensions PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
                ENVIRONMENT "KYTY_GPU_PIPELINE=0"
                PASS_REGULAR_EXPRESSION "kyty_shim_indirect_dispatch_dimensions: ok" FAIL_REGULAR_EXPRESSION "FAILED")
        target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/R8ImageAtomicOr.cpp)
        add_test_executable(kyty_shim_r8_image_atomic_or_tests ${CMAKE_CURRENT_SOURCE_DIR}/R8ImageAtomicOrMain.cpp)
        configure_host_test_executable(kyty_shim_r8_image_atomic_or_tests)
        target_link_libraries(kyty_shim_r8_image_atomic_or_tests PRIVATE libSceAgcDriver libkernel libc)
        add_test(NAME kyty_shim_r8_image_atomic_or COMMAND kyty_shim_r8_image_atomic_or_tests)
        set_tests_properties(kyty_shim_r8_image_atomic_or PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
                ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_WRITE_BACK_IMAGES=1;KYTY_COMPARE_WRITE_BACK=1"
                PASS_REGULAR_EXPRESSION "kyty_shim_r8_image_atomic_or: ok" FAIL_REGULAR_EXPRESSION "FAILED")
        target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/R8PromotedViews.cpp)
        add_test_executable(kyty_shim_r8_promoted_views_tests ${CMAKE_CURRENT_SOURCE_DIR}/R8PromotedViewsMain.cpp)
        configure_host_test_executable(kyty_shim_r8_promoted_views_tests)
        target_link_libraries(kyty_shim_r8_promoted_views_tests PRIVATE libSceAgcDriver libkernel libc)
        add_test(NAME kyty_shim_r8_promoted_views COMMAND kyty_shim_r8_promoted_views_tests)
        set_tests_properties(kyty_shim_r8_promoted_views PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
                ENVIRONMENT "KYTY_GPU_PIPELINE=0"
                PASS_REGULAR_EXPRESSION "kyty_shim_r8_promoted_views: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
        add_test(NAME kyty_shim_bulk_clear_readback
                COMMAND kyty_shim_indirect_dispatch_dimensions_tests bulk-clear-readback)
        set_tests_properties(kyty_shim_bulk_clear_readback PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
                ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_READBACK_TRACE=1"
                PASS_REGULAR_EXPRESSION "access=write_fault .* copy_bytes=28 .* bulk_store_bytes=8 bulk_store_copy_bytes=8"
                FAIL_REGULAR_EXPRESSION "FAILED")
        target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/SubmitAhead.cpp)
        add_test_executable(kyty_shim_submit_ahead_tests ${CMAKE_CURRENT_SOURCE_DIR}/SubmitAheadMain.cpp)
        configure_host_test_executable(kyty_shim_submit_ahead_tests)
        target_link_libraries(kyty_shim_submit_ahead_tests PRIVATE libSceAgcDriver libkernel libc)
        add_test(NAME kyty_shim_submit_ahead COMMAND kyty_shim_submit_ahead_tests)
        set_tests_properties(kyty_shim_submit_ahead PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
                PASS_REGULAR_EXPRESSION "kyty_shim_submit_ahead: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    endif()
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapLayoutLimits.cpp)
    add_test_executable(kyty_shim_image_heap_layout_limits_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapLayoutLimitsMain.cpp)
    configure_host_test_executable(kyty_shim_image_heap_layout_limits_tests)
    target_link_libraries(kyty_shim_image_heap_layout_limits_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_image_heap_layout_limits COMMAND kyty_shim_image_heap_layout_limits_tests)
    set_tests_properties(kyty_shim_image_heap_layout_limits PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_layout_limits: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/RtTableLayout.cpp)
    add_test_executable(kyty_shim_rt_table_layout_tests ${CMAKE_CURRENT_SOURCE_DIR}/RtTableLayoutMain.cpp)
    configure_host_test_executable(kyty_shim_rt_table_layout_tests)
    target_link_libraries(kyty_shim_rt_table_layout_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_rt_table_layout COMMAND kyty_shim_rt_table_layout_tests)
    set_tests_properties(kyty_shim_rt_table_layout PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_rt_table_layout: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ComputePipelineBinaries.cpp)
    add_test_executable(kyty_shim_compute_pipeline_binaries_tests ${CMAKE_CURRENT_SOURCE_DIR}/ComputePipelineBinariesMain.cpp)
    configure_host_test_executable(kyty_shim_compute_pipeline_binaries_tests)
    target_link_libraries(kyty_shim_compute_pipeline_binaries_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_compute_pipeline_binaries COMMAND kyty_shim_compute_pipeline_binaries_tests)
    set_tests_properties(kyty_shim_compute_pipeline_binaries PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_compute_pipeline_binaries: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/AsyncPipelineWaits.cpp)
    add_test_executable(kyty_shim_async_pipeline_waits_tests ${CMAKE_CURRENT_SOURCE_DIR}/AsyncPipelineWaitsMain.cpp)
    configure_host_test_executable(kyty_shim_async_pipeline_waits_tests)
    target_link_libraries(kyty_shim_async_pipeline_waits_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_async_pipeline_waits COMMAND kyty_shim_async_pipeline_waits_tests)
    set_tests_properties(kyty_shim_async_pipeline_waits PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_ASYNC_PIPELINES=1;KYTY_STARTUP_WAIT_SECONDS=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_async_pipeline_waits: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_generic_graphics_unlock COMMAND kyty_shim_async_pipeline_waits_tests graphics-unlock)
    set_tests_properties(kyty_shim_generic_graphics_unlock PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_ASYNC_PIPELINES=1;KYTY_STARTUP_WAIT_SECONDS=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_unlock: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_runtime_descriptor_routing COMMAND kyty_shim_async_pipeline_waits_tests runtime-routing)
    set_tests_properties(kyty_shim_runtime_descriptor_routing PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_ASYNC_PIPELINES=1;KYTY_STARTUP_WAIT_SECONDS=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_runtime_descriptor_routing: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/DriverCacheFile.cpp)
    add_test_executable(kyty_shim_driver_cache_file_tests ${CMAKE_CURRENT_SOURCE_DIR}/DriverCacheFileMain.cpp)
    configure_host_test_executable(kyty_shim_driver_cache_file_tests)
    target_link_libraries(kyty_shim_driver_cache_file_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_driver_cache_file COMMAND kyty_shim_driver_cache_file_tests)
    set_tests_properties(kyty_shim_driver_cache_file PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
            ENVIRONMENT "__GL_SHADER_DISK_CACHE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_driver_cache_file: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_driver_cache_file_large COMMAND kyty_shim_driver_cache_file_tests large)
    set_tests_properties(kyty_shim_driver_cache_file_large PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE
            PASS_REGULAR_EXPRESSION "kyty_shim_driver_cache_file: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_async_pipeline_sigterm COMMAND kyty_shim_async_pipeline_waits_tests sigterm)
    set_tests_properties(kyty_shim_async_pipeline_sigterm PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_ASYNC_PIPELINES=1"
            PASS_REGULAR_EXPRESSION "kyty_shim_async_pipeline_sigterm: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(WIN32)
    add_test_executable(kyty_shim_emutls_tests ${CMAKE_CURRENT_SOURCE_DIR}/EmuTlsThreadExit.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/EmuTls.cpp)
    set_target_properties(kyty_shim_emutls_tests PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(kyty_shim_emutls_tests PRIVATE -fasynchronous-unwind-tables)
    add_test(NAME kyty_shim_emutls COMMAND kyty_shim_emutls_tests)
    set_tests_properties(kyty_shim_emutls PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_emutls: ok")
endif()

add_test_executable(kyty_shim_shader_cache_policy_tests ${CMAKE_CURRENT_SOURCE_DIR}/ShaderCachePolicy.cpp)
configure_host_test_executable(kyty_shim_shader_cache_policy_tests)
target_include_directories(kyty_shim_shader_cache_policy_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
add_test(NAME kyty_shim_shader_cache_policy COMMAND kyty_shim_shader_cache_policy_tests)
set_tests_properties(kyty_shim_shader_cache_policy PROPERTIES TIMEOUT 20)

add_test(NAME kyty_shim_shader_store_sources COMMAND "${CMAKE_COMMAND}"
        "-DCHECK=${CMAKE_SOURCE_DIR}/core/kyty/cmake/check_shader_store_sources.cmake"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/shader_store_sources" -P "${CMAKE_CURRENT_SOURCE_DIR}/ShaderStoreSources.cmake")
set_tests_properties(kyty_shim_shader_store_sources PROPERTIES TIMEOUT 20)

if(NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_shader_store_encode_tests ${CMAKE_CURRENT_SOURCE_DIR}/ShaderStoreEncode.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_shader_store_encode_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_include_directories(kyty_shim_shader_store_encode_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
    if(WIN32)
        target_link_libraries(kyty_shim_shader_store_encode_tests PRIVATE Kyty::gpu)
        if(NOT CMAKE_VERSION VERSION_LESS 3.21)
            add_custom_command(TARGET kyty_shim_shader_store_encode_tests POST_BUILD
                    COMMAND "${CMAKE_COMMAND}" "-DDEST_DIR=$<TARGET_FILE_DIR:kyty_shim_shader_store_encode_tests>"
                    -P "${CMAKE_SOURCE_DIR}/cmake/CopyRuntimeFiles.cmake" "$<TARGET_FILE:libc>"
                    VERBATIM)
        endif()
    else()
        target_link_libraries(kyty_shim_shader_store_encode_tests PRIVATE Kyty::gpu libkernel libc)
    endif()
    add_test(NAME kyty_shim_shader_store_encode COMMAND "${CMAKE_COMMAND}"
            "-DTEST_EXECUTABLE=$<TARGET_FILE:kyty_shim_shader_store_encode_tests>" -P "${CMAKE_CURRENT_SOURCE_DIR}/ShaderStoreEncode.cmake")
    set_tests_properties(kyty_shim_shader_store_encode PROPERTIES TIMEOUT 20)
    if(NOT WIN32)
        add_test_executable(kyty_graphics_bench ${CMAKE_CURRENT_SOURCE_DIR}/../tools/GraphicsBench.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../tools/EffectsCoverage.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
        target_include_directories(kyty_graphics_bench PRIVATE ${LIBS_INCLUDE_DIR})
        target_include_directories(kyty_graphics_bench SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib
                ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
        target_link_libraries(kyty_graphics_bench PRIVATE Kyty::gpu libkernel libc)
    endif()
    add_dependencies(kyty_shim_shader_store_encode_tests kyty_compute_pipeline_replay)
    add_test(NAME kyty_shim_compute_pipeline_replay_cli COMMAND kyty_compute_pipeline_replay --help)
    set_tests_properties(kyty_shim_compute_pipeline_replay_cli PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "usage: kyty_compute_pipeline_replay")
endif()

add_test_executable(kyty_shim_presentation_upscale_tests ${CMAKE_CURRENT_SOURCE_DIR}/PresentationUpscale.cpp)
configure_host_test_executable(kyty_shim_presentation_upscale_tests)
target_include_directories(kyty_shim_presentation_upscale_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/libs
        ${CMAKE_SOURCE_DIR}/core/kyty ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
add_test(NAME kyty_shim_presentation_upscale COMMAND kyty_shim_presentation_upscale_tests)
set_tests_properties(kyty_shim_presentation_upscale PROPERTIES TIMEOUT 20)

if(NOT ANYPS5_KYTY_DLL)
add_test_executable(kyty_shim_fallback_tests ${CMAKE_CURRENT_SOURCE_DIR}/Fallback.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_fallback_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(kyty_shim_fallback_tests PRIVATE Kyty::gpu libkernel libc)
configure_windows_unwind(kyty_shim_fallback_tests)
add_test(NAME kyty_shim_fallback COMMAND kyty_shim_fallback_tests)
set_tests_properties(kyty_shim_fallback PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_FALLBACKS=1"
        PASS_REGULAR_EXPRESSION "kyty_shim_fallback: ok" FAIL_REGULAR_EXPRESSION "terminate called")
add_test(NAME kyty_shim_fallback_off COMMAND kyty_shim_fallback_tests stop)
set_tests_properties(kyty_shim_fallback_off PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_FALLBACKS=0"
        PASS_REGULAR_EXPRESSION "shader decode reached the code boundary before S_ENDPGM"
        FAIL_REGULAR_EXPRESSION "did not stop")

add_test_executable(kyty_shim_rt_oracle_tests ${CMAKE_CURRENT_SOURCE_DIR}/RtOracle.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_rt_oracle_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_rt_oracle_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
target_link_libraries(kyty_shim_rt_oracle_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_rt_oracle COMMAND kyty_shim_rt_oracle_tests)
set_tests_properties(kyty_shim_rt_oracle PROPERTIES TIMEOUT 20)
target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/RtContextPick.cpp)
add_test_executable(kyty_shim_rt_context_pick_tests ${CMAKE_CURRENT_SOURCE_DIR}/RtContextPickMain.cpp)
configure_host_test_executable(kyty_shim_rt_context_pick_tests)
if(MINGW)
    target_link_libraries(kyty_shim_rt_context_pick_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_rt_context_pick_tests PRIVATE libSceAgcDriver libkernel libc)
add_test(NAME kyty_shim_rt_context_pick COMMAND kyty_shim_rt_context_pick_tests)
set_tests_properties(kyty_shim_rt_context_pick PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_rt_context_pick: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_rt_check_tests ${CMAKE_CURRENT_SOURCE_DIR}/RtCheck.cpp)
target_include_directories(kyty_shim_rt_check_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(kyty_shim_rt_check_tests PRIVATE Kyty::gpu)
add_test(NAME kyty_shim_rt_check COMMAND kyty_shim_rt_check_tests)
set_tests_properties(kyty_shim_rt_check PROPERTIES TIMEOUT 20)

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/RtRefitGuest.cpp)
    add_test_executable(kyty_shim_rt_refit_guest_tests ${CMAKE_CURRENT_SOURCE_DIR}/RtRefitGuestMain.cpp)
    configure_host_test_executable(kyty_shim_rt_refit_guest_tests)
    target_link_libraries(kyty_shim_rt_refit_guest_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_rt_refit_guest COMMAND kyty_shim_rt_refit_guest_tests)
    set_tests_properties(kyty_shim_rt_refit_guest PROPERTIES TIMEOUT 20)
endif()

add_test_executable(kyty_shim_occlusion_segments_tests ${CMAKE_CURRENT_SOURCE_DIR}/OcclusionSegments.cpp)
target_link_libraries(kyty_shim_occlusion_segments_tests PRIVATE Kyty::gpu)
add_test(NAME kyty_shim_occlusion_segments COMMAND kyty_shim_occlusion_segments_tests)
set_tests_properties(kyty_shim_occlusion_segments PROPERTIES TIMEOUT 20)

add_test_executable(kyty_shim_plan_scratch_slots_tests ${CMAKE_CURRENT_SOURCE_DIR}/PlanScratchSlots.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_plan_scratch_slots_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_plan_scratch_slots_tests)
if(MINGW)
    target_link_libraries(kyty_shim_plan_scratch_slots_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_plan_scratch_slots_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_plan_scratch_slots COMMAND kyty_shim_plan_scratch_slots_tests)
set_tests_properties(kyty_shim_plan_scratch_slots PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_plan_scratch_slots: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_table_generic_specialization_unit_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableGenericSpecializationUnit.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_table_generic_specialization_unit_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_table_generic_specialization_unit_tests)
if(MINGW)
    target_link_libraries(kyty_shim_table_generic_specialization_unit_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_table_generic_specialization_unit_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_table_generic_specialization_unit COMMAND kyty_shim_table_generic_specialization_unit_tests)
set_tests_properties(kyty_shim_table_generic_specialization_unit PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_table_generic_specialization_unit: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_empty_buffer_variants_tests ${CMAKE_CURRENT_SOURCE_DIR}/EmptyBufferVariants.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_empty_buffer_variants_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_empty_buffer_variants_tests)
if(MINGW)
    target_link_libraries(kyty_shim_empty_buffer_variants_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_empty_buffer_variants_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_empty_buffer_variants COMMAND kyty_shim_empty_buffer_variants_tests)
set_tests_properties(kyty_shim_empty_buffer_variants PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_empty_buffer_variants: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_empty_buffer_variants_off COMMAND kyty_shim_empty_buffer_variants_tests)
set_tests_properties(kyty_shim_empty_buffer_variants_off PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_SHARE_EMPTY_BUFFERS=0"
        PASS_REGULAR_EXPRESSION "kyty_shim_empty_buffer_variants_off: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_buffer_reach_tests ${CMAKE_CURRENT_SOURCE_DIR}/BufferReach.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_buffer_reach_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_buffer_reach_tests)
if(MINGW)
    target_link_libraries(kyty_shim_buffer_reach_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_buffer_reach_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_buffer_reach COMMAND kyty_shim_buffer_reach_tests)
set_tests_properties(kyty_shim_buffer_reach PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_buffer_reach: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_manifest_startup_tests ${CMAKE_CURRENT_SOURCE_DIR}/ManifestStartup.cpp)
configure_host_test_executable(kyty_shim_manifest_startup_tests)
target_include_directories(kyty_shim_manifest_startup_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
add_test(NAME kyty_shim_manifest_startup COMMAND kyty_shim_manifest_startup_tests)
set_tests_properties(kyty_shim_manifest_startup PROPERTIES TIMEOUT 20)

if(NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_manifest_float_modes_tests ${CMAKE_CURRENT_SOURCE_DIR}/ManifestFloatModes.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_manifest_float_modes_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_manifest_float_modes_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_manifest_float_modes_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_manifest_float_modes_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_manifest_float_modes COMMAND kyty_shim_manifest_float_modes_tests)
    set_tests_properties(kyty_shim_manifest_float_modes PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_manifest_float_modes: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test_executable(kyty_shim_variant_key_coverage_tests ${CMAKE_CURRENT_SOURCE_DIR}/VariantKeyCoverage.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_variant_key_coverage_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_variant_key_coverage_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_variant_key_coverage_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_variant_key_coverage_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_variant_key_coverage COMMAND kyty_shim_variant_key_coverage_tests)
    set_tests_properties(kyty_shim_variant_key_coverage PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_variant_key_coverage: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    add_test_executable(kyty_shim_call_program_recipes_tests ${CMAKE_CURRENT_SOURCE_DIR}/CallProgramRecipes.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_call_program_recipes_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_call_program_recipes_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_call_program_recipes_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_call_program_recipes_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_call_program_recipes COMMAND kyty_shim_call_program_recipes_tests)
    set_tests_properties(kyty_shim_call_program_recipes PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_call_program_recipes: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    add_test_executable(kyty_shim_compute_recipes_tests ${CMAKE_CURRENT_SOURCE_DIR}/ComputeRecipes.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_compute_recipes_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_compute_recipes_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_compute_recipes_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_compute_recipes_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_compute_recipes COMMAND kyty_shim_compute_recipes_tests)
    set_tests_properties(kyty_shim_compute_recipes PROPERTIES TIMEOUT 30)

    add_test_executable(kyty_shim_wait_cause_tests ${CMAKE_CURRENT_SOURCE_DIR}/WaitCause.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_wait_cause_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_wait_cause_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_wait_cause_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_wait_cause_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_wait_cause COMMAND kyty_shim_wait_cause_tests)
    set_tests_properties(kyty_shim_wait_cause PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_wait_cause: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    add_test_executable(kyty_shim_sampled_descriptor_budget_tests ${CMAKE_CURRENT_SOURCE_DIR}/SampledDescriptorBudget.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_sampled_descriptor_budget_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(kyty_shim_sampled_descriptor_budget_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_sampled_descriptor_budget_tests PRIVATE stdc++ gcc_eh)
    endif()
    if(WIN32)
        target_link_libraries(kyty_shim_sampled_descriptor_budget_tests PRIVATE
                "$<TARGET_GENEX_EVAL:kyty_shim_sampled_descriptor_budget_tests,$<TARGET_PROPERTY:Kyty::gpu,INTERFACE_LINK_LIBRARIES>>"
                Kyty::gpu libSceAgcDriver libkernel libc)
    else()
        target_link_libraries(kyty_shim_sampled_descriptor_budget_tests PRIVATE Kyty::gpu libkernel libc)
    endif()
    add_test(NAME kyty_shim_sampled_descriptor_budget COMMAND kyty_shim_sampled_descriptor_budget_tests)
    set_tests_properties(kyty_shim_sampled_descriptor_budget PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_sampled_descriptor_budget: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    if(WIN32)
        set_property(TEST kyty_shim_sampled_descriptor_budget APPEND PROPERTY
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
    endif()
endif()

add_test_executable(kyty_shim_gpu_control_loads_tests ${CMAKE_CURRENT_SOURCE_DIR}/GpuControlLoads.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_gpu_control_loads_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_gpu_control_loads_tests)
if(MINGW)
    target_link_libraries(kyty_shim_gpu_control_loads_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_gpu_control_loads_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_gpu_control_loads COMMAND kyty_shim_gpu_control_loads_tests)
set_tests_properties(kyty_shim_gpu_control_loads PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_gpu_control_loads: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/SpeculativeCompile.cpp)
add_test_executable(kyty_shim_speculative_compile_tests ${CMAKE_CURRENT_SOURCE_DIR}/SpeculativeCompileMain.cpp)
configure_host_test_executable(kyty_shim_speculative_compile_tests)
target_link_libraries(kyty_shim_speculative_compile_tests PRIVATE libSceAgcDriver libkernel libc)
add_test(NAME kyty_shim_speculative_compile COMMAND kyty_shim_speculative_compile_tests)
set_tests_properties(kyty_shim_speculative_compile PROPERTIES TIMEOUT 60 ENVIRONMENT "KYTY_FALLBACKS=0"
        PASS_REGULAR_EXPRESSION "kyty_shim_speculative_compile: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_speculative_compile_required COMMAND kyty_shim_speculative_compile_tests required)
set_tests_properties(kyty_shim_speculative_compile_required PROPERTIES TIMEOUT 60 ENVIRONMENT "KYTY_FALLBACKS=0"
        PASS_REGULAR_EXPRESSION "buffer descriptor has reserved dst_sel" FAIL_REGULAR_EXPRESSION "did not stop")
target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/LinkedPlanSwitch.cpp)
add_test_executable(kyty_shim_linked_plan_switch_tests ${CMAKE_CURRENT_SOURCE_DIR}/LinkedPlanSwitchMain.cpp)
configure_host_test_executable(kyty_shim_linked_plan_switch_tests)
target_link_libraries(kyty_shim_linked_plan_switch_tests PRIVATE libSceAgcDriver libkernel libc)
add_test(NAME kyty_shim_linked_plan_switch COMMAND kyty_shim_linked_plan_switch_tests)
set_tests_properties(kyty_shim_linked_plan_switch PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_linked_plan_switch: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test_executable(kyty_shim_tiled_layout_tests ${CMAKE_CURRENT_SOURCE_DIR}/TiledLayout.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_tiled_layout_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(kyty_shim_tiled_layout_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_tiled_layout COMMAND kyty_shim_tiled_layout_tests)
set_tests_properties(kyty_shim_tiled_layout PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_tiled_layout: ok"
        FAIL_REGULAR_EXPRESSION "FAILED")
add_test(NAME kyty_shim_tiled_layout_stop COMMAND kyty_shim_tiled_layout_tests stop)
set_tests_properties(kyty_shim_tiled_layout_stop PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "TileGetTiledTextureLayout.*: format 76, tile mode 24, 2D 1009x1x1, 2 levels"
        FAIL_REGULAR_EXPRESSION "did not stop")

add_test_executable(kyty_shim_tiler_shaders_tests ${CMAKE_CURRENT_SOURCE_DIR}/TilerShaders.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_tiler_shaders_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_tiler_shaders_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_tiler_shaders_tests)
if(MINGW)
    target_link_libraries(kyty_shim_tiler_shaders_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_tiler_shaders_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_tiler_shaders COMMAND kyty_shim_tiler_shaders_tests)
set_tests_properties(kyty_shim_tiler_shaders PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_tiler_shaders: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_tiler_shaders_gpu COMMAND kyty_shim_tiler_shaders_tests gpu)
set_tests_properties(kyty_shim_tiler_shaders_gpu PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_tiler_shaders_gpu: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_merged_hull_tests ${CMAKE_CURRENT_SOURCE_DIR}/MergedHull.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_merged_hull_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_merged_hull_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_merged_hull_tests)
if(MINGW)
    target_link_libraries(kyty_shim_merged_hull_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_merged_hull_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_merged_hull COMMAND kyty_shim_merged_hull_tests)
set_tests_properties(kyty_shim_merged_hull PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_merged_hull: ok"
        FAIL_REGULAR_EXPRESSION "terminate called")
add_test(NAME kyty_shim_merged_hull_draw COMMAND kyty_shim_merged_hull_tests draw)
set_tests_properties(kyty_shim_merged_hull_draw PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77)

add_test_executable(kyty_shim_mesh_per_primitive_block_tests ${CMAKE_CURRENT_SOURCE_DIR}/MeshPerPrimitiveBlock.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_mesh_per_primitive_block_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_mesh_per_primitive_block_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_mesh_per_primitive_block_tests)
if(MINGW)
    target_link_libraries(kyty_shim_mesh_per_primitive_block_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_mesh_per_primitive_block_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_mesh_per_primitive_block COMMAND kyty_shim_mesh_per_primitive_block_tests)
set_tests_properties(kyty_shim_mesh_per_primitive_block PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_mesh_per_primitive_block: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_mesh_per_primitive_block_draw COMMAND kyty_shim_mesh_per_primitive_block_tests draw)
set_tests_properties(kyty_shim_mesh_per_primitive_block_draw PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_mesh_per_primitive_block_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_mesh_output_bounds_tests ${CMAKE_CURRENT_SOURCE_DIR}/MeshOutputBounds.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_mesh_output_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_mesh_output_bounds_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_mesh_output_bounds_tests)
if(MINGW)
    target_link_libraries(kyty_shim_mesh_output_bounds_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_mesh_output_bounds_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_mesh_output_bounds COMMAND kyty_shim_mesh_output_bounds_tests)
set_tests_properties(kyty_shim_mesh_output_bounds PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_mesh_output_bounds: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_mesh_output_bounds_draw COMMAND kyty_shim_mesh_output_bounds_tests draw)
set_tests_properties(kyty_shim_mesh_output_bounds_draw PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_mesh_output_bounds_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_mesh_lds_atomic_load_tests ${CMAKE_CURRENT_SOURCE_DIR}/MeshLdsAtomicLoad.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_mesh_lds_atomic_load_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_mesh_lds_atomic_load_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_mesh_lds_atomic_load_tests)
if(MINGW)
    target_link_libraries(kyty_shim_mesh_lds_atomic_load_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_mesh_lds_atomic_load_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_mesh_lds_atomic_load COMMAND kyty_shim_mesh_lds_atomic_load_tests)
set_tests_properties(kyty_shim_mesh_lds_atomic_load PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_mesh_lds_atomic_load: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_mesh_lds_atomic_load_draw COMMAND kyty_shim_mesh_lds_atomic_load_tests draw)
set_tests_properties(kyty_shim_mesh_lds_atomic_load_draw PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_mesh_lds_atomic_load_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_atomic_divergent_barrier_tests ${CMAKE_CURRENT_SOURCE_DIR}/AtomicDivergentBarrier.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_atomic_divergent_barrier_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_atomic_divergent_barrier_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_atomic_divergent_barrier_tests)
if(MINGW)
    target_link_libraries(kyty_shim_atomic_divergent_barrier_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_atomic_divergent_barrier_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_atomic_divergent_barrier COMMAND kyty_shim_atomic_divergent_barrier_tests)
set_tests_properties(kyty_shim_atomic_divergent_barrier PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_atomic_divergent_barrier: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_atomic_divergent_barrier_gpu COMMAND kyty_shim_atomic_divergent_barrier_tests gpu)
set_tests_properties(kyty_shim_atomic_divergent_barrier_gpu PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_atomic_divergent_barrier_gpu: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/MeshLdsWgpPad.cpp)
    if(WIN32)
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/MeshLdsWgpPad.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include"
                COMPILE_OPTIONS "-fno-extern-tls-init")
    else()
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/MeshLdsWgpPad.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include")
    endif()
    add_test_executable(kyty_shim_mesh_lds_wgp_pad_tests ${CMAKE_CURRENT_SOURCE_DIR}/MeshLdsWgpPadMain.cpp)
    configure_host_test_executable(kyty_shim_mesh_lds_wgp_pad_tests)
    target_link_libraries(kyty_shim_mesh_lds_wgp_pad_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_mesh_lds_wgp_pad COMMAND kyty_shim_mesh_lds_wgp_pad_tests)
    set_tests_properties(kyty_shim_mesh_lds_wgp_pad PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_mesh_lds_wgp_pad: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_mesh_lds_wgp_pad_draw COMMAND kyty_shim_mesh_lds_wgp_pad_tests draw)
    set_tests_properties(kyty_shim_mesh_lds_wgp_pad_draw PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_mesh_lds_wgp_pad_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/MeshOutputLayerWindows.cpp)
    if(WIN32)
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/MeshOutputLayerWindows.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include"
                COMPILE_OPTIONS "-fno-extern-tls-init")
    else()
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/MeshOutputLayerWindows.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include")
    endif()
    add_test_executable(kyty_shim_mesh_output_layer_windows_tests ${CMAKE_CURRENT_SOURCE_DIR}/MeshOutputLayerWindowsMain.cpp)
    configure_host_test_executable(kyty_shim_mesh_output_layer_windows_tests)
    target_link_libraries(kyty_shim_mesh_output_layer_windows_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_mesh_output_layer_windows COMMAND kyty_shim_mesh_output_layer_windows_tests)
    set_tests_properties(kyty_shim_mesh_output_layer_windows PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "kyty_shim_mesh_output_layer_windows: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_mesh_output_layer_windows_draw COMMAND kyty_shim_mesh_output_layer_windows_tests draw)
    set_tests_properties(kyty_shim_mesh_output_layer_windows_draw PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_mesh_output_layer_windows_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_mesh_output_layer_windows_draw_no_gpl COMMAND kyty_shim_mesh_output_layer_windows_tests draw)
    set_tests_properties(kyty_shim_mesh_output_layer_windows_draw_no_gpl PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_PIPELINE_LIBRARIES=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_mesh_output_layer_windows_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/GplGeneratedModuleLifetime.cpp)
    if(WIN32)
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/GplGeneratedModuleLifetime.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                COMPILE_OPTIONS "-fno-extern-tls-init")
    endif()
    add_test_executable(kyty_shim_gpl_generated_module_lifetime_tests ${CMAKE_CURRENT_SOURCE_DIR}/GplGeneratedModuleLifetimeMain.cpp)
    configure_host_test_executable(kyty_shim_gpl_generated_module_lifetime_tests)
    target_link_libraries(kyty_shim_gpl_generated_module_lifetime_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_gpl_generated_module_lifetime_draw COMMAND kyty_shim_gpl_generated_module_lifetime_tests)
    set_tests_properties(kyty_shim_gpl_generated_module_lifetime_draw PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_gpl_generated_module_lifetime_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/GraphicsPipelineBinaries.cpp)
    if(WIN32)
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/GraphicsPipelineBinaries.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include"
                COMPILE_OPTIONS "-fno-extern-tls-init")
    else()
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/GraphicsPipelineBinaries.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include")
    endif()
    add_test_executable(kyty_shim_graphics_pipeline_binaries_tests
            ${CMAKE_CURRENT_SOURCE_DIR}/GraphicsPipelineBinariesMain.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
    target_include_directories(kyty_shim_graphics_pipeline_binaries_tests PRIVATE
            ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
    configure_host_test_executable(kyty_shim_graphics_pipeline_binaries_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_graphics_pipeline_binaries_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_graphics_pipeline_binaries_tests PRIVATE libSceAgcDriver libkernel libc libzstd_static)
    add_dependencies(kyty_shim_graphics_pipeline_binaries_tests agc_frame_replay)
    add_test(NAME kyty_shim_graphics_pipeline_binaries
            COMMAND kyty_shim_graphics_pipeline_binaries_tests $<TARGET_FILE:agc_frame_replay>)
    set_tests_properties(kyty_shim_graphics_pipeline_binaries PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_graphics_pipeline_binaries: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    if(WIN32)
        set_property(TEST kyty_shim_graphics_pipeline_binaries APPEND PROPERTY
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
    endif()

    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/GplMultisampleFragment.cpp)
    if(WIN32)
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/GplMultisampleFragment.cpp
                TARGET_DIRECTORY libSceAgcDriver PROPERTIES
                COMPILE_OPTIONS "-fno-extern-tls-init")
    endif()
    add_test_executable(kyty_shim_gpl_multisample_fragment_tests ${CMAKE_CURRENT_SOURCE_DIR}/GplMultisampleFragmentMain.cpp)
    configure_host_test_executable(kyty_shim_gpl_multisample_fragment_tests)
    target_link_libraries(kyty_shim_gpl_multisample_fragment_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_gpl_multisample_fragment_draw COMMAND kyty_shim_gpl_multisample_fragment_tests)
    set_tests_properties(kyty_shim_gpl_multisample_fragment_draw PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_gpl_multisample_fragment_draw: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_recompiler_robustness_tests ${CMAKE_CURRENT_SOURCE_DIR}/RecompilerRobustness.cpp ${CMAKE_CURRENT_SOURCE_DIR}/FixedLoopTail.cpp ${CMAKE_CURRENT_SOURCE_DIR}/LoopGuardBarriers.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_recompiler_robustness_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../fuzz)
    target_include_directories(kyty_shim_recompiler_robustness_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
    configure_host_test_executable(kyty_shim_recompiler_robustness_tests)
    if(MINGW)
        target_link_libraries(kyty_shim_recompiler_robustness_tests PRIVATE stdc++ gcc_eh)
    endif()
    target_link_libraries(kyty_shim_recompiler_robustness_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_recompiler_robustness COMMAND kyty_shim_recompiler_robustness_tests)
    set_tests_properties(kyty_shim_recompiler_robustness PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_loop_guard_barriers COMMAND kyty_shim_recompiler_robustness_tests loop-guard-barriers)
    set_tests_properties(kyty_shim_recompiler_loop_guard_barriers PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "loop-guard-barriers: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_float_mode COMMAND kyty_shim_recompiler_robustness_tests float-mode-bits)
    set_tests_properties(kyty_shim_recompiler_float_mode PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_flat_offsets COMMAND kyty_shim_recompiler_robustness_tests flat-offsets)
    set_tests_properties(kyty_shim_recompiler_flat_offsets PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_ported_opcodes COMMAND kyty_shim_recompiler_robustness_tests ported-opcodes)
    set_tests_properties(kyty_shim_recompiler_ported_opcodes PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "ported-opcodes: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_min_lod_feature COMMAND kyty_shim_recompiler_robustness_tests min-lod-feature)
    set_tests_properties(kyty_shim_recompiler_min_lod_feature PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_valid_spirv COMMAND kyty_shim_recompiler_robustness_tests)
    set_tests_properties(kyty_shim_recompiler_valid_spirv PROPERTIES TIMEOUT 60 ENVIRONMENT "KYTY_FUZZ_SPIRV=abort"
            PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED|spirv-val refuses")
    add_test(NAME kyty_shim_recompiler_stale_lane_spill COMMAND kyty_shim_recompiler_robustness_tests stale-lane-spill-after-read-lane-elimination)
    set_tests_properties(kyty_shim_recompiler_stale_lane_spill PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_sampler_spill_phi COMMAND kyty_shim_recompiler_robustness_tests sampler-spill-phi)
    set_tests_properties(kyty_shim_recompiler_sampler_spill_phi PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "sampler-spill-phi: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_image_spill_other_lane COMMAND kyty_shim_recompiler_robustness_tests image-spill-other-lane)
    set_tests_properties(kyty_shim_recompiler_image_spill_other_lane PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "image-spill-other-lane: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_phi_reachability COMMAND kyty_shim_recompiler_robustness_tests phi-reachability)
    set_tests_properties(kyty_shim_recompiler_phi_reachability PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "phi-reachability: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_mad_not_fused COMMAND kyty_shim_recompiler_robustness_tests mad-not-fused)
    set_tests_properties(kyty_shim_recompiler_mad_not_fused PROPERTIES TIMEOUT 60
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_correlated_phi COMMAND kyty_shim_recompiler_robustness_tests correlated-phi)
    set_tests_properties(kyty_shim_recompiler_correlated_phi PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "correlated-phi: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_recompiler_dpp_row_shift COMMAND kyty_shim_recompiler_robustness_tests dpp-row-shift-bitfield-insert)
    set_tests_properties(kyty_shim_recompiler_dpp_row_shift PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED|spirv-val refuses")
    add_test(NAME kyty_shim_recompiler_uniform_image_query COMMAND kyty_shim_recompiler_robustness_tests uniform-image-query)
    set_tests_properties(kyty_shim_recompiler_uniform_image_query PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "kyty_shim_recompiler_robustness: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED|spirv-val refuses")
    add_test(NAME kyty_shim_recompiler_queued_user_requeue COMMAND kyty_shim_recompiler_robustness_tests queued-user-requeue)
    set_tests_properties(kyty_shim_recompiler_queued_user_requeue PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "queued-user-requeue: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
endif()

add_test_executable(kyty_shim_compute_execution_tests ${CMAKE_CURRENT_SOURCE_DIR}/ComputeExecution.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_compute_execution_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_compute_execution_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_compute_execution_tests)
if(MINGW)
    target_link_libraries(kyty_shim_compute_execution_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_compute_execution_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_compute_execution COMMAND kyty_shim_compute_execution_tests)
set_tests_properties(kyty_shim_compute_execution PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_dispatch_modes COMMAND kyty_shim_compute_execution_tests dispatch-modes)
set_tests_properties(kyty_shim_compute_dispatch_modes PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_call_program COMMAND kyty_shim_compute_execution_tests call-program)
set_tests_properties(kyty_shim_compute_call_program PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_ported_opcodes COMMAND kyty_shim_compute_execution_tests ported-opcodes)
set_tests_properties(kyty_shim_compute_ported_opcodes PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_sampler_spill COMMAND kyty_shim_compute_execution_tests sampler-spill)
set_tests_properties(kyty_shim_compute_sampler_spill PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "sampler spill: 32/32 lanes sampled 1.0" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_runtime_format_stores COMMAND kyty_shim_compute_execution_tests runtime-format-stores)
set_tests_properties(kyty_shim_compute_runtime_format_stores PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_direct_image_banks COMMAND kyty_shim_compute_execution_tests direct-image-banks)
set_tests_properties(kyty_shim_compute_direct_image_banks PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_runtime_image_tables COMMAND kyty_shim_compute_execution_tests runtime-image-tables)
set_tests_properties(kyty_shim_compute_runtime_image_tables PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_runtime_image_table_wide COMMAND kyty_shim_compute_execution_tests runtime-image-table-wide)
set_tests_properties(kyty_shim_compute_runtime_image_table_wide PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_narrow_image_atomic COMMAND kyty_shim_compute_execution_tests narrow-image-atomic)
set_tests_properties(kyty_shim_compute_narrow_image_atomic PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_narrow_image_atomic_subgroups COMMAND kyty_shim_compute_execution_tests narrow-image-atomic-subgroups)
set_tests_properties(kyty_shim_compute_narrow_image_atomic_subgroups PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_narrow_image_atomic_ops COMMAND kyty_shim_compute_execution_tests narrow-image-atomic-ops)
set_tests_properties(kyty_shim_compute_narrow_image_atomic_ops PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_compute_execution: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test_executable(kyty_shim_r8_image_atomic_bindings_tests ${CMAKE_CURRENT_SOURCE_DIR}/R8ImageAtomicBindings.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_r8_image_atomic_bindings_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_r8_image_atomic_bindings_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_r8_image_atomic_bindings_tests)
if(MINGW)
    target_link_libraries(kyty_shim_r8_image_atomic_bindings_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_r8_image_atomic_bindings_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_r8_image_atomic_bindings COMMAND kyty_shim_r8_image_atomic_bindings_tests)
set_tests_properties(kyty_shim_r8_image_atomic_bindings PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_r8_image_atomic_bindings: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_cube_array COMMAND kyty_shim_compute_execution_tests cube-array)
set_tests_properties(kyty_shim_compute_cube_array PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "cube array coordinates: 14 cases checked" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_correlated_phi COMMAND kyty_shim_compute_execution_tests correlated-phi)
set_tests_properties(kyty_shim_compute_correlated_phi PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "correlated phi execution: folded, all lane outputs checked"
        FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_divergent_waterfall COMMAND kyty_shim_compute_execution_tests divergent-waterfall)
set_tests_properties(kyty_shim_compute_divergent_waterfall PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "divergent waterfall: [1-4] variants, all lane outputs checked" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_compute_inline_f16 COMMAND kyty_shim_compute_execution_tests inline-f16)
set_tests_properties(kyty_shim_compute_inline_f16 PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "inline f16 constants: 64/64 lanes checked" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_mirror_shadow_tests ${CMAKE_CURRENT_SOURCE_DIR}/MirrorShadow.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_mirror_shadow_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_mirror_shadow_tests)
if(MINGW)
    target_link_libraries(kyty_shim_mirror_shadow_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_mirror_shadow_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_mirror_shadow COMMAND kyty_shim_mirror_shadow_tests)
set_tests_properties(kyty_shim_mirror_shadow PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_mirror_shadow: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_mirror_shadow_split_buffers COMMAND kyty_shim_mirror_shadow_tests split-buffers)
set_tests_properties(kyty_shim_mirror_shadow_split_buffers PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_mirror_shadow: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_mirror_shadow_split_base_address COMMAND kyty_shim_mirror_shadow_tests split-base-address)
set_tests_properties(kyty_shim_mirror_shadow_split_base_address PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "a split mirror needs a storage offset" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_mirror_shadow_default_sizes COMMAND kyty_shim_mirror_shadow_tests default-sizes)
set_tests_properties(kyty_shim_mirror_shadow_default_sizes PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_mirror_shadow: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_mirror_shadow_teardown COMMAND kyty_shim_mirror_shadow_tests teardown)
set_tests_properties(kyty_shim_mirror_shadow_teardown PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_mirror_shadow: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_pair_codegen_tests ${CMAKE_CURRENT_SOURCE_DIR}/PairCodegen.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_pair_codegen_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_pair_codegen_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_pair_codegen_tests)
if(MINGW)
    target_link_libraries(kyty_shim_pair_codegen_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_pair_codegen_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_pair_codegen COMMAND kyty_shim_pair_codegen_tests)
set_tests_properties(kyty_shim_pair_codegen PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_pair_codegen: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_f32_product_contraction_tests ${CMAKE_CURRENT_SOURCE_DIR}/F32ProductContraction.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_f32_product_contraction_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_f32_product_contraction_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include
        ${CMAKE_SOURCE_DIR}/3rdparty/xxHash ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
configure_host_test_executable(kyty_shim_f32_product_contraction_tests)
if(MINGW)
    target_link_libraries(kyty_shim_f32_product_contraction_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_f32_product_contraction_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_f32_product_contraction COMMAND kyty_shim_f32_product_contraction_tests)
set_tests_properties(kyty_shim_f32_product_contraction PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_f32_product_contraction: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/DescriptorTables.cpp)
    add_test_executable(kyty_shim_descriptor_tables_tests ${CMAKE_CURRENT_SOURCE_DIR}/DescriptorTablesMain.cpp)
    configure_host_test_executable(kyty_shim_descriptor_tables_tests)
    target_link_libraries(kyty_shim_descriptor_tables_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_descriptor_tables COMMAND kyty_shim_descriptor_tables_tests)
    set_tests_properties(kyty_shim_descriptor_tables PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_descriptor_tables: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_descriptor_tables_empty COMMAND kyty_shim_descriptor_tables_tests empty)
    set_tests_properties(kyty_shim_descriptor_tables_empty PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_TABLE_DESCRIPTOR_WRITES="
            PASS_REGULAR_EXPRESSION "kyty_shim_descriptor_tables_switch: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_descriptor_tables_one COMMAND kyty_shim_descriptor_tables_tests one)
    set_tests_properties(kyty_shim_descriptor_tables_one PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_TABLE_DESCRIPTOR_WRITES=1"
            PASS_REGULAR_EXPRESSION "kyty_shim_descriptor_tables_switch: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_descriptor_tables_copies COMMAND kyty_shim_descriptor_tables_tests copies)
    set_tests_properties(kyty_shim_descriptor_tables_copies PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_TABLE_DESCRIPTOR_WRITES=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_descriptor_tables_copies: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_descriptor_tables_bad COMMAND kyty_shim_descriptor_tables_tests bad)
    set_tests_properties(kyty_shim_descriptor_tables_bad PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_TABLE_DESCRIPTOR_WRITES=2"
            PASS_REGULAR_EXPRESSION "invalid KYTY_TABLE_DESCRIPTOR_WRITES: 2" FAIL_REGULAR_EXPRESSION "did not stop")
    add_test(NAME kyty_shim_runtime_image_table_bindings COMMAND kyty_shim_descriptor_tables_tests runtime-tables)
    set_tests_properties(kyty_shim_runtime_image_table_bindings PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_runtime_image_table_bindings: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_runtime_image_table_incremental COMMAND kyty_shim_descriptor_tables_tests runtime-tables-incremental)
    set_tests_properties(kyty_shim_runtime_image_table_incremental PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_runtime_image_table_incremental: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_fixed_image_table_content COMMAND kyty_shim_descriptor_tables_tests fixed-tables-content)
    set_tests_properties(kyty_shim_fixed_image_table_content PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_fixed_image_table_content: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_fixed_image_table_states COMMAND kyty_shim_descriptor_tables_tests fixed-tables-bench --programs 48 --views 7 --bases 5 --slots 4096 --rounds 3)
    set_tests_properties(kyty_shim_fixed_image_table_states PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_fixed_image_table_bench: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_descriptor_tables_draw COMMAND kyty_shim_descriptor_tables_tests draw)
    set_tests_properties(kyty_shim_descriptor_tables_draw PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77)
    add_test(NAME kyty_shim_image_heap_discovery COMMAND kyty_shim_descriptor_tables_tests heap-discovery)
    add_test(NAME kyty_shim_image_heap_discovery_checked COMMAND kyty_shim_descriptor_tables_tests heap-discovery-checked)
    set_tests_properties(kyty_shim_image_heap_discovery kyty_shim_image_heap_discovery_checked PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_image_heap_exhaustion COMMAND kyty_shim_descriptor_tables_tests heap-exhaustion)
    set_tests_properties(kyty_shim_image_heap_exhaustion PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_image_heap_dispatch_barriers COMMAND kyty_shim_descriptor_tables_tests heap-dispatch-barriers)
    set_tests_properties(kyty_shim_image_heap_dispatch_barriers PROPERTIES TIMEOUT 25 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_dispatch_barriers: ok"
            FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_image_heap_dcc_epoch COMMAND kyty_shim_descriptor_tables_tests heap-dcc-epoch)
    set_tests_properties(kyty_shim_image_heap_dcc_epoch PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_dcc_epoch: ok"
            FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_image_heap_slot_barriers COMMAND kyty_shim_descriptor_tables_tests heap-slot-barriers)
    set_tests_properties(kyty_shim_image_heap_slot_barriers PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_slot_barriers: ok"
            FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_image_heap_global_table COMMAND kyty_shim_descriptor_tables_tests heap-global-table)
    set_tests_properties(kyty_shim_image_heap_global_table PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_global_table: ok"
            FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/TableTextureFormats.cpp)
    add_test_executable(kyty_shim_table_texture_formats_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableTextureFormatsMain.cpp)
    configure_host_test_executable(kyty_shim_table_texture_formats_tests)
    target_link_libraries(kyty_shim_table_texture_formats_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_table_texture_formats COMMAND kyty_shim_table_texture_formats_tests)
    set_tests_properties(kyty_shim_table_texture_formats PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_table_texture_formats: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/TextureBaseTrim.cpp)
    add_test_executable(kyty_shim_texture_base_trim_tests ${CMAKE_CURRENT_SOURCE_DIR}/TextureBaseTrimMain.cpp)
    configure_host_test_executable(kyty_shim_texture_base_trim_tests)
    target_link_libraries(kyty_shim_texture_base_trim_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_texture_base_trim COMMAND kyty_shim_texture_base_trim_tests)
    set_tests_properties(kyty_shim_texture_base_trim PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_texture_base_trim: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_texture_base_trim_off COMMAND kyty_shim_texture_base_trim_tests)
    set_tests_properties(kyty_shim_texture_base_trim_off PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0;KYTY_TEXTURE_BASE_TRIM=0" PASS_REGULAR_EXPRESSION "kyty_shim_texture_base_trim: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    target_sources(libSceAgcDriver PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapReads.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapDepthAndBcFormats.cpp)
    add_test_executable(kyty_shim_image_heap_reads_tests ${CMAKE_CURRENT_SOURCE_DIR}/ImageHeapReadsMain.cpp)
    configure_host_test_executable(kyty_shim_image_heap_reads_tests)
    target_link_libraries(kyty_shim_image_heap_reads_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_image_heap_reads COMMAND kyty_shim_image_heap_reads_tests)
    set_tests_properties(kyty_shim_image_heap_reads PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_reads: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_image_heap_fixed_arms COMMAND kyty_shim_image_heap_reads_tests fixed)
    set_tests_properties(kyty_shim_image_heap_fixed_arms PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_fixed_arms: ok"
            FAIL_REGULAR_EXPRESSION "FAILED")
    add_test(NAME kyty_shim_image_heap_reuse_in_flight COMMAND kyty_shim_image_heap_reads_tests reuse)
    set_tests_properties(kyty_shim_image_heap_reuse_in_flight PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_reuse_in_flight: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_image_heap_format_reads COMMAND kyty_shim_image_heap_reads_tests formats)
    set_tests_properties(kyty_shim_image_heap_format_reads PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_format_reads: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_image_heap_depth_and_bc_reads COMMAND kyty_shim_image_heap_reads_tests depth-bc)
    set_tests_properties(kyty_shim_image_heap_depth_and_bc_reads PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_depth_and_bc_reads: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_image_heap_reads_crowded COMMAND kyty_shim_image_heap_reads_tests crowded)
    set_tests_properties(kyty_shim_image_heap_reads_crowded PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_reads_crowded: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_image_heap_reads_crowded_scale COMMAND kyty_shim_image_heap_reads_tests crowded-scale)
    set_tests_properties(kyty_shim_image_heap_reads_crowded_scale PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_reads_crowded_scale: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
    add_test(NAME kyty_shim_image_heap_reads_cost COMMAND kyty_shim_image_heap_reads_tests cost)
    set_tests_properties(kyty_shim_image_heap_reads_cost PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=0" PASS_REGULAR_EXPRESSION "kyty_shim_image_heap_reads_cost: ok"
            FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_rt_corpus_tests ${CMAKE_CURRENT_SOURCE_DIR}/RtCorpus.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_rt_corpus_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(kyty_shim_rt_corpus_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_rt_corpus COMMAND kyty_shim_rt_corpus_tests)
    set_tests_properties(kyty_shim_rt_corpus PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
endif()

function(kyty_register_thread_safety_tests)
    if(NOT ANYPS5_KYTY_CXX_COMPILER)
        return()
    endif()
    get_property(directory GLOBAL PROPERTY KYTY_THREAD_SAFETY_TESTS_DIRECTORY)
    set(compile ${ANYPS5_KYTY_CXX_COMPILER} -std=c++20 -fsyntax-only -Wthread-safety -Werror=thread-safety
            -I${CMAKE_SOURCE_DIR}/core/kyty)
    add_test(NAME kyty_shim_thread_safety_accepts COMMAND ${compile} ${directory}/ThreadSafetyGuarded.cpp)
    set_tests_properties(kyty_shim_thread_safety_accepts PROPERTIES TIMEOUT 60)
    add_test(NAME kyty_shim_thread_safety_rejects COMMAND ${compile} ${directory}/ThreadSafetyViolation.cpp)
    set_tests_properties(kyty_shim_thread_safety_rejects PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "reading variable 'm_value' requires holding mutex 'm_mutex'.*calling function 'BumpLocked' requires holding mutex 'm_mutex' exclusively")
endfunction()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test_executable(kyty_shim_compile_termination_tests ${CMAKE_CURRENT_SOURCE_DIR}/CompileTermination.cpp)
    target_include_directories(kyty_shim_compile_termination_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty ${LIBS_INCLUDE_DIR})
    target_link_libraries(kyty_shim_compile_termination_tests PRIVATE libkernel libc)
    add_test(NAME kyty_shim_compile_termination COMMAND kyty_shim_compile_termination_tests)
    set_tests_properties(kyty_shim_compile_termination PROPERTIES TIMEOUT 30
            PASS_REGULAR_EXPRESSION "kyty_shim_compile_termination: ok" FAIL_REGULAR_EXPRESSION "FAILED")

    set_property(GLOBAL PROPERTY KYTY_THREAD_SAFETY_TESTS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL kyty_register_thread_safety_tests)
endif()

if(NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_parallel_compile_tests ${CMAKE_CURRENT_SOURCE_DIR}/ParallelCompile.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_parallel_compile_tests PRIVATE ${LIBS_INCLUDE_DIR})
    if(WIN32)
        target_sources(kyty_shim_parallel_compile_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/EmuTls.cpp)
        set_target_properties(kyty_shim_parallel_compile_tests PROPERTIES CXX_EXTENSIONS OFF)
    endif()
    target_link_libraries(kyty_shim_parallel_compile_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_parallel_compile COMMAND kyty_shim_parallel_compile_tests)
    set_tests_properties(kyty_shim_parallel_compile PROPERTIES TIMEOUT 120
            PASS_REGULAR_EXPRESSION "kyty_shim_parallel_compile: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    add_test_executable(kyty_shim_relative_vgpr_stages_tests ${CMAKE_CURRENT_SOURCE_DIR}/RelativeVgprStages.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
    target_include_directories(kyty_shim_relative_vgpr_stages_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(kyty_shim_relative_vgpr_stages_tests PRIVATE Kyty::gpu libkernel libc)
    add_test(NAME kyty_shim_relative_vgpr_stages COMMAND kyty_shim_relative_vgpr_stages_tests)
    set_tests_properties(kyty_shim_relative_vgpr_stages PROPERTIES TIMEOUT 60
            PASS_REGULAR_EXPRESSION "kyty_shim_relative_vgpr_stages: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()

if(WIN32 OR (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64"))
    add_test_executable(kyty_shim_fault_replay_tests ${CMAKE_CURRENT_SOURCE_DIR}/FaultReplay.cpp)
    configure_host_test_executable(kyty_shim_fault_replay_tests)
    target_include_directories(kyty_shim_fault_replay_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
    add_test(NAME kyty_shim_fault_replay COMMAND kyty_shim_fault_replay_tests)
    set_tests_properties(kyty_shim_fault_replay PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "kyty_shim_fault_replay: ok")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    add_test_executable(kyty_shim_hot_write_watch_tests ${CMAKE_CURRENT_SOURCE_DIR}/HotWriteWatch.cpp
            ${CMAKE_SOURCE_DIR}/core/kyty/graphics/host_gpu/hotWriteWatch.cpp)
    configure_host_test_executable(kyty_shim_hot_write_watch_tests)
    target_include_directories(kyty_shim_hot_write_watch_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/kyty)
    add_test(NAME kyty_shim_hot_write_watch COMMAND kyty_shim_hot_write_watch_tests)
    set_tests_properties(kyty_shim_hot_write_watch PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_hot_write_watch: ok")
endif()

if(NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_frame_capture_round_trip_tests
            ${CMAKE_CURRENT_SOURCE_DIR}/FrameCaptureRoundTrip.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
    target_include_directories(kyty_shim_frame_capture_round_trip_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(kyty_shim_frame_capture_round_trip_tests PRIVATE libSceAgc libSceAgcDriver libkernel libc libzstd_static)
    set_target_properties(kyty_shim_frame_capture_round_trip_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(kyty_shim_frame_capture_round_trip_tests)
    add_dependencies(kyty_shim_frame_capture_round_trip_tests agc_frame_replay)
    add_test(NAME kyty_shim_frame_capture_round_trip
            COMMAND kyty_shim_frame_capture_round_trip_tests $<TARGET_FILE:agc_frame_replay>)
    set_tests_properties(kyty_shim_frame_capture_round_trip PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame capture round trip;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2")
    if(WIN32)
        set_property(TARGET kyty_shim_frame_capture_round_trip_tests APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:libSceAgcDriver>")
        set_property(TEST kyty_shim_frame_capture_round_trip APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
    endif()
endif()

if(WIN32 AND NOT ANYPS5_KYTY_DLL)
    add_test_executable(kyty_shim_gpu_exit_shutdown_tests ${CMAKE_CURRENT_SOURCE_DIR}/GpuExitShutdown.cpp)
    target_include_directories(kyty_shim_gpu_exit_shutdown_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
    target_link_libraries(kyty_shim_gpu_exit_shutdown_tests PRIVATE libSceVideoOut libSceAgcDriver libkernel libc)
    set_target_properties(kyty_shim_gpu_exit_shutdown_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(kyty_shim_gpu_exit_shutdown_tests)
    set_property(TARGET kyty_shim_gpu_exit_shutdown_tests APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:libSceAgcDriver>")
    foreach(mode exit close)
        add_test(NAME kyty_shim_gpu_${mode} COMMAND kyty_shim_gpu_exit_shutdown_tests ${mode})
        set_tests_properties(kyty_shim_gpu_${mode} PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77 RESOURCE_LOCK videoout_app0
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;SDL_VIDEODRIVER=windows"
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>"
                PASS_REGULAR_EXPRESSION "kyty_shim_gpu_${mode}: ok" FAIL_REGULAR_EXPRESSION "FAILED")
    endforeach()
endif()

add_test_executable(kyty_shim_depth_target_alias_tests ${CMAKE_CURRENT_SOURCE_DIR}/DepthTargetAlias.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_depth_target_alias_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_depth_target_alias_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_depth_target_alias_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_depth_target_alias_tests)
add_dependencies(kyty_shim_depth_target_alias_tests agc_frame_replay)
add_test(NAME kyty_shim_depth_target_alias COMMAND kyty_shim_depth_target_alias_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_depth_target_alias PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_depth_target_alias: ok")
add_test(NAME kyty_shim_restored_graphics_wait COMMAND kyty_shim_depth_target_alias_tests $<TARGET_FILE:agc_frame_replay> --restored)
set_tests_properties(kyty_shim_restored_graphics_wait PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        ENVIRONMENT "KYTY_PIPELINE_MANIFEST=1"
        PASS_REGULAR_EXPRESSION "kyty_shim_restored_graphics_wait: ok")
if(WIN32)
    set_property(TEST kyty_shim_depth_target_alias kyty_shim_restored_graphics_wait APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_bounds_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsBounds.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_bounds_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_bounds_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_bounds_tests)
add_dependencies(kyty_shim_generic_graphics_bounds_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_bounds COMMAND kyty_shim_generic_graphics_bounds_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_bounds PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_bounds: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_bounds APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_link_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsLink.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_link_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_link_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_link_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_link_tests)
add_dependencies(kyty_shim_generic_graphics_link_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_link COMMAND kyty_shim_generic_graphics_link_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_link PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_link: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_link APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_draw_bind_cost ${CMAKE_CURRENT_SOURCE_DIR}/DrawBindCost.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_draw_bind_cost PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_draw_bind_cost PRIVATE libzstd_static)
set_target_properties(kyty_draw_bind_cost PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_draw_bind_cost)
add_dependencies(kyty_draw_bind_cost agc_frame_replay)
add_test(NAME kyty_draw_bind_cost_cli COMMAND kyty_draw_bind_cost --help)
set_tests_properties(kyty_draw_bind_cost_cli PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "usage: kyty_draw_bind_cost")

add_test_executable(kyty_shim_table_pixel_set_tests ${CMAKE_CURRENT_SOURCE_DIR}/TablePixelSet.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_table_pixel_set_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_table_pixel_set_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_table_pixel_set_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_table_pixel_set_tests)
add_dependencies(kyty_shim_table_pixel_set_tests agc_frame_replay)
add_test(NAME kyty_shim_table_pixel_set COMMAND kyty_shim_table_pixel_set_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_table_pixel_set PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_table_pixel_set: ok")
if(WIN32)
    set_property(TEST kyty_shim_table_pixel_set APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_table_draw_words_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableDrawWords.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_table_draw_words_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_table_draw_words_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_table_draw_words_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_table_draw_words_tests)
add_dependencies(kyty_shim_table_draw_words_tests agc_frame_replay)
add_test(NAME kyty_shim_table_draw_words COMMAND kyty_shim_table_draw_words_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_table_draw_words PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_table_draw_words: ok")
if(WIN32)
    set_property(TEST kyty_shim_table_draw_words APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_table_generic_specialization_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableGenericSpecialization.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_table_generic_specialization_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_table_generic_specialization_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_table_generic_specialization_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_table_generic_specialization_tests)
add_dependencies(kyty_shim_table_generic_specialization_tests agc_frame_replay)
add_test(NAME kyty_shim_table_generic_specialization COMMAND kyty_shim_table_generic_specialization_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_table_generic_specialization PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_table_generic_specialization: ok")
if(WIN32)
    set_property(TEST kyty_shim_table_generic_specialization APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_table_dynamic_vfetch_draw_tests ${CMAKE_CURRENT_SOURCE_DIR}/TableDynamicVfetchDraw.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_table_dynamic_vfetch_draw_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_table_dynamic_vfetch_draw_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_table_dynamic_vfetch_draw_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_table_dynamic_vfetch_draw_tests)
add_dependencies(kyty_shim_table_dynamic_vfetch_draw_tests agc_frame_replay)
add_test(NAME kyty_shim_table_dynamic_vfetch_draw COMMAND kyty_shim_table_dynamic_vfetch_draw_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_table_dynamic_vfetch_draw PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_table_dynamic_vfetch_draw: ok")
if(WIN32)
    set_property(TEST kyty_shim_table_dynamic_vfetch_draw APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_heap_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsHeap.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_heap_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_heap_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_heap_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_heap_tests)
add_dependencies(kyty_shim_generic_graphics_heap_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_heap COMMAND kyty_shim_generic_graphics_heap_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_heap PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_heap: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_heap APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_tables_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsTables.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_tables_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_tables_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_tables_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_tables_tests)
add_dependencies(kyty_shim_generic_graphics_tables_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_tables COMMAND kyty_shim_generic_graphics_tables_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_tables PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_tables: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_tables APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_pixel_ancillary_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsPixelAncillary.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_pixel_ancillary_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_pixel_ancillary_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_pixel_ancillary_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_pixel_ancillary_tests)
add_dependencies(kyty_shim_generic_graphics_pixel_ancillary_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_pixel_ancillary COMMAND kyty_shim_generic_graphics_pixel_ancillary_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_pixel_ancillary PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_pixel_ancillary: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_pixel_ancillary APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_formats_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsFormats.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_formats_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_formats_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_formats_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_formats_tests)
add_dependencies(kyty_shim_generic_graphics_formats_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_formats COMMAND kyty_shim_generic_graphics_formats_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_formats PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_formats: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_formats APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_draw_fields_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsDrawFields.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_draw_fields_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_draw_fields_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_draw_fields_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_draw_fields_tests)
add_dependencies(kyty_shim_generic_graphics_draw_fields_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_draw_fields COMMAND kyty_shim_generic_graphics_draw_fields_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_draw_fields PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_draw_fields: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_draw_fields APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_direct_images_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsDirectImages.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_direct_images_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_direct_images_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_direct_images_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_direct_images_tests)
add_dependencies(kyty_shim_generic_graphics_direct_images_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_direct_images COMMAND kyty_shim_generic_graphics_direct_images_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_direct_images PROPERTIES TIMEOUT 420 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_direct_images: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_direct_images APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_recorded_exact_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsRecordedExact.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_recorded_exact_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_recorded_exact_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_recorded_exact_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_recorded_exact_tests)
add_dependencies(kyty_shim_generic_graphics_recorded_exact_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_recorded_exact COMMAND kyty_shim_generic_graphics_recorded_exact_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_recorded_exact PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_recorded_exact: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_recorded_exact APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_prefer_exact_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsPreferExact.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_prefer_exact_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_prefer_exact_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_prefer_exact_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_prefer_exact_tests)
add_dependencies(kyty_shim_generic_graphics_prefer_exact_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_prefer_exact COMMAND kyty_shim_generic_graphics_prefer_exact_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_prefer_exact PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_prefer_exact: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_prefer_exact APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_unbound_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsUnbound.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_unbound_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_unbound_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_unbound_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_unbound_tests)
add_dependencies(kyty_shim_generic_graphics_unbound_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_unbound COMMAND kyty_shim_generic_graphics_unbound_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_unbound PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_unbound: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_unbound APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_vertex_layouts_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsVertexLayouts.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_vertex_layouts_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_vertex_layouts_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_vertex_layouts_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_vertex_layouts_tests)
add_dependencies(kyty_shim_generic_graphics_vertex_layouts_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_vertex_layouts COMMAND kyty_shim_generic_graphics_vertex_layouts_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_vertex_layouts PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_vertex_layouts: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_vertex_layouts APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_vertex_draws_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsVertexDraws.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_vertex_draws_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_vertex_draws_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_vertex_draws_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_vertex_draws_tests)
add_dependencies(kyty_shim_generic_graphics_vertex_draws_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_vertex_draws COMMAND kyty_shim_generic_graphics_vertex_draws_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_vertex_draws PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_vertex_draws: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_vertex_draws APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_generic_graphics_vertex_fetch_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsVertexFetch.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_generic_graphics_vertex_fetch_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_generic_graphics_vertex_fetch_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include
        ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Headers/include)
configure_host_test_executable(kyty_shim_generic_graphics_vertex_fetch_tests)
if(MINGW)
    target_link_libraries(kyty_shim_generic_graphics_vertex_fetch_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_generic_graphics_vertex_fetch_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_generic_graphics_vertex_fetch COMMAND kyty_shim_generic_graphics_vertex_fetch_tests)
set_tests_properties(kyty_shim_generic_graphics_vertex_fetch PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_vertex_fetch: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_generic_graphics_formatted_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsFormatted.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_generic_graphics_formatted_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_generic_graphics_formatted_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include
        ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Headers/include)
configure_host_test_executable(kyty_shim_generic_graphics_formatted_tests)
if(MINGW)
    target_link_libraries(kyty_shim_generic_graphics_formatted_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_generic_graphics_formatted_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_generic_graphics_formatted COMMAND kyty_shim_generic_graphics_formatted_tests)
set_tests_properties(kyty_shim_generic_graphics_formatted PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_formatted: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_generic_graphics_direct_shapes_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsDirectShapes.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_generic_graphics_direct_shapes_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_generic_graphics_direct_shapes_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include
        ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Headers/include)
configure_host_test_executable(kyty_shim_generic_graphics_direct_shapes_tests)
if(MINGW)
    target_link_libraries(kyty_shim_generic_graphics_direct_shapes_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_generic_graphics_direct_shapes_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_generic_graphics_direct_shapes COMMAND kyty_shim_generic_graphics_direct_shapes_tests)
set_tests_properties(kyty_shim_generic_graphics_direct_shapes PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_direct_shapes: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_generic_graphics_draw_words_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsDrawWords.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_generic_graphics_draw_words_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_generic_graphics_draw_words_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include
        ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Headers/include)
configure_host_test_executable(kyty_shim_generic_graphics_draw_words_tests)
if(MINGW)
    target_link_libraries(kyty_shim_generic_graphics_draw_words_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_generic_graphics_draw_words_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_generic_graphics_draw_words COMMAND kyty_shim_generic_graphics_draw_words_tests)
set_tests_properties(kyty_shim_generic_graphics_draw_words PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_draw_words: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_generic_graphics_selectors_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericGraphicsSelectors.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_graphics_selectors_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_graphics_selectors_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_graphics_selectors_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_graphics_selectors_tests)
add_dependencies(kyty_shim_generic_graphics_selectors_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_graphics_selectors COMMAND kyty_shim_generic_graphics_selectors_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_graphics_selectors PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_graphics_selectors: ok")
if(WIN32)
    set_property(TEST kyty_shim_generic_graphics_selectors APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_depth_meta_fill_tests ${CMAKE_CURRENT_SOURCE_DIR}/DepthMetaFillReplay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_depth_meta_fill_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_depth_meta_fill_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_depth_meta_fill_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_depth_meta_fill_tests)
add_dependencies(kyty_shim_depth_meta_fill_tests agc_frame_replay)
add_test(NAME kyty_shim_depth_meta_fill COMMAND kyty_shim_depth_meta_fill_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_depth_meta_fill PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_depth_meta_fill: ok")
if(WIN32)
    set_property(TEST kyty_shim_depth_meta_fill APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_buffer_null_range_tests ${CMAKE_CURRENT_SOURCE_DIR}/BufferNullRange.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_buffer_null_range_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_buffer_null_range_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_buffer_null_range_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_buffer_null_range_tests)
add_dependencies(kyty_shim_buffer_null_range_tests agc_frame_replay)
add_test(NAME kyty_shim_buffer_null_range COMMAND kyty_shim_buffer_null_range_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_buffer_null_range PROPERTIES TIMEOUT 240 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_buffer_null_range: ok")

add_test_executable(kyty_shim_uniform_scalar_replay_tests ${CMAKE_CURRENT_SOURCE_DIR}/UniformScalarReplay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_uniform_scalar_replay_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_uniform_scalar_replay_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_uniform_scalar_replay_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_uniform_scalar_replay_tests)
add_dependencies(kyty_shim_uniform_scalar_replay_tests agc_frame_replay)
add_test(NAME kyty_shim_uniform_scalar_replay COMMAND kyty_shim_uniform_scalar_replay_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_uniform_scalar_replay PROPERTIES TIMEOUT 240 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_uniform_scalar_replay: ok")

add_test_executable(kyty_shim_empty_buffer_replay_tests ${CMAKE_CURRENT_SOURCE_DIR}/EmptyBufferReplay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_empty_buffer_replay_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_empty_buffer_replay_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_empty_buffer_replay_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_empty_buffer_replay_tests)
add_dependencies(kyty_shim_empty_buffer_replay_tests agc_frame_replay)
add_test(NAME kyty_shim_empty_buffer_replay COMMAND kyty_shim_empty_buffer_replay_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_empty_buffer_replay PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_empty_buffer_replay: ok")
add_test(NAME kyty_shim_empty_buffer_replay_off COMMAND kyty_shim_empty_buffer_replay_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_empty_buffer_replay_off PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        ENVIRONMENT "KYTY_SHARE_EMPTY_BUFFERS=0" PASS_REGULAR_EXPRESSION "kyty_shim_empty_buffer_replay_off: ok")

add_test_executable(kyty_shim_generic_compute_variants_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericComputeVariants.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_generic_compute_variants_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_generic_compute_variants_tests)
if(MINGW)
    target_link_libraries(kyty_shim_generic_compute_variants_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_generic_compute_variants_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_generic_compute_variants COMMAND kyty_shim_generic_compute_variants_tests)
set_tests_properties(kyty_shim_generic_compute_variants PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_compute_variants: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_generic_compute_variants_off COMMAND kyty_shim_generic_compute_variants_tests)
set_tests_properties(kyty_shim_generic_compute_variants_off PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_GENERIC_COMPUTE_VARIANT=0"
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_compute_variants_off: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_flattened_srt_uniform_tests ${CMAKE_CURRENT_SOURCE_DIR}/FlattenedSrtUniform.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_flattened_srt_uniform_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_flattened_srt_uniform_tests)
if(MINGW)
    target_link_libraries(kyty_shim_flattened_srt_uniform_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_flattened_srt_uniform_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_flattened_srt_uniform COMMAND kyty_shim_flattened_srt_uniform_tests)
set_tests_properties(kyty_shim_flattened_srt_uniform PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_flattened_srt_uniform: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_heap_read_emission_tests ${CMAKE_CURRENT_SOURCE_DIR}/HeapReadEmission.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_heap_read_emission_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_heap_read_emission_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include
        ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Headers/include)
configure_host_test_executable(kyty_shim_heap_read_emission_tests)
if(MINGW)
    target_link_libraries(kyty_shim_heap_read_emission_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_heap_read_emission_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_heap_read_emission COMMAND kyty_shim_heap_read_emission_tests)
set_tests_properties(kyty_shim_heap_read_emission PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_heap_read_emission: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_indirect_buffer_dst_sel_tests ${CMAKE_CURRENT_SOURCE_DIR}/IndirectBufferDstSel.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_indirect_buffer_dst_sel_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_indirect_buffer_dst_sel_tests)
if(MINGW)
    target_link_libraries(kyty_shim_indirect_buffer_dst_sel_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_indirect_buffer_dst_sel_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_indirect_buffer_dst_sel COMMAND kyty_shim_indirect_buffer_dst_sel_tests)
set_tests_properties(kyty_shim_indirect_buffer_dst_sel PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_indirect_buffer_dst_sel: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_uniform_scalar_loads_tests ${CMAKE_CURRENT_SOURCE_DIR}/UniformScalarLoads.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_uniform_scalar_loads_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_uniform_scalar_loads_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_uniform_scalar_loads_tests)
if(MINGW)
    target_link_libraries(kyty_shim_uniform_scalar_loads_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_uniform_scalar_loads_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_uniform_scalar_loads COMMAND kyty_shim_uniform_scalar_loads_tests)
set_tests_properties(kyty_shim_uniform_scalar_loads PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_uniform_scalar_loads: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_submit_stats_tests ${CMAKE_CURRENT_SOURCE_DIR}/SubmitStats.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_submit_stats_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_submit_stats_tests)
if(MINGW)
    target_link_libraries(kyty_shim_submit_stats_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_submit_stats_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_submit_stats COMMAND kyty_shim_submit_stats_tests)
set_tests_properties(kyty_shim_submit_stats PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_submit_stats: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_ab_switches_tests ${CMAKE_CURRENT_SOURCE_DIR}/AbSwitches.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_ab_switches_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_ab_switches_tests)
if(MINGW)
    target_link_libraries(kyty_shim_ab_switches_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_ab_switches_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_ab_switches COMMAND kyty_shim_ab_switches_tests)
set_tests_properties(kyty_shim_ab_switches PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_ab_switches: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_ab_switches_flip COMMAND kyty_shim_ab_switches_tests)
set_tests_properties(kyty_shim_ab_switches_flip PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_AB=1:KYTY_GENERIC_COMPUTE_VARIANT;KYTY_AB_SETTLE=0.5"
        PASS_REGULAR_EXPRESSION "kyty_shim_ab_switches_flip: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_ab_switches_refused COMMAND kyty_shim_ab_switches_tests)
set_tests_properties(kyty_shim_ab_switches_refused PROPERTIES TIMEOUT 20 ENVIRONMENT "KYTY_AB=30:KYTY_RELAXED_SHADER_FLOAT"
        PASS_REGULAR_EXPRESSION "KYTY_AB: KYTY_RELAXED_SHADER_FLOAT cannot change while the title runs; settings KYTY_AB can change"
        FAIL_REGULAR_EXPRESSION "kyty_shim_ab_switches_flip: ok")

target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/AheadRevalidation.cpp)
add_test_executable(kyty_shim_ahead_revalidation_tests ${CMAKE_CURRENT_SOURCE_DIR}/AheadRevalidationMain.cpp)
configure_host_test_executable(kyty_shim_ahead_revalidation_tests)
target_link_libraries(kyty_shim_ahead_revalidation_tests PRIVATE libSceAgcDriver libkernel libc)
add_test(NAME kyty_shim_ahead_revalidation COMMAND kyty_shim_ahead_revalidation_tests)
set_tests_properties(kyty_shim_ahead_revalidation PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_ahead_revalidation: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

add_test_executable(kyty_shim_generic_compute_replay_tests ${CMAKE_CURRENT_SOURCE_DIR}/GenericComputeReplay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_generic_compute_replay_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_generic_compute_replay_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_generic_compute_replay_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_generic_compute_replay_tests)
add_dependencies(kyty_shim_generic_compute_replay_tests agc_frame_replay)
add_test(NAME kyty_shim_generic_compute_replay COMMAND kyty_shim_generic_compute_replay_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_generic_compute_replay PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_generic_compute_replay: ok")
if(NOT ANYPS5_ENABLE_ASAN AND NOT ANYPS5_ENABLE_TSAN)
    add_test(NAME kyty_shim_prepared_variant_first_use COMMAND kyty_shim_generic_compute_replay_tests
            $<TARGET_FILE:agc_frame_replay> --prepared)
    set_tests_properties(kyty_shim_prepared_variant_first_use PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_prepared_variant_first_use: ok")
    add_test(NAME kyty_shim_rt_stats_cache_isolation COMMAND kyty_shim_generic_compute_replay_tests
            $<TARGET_FILE:agc_frame_replay> --rt-stats-cache)
    set_tests_properties(kyty_shim_rt_stats_cache_isolation PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            ENVIRONMENT "__GL_SHADER_DISK_CACHE=0"
            PASS_REGULAR_EXPRESSION "kyty_shim_rt_stats_cache_isolation: ok")
    add_test(NAME kyty_shim_warmup_release COMMAND kyty_shim_generic_compute_replay_tests
            $<TARGET_FILE:agc_frame_replay> --warmup-release)
    set_tests_properties(kyty_shim_warmup_release PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_warmup_release: ok")
    add_test(NAME kyty_shim_compute_heap_images COMMAND kyty_shim_generic_compute_replay_tests
            $<TARGET_FILE:agc_frame_replay> --heap-images)
    set_tests_properties(kyty_shim_compute_heap_images PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_compute_heap_images: ok")
    add_test(NAME kyty_shim_compute_heap_forms COMMAND kyty_shim_generic_compute_replay_tests
            $<TARGET_FILE:agc_frame_replay> --heap-forms)
    set_tests_properties(kyty_shim_compute_heap_forms PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_compute_heap_forms: ok")
endif()
add_test_executable(kyty_shim_call_program_replay_tests ${CMAKE_CURRENT_SOURCE_DIR}/CallProgramReplay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_call_program_replay_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_call_program_replay_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_call_program_replay_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_call_program_replay_tests)
add_dependencies(kyty_shim_call_program_replay_tests agc_frame_replay)
if(NOT ANYPS5_ENABLE_ASAN AND NOT ANYPS5_ENABLE_TSAN)
    add_test(NAME kyty_shim_call_program_replay COMMAND kyty_shim_call_program_replay_tests $<TARGET_FILE:agc_frame_replay>)
    set_tests_properties(kyty_shim_call_program_replay PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_call_program_replay: ok")
endif()
add_test_executable(kyty_shim_known_pipeline_first_use_tests ${CMAKE_CURRENT_SOURCE_DIR}/KnownPipelineFirstUse.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_known_pipeline_first_use_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_known_pipeline_first_use_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_known_pipeline_first_use_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_known_pipeline_first_use_tests)
add_dependencies(kyty_shim_known_pipeline_first_use_tests agc_frame_replay)
if(NOT ANYPS5_ENABLE_ASAN AND NOT ANYPS5_ENABLE_TSAN)
    add_test(NAME kyty_shim_known_pipeline_first_use COMMAND kyty_shim_known_pipeline_first_use_tests $<TARGET_FILE:agc_frame_replay>)
    set_tests_properties(kyty_shim_known_pipeline_first_use PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_known_pipeline_first_use: ok")
endif()
add_test_executable(kyty_shim_packed_unorm_blend_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/PackedUnormBlend.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp
)
target_include_directories(kyty_shim_packed_unorm_blend_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/kyty ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_compile_options(kyty_shim_packed_unorm_blend_tests PRIVATE -ffp-contract=off)
target_link_libraries(kyty_shim_packed_unorm_blend_tests PRIVATE Kyty::gpu libkernel libc ${CMAKE_DL_LIBS})
set_target_properties(kyty_shim_packed_unorm_blend_tests PROPERTIES CXX_EXTENSIONS OFF)
add_test(NAME kyty_shim_packed_unorm_blend COMMAND kyty_shim_packed_unorm_blend_tests)
set_tests_properties(kyty_shim_packed_unorm_blend PROPERTIES TIMEOUT 120)
add_test_executable(kyty_shim_formatted_buffer_norm_tests ${CMAKE_CURRENT_SOURCE_DIR}/FormattedBufferNorm.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_formatted_buffer_norm_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_formatted_buffer_norm_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_formatted_buffer_norm_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_formatted_buffer_norm_tests)
add_dependencies(kyty_shim_formatted_buffer_norm_tests agc_frame_replay)
add_test(NAME kyty_shim_formatted_buffer_norm COMMAND kyty_shim_formatted_buffer_norm_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_formatted_buffer_norm PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_formatted_buffer_norm: ok")
add_test_executable(kyty_shim_wave64_cross_lane_tests ${CMAKE_CURRENT_SOURCE_DIR}/Wave64CrossLane.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_wave64_cross_lane_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_wave64_cross_lane_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_wave64_cross_lane_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_wave64_cross_lane_tests)
add_dependencies(kyty_shim_wave64_cross_lane_tests agc_frame_replay)
add_test(NAME kyty_shim_wave64_cross_lane COMMAND kyty_shim_wave64_cross_lane_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_wave64_cross_lane PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_wave64_cross_lane: ok")
if(WIN32)
    set_property(TEST kyty_shim_wave64_cross_lane APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()
add_test_executable(kyty_shim_bda_submission_sync_tests ${CMAKE_CURRENT_SOURCE_DIR}/BdaSubmissionSync.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_bda_submission_sync_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_bda_submission_sync_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_bda_submission_sync_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_bda_submission_sync_tests)
add_dependencies(kyty_shim_bda_submission_sync_tests agc_frame_replay)
add_test(NAME kyty_shim_bda_submission_sync COMMAND kyty_shim_bda_submission_sync_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_bda_submission_sync PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_bda_submission_sync: ok")
add_test(NAME kyty_shim_indexed_buffer_reads COMMAND kyty_shim_bda_submission_sync_tests $<TARGET_FILE:agc_frame_replay> --indexed)
set_tests_properties(kyty_shim_indexed_buffer_reads PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_bda_submission_sync: ok")
add_test_executable(kyty_shim_bda_load_forms_tests ${CMAKE_CURRENT_SOURCE_DIR}/BdaLoadForms.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_bda_load_forms_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_bda_load_forms_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_bda_load_forms_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_bda_load_forms_tests)
add_dependencies(kyty_shim_bda_load_forms_tests agc_frame_replay)
add_test(NAME kyty_shim_bda_load_forms COMMAND kyty_shim_bda_load_forms_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_bda_load_forms PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_bda_load_forms: ok")
add_test_executable(kyty_shim_indirect_buffer_stores_tests ${CMAKE_CURRENT_SOURCE_DIR}/IndirectBufferStores.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_indirect_buffer_stores_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_indirect_buffer_stores_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_indirect_buffer_stores_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_indirect_buffer_stores_tests)
add_dependencies(kyty_shim_indirect_buffer_stores_tests agc_frame_replay)
add_test(NAME kyty_shim_indirect_buffer_stores COMMAND kyty_shim_indirect_buffer_stores_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_indirect_buffer_stores PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_indirect_buffer_stores: ok")
add_test_executable(kyty_shim_indirect_format_loads_tests ${CMAKE_CURRENT_SOURCE_DIR}/IndirectFormatLoads.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_indirect_format_loads_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_indirect_format_loads_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_indirect_format_loads_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_indirect_format_loads_tests)
add_dependencies(kyty_shim_indirect_format_loads_tests agc_frame_replay)
add_test(NAME kyty_shim_indirect_format_loads COMMAND kyty_shim_indirect_format_loads_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_indirect_format_loads PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_indirect_format_loads: ok")
add_test_executable(kyty_shim_loop_guard_marks_tests ${CMAKE_CURRENT_SOURCE_DIR}/LoopGuardMarks.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_loop_guard_marks_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_loop_guard_marks_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_loop_guard_marks_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_loop_guard_marks_tests)
add_dependencies(kyty_shim_loop_guard_marks_tests agc_frame_replay)
add_test(NAME kyty_shim_loop_guard_marks COMMAND kyty_shim_loop_guard_marks_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_loop_guard_marks PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_loop_guard_marks: ok")
add_test_executable(kyty_shim_bda_load_shapes_tests ${CMAKE_CURRENT_SOURCE_DIR}/BdaLoadShapes.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_bda_load_shapes_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_bda_load_shapes_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_bda_load_shapes_tests)
if(MINGW)
    target_link_libraries(kyty_shim_bda_load_shapes_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_bda_load_shapes_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_bda_load_shapes COMMAND kyty_shim_bda_load_shapes_tests)
set_tests_properties(kyty_shim_bda_load_shapes PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_bda_load_shapes: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test_executable(kyty_shim_bda_pointer_chase_tests ${CMAKE_CURRENT_SOURCE_DIR}/BdaPointerChase.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_bda_pointer_chase_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_bda_pointer_chase_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_bda_pointer_chase_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_bda_pointer_chase_tests)
add_dependencies(kyty_shim_bda_pointer_chase_tests agc_frame_replay)
add_test(NAME kyty_shim_bda_pointer_chase COMMAND kyty_shim_bda_pointer_chase_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_bda_pointer_chase PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_bda_pointer_chase: ok")
add_test_executable(kyty_shim_bda_guest_miss_tests ${CMAKE_CURRENT_SOURCE_DIR}/BdaGuestMiss.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_bda_guest_miss_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_bda_guest_miss_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_bda_guest_miss_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_bda_guest_miss_tests)
add_dependencies(kyty_shim_bda_guest_miss_tests agc_frame_replay)
foreach(scenario last_word store_then_read mirror_store)
    add_test(NAME kyty_shim_bda_guest_miss_${scenario}
            COMMAND kyty_shim_bda_guest_miss_tests $<TARGET_FILE:agc_frame_replay> ${scenario})
    set_tests_properties(kyty_shim_bda_guest_miss_${scenario} PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "kyty_shim_bda_guest_miss_${scenario}: ok")
endforeach()
set_tests_properties(kyty_shim_bda_guest_miss_mirror_store PROPERTIES ENVIRONMENT "KYTY_HOST_IMPORT_BUDGET_MB=1")
add_test_executable(kyty_shim_buffer_bounds_replay_tests ${CMAKE_CURRENT_SOURCE_DIR}/BufferBoundsReplay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_buffer_bounds_replay_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_buffer_bounds_replay_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_buffer_bounds_replay_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_buffer_bounds_replay_tests)
add_dependencies(kyty_shim_buffer_bounds_replay_tests agc_frame_replay)
add_test(NAME kyty_shim_buffer_bounds_replay COMMAND kyty_shim_buffer_bounds_replay_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_buffer_bounds_replay PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_buffer_bounds_replay: ok")
add_test_executable(kyty_shim_packed_buffer_format_tests ${CMAKE_CURRENT_SOURCE_DIR}/PackedBufferFormat.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_packed_buffer_format_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_packed_buffer_format_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_packed_buffer_format_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_packed_buffer_format_tests)
add_dependencies(kyty_shim_packed_buffer_format_tests agc_frame_replay)
add_test(NAME kyty_shim_packed_buffer_format COMMAND kyty_shim_packed_buffer_format_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_packed_buffer_format PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_packed_buffer_format: ok")
add_test_executable(kyty_shim_cross_queue_order_tests ${CMAKE_CURRENT_SOURCE_DIR}/CrossQueueOrder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_cross_queue_order_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_cross_queue_order_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_cross_queue_order_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_cross_queue_order_tests)
add_dependencies(kyty_shim_cross_queue_order_tests agc_frame_replay)
foreach(scenario compute_waits_graphics_data graphics_waits_compute_data dma_wait generated_command_buffer
        compute_waits_graphics_clock graphics_waits_compute_clock recycled_label early_label
        shader_counter_wait cond_exec_label label_descriptor_writes label_clock_write label_dma_write
        rewind_written_tail rewind_gpu_written_tail rewind_written_indirect_body rewind_later_written_indirect_body rewind_post_wait_dispatch
        rewind_patched_next_submission label_patched_next_submission)
    add_test(NAME kyty_shim_cross_queue_${scenario}
            COMMAND kyty_shim_cross_queue_order_tests $<TARGET_FILE:agc_frame_replay> ${scenario})
    set_tests_properties(kyty_shim_cross_queue_${scenario} PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
            LABELS "cross_queue_order" PASS_REGULAR_EXPRESSION "kyty_shim_cross_queue_${scenario}: ok")
endforeach()
add_test(NAME kyty_shim_cross_queue_recycled_label_serial
        COMMAND kyty_shim_cross_queue_order_tests $<TARGET_FILE:agc_frame_replay> recycled_label)
set_tests_properties(kyty_shim_cross_queue_recycled_label_serial PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        LABELS "cross_queue_order" ENVIRONMENT "KYTY_GPU_PIPELINE=0"
        PASS_REGULAR_EXPRESSION "kyty_shim_cross_queue_recycled_label: ok")
if(WIN32)
    set_property(TEST kyty_shim_buffer_null_range kyty_shim_uniform_scalar_replay kyty_shim_empty_buffer_replay
            kyty_shim_empty_buffer_replay_off kyty_shim_bda_load_forms kyty_shim_packed_buffer_format kyty_shim_formatted_buffer_norm
            kyty_shim_indirect_buffer_stores kyty_shim_indirect_format_loads kyty_shim_loop_guard_marks
            kyty_shim_bda_pointer_chase kyty_shim_bda_guest_miss_last_word kyty_shim_bda_guest_miss_store_then_read kyty_shim_bda_guest_miss_mirror_store
            kyty_shim_buffer_bounds_replay
            kyty_shim_generic_compute_replay
            kyty_shim_bda_submission_sync kyty_shim_indexed_buffer_reads
            kyty_shim_cross_queue_compute_waits_graphics_data kyty_shim_cross_queue_graphics_waits_compute_data
            kyty_shim_cross_queue_dma_wait kyty_shim_cross_queue_generated_command_buffer kyty_shim_cross_queue_compute_waits_graphics_clock
            kyty_shim_cross_queue_graphics_waits_compute_clock kyty_shim_cross_queue_recycled_label
            kyty_shim_cross_queue_early_label kyty_shim_cross_queue_recycled_label_serial
            kyty_shim_cross_queue_shader_counter_wait kyty_shim_cross_queue_cond_exec_label
            kyty_shim_cross_queue_label_descriptor_writes kyty_shim_cross_queue_label_clock_write
            kyty_shim_cross_queue_label_dma_write kyty_shim_cross_queue_rewind_written_tail
            kyty_shim_cross_queue_rewind_gpu_written_tail kyty_shim_cross_queue_rewind_written_indirect_body
            kyty_shim_cross_queue_rewind_later_written_indirect_body
            kyty_shim_cross_queue_rewind_post_wait_dispatch kyty_shim_cross_queue_rewind_patched_next_submission
            kyty_shim_cross_queue_label_patched_next_submission
            APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
    if(NOT ANYPS5_ENABLE_ASAN AND NOT ANYPS5_ENABLE_TSAN)
        set_property(TEST kyty_shim_prepared_variant_first_use kyty_shim_rt_stats_cache_isolation kyty_shim_warmup_release
                kyty_shim_call_program_replay kyty_shim_known_pipeline_first_use
                kyty_shim_compute_heap_images kyty_shim_compute_heap_forms
                APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
    endif()
endif()
endif()

add_test_executable(kyty_shim_wave_split_written_reads_tests ${CMAKE_CURRENT_SOURCE_DIR}/WaveSplitWrittenReads.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../Execution/src/FrameCapture.cpp)
target_include_directories(kyty_shim_wave_split_written_reads_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
target_link_libraries(kyty_shim_wave_split_written_reads_tests PRIVATE libzstd_static)
set_target_properties(kyty_shim_wave_split_written_reads_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(kyty_shim_wave_split_written_reads_tests)
add_dependencies(kyty_shim_wave_split_written_reads_tests agc_frame_replay)
add_test(NAME kyty_shim_wave_split_written_reads COMMAND kyty_shim_wave_split_written_reads_tests $<TARGET_FILE:agc_frame_replay>)
set_tests_properties(kyty_shim_wave_split_written_reads PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_wave_split_written_reads: ok")
if(WIN32)
    set_property(TEST kyty_shim_wave_split_written_reads APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
endif()

add_test_executable(kyty_shim_wave_split_codegen_tests ${CMAKE_CURRENT_SOURCE_DIR}/WaveSplitCodegen.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_wave_split_codegen_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_wave_split_codegen_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_wave_split_codegen_tests)
if(MINGW)
    target_link_libraries(kyty_shim_wave_split_codegen_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_wave_split_codegen_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_wave_split_codegen COMMAND kyty_shim_wave_split_codegen_tests)
set_tests_properties(kyty_shim_wave_split_codegen PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_wave_split_codegen: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_subdirectory(${CMAKE_SOURCE_DIR}/tools/hw-oracle/kyty ${CMAKE_CURRENT_BINARY_DIR}/hw-oracle-kyty)
add_test_executable(kyty_shim_hw_oracle_tests ${CMAKE_CURRENT_SOURCE_DIR}/HwOracle.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
configure_host_test_executable(kyty_shim_hw_oracle_tests)
if(MINGW)
    target_link_libraries(kyty_shim_hw_oracle_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_hw_oracle_tests PRIVATE kyty_hw_oracle libkernel libc)
add_dependencies(kyty_shim_hw_oracle_tests kyty_oracle_runner)
add_test(NAME kyty_shim_hw_oracle COMMAND kyty_shim_hw_oracle_tests)
set_tests_properties(kyty_shim_hw_oracle PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "kyty_shim_hw_oracle: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
add_test(NAME kyty_shim_hw_oracle_rows COMMAND kyty_shim_hw_oracle_tests rows)
set_tests_properties(kyty_shim_hw_oracle_rows PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_hw_oracle_rows: ok" FAIL_REGULAR_EXPRESSION "terminate called|FAILED")

if(NOT ANYPS5_KYTY_DLL)
add_test_executable(kyty_shim_descriptor_pool_oversize_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/DescriptorPoolOversize.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_descriptor_pool_oversize_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_descriptor_pool_oversize_tests)
if(MINGW)
    target_link_libraries(kyty_shim_descriptor_pool_oversize_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_descriptor_pool_oversize_tests PRIVATE
        "$<TARGET_GENEX_EVAL:kyty_shim_descriptor_pool_oversize_tests,$<TARGET_PROPERTY:Kyty::gpu,INTERFACE_LINK_LIBRARIES>>"
        Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_descriptor_pool_oversize COMMAND kyty_shim_descriptor_pool_oversize_tests)
set_tests_properties(kyty_shim_descriptor_pool_oversize PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
add_test_executable(kyty_shim_runtime_table_pools_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/RuntimeTablePools.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_runtime_table_pools_tests PRIVATE ${LIBS_INCLUDE_DIR})
configure_host_test_executable(kyty_shim_runtime_table_pools_tests)
if(MINGW)
    target_link_libraries(kyty_shim_runtime_table_pools_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_runtime_table_pools_tests PRIVATE
        "$<TARGET_GENEX_EVAL:kyty_shim_runtime_table_pools_tests,$<TARGET_PROPERTY:Kyty::gpu,INTERFACE_LINK_LIBRARIES>>"
        Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_runtime_table_pools COMMAND kyty_shim_runtime_table_pools_tests)
set_tests_properties(kyty_shim_runtime_table_pools PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "kyty_shim_runtime_table_pools: ok" FAIL_REGULAR_EXPRESSION "FAILED")
add_test(NAME kyty_shim_descriptor_pool_budget COMMAND kyty_shim_descriptor_pool_oversize_tests budget)
set_tests_properties(kyty_shim_descriptor_pool_budget PROPERTIES TIMEOUT 30
        PASS_REGULAR_EXPRESSION "kyty_shim_descriptor_pool_budget: ok"
        FAIL_REGULAR_EXPRESSION "FAILED")
add_test_executable(kyty_shim_wqm_exec_active_lanes_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/WqmExecActiveLanes.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/Log.cpp)
target_include_directories(kyty_shim_wqm_exec_active_lanes_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_include_directories(kyty_shim_wqm_exec_active_lanes_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Tools/include)
configure_host_test_executable(kyty_shim_wqm_exec_active_lanes_tests)
if(MINGW)
    target_link_libraries(kyty_shim_wqm_exec_active_lanes_tests PRIVATE stdc++ gcc_eh)
endif()
target_link_libraries(kyty_shim_wqm_exec_active_lanes_tests PRIVATE Kyty::gpu libkernel libc)
add_test(NAME kyty_shim_wqm_exec_active_lanes COMMAND kyty_shim_wqm_exec_active_lanes_tests)
set_tests_properties(kyty_shim_wqm_exec_active_lanes PROPERTIES TIMEOUT 20
        PASS_REGULAR_EXPRESSION "kyty_shim_wqm_exec_active_lanes: ok"
        FAIL_REGULAR_EXPRESSION "terminate called|FAILED")
endif()

if(NOT ANYPS5_KYTY_DLL AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    target_sources(libSceAgcDriver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/CpTargetedWaits.cpp)
    add_test_executable(kyty_shim_cp_targeted_waits_tests ${CMAKE_CURRENT_SOURCE_DIR}/CpTargetedWaitsMain.cpp)
    configure_host_test_executable(kyty_shim_cp_targeted_waits_tests)
    target_link_libraries(kyty_shim_cp_targeted_waits_tests PRIVATE libSceAgcDriver libkernel libc)
    add_test(NAME kyty_shim_cp_targeted_waits COMMAND kyty_shim_cp_targeted_waits_tests)
    set_tests_properties(kyty_shim_cp_targeted_waits PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
            ENVIRONMENT "KYTY_GPU_PIPELINE=1"
            LABELS "cross_queue_order"
            PASS_REGULAR_EXPRESSION "kyty_shim_cp_targeted_waits: ok" FAIL_REGULAR_EXPRESSION "FAILED")
endif()
