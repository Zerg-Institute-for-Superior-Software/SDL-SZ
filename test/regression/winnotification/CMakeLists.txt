if(WIN32 AND HAVE_WINDOWS_UI_NOTIFICATIONS_H)
    add_sdl_regression_test(winnotification
        SOURCES regress_winnotification.c
        CASES
            action_references
            image_out_of_memory
            init_out_of_memory
            long_action
            long_action_id
            long_image_path
            long_sound_path
            no_message
            special_characters
            special_characters_in_paths
            setup_references
            show_error
            sound_in_package
            temporary_files
    )
endif()
