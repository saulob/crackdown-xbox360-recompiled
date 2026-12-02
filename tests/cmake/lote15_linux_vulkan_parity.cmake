crackdown_add_test(lote15_linux_vulkan_parity_tests SOURCES
    lote15_linux_vulkan_parity_tests.cpp
    "${CRACKDOWN_SRC_DIR}/graphics_adapters.cpp"
)
if(WIN32)
    target_link_libraries(lote15_linux_vulkan_parity_tests PRIVATE dxgi d3d12)
else()
    target_link_libraries(lote15_linux_vulkan_parity_tests PRIVATE ${CMAKE_DL_LIBS})
endif()
