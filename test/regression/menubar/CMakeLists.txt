add_sdl_regression_test(menubar
    SOURCES regress_menubar.c
    CASES
        dummy_driver_and_validation
        native_menubar_lifecycle_and_dispatch
)
