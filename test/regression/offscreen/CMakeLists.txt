# The EGL library is replaced by the fake one in this directory, so this needs neither a GPU nor OpenGL.
if(NOT SDL_OFFSCREEN OR NOT HAVE_OPENGL_EGL)
    return()
endif()

add_sdl_regression_test(offscreen
    SOURCES regress_offscreen.c
    CASES
        failed_attribute_callbacks
        resized_window
        fullscreen_window
        window_resized_on_other_thread
        resize_after_attributes_changed
        failed_resize
        context_without_window
        window_surface_without_memory
)

# Don't show warnings about the headers of the libraries.
target_include_directories(regress_offscreen SYSTEM PRIVATE
    "${SDL3_SOURCE_DIR}/src/video/khronos"
    "${SDL3_BINARY_DIR}/wayland-generated-protocols"
)
