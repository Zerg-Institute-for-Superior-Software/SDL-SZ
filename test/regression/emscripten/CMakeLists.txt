# SDL's Emscripten code, compiled on the host against fake Emscripten headers.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_emscripten_regression_test NAME)
    add_sdl_regression_test(emscripten/${NAME}
        SOURCES regress_emscripten_${NAME}.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        ${ARGN}
    )
endfunction()

if(SDL_DUMMYAUDIO)
    add_emscripten_regression_test(audio
        DEFINITIONS
            SDL_AUDIO_DRIVER_EMSCRIPTEN=1
            EMSCRIPTENAUDIO_bootstrap=DUMMYAUDIO_bootstrap
        CASES
            sample_frames_hint
    )
endif()

# The tests of the JavaScript code are skipped without Node.js
find_program(NODEJS_EXECUTABLE NAMES node nodejs)
if(NOT NODEJS_EXECUTABLE)
    set(NODEJS_EXECUTABLE "")
endif()
add_sdl_regression_script(emscripten/javascript
    SCRIPT regress_emscripten_javascript.py
    ENVIRONMENT
        "REGRESSION_CC=${CMAKE_C_COMPILER}"
        "REGRESSION_CFLAGS=${CMAKE_C_FLAGS}"
        "REGRESSION_INCLUDE_DIRS=$<JOIN:$<TARGET_PROPERTY:SDL3-static,INCLUDE_DIRECTORIES>,:>"
        "REGRESSION_NODEJS=${NODEJS_EXECUTABLE}"
    CASES
        clipboard_async_races
        clipboard_wasm64
        close_audio_context
        close_in_callback
        close_microphone
        cursor_wasm64
        destroy_window_after_file_drop
        destroy_window_during_file_drop
        dialog_wasm64
        drop_complete_after_files
        drop_wasm64
        dummy_audio_wasm64
        microphone_allowed_after_close
        start_wasm64
        webhid_lifecycle_and_bounds
        webhid_wasm64
)
# There is nothing to compile, but it can be built by name like the other tests
add_custom_target(regress_emscripten_javascript)

add_emscripten_regression_test(hidapi
    CASES
        init_and_enumerate_filter
        open_null_serial_and_invalid_paths
)

add_emscripten_regression_test(power
    CASES
        percentage
        unknown_time
)

if(SDL_SENSOR)
    add_emscripten_regression_test(sensor
        DEFINITIONS
            SDL_SENSOR_EMSCRIPTEN=1
            SDL_EMSCRIPTEN_SensorDriver=SDL_DUMMY_SensorDriver
        CASES
            tilted_device
            no_gravity
    )
endif()

add_emscripten_regression_test(timer
    CASES
        remove_from_callback
        finished_timer
)

if(SDL_DUMMYVIDEO)
    add_emscripten_regression_test(video
        DEFINITIONS
            SDL_VIDEO_DRIVER_EMSCRIPTEN=1
            Emscripten_bootstrap=DUMMY_bootstrap
        CASES
            messagebox_button_id
            resize_while_fullscreen
            clipboard_c_bridge
    )
endif()
