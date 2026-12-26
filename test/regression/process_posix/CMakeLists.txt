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
        inherited_pipe
        create_out_of_memory
        create_options_out_of_memory
        fork_failure
        pipe_failure
        destroy_running_process
        wait_background_zombie
        current_process_id_and_name
        process_group_and_kill_on_exit
)

# The same for platforms that don't have pipe2()
add_sdl_regression_test(process_posix_no_pipe2
    SOURCES regress_process_posix.c
    DEFINITIONS TEST_WITHOUT_PIPE2
    CASES
        inherited_pipe
)
