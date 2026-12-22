# The EGL and Vulkan libraries are replaced by the fake ones in this directory, so this doesn't need a GPU.
if(NOT SDL_OFFSCREEN OR NOT HAVE_OPENGL_EGL)
    return()
endif()

add_sdl_regression_test(offscreen
    SOURCES regress_offscreen.c
    CASES
        failed_attribute_callbacks
        resized_window
        fullscreen_window
        resize_while_fullscreen
        window_resized_on_other_thread
        resize_after_attributes_changed
        failed_resize
        context_without_window
        egl_device_hint
        window_surface_without_memory
        window_surface_10_bits
        vulkan_extensions_after_unload
)

# Don't show warnings about the headers of the libraries.
target_include_directories(regress_offscreen SYSTEM PRIVATE
    "${SDL3_SOURCE_DIR}/src/video/khronos"
    "${SDL3_BINARY_DIR}/wayland-generated-protocols"
)
