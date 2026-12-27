# SDL's DOS code, compiled on the host against fake DJGPP headers and a fake PC.
#
# The tests define the functions and drivers that replace the ones in the static library, so
# the linker takes everything but those from the library.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_dos_regression_test NAME)
    add_sdl_regression_test(dos/${NAME}
        SOURCES regress_dos_${NAME}.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/djgpp"
        ${ARGN}
    )
    # DOS programs are always 32-bit
    target_compile_options(regress_dos_${NAME} PRIVATE ${SDL_TEST_NO_POINTER_TO_INT_CAST})
endfunction()

if(SDL_DUMMYAUDIO)
    add_dos_regression_test(audio
        CASES
            close_without_interrupts
            missing_dma_channel
            invalid_blaster_values
            frequency
    )
endif()

if(SDL_FILESYSTEM_UNIX)
    # DJGPP has the same functions for files
    add_dos_regression_test(filesystem
        CASES
            pref_path
    )
endif()

add_dos_regression_test(joystick
    CASES
        axes_after_restart
)

if(SDL_DUMMYVIDEO)
    add_dos_regression_test(video
        CASES
            current_mode_pointer
            window_larger_than_modes
            vga_only
            format_change
            surface_leak
            surface_without_memory
            cursor_colors
            default_palette
            window_size
            leave_fullscreen
            failed_init
    )
endif()

include(CheckSymbolExists)

check_symbol_exists(makecontext "ucontext.h" HAVE_MAKECONTEXT)
if(HAVE_MAKECONTEXT)
    # The threads switch stacks, which confuses the detection of stack use after return
    add_dos_regression_test(thread
        ENVIRONMENT ASAN_OPTIONS=detect_stack_use_after_return=0
        CASES
            tls_keeps_values
            tls_in_all_threads
            thread_id
            detached_threads
    )
    target_sources(regress_dos_thread PRIVATE
        "${SDL3_SOURCE_DIR}/src/thread/generic/SDL_syscond.c"
        "${SDL3_SOURCE_DIR}/src/thread/generic/SDL_sysrwlock.c"
    )
endif()
