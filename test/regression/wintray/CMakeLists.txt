if(WIN32)
    add_sdl_regression_test(wintray
        SOURCES regress_wintray.c
        CASES
            entry_enabled
            submenu_position
            null_label
            part_of_label
            separator_label
            many_new_entries
            insert_out_of_memory
            insert_into_full_menu
            tooltip_out_of_memory
            create_with_full_object_table
            tray_window_exstyle_noactivate_toolwindow
    )
endif()
