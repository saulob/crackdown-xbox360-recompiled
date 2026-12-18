# Crackdown runtime tests that build SDK classes the modules do not export (APU, XMADecoder, TitleState, SocketObject).
# CMAKE_PROJECT_INCLUDE puts them into the patched SDK's own configure (tools/run-sdk-internal-test.ps1). They link the
# module object files the way the SDK's unit tests do, so they run the sources the installed runtime was built from. The
# object files that import from another linked module come from copies (monolithic_objects.cmake).
include_guard(GLOBAL)
if(NOT PROJECT_NAME STREQUAL CMAKE_PROJECT_NAME)
    return()
endif()

set(CRACKDOWN_SDK_INTERNAL_TESTS_DIR "${CMAKE_CURRENT_LIST_DIR}")
include("${CMAKE_CURRENT_LIST_DIR}/monolithic_objects.cmake")

function(crackdown_define_sdk_internal_tests)
    set(tests_dir "${CRACKDOWN_SDK_INTERNAL_TESTS_DIR}/..")
    set(crackdown_src "${tests_dir}/../src")
    crackdown_define_monolithic_objects()
    foreach(entry IN ITEMS "crackdown_lote1_runtime_tests|lote1_runtime_tests.cpp"
                           "crackdown_lote3_audio_runtime_tests|lote3_audio_runtime_tests.cpp")
        string(REPLACE "|" ";" entry "${entry}")
        list(GET entry 0 name)
        list(GET entry 1 source)
        add_executable(${name} EXCLUDE_FROM_ALL
            "${tests_dir}/${source}"
            "${crackdown_src}/setting_access.cpp"
            "${PROJECT_SOURCE_DIR}/tests/object_app.cpp"
            $<TARGET_OBJECTS:rexkernel-objects>
            $<TARGET_OBJECTS:rexxam-objects>
            $<TARGET_OBJECTS:rexxbdm-objects>
            $<TARGET_OBJECTS:rexapp-objects>
            $<TARGET_OBJECTS:rexhid-objects>
            $<TARGET_OBJECTS:rexapu-objects>
            $<TARGET_OBJECTS:rexui-objects>
            $<TARGET_OBJECTS:rexfilesystem-objects>)
        crackdown_use_monolithic_objects(${name})
        rexglue_link_host_allocator(${name})
        target_include_directories(${name} PRIVATE
            "${crackdown_src}" "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/tests" "${PROJECT_SOURCE_DIR}/thirdparty"
            $<TARGET_PROPERTY:rexkernel-objects,INTERFACE_INCLUDE_DIRECTORIES>)
        target_link_libraries(${name} PRIVATE
            rexppc excrypt mspack rexbase simde tlsf libavcodec libavutil SDL3::SDL3 tomlplusplus xxHash::xxhash
            rex-vulkan-headers)
        target_compile_definitions(${name} PRIVATE
            REX_BUILDING_KERNEL REX_BUILDING_XAM REX_BUILDING_APP REX_BUILDING_HID REX_BUILDING_UI REX_BUILDING_APU)
        if(WIN32)
            target_link_libraries(${name} PRIVATE ws2_32 winmm)
        endif()
    endforeach()
endfunction()

cmake_language(DEFER CALL crackdown_define_sdk_internal_tests)
