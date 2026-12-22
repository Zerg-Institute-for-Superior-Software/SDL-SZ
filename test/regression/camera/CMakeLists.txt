if(NOT SDL_CAMERA)
    return()
endif()

add_sdl_regression_test(camera
    SOURCES regress_camera.c
    CASES
        failed_open_before_backend
        failed_open_in_backend
        failed_open_without_surfaces
        failed_open_without_thread
)
