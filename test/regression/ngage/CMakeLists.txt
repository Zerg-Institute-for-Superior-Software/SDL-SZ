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
    # CBase has an operator new that fills the memory with zeros, and GCC can drop these without the option
    target_compile_options(regress_ngage_${NAME} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-lifetime-dse>")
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
            quit_without_device
            switch_threads
    )
endif()

if(SDL_RENDER AND SDL_DUMMYVIDEO)
    add_ngage_regression_test(render
        SOURCES
            regress_ngage_render.cpp
            "${SDL3_SOURCE_DIR}/src/render/SDL_render.c"
            "${SDL3_SOURCE_DIR}/src/render/ngage/SDL_render_ngage.c"
            "${SDL3_SOURCE_DIR}/src/render/ngage/SDL_render_ngage.cpp"
            "${SDL3_SOURCE_DIR}/src/render/ngage/SDL_render_ops.cpp"
        DEFINITIONS SDL_VIDEO_RENDER_NGAGE=1
        CASES
            fill_rects_in_viewport
            read_pixels
            connected_lines
            color_mod
            texture_state_changes
            triangles_off_screen
            clip_rect
            clip_direct_drawing
            rotation_by_many_turns
    )
    target_compile_options(regress_ngage_render PRIVATE -Wno-unused-private-field)
endif()

if(SDL_RENDER AND SDL_DUMMYAUDIO)
    # E32Main() leaves some of the memory to the system when the app ends
    add_ngage_regression_test(main
        ENVIRONMENT ASAN_OPTIONS=detect_leaks=0
        SOURCES
            regress_ngage_main.cpp
            "${SDL3_SOURCE_DIR}/src/main/ngage/SDL_sysmain_main.cpp"
            "${SDL3_SOURCE_DIR}/src/audio/ngage/SDL_ngageaudio.c"
            "${SDL3_SOURCE_DIR}/src/audio/ngage/SDL_ngageaudio.cpp"
            "${SDL3_SOURCE_DIR}/src/render/ngage/SDL_render_ngage.cpp"
            "${SDL3_SOURCE_DIR}/src/render/ngage/SDL_render_ops.cpp"
        DEFINITIONS
            SDL_AUDIO_DRIVER_NGAGE=1
            SDL_VIDEO_RENDER_NGAGE=1
            NGAGEAUDIO_bootstrap=DUMMYAUDIO_bootstrap
        CASES
            app_state
            failed_init
    )
    target_compile_options(regress_ngage_main PRIVATE -Wno-unused-private-field -Wno-write-strings)
endif()

add_ngage_regression_test(time
    SOURCES
        regress_ngage_time.cpp
        "${SDL3_SOURCE_DIR}/src/time/ngage/SDL_systime.cpp"
    DEFINITIONS SDL_TIME_NGAGE=1
    CASES
        locale_preferences
)
