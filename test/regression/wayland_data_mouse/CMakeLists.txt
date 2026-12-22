# Runs the Wayland backend against the small compositor of the area wayland_events
if(NOT HAVE_WAYLAND)
    return()
endif()

pkg_check_modules(PkgWaylandServer QUIET IMPORTED_TARGET wayland-server>=1.18)
if(NOT TARGET PkgConfig::PkgWaylandServer)
    message(STATUS "libwayland-server was not found, skipping regression test wayland_data_mouse")
    return()
endif()

add_sdl_regression_test(wayland_data_mouse
    SOURCES regress_wayland_data_mouse.c ../wayland_events/compositor.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../wayland_events"
    LIBRARIES PkgConfig::PkgWaylandServer PkgConfig::PkgWaylandClient
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        declined_drag_after_drag
        destroy_window_during_drag
        drop_without_file_portal
        selection_out_of_memory
        set_selection_out_of_memory
        system_cursor_after_scale_change
        animated_cursor_after_scale_change
        theme_without_delays
        cursor_with_long_frames
)
