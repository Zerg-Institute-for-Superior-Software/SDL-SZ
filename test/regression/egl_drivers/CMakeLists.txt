# The OpenGL functions of the drivers for Android, OpenHarmony and the Vita, compiled on the host. The fake headers of
# their SDKs belong to the tests for these platforms.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_DUMMYVIDEO OR NOT HAVE_OPENGL_EGL)
    return()
endif()

function(add_egl_driver_regression_test NAME)
    string(TOUPPER "${NAME}" definition)
    add_sdl_regression_test(egl_drivers/${NAME}
        SOURCES regress_egl_drivers.c
        DEFINITIONS TEST_${definition}=1
        CASES
            context_without_window
        ${ARGN}
    )
    # SDL_egl_c.h repeats typedefs of the EGL headers
    set_target_properties(regress_egl_drivers_${NAME} PROPERTIES C_STANDARD 11)
endfunction()

add_egl_driver_regression_test(android INCLUDES "${SDL_REGRESSION_DIR}/android/ndk")
add_egl_driver_regression_test(openharmony INCLUDES "${SDL_REGRESSION_DIR}/openharmony/ndk")
add_egl_driver_regression_test(vita INCLUDES "${SDL_REGRESSION_DIR}/vita" "${CMAKE_CURRENT_BINARY_DIR}/../vita/vitasdk")
