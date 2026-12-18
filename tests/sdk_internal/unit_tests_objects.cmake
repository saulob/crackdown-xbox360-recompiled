# CMAKE_PROJECT_INCLUDE of the benchmark configure (tools/run-sdk-benchmarks.*): the SDK's unit_tests links copies of the
# object libraries that import from the modules it links as well (monolithic_objects.cmake). The option is removed after
# the run, so the runtime build never sees it.
include_guard(GLOBAL)
if(NOT PROJECT_NAME STREQUAL CMAKE_PROJECT_NAME)
    return()
endif()
include("${CMAKE_CURRENT_LIST_DIR}/monolithic_objects.cmake")

function(crackdown_unit_tests_objects)
    if(NOT TARGET unit_tests)
        return()
    endif()
    crackdown_define_monolithic_objects()
    crackdown_use_monolithic_objects(unit_tests)
endfunction()

cmake_language(DEFER CALL crackdown_unit_tests_objects)
