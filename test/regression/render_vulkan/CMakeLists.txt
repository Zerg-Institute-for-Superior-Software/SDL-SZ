add_sdl_regression_test(render_vulkan
    SOURCES regress_render_vulkan.c
    CASES
        draws_around_texture_update
        out_of_memory_vertices
        draws_of_unfinished_frames
        out_of_memory_constants
        out_of_memory_read_pixels
        update_planar_texture
        lock_part_of_yuv_texture
        render_target_without_swapchain
        semaphores_after_device_lost
        render_target_after_device_lost
        renderer_memory
        out_of_memory_create
        out_of_memory_swapchain
        out_of_memory_draws
)
