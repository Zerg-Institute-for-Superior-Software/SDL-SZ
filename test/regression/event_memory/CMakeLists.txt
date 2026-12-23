add_sdl_regression_test(event_memory
    SOURCES regress_event_memory.c
    CASES
        pump_in_event_watch
        pump_in_event_filter
        pump_in_event_filter_and_reject
        pump_in_log_function
        nested_event_watches
        polled_event_while_watch_pumps
        event_loop_in_watch
        thread_cleanup_in_event_filter
        pump_in_clipboard_cleanup
)
