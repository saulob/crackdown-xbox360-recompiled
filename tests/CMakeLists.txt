# Pure-logic tests: no game files, no ReXGlue runtime. tools/test.ps1 and tools/test.sh configure and run this project.

cmake_minimum_required(VERSION 3.25)
project(crackdown_tests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
    set(_crackdown_sdk_platform win-amd64)
else()
    set(_crackdown_sdk_platform linux-amd64)
endif()
set(CRACKDOWN_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../tools/rexglue/${_crackdown_sdk_platform}" CACHE PATH "Unpacked ReXGlue SDK")
set(CRACKDOWN_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")

enable_testing()
add_custom_target(crackdown_tests)

# crackdown_add_test(<name> SOURCES <files...> [SDK_HEADERS])
function(crackdown_add_test name)
    cmake_parse_arguments(ARG "SDK_HEADERS" "" "SOURCES" ${ARGN})
    add_executable(${name} ${ARG_SOURCES})
    target_include_directories(${name} PRIVATE "${CRACKDOWN_SRC_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(${name} PRIVATE CRACKDOWN_SRC_DIR="${CRACKDOWN_SRC_DIR}")
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    if(ARG_SDK_HEADERS)
        target_include_directories(${name} SYSTEM PRIVATE "${CRACKDOWN_SDK_DIR}/include")
    endif()
    add_test(NAME ${name} COMMAND ${name})
    add_dependencies(crackdown_tests ${name})
endfunction()

file(GLOB _fragments CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/*.cmake")
foreach(_fragment ${_fragments})
    include("${_fragment}")
endforeach()

option(CRACKDOWN_BUILD_RUNTIME_TESTS "Build headless runtime-linked test targets" OFF)
if(CRACKDOWN_BUILD_RUNTIME_TESTS)
    list(APPEND CMAKE_PREFIX_PATH "${CRACKDOWN_SDK_DIR}")
    find_package(rexglue REQUIRED)
    add_custom_target(crackdown_runtime_tests)
    function(crackdown_add_headless_runtime_test name source)
        add_executable(${name} "${source}")
        target_link_libraries(${name} PRIVATE rex::runtime)
        target_compile_options(${name} PRIVATE -Wall -Wextra)
        add_custom_command(TARGET ${name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:rex::runtime>" "$<TARGET_FILE_DIR:${name}>"
            VERBATIM
        )
        if(NOT WIN32)
            set_target_properties(${name} PROPERTIES BUILD_RPATH "$ORIGIN")
        endif()
        add_dependencies(crackdown_runtime_tests ${name})
    endfunction()
    crackdown_add_headless_runtime_test(crackdown_physical_heap_stress physical_heap_stress.cpp)
    crackdown_add_headless_runtime_test(crackdown_title_thread_shutdown_tests title_thread_shutdown_tests.cpp)
    crackdown_add_headless_runtime_test(crackdown_lote1_runtime_tests lote1_runtime_tests.cpp)
    crackdown_add_headless_runtime_test(crackdown_lote3_audio_runtime_tests lote3_audio_runtime_tests.cpp)
    target_include_directories(crackdown_lote3_audio_runtime_tests BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../out/rexglue-sdk-src/include")
    crackdown_add_headless_runtime_test(crackdown_lote5_cpu_runtime_tests lote5_cpu_runtime_live_tests.cpp)

    include(../cmake/crackdown_launcher.cmake)
    crackdown_add_headless_runtime_test(crackdown_bug_report_imgui_tests bug_report_imgui_tests.cpp)
    target_sources(crackdown_bug_report_imgui_tests PRIVATE ../src/launcher_l10n.cpp)
    target_include_directories(crackdown_bug_report_imgui_tests PRIVATE "${CRACKDOWN_SRC_DIR}")
    target_compile_definitions(crackdown_bug_report_imgui_tests PRIVATE CRACKDOWN_SRC_DIR="${CRACKDOWN_SRC_DIR}")
    target_link_libraries(crackdown_bug_report_imgui_tests PRIVATE trg::launcher)

    add_executable(crackdown_lote8_sdl_input_tests
        lote8_sdl_input_tests.cpp
        ../src/controller_db.cpp
        ../src/privacy.cpp
    )
    target_include_directories(crackdown_lote8_sdl_input_tests PRIVATE "${CRACKDOWN_SRC_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(crackdown_lote8_sdl_input_tests PRIVATE CRACKDOWN_SRC_DIR="${CRACKDOWN_SRC_DIR}")
    target_link_libraries(crackdown_lote8_sdl_input_tests PRIVATE rex::runtime)
    target_compile_options(crackdown_lote8_sdl_input_tests PRIVATE -Wall -Wextra)
    add_custom_command(TARGET crackdown_lote8_sdl_input_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:rex::runtime>" "$<TARGET_FILE_DIR:crackdown_lote8_sdl_input_tests>"
        VERBATIM
    )
    if(NOT WIN32)
        set_target_properties(crackdown_lote8_sdl_input_tests PROPERTIES BUILD_RPATH "$ORIGIN")
    endif()
    add_dependencies(crackdown_runtime_tests crackdown_lote8_sdl_input_tests)

    add_executable(crackdown_lote11_runtime_tests
        lote11_runtime_tests.cpp
        ../src/launcher_achievements.cpp
        ../src/launcher_achievements_loader.cpp
    )
    target_include_directories(crackdown_lote11_runtime_tests BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../out/rexglue-sdk-src/include")
    target_include_directories(crackdown_lote11_runtime_tests PRIVATE "${CRACKDOWN_SRC_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(crackdown_lote11_runtime_tests PRIVATE CRACKDOWN_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(crackdown_lote11_runtime_tests PRIVATE rex::runtime)
    target_compile_options(crackdown_lote11_runtime_tests PRIVATE -Wall -Wextra)
    add_custom_command(TARGET crackdown_lote11_runtime_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:rex::runtime>" "$<TARGET_FILE_DIR:crackdown_lote11_runtime_tests>"
        VERBATIM
    )
    if(NOT WIN32)
        set_target_properties(crackdown_lote11_runtime_tests PROPERTIES BUILD_RPATH "$ORIGIN")
    endif()
    add_dependencies(crackdown_runtime_tests crackdown_lote11_runtime_tests)

    add_executable(crackdown_active_log_tests active_log_tests.cpp ../src/active_log.cpp ../src/log_filter.cpp)
    target_include_directories(crackdown_active_log_tests PRIVATE "${CRACKDOWN_SRC_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(crackdown_active_log_tests PRIVATE rex::runtime)
    target_compile_options(crackdown_active_log_tests PRIVATE -Wall -Wextra)
    add_dependencies(crackdown_runtime_tests crackdown_active_log_tests)

    add_executable(crackdown_log_filter_tests
        log_filter_tests.cpp
        ../src/active_log.cpp
        ../src/crash_dump.cpp
        ../src/crash_report.cpp
        ../src/diagnostics.cpp
        ../src/lifecycle.cpp
        ../src/log_filter.cpp
        ../src/log_path.cpp
        ../src/log_retention.cpp
        ../src/privacy.cpp
        ../src/session_log.cpp
        ../src/system_info.cpp
    )
    target_include_directories(crackdown_log_filter_tests PRIVATE "${CRACKDOWN_SRC_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(crackdown_log_filter_tests PRIVATE CRACKDOWN_SRC_DIR="${CRACKDOWN_SRC_DIR}")
    target_link_libraries(crackdown_log_filter_tests PRIVATE rex::runtime)
    if(WIN32)
        target_link_libraries(crackdown_log_filter_tests PRIVATE shell32 dbghelp)
    endif()
    target_compile_options(crackdown_log_filter_tests PRIVATE -Wall -Wextra)
    add_dependencies(crackdown_runtime_tests crackdown_log_filter_tests)
endif()
