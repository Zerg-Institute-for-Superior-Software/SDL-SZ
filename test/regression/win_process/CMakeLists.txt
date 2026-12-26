if(NOT WIN32)
    return()
endif()

# The process that the tests start. It doesn't use SDL or user32, so it has no message queue.
add_executable(regress_win_process_child win_process_child.c)

add_sdl_regression_test(win_process
    SOURCES regress_win_process.c
    DEPENDS regress_win_process_child
    CASES
        stop_console_child
        backslashes_before_quote
        batch_leading_quote
        batch_percent
        batch_quotes
        batch_separators
        batch_unicode_spaces
        batch_trailing_dots
        batch_line_breaks
        unquoted_path_split
        batch_caret_env_var
        inherited_pipes
        invalid_standard_handles
        background_exit_code
        out_of_memory
        streams_out_of_memory
        current_process_id_and_name
        process_group_job_and_hidden
)
