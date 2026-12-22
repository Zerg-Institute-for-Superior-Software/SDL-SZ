if(WIN32)
    add_sdl_regression_test(win_keyboard
        SOURCES regress_win_keyboard.c
        CASES
            ime_result_with_space
            ime_composition_with_placeholder
    )
    # Like in the library, or some compilers warn about its typedefs
    target_include_directories(regress_win_keyboard SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")
endif()
