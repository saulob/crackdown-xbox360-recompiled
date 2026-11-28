# Lote 10 launcher robustness, startup reliability, pacing, recovery and transition tests.
crackdown_add_test(lote10_launcher_robustness_tests
    SOURCES
        lote10_launcher_robustness_tests.cpp
        ../src/launcher_pacing.cpp
        ../src/lifecycle.cpp
)
