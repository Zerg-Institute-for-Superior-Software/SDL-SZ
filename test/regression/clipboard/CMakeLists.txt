add_sdl_regression_test(clipboard
    SOURCES regress_clipboard.c
    CASES
        mime_types_out_of_memory
        driver_text_out_of_memory
        set_text_out_of_memory
        set_in_cleanup_after_update
        set_in_cleanup
        always_set_in_cleanup
)
