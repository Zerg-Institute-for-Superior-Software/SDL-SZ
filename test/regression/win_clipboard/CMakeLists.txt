if(WIN32)
    add_sdl_regression_test(win_clipboard
        SOURCES regress_win_clipboard.c
        CASES
            clipboard_html
        dibv5_color_masks
            bmp_truncated_header
            bmp_layouts
            bmp_layouts_invalid
    )
    # Like in the library, or some compilers warn about its typedefs
    target_include_directories(regress_win_clipboard SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")
endif()
