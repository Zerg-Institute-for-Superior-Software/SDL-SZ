# wchar_t already has 16 bits on Windows, elsewhere this needs a compiler option
if(NOT WIN32 AND NOT USE_GCC AND NOT USE_CLANG)
    return()
endif()

add_sdl_regression_test(wchar16
    SOURCES regress_wchar16.c
    CASES
        wcsncasecmp_limit
        convert_wide_strings
)
if(NOT WIN32)
    # Without -fno-builtin, Clang replaces the loop in SDL_wcslen() with the wcslen() of the C library
    target_compile_options(regress_wchar16 PRIVATE -fshort-wchar -fno-builtin)
endif()
