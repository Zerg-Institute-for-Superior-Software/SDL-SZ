# Runs the D-Bus code against a message bus that the test starts itself
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT HAVE_DBUS)
    return()
endif()

pkg_check_modules(PkgDBus QUIET IMPORTED_TARGET dbus-1)
if(NOT TARGET PkgConfig::PkgDBus)
    message(STATUS "libdbus was not found, skipping regression test dbus")
    return()
endif()

add_sdl_regression_test(dbus/tray
    SOURCES regress_dbus_tray.c testbus.c
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        remove_first_submenu_entry
        notification_outlives_tray
        quit_with_tray_and_notification
        event_with_wrong_types
        item_get_with_wrong_types
        item_get_all_with_wrong_types
        event_group
        event_group_removes_entries
        event_group_destroys_tray
        event_group_quits
        click_entry
        initial_entry_state
        entry_list_memory
        layout_of_one_item
        layout_depth
        layout_revision
        layout_revision_with_new_first_item
        entries_without_count
        insert_position_out_of_bounds
        parent_of_menu
        label_of_separator
        label_from_old_label
        insert_entry_out_of_memory
        create_tray_out_of_memory
        create_tray_with_full_object_table
)

add_sdl_regression_test(dbus/portal
    SOURCES regress_dbus_portal.c testbus.c
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        camera_access
        camera_malformed_response
        camera_without_portal
)

add_sdl_regression_test(dbus/fcitx
    SOURCES regress_dbus_fcitx.c testbus.c
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        commit_string_with_wrong_types
        exe_name_without_utf8
        input_context_path
)

# IBus talks over D-Bus using inline protocol constants, so no ibus-1.0 dev headers are needed
add_sdl_regression_test(dbus/ibus
    SOURCES regress_dbus_ibus.c testbus.c
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}" HAVE_IBUS=1
    CASES
        address_from_environment
        address_from_file
        lose_connection_while_handling_text
        modifiers
        preedit_attribute_with_wrong_types
        release_lost_connection
        release_portal_connection
        release_refused_connection
        release_unused_connection
        signal_after_quit
        text_with_wrong_struct_name
)

add_sdl_regression_test(dbus/realtime
    SOURCES regress_dbus_realtime.c testbus.c
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        priority_of_first_thread
)

add_sdl_regression_test(dbus/location
    SOURCES regress_dbus_location.c testbus.c
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        location_portal_lifecycle
        location_session_closed_and_error_cleanup
)
