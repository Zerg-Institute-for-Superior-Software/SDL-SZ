add_sdl_regression_test(log
    SOURCES regress_log.c
    CASES
        reset_while_hint_changes
        remove_output_function
        first_message_in_two_threads
        quit_while_hint_callback_logs
)
