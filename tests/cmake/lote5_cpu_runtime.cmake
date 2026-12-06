# Pure-logic tests for Lote 5: real SIMDe PowerPC instruction fixtures (vcmpbfp, srad/sraw, fctid/fctidz),
# actual Base & TU6 generated-code verification, WAIT_REG_MEM semantics, and Lote 5 SDK patch contracts (0124-0132).
crackdown_add_test(lote5_cpu_runtime_tests SOURCES lote5_cpu_runtime_tests.cpp SDK_HEADERS)
target_compile_definitions(lote5_cpu_runtime_tests PRIVATE
    CRACKDOWN_PATCH_DIR="${CRACKDOWN_PATCH_DIR}"
    CRACKDOWN_SDK_SRC_DIR="${CRACKDOWN_SDK_SRC_DIR}"
    CRACKDOWN_GENERATED_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../generated"
)
