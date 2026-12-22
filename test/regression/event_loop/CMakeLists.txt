add_sdl_regression_test(event_loop
    SOURCES regress_event_loop.c
    CASES
        notification_action_id
        register_all_events
        disable_first_events_in_two_threads
        events_quit_during_push
        wait_window_destroyed_by_callback
        wait_video_quit_by_callback
        wait_video_quit_in_wait
        window_destroyed_during_wakeup
        window_destroyed_in_wait_during_wakeup
        window_recreated_in_wait_during_wakeup
        push_event_while_video_quits
        events_quit_during_event_watch
        drop_with_unwanted_events
        drop_begin_disabled
)
