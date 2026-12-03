# The recovery policy header ships in the patched SDK source tree the build prepares.
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/include/rex/kernel/guest_page_recovery.h")
    crackdown_add_test(save_recovery_tests SOURCES save_recovery_tests.cpp SDK_HEADERS)
endif()
