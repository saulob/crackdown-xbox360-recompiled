# crackdown - ReXGlue Recompiled Project
#
# SDK wiring lives in cmake/rexglue_pregenerated.cmake; the recompiled guests (base game and Title Update 6) in
# cmake/crackdown_guests.cmake.

cmake_minimum_required(VERSION 3.25)
project(crackdown VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Where tools/codegen.ps1 and tools/package-linux.sh unpack the pinned SDK.
if(WIN32)
    set(CRACKDOWN_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/rexglue/win-amd64")
else()
    set(CRACKDOWN_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/rexglue/linux-amd64")
endif()
list(APPEND CMAKE_PREFIX_PATH "${CRACKDOWN_SDK_DIR}")

get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _multi_config AND NOT CMAKE_BUILD_TYPE MATCHES "^(Debug|RelWithDebInfo|Release)$")
    message(FATAL_ERROR "Set CMAKE_BUILD_TYPE to Debug, RelWithDebInfo or Release (the presets and tools/build.ps1 "
        "do): the ReXGlue runtime and GPU plugin are checked per configuration")
endif()

# Release binaries must not carry the build machine's folders (__FILE__ in log calls).
add_compile_options("$<$<CONFIG:Release>:-fmacro-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=.>")

include(cmake/rexglue_pregenerated.cmake)

# ReXGlue v0.12 no longer installs toml++; the project keeps its own copy of the revision the SDK pins.
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tomlplusplus/include")

include(cmake/crackdown_launcher.cmake)

set(CRACKDOWN_SOURCES
    src/main.cpp
    src/achievements_input.cpp
    src/achievements_overlay.cpp
    src/active_log.cpp
    src/aspect_render.cpp
    src/field_of_view.cpp
    src/field_of_view_setting.cpp
    src/audio_mixer_priority.cpp
    src/audio_guest_sync.cpp
    src/audio_pcm_firewall.cpp
    src/audio_wave_timeout.cpp
    src/cache_device.cpp
    src/character_step_fixes.cpp
    src/cheat_hooks.cpp
    src/grenade_cheat.cpp
    src/cheat_menu_input.cpp
    src/cheat_menu_overlay.cpp
    src/cheats.cpp
    src/notice_overlay.cpp
    src/build_diagnostics.cpp
    src/content_fs.cpp
    src/content_install.cpp
    src/content_state.cpp
    src/controller_db.cpp
    src/cpu_features.cpp
    src/crash_dump.cpp
    src/decoded_image_probe.cpp
    src/crash_report.cpp
    src/crt_native.cpp
    src/coop_ocean.cpp
    src/diagnostics.cpp
    src/dlc.cpp
    src/entity_registry.cpp
    src/font_atlas.cpp
    src/font_rerender.cpp
    src/frame_counter.cpp
    src/frame_pacing.cpp
    src/frame_rate.cpp
    src/frame_rate_swap_hooks.cpp
    src/game_files.cpp
    src/glyph_overlay.cpp
    src/gpu_fence_wait.cpp
    src/graphics_adapters.cpp
    src/guest_fault_log.cpp
    src/guest_image.cpp
    src/hang_report.cpp
    src/hang_watchdog.cpp
    src/imgui_gamepad.cpp
    src/install_ownership.cpp
    src/launcher.cpp
    src/launcher_achievements.cpp
    src/launcher_achievements_loader.cpp
    src/launcher_achievements_page.cpp
    src/launcher_bug_report.cpp
    src/launcher_bug_report_client.cpp
    src/launcher_http.cpp
    src/launcher_content_page.cpp
    src/launcher_l10n.cpp
    src/localization/localization_overlay.cpp
    src/localization/online_names.cpp
    src/localization/pt_br_resources.cpp
    src/localization/text_catalog.cpp
    src/localization/text_formats.cpp
    src/localization/xur_text.cpp
    src/localization/xur_layout.cpp
    src/launcher_pacing.cpp
    src/lifecycle.cpp
    src/log_filter.cpp
    src/log_path.cpp
    src/log_retention.cpp
    src/main_menu_quit.cpp
    src/massive_server_guard.cpp
    src/mouse_look.cpp
    src/nan_guards.cpp
    src/orb_map.cpp
    src/overlay_keystroke.cpp
    src/page_icons.cpp
    src/platform.cpp
    src/ppc_locator.cpp
    src/ppc_locator_base.cpp
    src/ppc_locator_tu6.cpp
    src/privacy.cpp
    src/save_compat.cpp
    src/save_generation.cpp
    src/session_log.cpp
    src/setting_access.cpp
    src/settings.cpp
    src/settings_file.cpp
    src/startup_selection.cpp
    src/stfs.cpp
    src/system_info.cpp
    src/title_compat.cpp
    src/title_language.cpp
    src/audio_sliders.cpp
    src/title_update.cpp
    src/ui_texture.cpp
    src/update_config.cpp
    src/updater/github_release.cpp
    src/updater/json.cpp
    src/updater/sha256.cpp
    src/updater/third_party/miniz/miniz.c
    src/updater/update_check.cpp
    src/updater/update_controller.cpp
    src/updater/update_job.cpp
    src/updater/update_paths.cpp
    src/updater/update_platform.cpp
    src/updater/update_ui.cpp
    src/updater/update_zip.cpp
    src/updater/version.cpp
    src/user_data.cpp
    src/vehicle_action_step.cpp
    src/visibility_grid_guard.cpp
    src/window_host.cpp
    src/xdvdfs.cpp
    src/skip_intro.cpp
    src/free_aim.cpp
    src/input_context.cpp
    src/binding_editor.cpp
)

set(CRACKDOWN_PAGE_ICON_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/play.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/dlc.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/display.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/graphics.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/gameplay.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/cheats.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/controls.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/online.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/achievements.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/bug-report.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/icons/about.svg"
)
set(CRACKDOWN_PAGE_ICONS_LIST "${CMAKE_CURRENT_BINARY_DIR}/generated/page_icons.txt")
set(CRACKDOWN_PAGE_ICONS_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/page_icons_data.cpp")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(CONFIGURE OUTPUT "${CRACKDOWN_PAGE_ICONS_LIST}" CONTENT "${CRACKDOWN_PAGE_ICON_FILES}")
add_custom_command(
    OUTPUT "${CRACKDOWN_PAGE_ICONS_CPP}"
    COMMAND ${CMAKE_COMMAND}
        "-DINPUT_LIST=${CRACKDOWN_PAGE_ICONS_LIST}"
        "-DOUTPUT=${CRACKDOWN_PAGE_ICONS_CPP}"
        "-DSYMBOL=kPageIconFiles"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/src/embed_files.cmake"
    DEPENDS "${CRACKDOWN_PAGE_ICONS_LIST}" ${CRACKDOWN_PAGE_ICON_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/src/embed_files.cmake"
    COMMENT "Embedding launcher sidebar icons"
    VERBATIM
)
list(APPEND CRACKDOWN_SOURCES "${CRACKDOWN_PAGE_ICONS_CPP}")

# Online play: the service client, the peer transport and the hooks that give the game's Xbox LIVE calls to them.
list(APPEND CRACKDOWN_SOURCES
    src/netplay/guest_sockets.cpp
    src/netplay/lan_session.cpp
    src/netplay/lobby_mux.cpp
    src/netplay/online_game_socket.cpp
    src/netplay/reliable_stream.cpp
    src/netplay/relay_frame.cpp
    src/netplay/udp_transport.cpp
    src/online/connection_test.cpp
    src/online/friend_view.cpp
    src/online/identity.cpp
    src/online/instance.cpp
    src/online/lobby_link.cpp
    src/online/local_addresses.cpp
    src/online/match_session.cpp
    src/online/net_addr.cpp
    src/online/online_service.cpp
    src/online/peer_ping.cpp
    src/online/protocol.cpp
    src/online/random.cpp
    src/online/rendezvous.cpp
    src/online/stun.cpp
    src/online/telemetry.cpp
    src/online/upnp.cpp
    src/online/websocket.cpp
    src/online/websocket_frame.cpp
    src/friend_code_field.cpp
    src/invite_ui.cpp
    src/online_bridge.cpp
    src/online_live_hooks.cpp
    src/online_log.cpp
    src/online_net_hooks.cpp
    src/system_link.cpp
    src/online_page.cpp
    src/online_refusal_text.cpp
    src/online_runtime.cpp
    src/ping_overlay.cpp
    src/player_match.cpp
    src/player_match_net.cpp
    src/title_storage.cpp
    src/live_calls.cpp
)
if(WIN32)
    list(APPEND CRACKDOWN_SOURCES
        src/online/websocket_win.cpp
        src/clipboard_win32.cpp
    )
else()
    list(APPEND CRACKDOWN_SOURCES
        src/online/websocket_posix.cpp
        src/clipboard_sdl.cpp
    )
endif()

# The Brazilian Portuguese text catalogs (localization/pt-BR), built into the program: the translated game text is
# generated from them and the player's own English files at launch.
set(CRACKDOWN_PTBR_CATALOG_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/localization/pt-BR/game_strings.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/localization/pt-BR/game_strings_dlc.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/localization/pt-BR/subtitles.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/localization/pt-BR/scenes.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/localization/pt-BR/dlc_scenes.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/localization/pt-BR/credits.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/localization/pt-BR/achievements.tsv"
)
set(CRACKDOWN_PTBR_CATALOG_LIST "${CMAKE_CURRENT_BINARY_DIR}/generated/ptbr_catalogs.txt")
set(CRACKDOWN_PTBR_CATALOG_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/ptbr_catalogs_data.cpp")
file(CONFIGURE OUTPUT "${CRACKDOWN_PTBR_CATALOG_LIST}" CONTENT "${CRACKDOWN_PTBR_CATALOG_FILES}")
add_custom_command(
    OUTPUT "${CRACKDOWN_PTBR_CATALOG_CPP}"
    COMMAND ${CMAKE_COMMAND}
        "-DINPUT_LIST=${CRACKDOWN_PTBR_CATALOG_LIST}"
        "-DOUTPUT=${CRACKDOWN_PTBR_CATALOG_CPP}"
        "-DSYMBOL=kPtBrCatalogFiles"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/src/embed_files.cmake"
    DEPENDS "${CRACKDOWN_PTBR_CATALOG_LIST}" ${CRACKDOWN_PTBR_CATALOG_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/src/embed_files.cmake"
    COMMENT "Embedding the Brazilian Portuguese text catalogs"
    VERBATIM
)
list(APPEND CRACKDOWN_SOURCES "${CRACKDOWN_PTBR_CATALOG_CPP}")
set_source_files_properties(src/updater/third_party/miniz/miniz.c PROPERTIES COMPILE_OPTIONS "-w")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    # Keep CPUID/XGETBV capability detection executable on baseline x86-64 CPUs before AVX/FMA checks run.
    set_property(SOURCE src/cpu_features.cpp APPEND PROPERTY COMPILE_OPTIONS
        "$<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang,GNU>:-mno-avx;-mno-avx2;-mno-fma>")
endif()
# Stricter checks for the project's own C++ only: not the generated code, the SDK headers (system includes) or the SDK
# sources rexglue_configure_target adds to this target.
set(CRACKDOWN_WARNINGS -Wall -Wextra
    -Wshadow-all -Wimplicit-fallthrough -Wnull-dereference -Wformat=2 -Wundef -Wcast-qual -Wextra-semi
    -Wunreachable-code-aggressive -Wconditional-uninitialized -Wloop-analysis -Wrange-loop-analysis -Wcomma
    -Wunused-member-function -Wunused-template -Wdeprecated -Wsuggest-override -Wnewline-eof)
set_property(SOURCE ${CRACKDOWN_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
    "$<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang>:${CRACKDOWN_WARNINGS}>")

if(WIN32)
    # Resource 1 is the first icon in the executable: Explorer, and SDL's window class, use it. The icon is
    # generated from packaging/icons/app-icon.svg by tools/make-app-icon.py and is committed to the repository.
    enable_language(RC)
    set(CRACKDOWN_ICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons/app-icon.ico")
    if(EXISTS "${CRACKDOWN_ICON}")
        set(CRACKDOWN_RC_ICON_LINE "1 ICON \"${CRACKDOWN_ICON}\"")
    else()
        set(CRACKDOWN_RC_ICON_LINE "")
        message(STATUS "No packaging/icons/app-icon.ico: the executable gets no icon (run tools/make-app-icon.py)")
    endif()
    string(REPLACE "\\" "/" CRACKDOWN_RC_ICON_LINE "${CRACKDOWN_RC_ICON_LINE}")
    set(CRACKDOWN_VERSION_COMMA "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")
    set(CRACKDOWN_EXE_NAME crackdown)
    configure_file(packaging/windows/crackdown.rc.in "${CMAKE_CURRENT_BINARY_DIR}/crackdown.rc" @ONLY)
    if(EXISTS "${CRACKDOWN_ICON}")
        set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/crackdown.rc" PROPERTIES OBJECT_DEPENDS "${CRACKDOWN_ICON}")
    endif()
    list(APPEND CRACKDOWN_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/crackdown.rc")
    add_executable(crackdown WIN32 ${CRACKDOWN_SOURCES})
    set(CRACKDOWN_APP_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/crackdown.manifest")
    target_link_options(crackdown PRIVATE "LINKER:/MANIFESTINPUT:${CRACKDOWN_APP_MANIFEST}")
    set_property(TARGET crackdown APPEND PROPERTY LINK_DEPENDS "${CRACKDOWN_APP_MANIFEST}")
else()
    add_executable(crackdown ${CRACKDOWN_SOURCES})
endif()

set(CRACKDOWN_RUNTIME_FINGERPRINT_VALUE "unknown")
if(WIN32 AND NOT CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    set(_crackdown_stamp_file "${CRACKDOWN_SDK_DIR}/rexruntime-patch-${CMAKE_BUILD_TYPE}.txt")
else()
    set(_crackdown_stamp_file "${CRACKDOWN_SDK_DIR}/rexruntime-patch.txt")
endif()
if(EXISTS "${_crackdown_stamp_file}")
    file(STRINGS "${_crackdown_stamp_file}" _crackdown_stamp_lines REGEX "^inputs_sha256=[0-9A-Fa-f]+")
    if(_crackdown_stamp_lines)
        list(GET _crackdown_stamp_lines 0 _crackdown_stamp_first)
        string(REGEX REPLACE "^inputs_sha256=" "" _crackdown_stamp_full "${_crackdown_stamp_first}")
        string(LENGTH "${_crackdown_stamp_full}" _crackdown_stamp_len)
        if(_crackdown_stamp_len GREATER_EQUAL 12)
            string(SUBSTRING "${_crackdown_stamp_full}" 0 12 CRACKDOWN_RUNTIME_FINGERPRINT_VALUE)
        endif()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_crackdown_stamp_file}")
endif()

# The SDK stages the runtime libraries and provider modules next to the program (rexglue_configure_target); Release
# does not use the Tracy client.
set(CRACKDOWN_SDK_STAGE_ARGS "")
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(CRACKDOWN_SDK_STAGE_ARGS EXCLUDE TracyClient)
endif()
rexglue_setup_host_target(crackdown ${CRACKDOWN_SDK_STAGE_ARGS})
if(UNIX AND NOT APPLE)
    # The AppImage's usr/lib holds a fallback C++ runtime that only AppRun may select.
    set_target_properties(crackdown PROPERTIES INSTALL_RPATH "$ORIGIN")
endif()
# The source revision compiled into the executable, so a session log names the code and not only the ReXGlue runtime.
set(CRACKDOWN_CODE_REVISION "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --short=12 HEAD
        OUTPUT_VARIABLE _crackdown_revision OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}" status --porcelain --untracked-files=no
        OUTPUT_VARIABLE _crackdown_dirty OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_crackdown_revision)
        set(CRACKDOWN_CODE_REVISION "${_crackdown_revision}")
        if(_crackdown_dirty)
            string(APPEND CRACKDOWN_CODE_REVISION "-dirty")
        endif()
    endif()
endif()
message(STATUS "Crackdown code revision: ${CRACKDOWN_CODE_REVISION}")

target_link_libraries(crackdown PRIVATE trg::launcher SDL3::SDL3-shared crackdown::rexhid crackdown::rexui crackdown::rexfilesystem)
target_compile_definitions(crackdown PRIVATE
    CRACKDOWN_PORT_VERSION="${PROJECT_VERSION}"
    CRACKDOWN_TRG_VERSION="${CRACKDOWN_TRG_VERSION}"
    CRACKDOWN_BUILD_CONFIG="$<CONFIG>"
    CRACKDOWN_RUNTIME_FINGERPRINT="${CRACKDOWN_RUNTIME_FINGERPRINT_VALUE}"
    # CD_UPDATE_TEST* environment overrides for manual updater testing; release packages are built as Release.
    $<$<NOT:$<CONFIG:Release>>:CRACKDOWN_UPDATE_TEST_OVERRIDES>)

# Only the users of build_revision.h: the revision changes with every commit and must not recompile the rest.
set_property(SOURCE src/main.cpp src/crash_report.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS CRACKDOWN_CODE_REVISION="${CRACKDOWN_CODE_REVISION}")

if(WIN32)
    target_link_libraries(crackdown PRIVATE shcore synchronization dxgi dbghelp winhttp ws2_32 bcrypt iphlpapi)
else()
    # glibc before 2.34 keeps pthread_create and the clock waits in libpthread, which the Release runtime is built against.
    find_package(Threads REQUIRED)
    target_link_libraries(crackdown PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()

# Every build checks that tools/rexglue holds the runtime built from the patches in patches/rexglue-sdk, and that the
# copies the SDK staged next to the program are those; tools/build.ps1 and tools/build.sh rebuild the runtime when it is
# not current. The SDK's staging relinks the program when a staged library changes.
if(WIN32)
    # Windows PowerShell has a fixed path, unlike a Store pwsh; the module path a parent pwsh sets breaks it.
    find_program(CRACKDOWN_WINDOWS_POWERSHELL NAMES powershell REQUIRED)
    set(CRACKDOWN_REXGLUE_CHECK "${CMAKE_COMMAND}" -E env --unset=PSModulePath
        "${CRACKDOWN_WINDOWS_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
        -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/build-patched-rexruntime.ps1" -Check -Config $<CONFIG>)
    set(CRACKDOWN_REXGLUE_STAGED -Reconcile -Staged)
    set(CRACKDOWN_REXGLUE_RECONCILE "")
else()
    find_program(CRACKDOWN_BASH bash REQUIRED)
    set(CRACKDOWN_REXGLUE_CHECK "${CRACKDOWN_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build-patched-rexruntime.sh"
        --check "${CRACKDOWN_SDK_DIR}" --config $<CONFIG>)
    set(CRACKDOWN_REXGLUE_STAGED --staged)
    set(CRACKDOWN_REXGLUE_RECONCILE "${CRACKDOWN_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build-patched-rexruntime.sh"
        --reconcile-staged "${CRACKDOWN_SDK_DIR}" $<CONFIG> "$<TARGET_FILE_DIR:crackdown>")
endif()
add_custom_target(crackdown_rexglue_check COMMAND ${CRACKDOWN_REXGLUE_CHECK} VERBATIM)
add_dependencies(crackdown crackdown_rexglue_check)
# The program folder is reconciled (runtime libraries of other configurations removed, installed ones restaged) and then
# held to the same check as before; a build folder that was used for another configuration needs no clean build.
if(CRACKDOWN_REXGLUE_RECONCILE)
    add_custom_target(crackdown_rexglue_staging ALL
        COMMAND ${CRACKDOWN_REXGLUE_RECONCILE}
        COMMAND ${CRACKDOWN_REXGLUE_CHECK} ${CRACKDOWN_REXGLUE_STAGED} "$<TARGET_FILE_DIR:crackdown>"
        VERBATIM
    )
else()
    add_custom_target(crackdown_rexglue_staging ALL
        COMMAND ${CRACKDOWN_REXGLUE_CHECK} ${CRACKDOWN_REXGLUE_STAGED} "$<TARGET_FILE_DIR:crackdown>"
        VERBATIM
    )
endif()
add_dependencies(crackdown_rexglue_staging crackdown)

set(CRACKDOWN_LAUNCHER_STAGED_DIR "$<TARGET_FILE_DIR:crackdown>/assets/launcher")
set(CRACKDOWN_LAUNCHER_ASSETS
    header-art.png
    sponsor-heart.png
)
set(CRACKDOWN_STAGED_LAUNCHER_ASSETS "")
foreach(_asset IN LISTS CRACKDOWN_LAUNCHER_ASSETS)
    set(_src_asset "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/${_asset}")
    set(_dst_asset "${CMAKE_CURRENT_BINARY_DIR}/assets/launcher/${_asset}")
    add_custom_command(
        OUTPUT "${_dst_asset}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/launcher"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_src_asset}" "${_dst_asset}"
        DEPENDS "${_src_asset}"
        COMMENT "Staging launcher asset ${_asset}"
        VERBATIM
    )
    list(APPEND CRACKDOWN_STAGED_LAUNCHER_ASSETS "${_dst_asset}")
endforeach()
add_custom_target(crackdown_launcher_assets ALL DEPENDS ${CRACKDOWN_STAGED_LAUNCHER_ASSETS})
add_dependencies(crackdown crackdown_launcher_assets)

add_custom_command(TARGET crackdown POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CRACKDOWN_LAUNCHER_STAGED_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/header-art.png"
        "${CRACKDOWN_LAUNCHER_STAGED_DIR}/header-art.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/sponsor-heart.png"
        "${CRACKDOWN_LAUNCHER_STAGED_DIR}/sponsor-heart.png"
    VERBATIM
)

# ThinLTO in Release and RelWithDebInfo; the runtime and GPU plugin are prebuilt. Debug compiles at -O0, which marks
# every function optnone, so LTO would optimize nothing there.
function(crackdown_enable_thinlto target)
    set(_lto "$<CONFIG:Release,RelWithDebInfo>")
    if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
        # lld-link runs the LTO backend at -O2 unless told otherwise; Release compiles at -O3.
        set(_link -flto=thin "$<$<CONFIG:Release>:-Wl,/opt:lldlto=3>"
            "-Wl,/lldltocache:${CMAKE_BINARY_DIR}/lto-cache")
    elseif(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(_link -flto=thin -fuse-ld=lld "-Wl,--thinlto-cache-dir=${CMAKE_BINARY_DIR}/lto-cache")
    else()
        return()
    endif()
    target_compile_options(${target} PRIVATE "$<$<AND:${_lto},$<COMPILE_LANGUAGE:CXX>>:-flto=thin>")
    get_target_property(_type ${target} TYPE)
    if(NOT _type STREQUAL "OBJECT_LIBRARY")
        target_link_options(${target} PRIVATE "$<${_lto}:${_link}>")
    endif()
endfunction()
crackdown_enable_thinlto(crackdown)

include(cmake/crackdown_guests.cmake)

# The update helper runs from the temporary update workspace, away from the installation, so it keeps its runtime
# inside the executable. Release packages ship the MSYS2 CLANG64 build of these sources (tools/build-updater.ps1).
if(WIN32)
    add_executable(trg-updater WIN32
        src/updater/helper_main.cpp
        src/updater/install_transaction.cpp
        src/updater/sha256.cpp
        src/updater/update_job.cpp
        src/updater/update_paths.cpp
        src/updater/update_platform.cpp
    )
    target_include_directories(trg-updater PRIVATE src)
    target_link_libraries(trg-updater PRIVATE shell32)
    target_link_options(trg-updater PRIVATE -static)
    set_property(TARGET trg-updater PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(trg-updater PRIVATE -Wall -Wextra)
    set_target_properties(trg-updater PROPERTIES OUTPUT_NAME "trg-updater")
endif()

# The runtime reads its cvars from <exe dir>/crackdown.toml.
add_custom_command(TARGET crackdown POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/config/crackdown.toml"
        "$<TARGET_FILE_DIR:crackdown>"
    VERBATIM
)

# The button glyph sheet the font overlay reads from <exe dir>/glyphs (src/glyph_overlay.cpp).
add_custom_command(TARGET crackdown POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:crackdown>/glyphs"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/glyphs/button_glyphs.dds"
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/glyphs/button_glyphs.toml"
        "$<TARGET_FILE_DIR:crackdown>/glyphs"
    VERBATIM
)

# The bundled fonts in <exe dir>/fonts: the HUD text redraw and the overlays' CJK text (src/font_rerender.cpp, SDK ImGui).
set(CRACKDOWN_FONT_FILES
    LiberationSans-Regular.ttf LICENSE-LiberationSans.txt NotoSansCJKjp-Regular-Subset.otf LICENSE-NotoSansCJK.txt)
list(TRANSFORM CRACKDOWN_FONT_FILES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/packaging/fonts/" OUTPUT_VARIABLE _crackdown_fonts)
add_custom_command(TARGET crackdown POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:crackdown>/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_crackdown_fonts} "$<TARGET_FILE_DIR:crackdown>/fonts"
    VERBATIM
)

# Runtime-linked tests, not part of the default build. Each gets the runtime next to itself; tools/test.ps1 runs the
# pure-logic tests in tests/ without the runtime.
function(crackdown_add_runtime_test name source)
    add_executable(${name} EXCLUDE_FROM_ALL "tests/${source}")
    crackdown_link_sdk_runtime(${name})
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    if(NOT WIN32)
        set_target_properties(${name} PROPERTIES BUILD_RPATH "$ORIGIN")
    endif()
endfunction()
crackdown_add_runtime_test(crackdown_physical_heap_stress physical_heap_stress.cpp)
crackdown_add_runtime_test(crackdown_title_memory_budget_tests title_memory_budget_tests.cpp)
target_include_directories(crackdown_title_memory_budget_tests PRIVATE src)
crackdown_add_runtime_test(crackdown_title_thread_shutdown_tests title_thread_shutdown_tests.cpp)
crackdown_add_runtime_test(crackdown_shutdown_order_tests shutdown_order_tests.cpp)

# Log file selection and the Detailed logging filter need the runtime's logger registry.
function(crackdown_add_logging_test name)
    add_executable(${name} EXCLUDE_FROM_ALL ${ARGN})
    target_include_directories(${name} PRIVATE src)
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    crackdown_link_sdk_runtime(${name})
    if(WIN32)
        target_link_libraries(${name} PRIVATE shell32)
    endif()
    if(NOT WIN32)
        set_target_properties(${name} PROPERTIES BUILD_RPATH "$ORIGIN")
    endif()
endfunction()
crackdown_add_logging_test(crackdown_active_log_tests
    tests/active_log_tests.cpp
    src/active_log.cpp
    src/diagnostics.cpp
    src/lifecycle.cpp
    src/log_filter.cpp
    src/privacy.cpp
    src/system_info.cpp
)
crackdown_add_logging_test(crackdown_log_filter_tests
    tests/log_filter_tests.cpp
    src/active_log.cpp
    src/crash_dump.cpp
    src/crash_report.cpp
    src/diagnostics.cpp
    src/lifecycle.cpp
    src/log_filter.cpp
    src/log_path.cpp
    src/log_retention.cpp
    src/privacy.cpp
    src/session_log.cpp
    src/system_info.cpp
)
target_compile_definitions(crackdown_log_filter_tests PRIVATE CRACKDOWN_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src")

# RenderDoc detection test (Linux; the fake library goes into renderdoc/, out of reach of the runtime's RUNPATH).
# v0.12.0 has no rex::renderdoc target, so the test needs its replacement before it can build.
if(UNIX AND NOT APPLE AND TARGET rex::renderdoc)
    add_library(crackdown_fake_renderdoc SHARED EXCLUDE_FROM_ALL tests/fake_renderdoc.cpp)
    set_target_properties(crackdown_fake_renderdoc PROPERTIES OUTPUT_NAME renderdoc
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/renderdoc")
    crackdown_add_runtime_test(crackdown_renderdoc_detect_tests renderdoc_detect_tests.cpp)
    target_link_libraries(crackdown_renderdoc_detect_tests PRIVATE rex::renderdoc ${CMAKE_DL_LIBS})
    add_dependencies(crackdown_renderdoc_detect_tests crackdown_fake_renderdoc)
endif()

# Writes the decrypted guest image of the supported XEX (the input of tools/make-app-icon.py and of the analysis
# tools): cmake --build <dir> --target crackdown_dump_image
add_executable(crackdown_dump_image EXCLUDE_FROM_ALL tools/dump_image/main.cpp)
crackdown_link_sdk_runtime(crackdown_dump_image)
