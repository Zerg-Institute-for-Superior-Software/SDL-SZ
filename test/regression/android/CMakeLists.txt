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

add_android_regression_test(callbacks
    SOURCES regress_android_callbacks.c
    CASES
        choreographer64_vsync_pacing
        choreographer32_fallback_pacing
        legacy_fallback_without_choreographer
        hint_rate_waitevent_and_numeric_clamping
        external_wake_and_looper_error
        external_runloop_hint
        early_wakeup_event_quit
)

add_android_regression_test(core
    SOURCES regress_android_core.c
    CASES
        asset_times
        assets_on_two_threads
        content_uri_normalization
        content_enumerate_and_info
        missing_package
        mutf8_utf8_conversion
        open_file_descriptor
)

add_android_regression_test(lifecycle
    SOURCES regress_android_lifecycle.c
    CASES
        messagebox_null_context_and_exception
        create_window_waits_for_recreated_surface
        destroy_while_paused_skips_audio_resume_and_delivers_quit
        recreated_activity_clears_stale_destroy_event
        jni_callbacks_marshaled_to_main_thread
        resume_emits_window_exposed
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
            mutf8_device_strings
            read_buffer_size
            short_string_buffer
    )
endif()

add_android_regression_test(iostream
    SOURCES regress_android_iostream.c
    CASES
        open_directory
)

add_android_regression_test(pen
    SOURCES regress_android_pen.c
    CASES
        pen_proximity_out_on_lift_and_cancel
)

# The Java code. This needs a JDK, and is skipped if there is none.
add_custom_target(regress_android_java SOURCES # There is nothing to build
    regress_android_java.py
    java/HIDRegression.java
    java/android_stubs.java.in
)
add_sdl_regression_script(android/java
    SCRIPT regress_android_java.py
    TIMEOUT 120
    CASES
        ble_early_disconnect
        ble_lost_answer
        ble_refused_request
        ble_report_length
        ble_slow_answer
        broadcast_without_device
        usb_report_id
        usb_close_nonblocking_and_single_release
        usb_close_immediate_reopen
)

if(SDL_SENSOR_DUMMY)
    add_android_regression_test(sensor
        SOURCES regress_android_sensor.c
        CASES
            failed_enable
            failed_event_queue
    )
endif()
