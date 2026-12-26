# wchar_t already has 16 bits on Windows, elsewhere this needs a compiler option
if(NOT WIN32 AND NOT USE_GCC AND NOT USE_CLANG)
    return()
endif()
if(NOT WIN32)
    include(CheckCSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state()
    list(APPEND CMAKE_REQUIRED_FLAGS "-fshort-wchar")
    check_c_source_compiles("
        #include <stddef.h>
        typedef char check_wchar_is_16[(sizeof(wchar_t) == 2 && sizeof(L\"a\") == 4) ? 1 : -1];
        int main(void) { const wchar_t *p = L\"a\"; return (int)p[0]; }
    " SDL_REGRESSION_HAVE_SHORT_WCHAR)
    cmake_pop_check_state()
    if(NOT SDL_REGRESSION_HAVE_SHORT_WCHAR)
        return()
    endif()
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
