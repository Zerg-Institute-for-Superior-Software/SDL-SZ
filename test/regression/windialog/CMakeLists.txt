if(WIN32)
    add_sdl_regression_test(windialog
        SOURCES regress_windialog.c
        CASES
            filters_out_of_memory
            forward_slashes
            old_file_location
            old_file_out_of_memory
            old_file_result
            old_folder_location
            old_folder_result
            save_options
            result_out_of_memory
    )
endif()
