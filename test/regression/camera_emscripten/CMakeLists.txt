# SDL's Emscripten camera backend, compiled on the host against a fake header of Emscripten.
if(NOT SDL_CAMERA OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

add_sdl_regression_test(camera_emscripten
    SOURCES regress_camera_emscripten.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
    CASES
        close_and_reopen
)
