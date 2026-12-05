# Pure-logic regression tests for Lote 8 (input, controller DB, focus isolation, glyphs, cursor QoL).
crackdown_add_test(lote8_input_controller_qol_tests SOURCES lote8_input_controller_qol_tests.cpp SDK_HEADERS)
target_include_directories(lote8_input_controller_qol_tests PRIVATE "${CRACKDOWN_SRC_DIR}/../third_party/trg-launcher/include")
target_compile_definitions(lote8_input_controller_qol_tests PRIVATE
    CRACKDOWN_PATCH_DIR="${CRACKDOWN_PATCH_DIR}"
    CRACKDOWN_SDK_SRC_DIR="${CRACKDOWN_SDK_SRC_DIR}"
)
