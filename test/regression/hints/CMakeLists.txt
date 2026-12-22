add_sdl_regression_test(hints
    SOURCES regress_hints.c
    CASES
        reset_all_updates_value_first
        reset_all_callback_removes_next
        reset_all_callback_sets_hint
)
