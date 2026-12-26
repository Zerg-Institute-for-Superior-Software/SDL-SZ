# Runs the Wayland backend against the small compositor of the area wayland_events
if(NOT HAVE_WAYLAND)
    return()
endif()

pkg_check_modules(PkgWaylandServer QUIET IMPORTED_TARGET wayland-server>=1.18)
if(NOT TARGET PkgConfig::PkgWaylandServer)
    message(STATUS "libwayland-server was not found, skipping regression test wayland_data_mouse")
    return()
endif()

# The desktop portal of these tests needs the message bus of the area dbus, which looks for its configuration in TEST_DIR
set(dbus_sources)
set(dbus_libraries)
set(dbus_definitions)
set(dbus_cases)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND HAVE_DBUS)
    pkg_check_modules(PkgDBus QUIET IMPORTED_TARGET dbus-1)
    if(TARGET PkgConfig::PkgDBus)
        set(dbus_sources ../dbus/testbus.c)
        set(dbus_libraries PkgConfig::PkgDBus)
        set(dbus_definitions HAVE_TEST_BUS)
        set(dbus_cases
            change_cursor_theme
            change_animated_cursor_theme
            change_cursor_size
            change_theme_after_video_restart
            drop_with_file_portal
        )
    endif()
endif()

add_sdl_regression_test(wayland_data_mouse
    SOURCES regress_wayland_data_mouse.c ../wayland_events/compositor.c ${dbus_sources}
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../wayland_events" "${CMAKE_CURRENT_SOURCE_DIR}/../dbus"
    LIBRARIES PkgConfig::PkgWaylandServer PkgConfig::PkgWaylandClient ${dbus_libraries}
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../dbus" ${dbus_definitions}
    CASES
        declined_drag_after_drag
        destroy_window_during_drag
        drop_without_file_portal
        drag_during_slow_drop
        seat_removed_after_drop
        seat_removed_during_drag
        drop_out_of_memory
        drop_out_of_memory_with_event_watch
        selection_out_of_memory
        clear_primary_selection_without_clipboard
        set_selection_out_of_memory
        system_cursor_after_scale_change
        animated_cursor_after_scale_change
        theme_without_delays
        cursor_with_long_frames
        cursor_images_for_scales
        cursor_images_with_equal_sizes
        huge_cursor_images
        system_cursor_out_of_memory
        dockable_window_drag_bounds_and_drop
        ${dbus_cases}
)
