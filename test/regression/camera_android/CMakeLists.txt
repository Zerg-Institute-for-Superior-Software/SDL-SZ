# SDL's Android camera backend, compiled on the host against fake headers of the Android NDK.
if(NOT SDL_CAMERA OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

add_sdl_regression_test(camera_android
    SOURCES regress_camera_android.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/ndk"
    CASES
        available_while_open
        supported_formats
)
