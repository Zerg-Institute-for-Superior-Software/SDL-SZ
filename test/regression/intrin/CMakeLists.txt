# SDL_intrin.h treats a compiler that defines _MSC_VER as Visual Studio, even with the MinGW-w64 macros
if(MSVC)
    return()
endif()

add_sdl_regression_test(intrin
    SOURCES regress_intrin.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
    CASES
        mingw_sve2
)
