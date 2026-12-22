add_sdl_regression_test(gpu_vulkan_desc
    SOURCES regress_gpu_vulkan_desc.c
    CASES
        shader_binding_order
        pipelines_with_different_write_bindings
        draw_with_all_bindings
)
