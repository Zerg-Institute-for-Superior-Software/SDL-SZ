if(WIN32)
    add_sdl_regression_test(win_messagebox
        SOURCES regress_win_messagebox.c
        CASES
            out_of_memory
            dpi_awareness_restored
            old_dialog_gdi_objects
    )
    # Like in the library, or some compilers warn about its typedefs
    target_include_directories(regress_win_messagebox SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")
endif()
