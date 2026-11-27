# Exercises production CallbackPacer, XMA stream continuity, downmix, PCM firewall, and Lote 3 patch guards.
set(_lote3_sdk_include "${CMAKE_CURRENT_SOURCE_DIR}/../out/rexglue-sdk-src/include")
if(EXISTS "${_lote3_sdk_include}/rex/audio/callback_pacer.h" AND
   EXISTS "${_lote3_sdk_include}/rex/audio/xma/helpers.h")
    crackdown_add_test(lote3_audio_hardening_tests SOURCES lote3_audio_hardening_tests.cpp SDK_HEADERS)
    target_include_directories(lote3_audio_hardening_tests BEFORE PRIVATE "${_lote3_sdk_include}")
    target_compile_definitions(lote3_audio_hardening_tests PRIVATE
        SPDLOG_FMT_EXTERNAL=1
        CRACKDOWN_PATCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../patches/rexglue-sdk"
        CRACKDOWN_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/.."
    )
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64|x64")
        target_compile_options(lote3_audio_hardening_tests PRIVATE -mssse3)
    endif()
endif()
