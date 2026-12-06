crackdown_add_test(lote4_diagnostics_tests SDK_HEADERS SOURCES
    lote4_diagnostics_tests.cpp
    ../src/crash_dump.cpp
    ../src/crash_report.cpp
    ../src/diagnostics.cpp
    ../src/lifecycle.cpp
    ../src/log_path.cpp
    ../src/log_retention.cpp
    ../src/privacy.cpp
    ../src/system_info.cpp
)
target_compile_definitions(lote4_diagnostics_tests PRIVATE CRACKDOWN_RUNTIME_FINGERPRINT="0123456789AB")
if(WIN32)
    target_link_libraries(lote4_diagnostics_tests PRIVATE shell32 dbghelp)
endif()

crackdown_add_test(lote4_retention_tests SOURCES
    lote4_retention_tests.cpp
    ../src/log_path.cpp
    ../src/log_retention.cpp
)
