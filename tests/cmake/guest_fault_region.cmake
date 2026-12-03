# The classifier header ships in the patched SDK source tree the build prepares.
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/include/rex/kernel/guest_fault_region.h")
    crackdown_add_test(guest_fault_region_tests SOURCES guest_fault_region_tests.cpp SDK_HEADERS)
endif()
