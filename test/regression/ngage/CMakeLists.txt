# SDL's Nokia N-Gage code, compiled on the host against a fake Symbian OS.
#
# The tests define the functions and drivers that replace the ones in the static library, so
# the linker takes everything but those from the library.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER)
    return()
endif()

function(add_ngage_regression_test NAME)
    add_sdl_regression_test(ngage/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/symbian"
        ${ARGN}
    )
endfunction()

if(SDL_DUMMYAUDIO)
    add_ngage_regression_test(audio
        SOURCES
            regress_ngage_audio.cpp
            "${SDL3_SOURCE_DIR}/src/audio/ngage/SDL_ngageaudio.c"
        DEFINITIONS
            SDL_AUDIO_DRIVER_NGAGE=1
            NGAGEAUDIO_bootstrap=DUMMYAUDIO_bootstrap
        CASES
            buffer_size
            out_of_memory
            restart_subsystem
    )
endif()
