# Pure-logic tests: no game files, no ReXGlue runtime. tools/test.ps1 and tools/test.sh configure and run this project.

cmake_minimum_required(VERSION 3.25)
project(crackdown_tests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
    set(_crackdown_sdk_platform win-amd64)
else()
    set(_crackdown_sdk_platform linux-amd64)
    # glibc before 2.34 keeps pthread_create in libpthread; every test target that starts a thread needs it.
    find_package(Threads REQUIRED)
    link_libraries(Threads::Threads)
endif()
set(CRACKDOWN_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../tools/rexglue/${_crackdown_sdk_platform}" CACHE PATH "Unpacked ReXGlue SDK")
set(CRACKDOWN_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")
set(CRACKDOWN_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# The patch folder; its baseline.env names the SDK version the private headers must match.
set(CRACKDOWN_PATCH_DIR "${CRACKDOWN_REPO_ROOT}/patches/rexglue-sdk")
file(STRINGS "${CRACKDOWN_PATCH_DIR}/baseline.env" _crackdown_version_line REGEX "^SDK_VERSION=")
string(REGEX REPLACE "^SDK_VERSION=([^\r\n]*).*" "\\1" CRACKDOWN_SDK_VERSION "${_crackdown_version_line}")

# The patched ReXGlue source tree the build prepares from the baseline; its src/ holds the private headers. tools/test.ps1
# passes the workspace it resolved; the default is the folder tools/sdk-workspace.ps1 names for the baseline.
file(STRINGS "${CRACKDOWN_PATCH_DIR}/baseline.env" _crackdown_commit_line REGEX "^SDK_COMMIT=")
string(REGEX REPLACE "^SDK_COMMIT=([^\r\n]*).*" "\\1" _crackdown_sdk_commit "${_crackdown_commit_line}")
string(SUBSTRING "${_crackdown_sdk_commit}" 0 12 _crackdown_sdk_commit_short)
if(DEFINED ENV{CRACKDOWN_SDK_SOURCE} AND NOT "$ENV{CRACKDOWN_SDK_SOURCE}" STREQUAL "")
    set(_crackdown_sdk_default "$ENV{CRACKDOWN_SDK_SOURCE}")
else()
    set(_crackdown_sdk_default "${CRACKDOWN_REPO_ROOT}/out/rexglue-sdk-${CRACKDOWN_SDK_VERSION}-${_crackdown_sdk_commit_short}")
endif()
set(CRACKDOWN_SDK_SRC_DIR "${_crackdown_sdk_default}" CACHE PATH "Patched ReXGlue source tree")
set(CRACKDOWN_SDK_SRC_READY OFF)
if(EXISTS "${CRACKDOWN_SDK_SRC_DIR}/CMakeLists.txt" AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/include/rex/kernel/heap.h")
    file(READ "${CRACKDOWN_SDK_SRC_DIR}/CMakeLists.txt" _crackdown_sdk_cmake)
    string(REPLACE "." "\\." _crackdown_version_pattern "${CRACKDOWN_SDK_VERSION}")
    if(_crackdown_sdk_cmake MATCHES "VERSION[ \t\r\n]+${_crackdown_version_pattern}[ \t\r\n]")
        set(CRACKDOWN_SDK_SRC_READY ON)
    endif()
endif()
if(CRACKDOWN_SDK_SRC_READY)
    # Fragments register SDK-header tests by file presence; listing these folders reconfigures when a header appears.
    foreach(_crackdown_sdk_dir include/rex include/rex/kernel include/rex/filesystem src/gpu/xenos
            src/gpu/xenos/pipeline/shader src/hid)
        file(GLOB _crackdown_sdk_listing CONFIGURE_DEPENDS "${CRACKDOWN_SDK_SRC_DIR}/${_crackdown_sdk_dir}/*.h")
    endforeach()
endif()
if(NOT CRACKDOWN_SDK_SRC_READY)
    message(STATUS "Tests that read the private SDK sources are skipped: ${CRACKDOWN_SDK_SRC_DIR} is not the ReXGlue ${CRACKDOWN_SDK_VERSION} source the build prepares")
endif()

include_directories(SYSTEM "${CRACKDOWN_REPO_ROOT}/third_party/tomlplusplus/include")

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
        if(CRACKDOWN_SDK_SRC_READY)
            target_include_directories(${name} SYSTEM BEFORE PRIVATE "${CRACKDOWN_SDK_SRC_DIR}/include")
        endif()
        target_include_directories(${name} SYSTEM PRIVATE "${CRACKDOWN_SDK_DIR}/include")
    endif()
    add_test(NAME ${name} COMMAND ${name})
    # 78 is the exit code of a test that could not run here (tests/test_isolation.h): CTest reports it as skipped, never as a
    # failure or a pass, and tools/test.sh turns that into BLOCKED.
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 78)
    add_dependencies(crackdown_tests ${name})
endfunction()

# crackdown_use_pinned_sdk_source(<target>): the private headers and the source tree of the pinned patched SDK, and the
# patch folder of the active stack. Only for targets created while CRACKDOWN_SDK_SRC_READY.
function(crackdown_use_pinned_sdk_source target)
    # Patches 0158-0163 change public headers, so the patched include comes before the stock installed one.
    target_include_directories(${target} SYSTEM BEFORE PRIVATE "${CRACKDOWN_SDK_SRC_DIR}/include")
    target_include_directories(${target} SYSTEM PRIVATE "${CRACKDOWN_SDK_SRC_DIR}/src" "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/tomlplusplus/include")
    # rex::sdk sets this for the targets that link it; a pure test that reaches mapped_ptr.h through a private header
    # needs it too. Only arm64 hosts with pages above 4 KiB turn it on.
    get_target_property(_crackdown_links ${target} LINK_LIBRARIES)
    if(NOT "rex::sdk" IN_LIST _crackdown_links)
        target_compile_definitions(${target} PRIVATE REX_PHYSICAL_OFFSET_IN_CODE=0)
    endif()
    target_compile_definitions(${target} PRIVATE
        CRACKDOWN_PATCH_DIR="${CRACKDOWN_PATCH_DIR}"
        CRACKDOWN_SDK_SRC_DIR="${CRACKDOWN_SDK_SRC_DIR}"
        CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}"
        CRACKDOWN_GENERATED_DIR="${CRACKDOWN_REPO_ROOT}/generated"
    )
endfunction()

file(GLOB _fragments CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/*.cmake")
foreach(_fragment ${_fragments})
    include("${_fragment}")
endforeach()

option(CRACKDOWN_BUILD_RUNTIME_TESTS "Build headless runtime-linked test targets" OFF)
if(CRACKDOWN_BUILD_RUNTIME_TESTS)
    list(APPEND CMAKE_PREFIX_PATH "${CRACKDOWN_SDK_DIR}")
    find_package(rexglue ${CRACKDOWN_SDK_VERSION} EXACT REQUIRED)
    add_custom_target(crackdown_runtime_tests)
    function(crackdown_add_headless_runtime_test name source)
        add_executable(${name} "${source}")
        target_link_libraries(${name} PRIVATE rex::sdk)
        rexglue_configure_target(${name})
        target_include_directories(${name} PRIVATE "${CRACKDOWN_SRC_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
        if(CRACKDOWN_SDK_SRC_READY)
            crackdown_use_pinned_sdk_source(${name})
        endif()
        target_compile_options(${name} PRIVATE -Wall -Wextra)
        if(NOT WIN32)
            set_target_properties(${name} PROPERTIES BUILD_RPATH "$ORIGIN")
        endif()
        add_dependencies(crackdown_runtime_tests ${name})
    endfunction()
    # Project sources that Settings(), the log filter and the session log pull in; every settings-based target links them.
    set(CRACKDOWN_SETTINGS_SOURCES
        ../src/setting_access.cpp
        ../src/settings.cpp
        ../src/field_of_view_setting.cpp
        ../src/settings_file.cpp
        ../src/cheats.cpp
        ../src/mouse_look.cpp
        ../src/graphics_adapters.cpp
        ../src/platform.cpp
        ../src/privacy.cpp
        ../src/active_log.cpp
        ../src/log_filter.cpp
        ../src/log_path.cpp
        ../src/log_retention.cpp
        ../src/session_log.cpp
        ../src/system_info.cpp
        ../src/diagnostics.cpp
        ../src/lifecycle.cpp
        ../src/crash_dump.cpp
        ../src/crash_report.cpp
        window_host_test_stubs.cpp
    )
    # crackdown_add_runtime_exe(<name> <sources...>): an executable on the SDK runtime with the pinned patched headers.
    function(crackdown_add_runtime_exe name)
        add_executable(${name} ${ARGN})
        target_link_libraries(${name} PRIVATE rex::sdk)
        rexglue_configure_target(${name})
        target_include_directories(${name} PRIVATE "${CRACKDOWN_SRC_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
        target_compile_definitions(${name} PRIVATE CRACKDOWN_SRC_DIR="${CRACKDOWN_SRC_DIR}")
        if(CRACKDOWN_SDK_SRC_READY)
            crackdown_use_pinned_sdk_source(${name})
        endif()
        target_compile_options(${name} PRIVATE -Wall -Wextra)
        if(NOT WIN32)
            set_target_properties(${name} PROPERTIES BUILD_RPATH "$ORIGIN")
        endif()
        add_dependencies(crackdown_runtime_tests ${name})
    endfunction()
    # rex::ui is a runtime-loaded module; the patched install adds the import library that exports the image decoder.
    add_library(crackdown_rexui SHARED IMPORTED)
    if(WIN32)
        set_target_properties(crackdown_rexui PROPERTIES
            IMPORTED_CONFIGURATIONS "RELEASE;RELWITHDEBINFO;DEBUG"
            IMPORTED_IMPLIB_RELEASE "${CRACKDOWN_SDK_DIR}/lib/rexui.lib"
            IMPORTED_IMPLIB_RELWITHDEBINFO "${CRACKDOWN_SDK_DIR}/lib/rexuird.lib"
            IMPORTED_IMPLIB_DEBUG "${CRACKDOWN_SDK_DIR}/lib/rexuid.lib"
            IMPORTED_LOCATION_RELEASE "${CRACKDOWN_SDK_DIR}/bin/rexui.dll"
            IMPORTED_LOCATION_RELWITHDEBINFO "${CRACKDOWN_SDK_DIR}/bin/rexuird.dll"
            IMPORTED_LOCATION_DEBUG "${CRACKDOWN_SDK_DIR}/bin/rexuid.dll")
    else()
        set_target_properties(crackdown_rexui PROPERTIES IMPORTED_LOCATION "${CRACKDOWN_SDK_DIR}/lib/librexui.so")
    endif()
    function(crackdown_link_settings_closure name)
        target_link_libraries(${name} PRIVATE trg::launcher)
        if(WIN32)
            target_link_libraries(${name} PRIVATE shell32 dbghelp dxgi shcore)
        endif()
    endfunction()

    include(../cmake/crackdown_launcher.cmake)
    crackdown_add_headless_runtime_test(crackdown_physical_heap_stress physical_heap_stress.cpp)
    crackdown_add_headless_runtime_test(crackdown_title_memory_budget_tests title_memory_budget_tests.cpp)
    crackdown_add_headless_runtime_test(crackdown_grenade_cheat_tests grenade_cheat_tests.cpp)
    target_sources(crackdown_grenade_cheat_tests PRIVATE ../src/grenade_cheat.cpp)

    # Title and Settings() users: setting_access.cpp resolves the settings the runtime registers.
    crackdown_add_headless_runtime_test(crackdown_title_thread_shutdown_tests title_thread_shutdown_tests.cpp)
    target_sources(crackdown_title_thread_shutdown_tests PRIVATE ../src/setting_access.cpp)
    crackdown_add_headless_runtime_test(crackdown_guest_memory_shutdown_tests guest_memory_shutdown_tests.cpp)
    target_sources(crackdown_guest_memory_shutdown_tests PRIVATE ../src/setting_access.cpp ../src/audio_pcm_firewall.cpp)
    crackdown_add_headless_runtime_test(crackdown_lote5_cpu_runtime_tests lote5_cpu_runtime_live_tests.cpp)
    crackdown_add_headless_runtime_test(crackdown_netwait_runtime_tests netwait_runtime_tests.cpp)
    target_sources(crackdown_netwait_runtime_tests PRIVATE ../src/setting_access.cpp)
    crackdown_add_headless_runtime_test(crackdown_log_abi_runtime_tests log_abi_runtime_tests.cpp)
    target_sources(crackdown_log_abi_runtime_tests PRIVATE ../src/setting_access.cpp)
    target_link_libraries(crackdown_log_abi_runtime_tests PRIVATE ${CMAKE_DL_LIBS})

    foreach(_guest base tu6)
        set(_generated "${CRACKDOWN_REPO_ROOT}/generated/default")
        if(_guest STREQUAL tu6)
            set(_generated "${CRACKDOWN_REPO_ROOT}/generated/tu6")
        endif()
        if(EXISTS "${_generated}/crackdown_pch.h")
            set(_target crackdown_session_${_guest}_runtime_tests)
            crackdown_add_headless_runtime_test(${_target} session_lifecycle_runtime_tests.cpp)
            target_sources(${_target} PRIVATE ../src/online_live_hooks.cpp ../src/online_net_hooks.cpp
                ../src/online_bridge.cpp ../src/live_calls.cpp ../src/title_storage.cpp ../src/player_match.cpp
                ../src/player_match_net.cpp ../src/online_log.cpp ../src/setting_access.cpp
                ../src/online_refusal_text.cpp ../src/launcher_l10n.cpp ../src/system_link.cpp
                ${CRACKDOWN_ONLINE_TEST_SOURCES})
            target_link_libraries(${_target} PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
            crackdown_use_guest(${_target} session_${_guest} "${_generated}")
        endif()
    endforeach()

    # crackdown_lote1_runtime_tests and crackdown_lote3_audio_runtime_tests need hidden SDK classes (APU, XMADecoder,
    # TitleState, SocketObject); they are built inside the patched SDK tree by tests/sdk_internal/include.cmake.

    crackdown_add_headless_runtime_test(crackdown_bug_report_imgui_tests bug_report_imgui_tests.cpp)
    target_sources(crackdown_bug_report_imgui_tests PRIVATE ../src/launcher_l10n.cpp ../src/setting_access.cpp)
    target_compile_definitions(crackdown_bug_report_imgui_tests PRIVATE CRACKDOWN_SRC_DIR="${CRACKDOWN_SRC_DIR}")
    target_link_libraries(crackdown_bug_report_imgui_tests PRIVATE trg::launcher)
    # The graphical shutdown-order sequence on SDL's offscreen driver; it never shows a window.
    crackdown_add_headless_runtime_test(crackdown_shutdown_order_headless_tests shutdown_order_tests.cpp)
    target_compile_definitions(crackdown_shutdown_order_headless_tests PRIVATE CRACKDOWN_SHUTDOWN_HEADLESS)
    target_link_libraries(crackdown_shutdown_order_headless_tests PRIVATE SDL3::SDL3-shared)

    crackdown_add_headless_runtime_test(crackdown_overlay_theme_tests overlay_theme_tests.cpp)
    target_link_libraries(crackdown_overlay_theme_tests PRIVATE trg::launcher crackdown_rexui)

    crackdown_add_headless_runtime_test(crackdown_binding_editor_layout_tests binding_editor_layout_tests.cpp)
    target_sources(crackdown_binding_editor_layout_tests PRIVATE ../src/binding_editor.cpp ../src/launcher_l10n.cpp ../src/setting_access.cpp)
    target_link_libraries(crackdown_binding_editor_layout_tests PRIVATE trg::launcher SDL3::SDL3-shared)

    # The SDK hid sources are compiled in: rex::hid::InputSystem is not exported by rexhid.
    if(CRACKDOWN_SDK_SRC_READY)
        set(_hid "${CRACKDOWN_SDK_SRC_DIR}/src/hid")
        crackdown_add_runtime_exe(crackdown_lote8_sdl_input_tests
            lote8_sdl_input_tests.cpp
            ../src/controller_db.cpp
            ../src/privacy.cpp
            ../src/setting_access.cpp
            ${_hid}/assignment.cpp
            ${_hid}/binding.cpp
            ${_hid}/idle_pad.cpp
            ${_hid}/input_system.cpp
            ${_hid}/key_capture.cpp
            ${_hid}/keyboard_mouse_pad.cpp
            ${_hid}/keystroke.cpp
            ${_hid}/merge.cpp
        )
        target_include_directories(crackdown_lote8_sdl_input_tests PRIVATE "${CRACKDOWN_SRC_DIR}/../third_party/trg-launcher/include")
        target_compile_definitions(crackdown_lote8_sdl_input_tests PRIVATE REX_BUILDING_HID)
        target_link_libraries(crackdown_lote8_sdl_input_tests PRIVATE SDL3::SDL3-shared)
    else()
        message(STATUS "crackdown_lote8_sdl_input_tests skipped: it compiles the private SDK hid sources")
    endif()

    # The SDK shader translators and draw state are compiled in: the GPU plugins export none of them.
    if(CRACKDOWN_SDK_SRC_READY)
        set(_xenos "${CRACKDOWN_SDK_SRC_DIR}/src/gpu/xenos")
        set(_shader "${_xenos}/pipeline/shader")
        set(_spirv "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/glslang/SPIRV")
        set(_spirv_sources ${_spirv}/InReadableOrder.cpp ${_spirv}/Logger.cpp ${_spirv}/SpvBuilder.cpp
            ${_spirv}/SpvPostProcess.cpp ${_spirv}/doc.cpp)
        crackdown_add_runtime_exe(crackdown_texture_translation_tests
            texture_translation_tests.cpp
            ../src/setting_access.cpp
            ${_xenos}/draw_state.cpp
            ${_xenos}/host/fixed_point.cpp
            ${_shader}/dxbc.cpp
            ${_shader}/dxbc_translator.cpp
            ${_shader}/dxbc_translator_alu.cpp
            ${_shader}/dxbc_translator_fetch.cpp
            ${_shader}/dxbc_translator_memexport.cpp
            ${_shader}/dxbc_translator_om.cpp
            ${_shader}/shader.cpp
            ${_shader}/spirv.cpp
            ${_shader}/spirv_builder.cpp
            ${_shader}/spirv_translator.cpp
            ${_shader}/spirv_translator_alu.cpp
            ${_shader}/spirv_translator_fetch.cpp
            ${_shader}/spirv_translator_memexport.cpp
            ${_shader}/spirv_translator_rb.cpp
            ${_shader}/translator.cpp
            ${_shader}/translator_disasm.cpp
            "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/dxbc/DXBCChecksum.cpp"
            ${_spirv_sources}
        )
        target_include_directories(crackdown_texture_translation_tests SYSTEM PRIVATE
            "${CRACKDOWN_SDK_SRC_DIR}"
            "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/glslang"
            "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/renderdoc"
            "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/simde"
            "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/Vulkan-Headers/include"
            "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/xxHash"
        )
        target_compile_definitions(crackdown_texture_translation_tests PRIVATE REX_GPU_XENOS_STATIC)
        set_source_files_properties(${_spirv_sources} "${CRACKDOWN_SDK_SRC_DIR}/thirdparty/dxbc/DXBCChecksum.cpp"
            PROPERTIES COMPILE_OPTIONS -w)
    else()
        message(STATUS "crackdown_texture_translation_tests skipped: it compiles the private SDK shader translators")
    endif()

    crackdown_add_runtime_exe(crackdown_lote11_runtime_tests
        lote11_runtime_tests.cpp
        ../src/launcher_achievements.cpp
        ../src/launcher_achievements_loader.cpp
        ../src/launcher_l10n.cpp
        ../src/localization/text_catalog.cpp
        "${CRACKDOWN_TEST_PTBR_CATALOG_CPP}"
        ../src/setting_access.cpp
        ../src/ui_texture.cpp
        "${CRACKDOWN_SDK_SRC_DIR}/src/xam/achievement_manager.cpp"
    )
    target_link_libraries(crackdown_lote11_runtime_tests PRIVATE crackdown_rexui)
    target_compile_definitions(crackdown_lote11_runtime_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")

    crackdown_add_runtime_exe(crackdown_cache_device_tests
        cache_device_tests.cpp
        ../src/cache_device.cpp
        ../src/save_compat.cpp
    )
    target_compile_definitions(crackdown_cache_device_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")

    crackdown_add_runtime_exe(crackdown_localization_runtime_tests
        localization_runtime_tests.cpp
        ../src/localization/localization_overlay.cpp
        ../src/localization/online_names.cpp
        ../src/localization/pt_br_resources.cpp
        ../src/localization/text_catalog.cpp
        ../src/localization/text_formats.cpp
        ../src/localization/xur_text.cpp
        ../src/localization/xur_layout.cpp
        ../src/game_files.cpp
        ../src/install_ownership.cpp
        ../src/content_fs.cpp
        ../src/xdvdfs.cpp
        ../src/glyph_overlay.cpp
        ../src/font_atlas.cpp
        ../src/font_rerender.cpp
        ../src/setting_access.cpp
        "${CRACKDOWN_TEST_PTBR_CATALOG_CPP}"
    )
    target_compile_definitions(crackdown_localization_runtime_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")
    add_custom_command(TARGET crackdown_localization_runtime_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:crackdown_localization_runtime_tests>/glyphs"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/../packaging/glyphs/button_glyphs.dds"
            "${CMAKE_CURRENT_SOURCE_DIR}/../packaging/glyphs/button_glyphs.toml"
            "$<TARGET_FILE_DIR:crackdown_localization_runtime_tests>/glyphs"
        VERBATIM
    )

    crackdown_add_headless_runtime_test(crackdown_filesystem_link_tests filesystem_link_tests.cpp)
    target_compile_definitions(crackdown_filesystem_link_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")

    crackdown_add_runtime_exe(crackdown_guest_stop_tests guest_stop_tests.cpp)

    crackdown_add_runtime_exe(crackdown_settings_migration_tests settings_migration_tests.cpp ../src/setting_access.cpp)

    crackdown_add_runtime_exe(crackdown_active_log_tests active_log_tests.cpp ${CRACKDOWN_SETTINGS_SOURCES})
    crackdown_link_settings_closure(crackdown_active_log_tests)

    crackdown_add_runtime_exe(crackdown_log_filter_tests log_filter_tests.cpp ${CRACKDOWN_SETTINGS_SOURCES})
    crackdown_link_settings_closure(crackdown_log_filter_tests)

    crackdown_add_runtime_exe(crackdown_frame_rate_prelaunch_tests frame_rate_prelaunch_tests.cpp ../src/frame_rate.cpp ${CRACKDOWN_SETTINGS_SOURCES})
    crackdown_link_settings_closure(crackdown_frame_rate_prelaunch_tests)
endif()
