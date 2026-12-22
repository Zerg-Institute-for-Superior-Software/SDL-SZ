# SDL's PlayStation Vita code, compiled on the host against a small fake of the Vita SDK, see
# fakevita.h. The PSP code that it was made from is tested along with it, see fakepsp.h.
#
# The tests define the functions and drivers that replace the ones in the static library, so
# the linker takes everything but those from the library.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

foreach(header
    psp2/apputil.h
    psp2/audioin.h
    psp2/audioout.h
    psp2/kernel/error.h
    psp2/kernel/threadmgr.h
    psp2/motion.h
    psp2/rtc.h
    psp2/system_param.h
    psp2/types.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vitasdk/${header}" CONTENT "#include \"fakevita.h\"\n")
endforeach()

foreach(header
    pspkerror.h
    psprtc.h
    pspthreadman.h
    psptypes.h
    psputility_sysparam.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/pspsdk/${header}" CONTENT "#include \"fakepsp.h\"\n")
endforeach()

function(add_vita_regression_test NAME)
    add_sdl_regression_test(vita/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/vitasdk"
        ${ARGN}
    )
endfunction()

function(add_psp_regression_test NAME)
    add_sdl_regression_test(vita/psp_${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/pspsdk"
        ${ARGN}
    )
endfunction()

if(SDL_DUMMYAUDIO)
    add_vita_regression_test(audio
        SOURCES
            regress_vita_audio.c
            "${SDL3_SOURCE_DIR}/src/audio/vita/SDL_vitaaudio.c"
        DEFINITIONS
            SDL_AUDIO_DRIVER_VITA=1
            VITAAUD_bootstrap=DUMMYAUDIO_bootstrap
        CASES
            surround_sound
    )
endif()

add_vita_regression_test(semaphore
    SOURCES
        regress_vita_semaphore.c
        "${SDL3_SOURCE_DIR}/src/thread/vita/SDL_syssem.c"
    DEFINITIONS SDL_THREAD_VITA=1
    CASES
        long_timeouts
)

add_psp_regression_test(semaphore
    SOURCES
        regress_vita_semaphore.c
        "${SDL3_SOURCE_DIR}/src/thread/psp/SDL_syssem.c"
    DEFINITIONS SDL_THREAD_PSP=1
    CASES
        long_timeouts
)

if(SDL_SENSOR)
    add_vita_regression_test(sensor
        SOURCES
            regress_vita_sensor.c
            "${SDL3_SOURCE_DIR}/src/sensor/vita/SDL_vitasensor.c"
        DEFINITIONS
            SDL_SENSOR_VITA=1
            SDL_VITA_SensorDriver=SDL_DUMMY_SensorDriver
        CASES
            leaks
    )
endif()

add_vita_regression_test(time
    SOURCES
        regress_vita_time.c
        "${SDL3_SOURCE_DIR}/src/time/vita/SDL_systime.c"
    DEFINITIONS SDL_TIME_VITA=1
    CASES
        to_date_time
        locale_preferences
)

add_psp_regression_test(time
    SOURCES
        regress_vita_time.c
        "${SDL3_SOURCE_DIR}/src/time/psp/SDL_systime.c"
    DEFINITIONS SDL_TIME_PSP=1
    CASES
        to_date_time
)
