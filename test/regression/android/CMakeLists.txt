# SDL's Android code, compiled on the host against fake headers of the Android NDK.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_android_regression_test NAME)
    add_sdl_regression_test(android/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/ndk"
        ${ARGN}
    )
endfunction()

if(SDL_DUMMYAUDIO)
    add_android_regression_test(aaudio
        SOURCES regress_android_aaudio.c
        CASES
            record_after_error
    )
endif()

add_android_regression_test(core
    SOURCES regress_android_core.c
    CASES
        asset_times
        assets_on_two_threads
        missing_package
        open_file_descriptor
)

if(SDL_HAPTIC)
    add_android_regression_test(haptic
        SOURCES regress_android_haptic.c
        CASES
            close_frees_memory
            create_second_effect
            destroy_running_effect
            open_after_failure
            stop_all_effects
    )
endif()

if(SDL_HIDAPI AND CMAKE_CXX_COMPILER)
    add_android_regression_test(hid
        SOURCES regress_android_hid.cpp
        CASES
            enumeration_allocator
            get_input_report
            read_buffer_size
            short_string_buffer
    )
endif()

add_android_regression_test(iostream
    SOURCES regress_android_iostream.c
    CASES
        open_directory
)

if(SDL_SENSOR_DUMMY)
    add_android_regression_test(sensor
        SOURCES regress_android_sensor.c
        CASES
            failed_enable
            failed_event_queue
    )
endif()
