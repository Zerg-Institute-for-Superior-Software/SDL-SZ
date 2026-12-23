add_sdl_regression_test(hints
    SOURCES regress_hints.c
    CASES
        reset_all_updates_value_first
        reset_all_callback_removes_next
        reset_all_callback_sets_hint
        quit_in_callback
        reset_all_quit_in_callback
        quit_in_nested_callback
)

# This has its own build of SDL_hints.c with the code for Android
add_sdl_regression_test(hints/android
    SOURCES regress_hints_android.c
    CASES
        rejected_recreate_activity
)
