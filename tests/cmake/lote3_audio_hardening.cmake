# Exercises the production XMA stream continuity, downmix and PCM firewall (private apu/kernel headers) and the Lote 3 patch guards.
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/apu/mix.h" AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/apu/mix.cpp" AND
   EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/kernel/xma/packet.h" AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/kernel/xma/context.h")
    crackdown_add_test(lote3_audio_hardening_tests SOURCES lote3_audio_hardening_tests.cpp "${CRACKDOWN_SDK_SRC_DIR}/src/apu/mix.cpp" SDK_HEADERS)
    crackdown_use_pinned_sdk_source(lote3_audio_hardening_tests)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64|x64")
        target_compile_options(lote3_audio_hardening_tests PRIVATE -mssse3)
    endif()
endif()
