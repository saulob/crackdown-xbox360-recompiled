# Compile wiring for the sources codegen wrote to generated/default and generated/tu6.
# generated/<guest>/rexglue.cmake adds a codegen rule that reruns during cmake --build,
# so it is not included. tools/codegen.ps1 is the only codegen entry point.
# The guests themselves are wired in cmake/crackdown_guests.cmake.

# The SDK version is the one the active patch stack pins (patches/rexglue-sdk-stack.env and its baseline.env);
# tools/build-patched-rexruntime checks the installed files against it. Changing the stack reconfigures.
set(_crackdown_stack_file "${CMAKE_CURRENT_SOURCE_DIR}/patches/rexglue-sdk-stack.env")
file(STRINGS "${_crackdown_stack_file}" _crackdown_stack_line REGEX "^ACTIVE_SDK_STACK=")
string(REGEX REPLACE "^ACTIVE_SDK_STACK=([^\r\n]*).*" "\\1" _crackdown_sdk_stack "${_crackdown_stack_line}")
set(_crackdown_baseline_file "${CMAKE_CURRENT_SOURCE_DIR}/patches/${_crackdown_sdk_stack}/baseline.env")
file(STRINGS "${_crackdown_baseline_file}" _crackdown_version_line REGEX "^SDK_VERSION=")
string(REGEX REPLACE "^SDK_VERSION=([^\r\n]*).*" "\\1" CRACKDOWN_SDK_VERSION "${_crackdown_version_line}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_crackdown_stack_file}" "${_crackdown_baseline_file}")
find_package(rexglue ${CRACKDOWN_SDK_VERSION} EXACT REQUIRED CONFIG)

# The SDK's rex::hid, rex::ui and rex::filesystem are runtime-loaded modules without an import library. The program
# calls into them directly, so it links the import libraries the patched install adds.
function(crackdown_add_sdk_import name)
    add_library(crackdown::rex${name} SHARED IMPORTED)
    set(_dir "${CRACKDOWN_SDK_DIR}")
    if(WIN32)
        set_target_properties(crackdown::rex${name} PROPERTIES
            IMPORTED_CONFIGURATIONS "RELEASE;RELWITHDEBINFO;DEBUG"
            IMPORTED_IMPLIB_RELEASE "${_dir}/lib/rex${name}.lib"
            IMPORTED_IMPLIB_RELWITHDEBINFO "${_dir}/lib/rex${name}rd.lib"
            IMPORTED_IMPLIB_DEBUG "${_dir}/lib/rex${name}d.lib"
            IMPORTED_LOCATION_RELEASE "${_dir}/bin/rex${name}.dll"
            IMPORTED_LOCATION_RELWITHDEBINFO "${_dir}/bin/rex${name}rd.dll"
            IMPORTED_LOCATION_DEBUG "${_dir}/bin/rex${name}d.dll")
    else()
        set_target_properties(crackdown::rex${name} PROPERTIES IMPORTED_LOCATION "${_dir}/lib/librex${name}.so")
    endif()
endfunction()
crackdown_add_sdk_import(hid)
crackdown_add_sdk_import(ui)
crackdown_add_sdk_import(filesystem)

# Guest SEH scopes need asynchronous EH to trap hardware faults.
set(REXGLUE_RECOMP_OPTIONS "")
if(WIN32)
    if(MSVC)
        list(APPEND REXGLUE_RECOMP_OPTIONS /EHa)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        list(APPEND REXGLUE_RECOMP_OPTIONS -fasync-exceptions)
    endif()
endif()
list(APPEND REXGLUE_RECOMP_OPTIONS
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-gline-tables-only>)

option(CRACKDOWN_ENABLE_PCH "Enable precompiled headers for recompiled guest code" ON)

# clang rejects a PCH whose EH mode differs from the including TU, so the options go on the target too.
function(rexglue_apply_recomp_settings target_name pch_header)
    if(CRACKDOWN_ENABLE_PCH)
        target_precompile_headers(${target_name} PRIVATE "${pch_header}")
    endif()
    target_compile_options(${target_name} PRIVATE ${REXGLUE_RECOMP_OPTIONS})
endfunction()

# Links the SDK and stages its runtime libraries (rexglue_configure_target) next to a program or test.
function(crackdown_link_sdk_runtime target_name)
    target_link_libraries(${target_name} PRIVATE rex::sdk)
    rexglue_configure_target(${target_name} ${ARGN})
endfunction()

macro(rexglue_setup_host_target target_name)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(${target_name} PRIVATE rex::sdk)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/metadata/icons")
        rexglue_embed_metadata(${target_name}
            DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/metadata/icons"
            PREFIX "icons")
    endif()
    rexglue_configure_target(${target_name} ${ARGN})
endmacro()
