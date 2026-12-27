# SDL's Apple code, compiled on the host against fake headers of the Apple frameworks.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

if(SDL_HAPTIC)
    add_sdl_regression_test(apple/haptic
        SOURCES regress_apple_haptic.c fake_iokit.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        CASES
            product_name
            missing_product_name
            mouse
            effect_duration
            effect_repeat_interval
            open_from_joystick_twice
            more_than_three_axes
            custom_effect_without_memory
    )
endif()

if(SDL_HIDAPI)
    add_sdl_regression_test(apple/hid
        SOURCES regress_apple_hid.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        CASES
            info_of_filtered_device
            enumerate_filtered_usages
            enumerate_from_exited_worker_thread
    )
    # uint64_t is unsigned long long on macOS
    target_compile_options(regress_apple_hid PRIVATE -Wno-format)
endif()

# The Objective-C code runs on the small runtime in objc_runtime.c. Only clang can compile it, because GCC has neither
# automatic reference counting nor blocks. It's compiled as C with additional options, so that the build doesn't need
# to enable the language.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    function(add_apple_objc_regression_test NAME)
        cmake_parse_arguments(AAT "" "" "SOURCES;CASES" ${ARGN})
        add_sdl_regression_test(apple/${NAME}
            SOURCES ${AAT_SOURCES} foundation.m objc_runtime.c
            CASES ${AAT_CASES}
            INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        )
        set_source_files_properties(${AAT_SOURCES} foundation.m PROPERTIES
            LANGUAGE C
            COMPILE_OPTIONS "-x;objective-c;-fobjc-runtime=gnustep-1.9;-fobjc-legacy-dispatch;-fobjc-arc;-fblocks;-fno-exceptions;-fno-objc-exceptions"
        )
    endfunction()

    add_apple_objc_regression_test(metal
        SOURCES regress_apple_metal.m fake_metal.m
        CASES
            constant_vertex_pitch
            failed_buffer
            failed_buffer_cycle
            failed_texture_cycle
            large_uniform_data
            submission_during_idle_wait
            stencil_level_and_layer
            download_pitch
            download_compressed_slices
            window_claimed_twice
            cube_array_formats
            buffer_name_after_cycle
            released_device
            missing_uniform_buffers
            no_uniform_buffer_for_data
            released_resources_without_memory
            release_without_memory
            cycled_resources_without_memory
            uniform_buffer_without_memory
            second_window_without_memory
            timestamps_without_memory
            cycling_without_memory
            claimed_window_without_memory
            command_buffers_without_memory
            finished_commands_without_memory
            submission_without_memory
            device_without_memory
            command_buffers_after_failures
            low_latency_presented_handler_pacing
            display_link_frame_pacing
            transient_texture_memoryless_storage_mode
    )

    # This only needs the syntax of Objective-C
    if(SDL_DUMMYAUDIO)
        set_source_files_properties(regress_apple_coreaudio.m PROPERTIES LANGUAGE C COMPILE_OPTIONS "-x;objective-c")
        add_sdl_regression_test(apple/coreaudio
            SOURCES regress_apple_coreaudio.m
            INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
            DEFINITIONS
                SDL_AUDIO_DRIVER_COREAUDIO=1
                COREAUDIO_bootstrap=DUMMYAUDIO_bootstrap
            CASES
                channel_order_playback
                channel_order_recording
                device_name_without_memory
                replug_recording_recovers_from_66681
                combo_device_readds_recording_independently
        )
    endif()

    if(SDL_HIDAPI)
        add_apple_objc_regression_test(hidapi
            SOURCES regress_apple_hidapi.m fake_bluetooth.m
            CASES
                read_into_small_buffer
                small_string_buffers
                short_notification
                feature_report_length
        )
    endif()

    if(SDL_JOYSTICK)
        add_apple_objc_regression_test(joystick
            SOURCES regress_apple_joystick.m fake_gamecontroller.m
            CASES
                symbols_after_disconnect
                trigger_rumble
                close_during_rumble
                disconnect_during_rumble
                disconnect_siri_remote
        )
    endif()
else()
    message(STATUS "The compiler is not clang, skipping the regression tests of the Objective-C code")
endif()
