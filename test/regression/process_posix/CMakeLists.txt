if(NOT SDL_PROCESS_POSIX)
    return()
endif()

add_sdl_regression_test(process_posix
    SOURCES regress_process_posix.c
    CASES
        child_ignored_signals
        read_out_of_memory
        background_launch_failure
        wait_interrupted
        background_launch_interrupted
        redirect_process_streams
        child_signal_mask
)
