# SDL's Nintendo 3DS code, compiled on the host against a fake libctru.
#
# The tests define the functions and drivers that replace the ones in the static library, so
# the linker takes everything but those from the library.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_n3ds_regression_test NAME)
    add_sdl_regression_test(n3ds/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/libctru"
        ${ARGN}
    )
endfunction()

add_n3ds_regression_test(locale
    SOURCES
        regress_n3ds_locale.c
        "${SDL3_SOURCE_DIR}/src/locale/n3ds/SDL_syslocale.c"
    DEFINITIONS FAKE_LIBCTRU_CUSTOM_CFGU=1
    CASES
        country_override_and_bounds
)

add_n3ds_regression_test(mutex
    SOURCES
        regress_n3ds_mutex.c
        "${SDL3_SOURCE_DIR}/src/thread/n3ds/SDL_sysmutex.c"
    DEFINITIONS SDL_THREAD_N3DS=1
    CASES
        try_lock
)

if(SDL_SENSOR)
    add_n3ds_regression_test(sensor
        SOURCES regress_n3ds_sensor.c
        DEFINITIONS
            SDL_SENSOR_N3DS=1
            SDL_N3DS_SensorDriver=SDL_DUMMY_SensorDriver
        CASES
            data
    )
endif()

add_n3ds_regression_test(time
    SOURCES
        regress_n3ds_time.c
        "${SDL3_SOURCE_DIR}/src/time/n3ds/SDL_systime.c"
    DEFINITIONS SDL_TIME_N3DS=1
    CASES
        to_date_time
)

if(SDL_DUMMYVIDEO)
    add_n3ds_regression_test(video
        SOURCES regress_n3ds_video.c
        CASES
            format_change
            stereo_3d
            surface_without_memory
            failed_init
    )
endif()
