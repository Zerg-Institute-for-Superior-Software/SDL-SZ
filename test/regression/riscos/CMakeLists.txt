# SDL's RISC OS code, compiled on the host against fake RISC OS headers.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_DUMMYVIDEO)
    return()
endif()

add_sdl_regression_test(riscos/framebuffer
    SOURCES
        regress_riscos_framebuffer.c
        "${SDL3_SOURCE_DIR}/src/video/riscos/SDL_riscosframebuffer.c"
        "${SDL3_SOURCE_DIR}/src/video/riscos/SDL_riscoswindow.c"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
    DEFINITIONS SDL_VIDEO_DRIVER_RISCOS=1
    CASES
        sprite_errors
)

add_sdl_regression_test(riscos/messagebox
    SOURCES
        regress_riscos_messagebox.c
        "${SDL3_SOURCE_DIR}/src/video/riscos/SDL_riscosmessagebox.c"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
    DEFINITIONS SDL_VIDEO_DRIVER_RISCOS=1
    CASES
        comma_in_label
)

# Pointers have 32 bits on RISC OS, and are passed to the system in integers
target_compile_options(regress_riscos_framebuffer PRIVATE ${SDL_TEST_NO_POINTER_TO_INT_CAST})
target_compile_options(regress_riscos_messagebox PRIVATE ${SDL_TEST_NO_POINTER_TO_INT_CAST})
