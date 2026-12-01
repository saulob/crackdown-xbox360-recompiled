# Lote 13: read-only unknown-build diagnostics (XEX metadata, execution id, PE sections, SHA-256).
find_package(Threads REQUIRED)

crackdown_add_test(lote13_build_diagnostics_tests
    SOURCES
        lote13_build_diagnostics_tests.cpp
        ../src/build_diagnostics.cpp
        ../src/game_files.cpp
        ../src/install_ownership.cpp
        ../src/content_fs.cpp
        ../src/xdvdfs.cpp
        ../src/stfs.cpp
)
target_link_libraries(lote13_build_diagnostics_tests PRIVATE Threads::Threads)