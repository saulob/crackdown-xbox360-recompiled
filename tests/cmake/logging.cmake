crackdown_add_test(dpi_tests SOURCES dpi_tests.cpp)
crackdown_add_test(log_path_tests SOURCES log_path_tests.cpp ../src/log_path.cpp)
crackdown_add_test(hang_report_tests SOURCES hang_report_tests.cpp ../src/hang_report.cpp)
crackdown_add_test(crash_report_tests SOURCES
    crash_report_tests.cpp
    ../src/crash_dump.cpp
    ../src/crash_report.cpp
    ../src/diagnostics.cpp
    ../src/lifecycle.cpp
    ../src/privacy.cpp
    ../src/system_info.cpp
)
if(WIN32)
    target_link_libraries(crash_report_tests PRIVATE shell32 dbghelp)
else()
    target_link_libraries(crash_report_tests PRIVATE ${CMAKE_DL_LIBS})
endif()
