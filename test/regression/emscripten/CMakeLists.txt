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
    )
endif()
