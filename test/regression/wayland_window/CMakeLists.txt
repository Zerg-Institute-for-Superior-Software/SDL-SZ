# Runs the Wayland backend against the small compositor of the area wayland_events
if(NOT HAVE_WAYLAND)
    return()
endif()

pkg_check_modules(PkgWaylandServer QUIET IMPORTED_TARGET wayland-server>=1.18)
if(NOT TARGET PkgConfig::PkgWaylandServer)
    message(STATUS "libwayland-server was not found, skipping regression test wayland_window")
    return()
endif()

add_sdl_regression_test(wayland_window
    SOURCES regress_wayland_window.c ../wayland_events/compositor.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../wayland_events"
    LIBRARIES PkgConfig::PkgWaylandServer PkgConfig::PkgWaylandClient
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        leave_removed_output
        enter_removed_output
        disconnect_with_pending_fullscreen
        disconnect_before_sync
        disconnect_before_show
        disconnect_before_open_url
        disconnect_during_color_request
        icc_profile_files
)
