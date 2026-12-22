if(WIN32)
    add_sdl_regression_test(windialog
        SOURCES regress_windialog.c
        CASES
            forward_slashes
            old_folder_location
    )
endif()
