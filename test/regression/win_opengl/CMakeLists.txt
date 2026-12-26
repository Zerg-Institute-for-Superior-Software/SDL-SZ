if(WIN32)
    add_sdl_regression_test(win_opengl
        SOURCES regress_win_opengl.c
        CASES
            load_without_context
            failed_context_keeps_current
            srgb_pixel_format_attributes
            dummy_probe_window_exstyle
    )
    # Like in the library, or some compilers warn about its typedefs
    target_include_directories(regress_win_opengl SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")
endif()
