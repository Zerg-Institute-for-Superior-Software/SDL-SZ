# SDL's PlayStation Vita code, compiled on the host against a small fake of the Vita SDK, see
# fakevita.h. The PSP code that it was made from is tested along with it, see fakepsp.h.
#
# The tests define the functions and drivers that replace the ones in the static library, so
# the linker takes everything but those from the library.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

foreach(header
    gpu_es4/psp2_pvr_hint.h
    psp2/appmgr.h
    psp2/apputil.h
    psp2/audioin.h
    psp2/audioout.h
    psp2/ctrl.h
    psp2/hid.h
    psp2/ime_dialog.h
    psp2/io/stat.h
    psp2/libime.h
    psp2/kernel/error.h
    psp2/kernel/modulemgr.h
    psp2/kernel/threadmgr.h
    psp2/message_dialog.h
    psp2/motion.h
    psp2/rtc.h
    psp2/sysmodule.h
    psp2/system_param.h
    psp2/touch.h
    psp2/types.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vitasdk/${header}" CONTENT "#include \"fakevita.h\"\n")
endforeach()

foreach(header
    psp2/common_dialog.h
    psp2/display.h
    psp2/gxm.h
    psp2/kernel/clib.h
    psp2/kernel/processmgr.h
    psp2/kernel/sysmem.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vitasdk/${header}" CONTENT "#include \"fakegxm.h\"\n")
endforeach()

foreach(header
    pspkerneltypes.h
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

if(SDL_FILESYSTEM_UNIX)
    # The Vita has the same functions for files
    add_vita_regression_test(filesystem
        SOURCES regress_vita_filesystem.c
        CASES pref_path
    )
endif()

add_vita_regression_test(messagebox
    SOURCES
        regress_vita_messagebox.c
        "${SDL3_SOURCE_DIR}/src/video/vita/SDL_vitamessagebox.c"
    DEFINITIONS
        SDL_VIDEO_DRIVER_VITA=1
        SDL_VIDEO_RENDER_VITA_GXM=1
    CASES
        number_of_buttons
        dialog_fails
)
# SDL_egl_c.h repeats typedefs of the EGL headers
set_target_properties(regress_vita_messagebox PROPERTIES C_STANDARD 11)

if(SDL_RENDER AND SDL_DUMMYVIDEO)
    add_vita_regression_test(render
        SOURCES
            fakegxm.c
            regress_vita_render.c
            "${SDL3_SOURCE_DIR}/src/render/SDL_render.c"
            "${SDL3_SOURCE_DIR}/src/render/vitagxm/SDL_render_vita_gxm.c"
            "${SDL3_SOURCE_DIR}/src/render/vitagxm/SDL_render_vita_gxm_memory.c"
            "${SDL3_SOURCE_DIR}/src/render/vitagxm/SDL_render_vita_gxm_tools.c"
        DEFINITIONS SDL_VIDEO_RENDER_VITA_GXM=1
        CASES
            blend_modes
            many_vertices
            nv12_partial_update
            read_pixels_of_rect
            read_pixels_before_present
            too_many_vertices
            too_many_vertices_to_clip
            two_viewports
            clip_rect_larger_than_viewport
            no_clip_rect_in_viewport
            empty_clip_rect
            clip_rect_in_two_targets
            same_viewport_in_two_targets
            clear_with_viewport
            scale_and_address_modes
    )
    # The renderer casts pointers to unsigned int and back, fakegxm.c gives it memory where that works
    target_compile_options(regress_vita_render PRIVATE ${SDL_TEST_NO_POINTER_TO_INT_CAST} -Wno-int-to-pointer-cast)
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

# The threads of the kernel are those of the host
if(SDL_THREAD_PTHREAD)
    set(thread_cases
        detached_threads
        joined_threads
    )
    add_vita_regression_test(thread
        SOURCES regress_vita_thread.c
        DEFINITIONS SDL_THREAD_VITA=1
        CASES ${thread_cases}
    )
    add_psp_regression_test(thread
        SOURCES regress_vita_thread.c
        DEFINITIONS SDL_THREAD_PSP=1
        CASES ${thread_cases}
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

if(SDL_DUMMYVIDEO)
    set(video_sources
        regress_vita_video.c
        "${SDL3_SOURCE_DIR}/src/video/vita/SDL_vitakeyboard.c"
        "${SDL3_SOURCE_DIR}/src/video/vita/SDL_vitamessagebox.c"
        "${SDL3_SOURCE_DIR}/src/video/vita/SDL_vitamouse.c"
        "${SDL3_SOURCE_DIR}/src/video/vita/SDL_vitatouch.c"
        "${SDL3_SOURCE_DIR}/src/video/vita/SDL_vitavideo.c"
    )
    add_vita_regression_test(video
        SOURCES ${video_sources}
        DEFINITIONS
            SDL_VIDEO_DRIVER_VITA=1
            VITA_bootstrap=DUMMY_bootstrap # Take the place of the dummy driver
        CASES
            held_keys
            leaks
            long_text
            second_window
            surrogate_pairs
    )
    # The driver has u"" strings, and SDL_egl_c.h repeats typedefs of the EGL headers
    set_target_properties(regress_vita_video PROPERTIES C_STANDARD 11)

    # The driver for Pigs in a Blanket, another OpenGL ES
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vitasdk/pib.h" CONTENT "")
    add_vita_regression_test(video_pib
        SOURCES ${video_sources}
        DEFINITIONS
            SDL_VIDEO_DRIVER_VITA=1
            SDL_VIDEO_VITA_PIB=1
            VITA_bootstrap=DUMMY_bootstrap
            EGL_NO_PLATFORM_SPECIFIC_TYPES=1 # Not those of X11
        CASES
            leaks
    )
    set_target_properties(regress_vita_video_pib PROPERTIES C_STANDARD 11)

    # The driver for PowerVR, which has OpenGL ES
    if(HAVE_OPENGL_EGL)
        add_vita_regression_test(video_pvr
            SOURCES ${video_sources}
            DEFINITIONS
                SDL_VIDEO_DRIVER_VITA=1
                SDL_VIDEO_VITA_PVR=1
                VITA_bootstrap=DUMMY_bootstrap
                EGL_NO_PLATFORM_SPECIFIC_TYPES=1 # Not those of X11
            CASES
                held_keys
                leaks
                long_text
                second_window
                surrogate_pairs
                resolution_hint
        )
        set_target_properties(regress_vita_video_pvr PROPERTIES C_STANDARD 11)
    endif()
endif()
