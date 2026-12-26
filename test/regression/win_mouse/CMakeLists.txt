if(WIN32)
    add_sdl_regression_test(win_mouse
        SOURCES regress_win_mouse.c
        CASES
            system_scale_curves
            transparent_color_cursor
    )
    # Like in the library, or some compilers warn about its typedefs
    target_include_directories(regress_win_mouse SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")
endif()
