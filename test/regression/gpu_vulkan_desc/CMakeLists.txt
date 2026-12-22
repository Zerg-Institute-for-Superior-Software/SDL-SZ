add_sdl_regression_test(gpu_vulkan_desc
    SOURCES regress_gpu_vulkan_desc.c
    CASES
        shader_binding_order
        pipelines_with_different_write_bindings
        draw_with_all_bindings
        unused_resolve_texture
        resolve_another_color_target
        formats_reported_as_color_targets
        choose_between_two_gpus
        failed_graphics_pipeline
        failed_descriptor_set_layout
        failed_3d_color_target
        failed_device_creation
        vulkan_library_unloaded
)
