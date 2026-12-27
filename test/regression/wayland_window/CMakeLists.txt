# Runs the Wayland backend against the small compositor of the area wayland_events
if(NOT HAVE_WAYLAND)
    return()
endif()

pkg_check_modules(PkgWaylandServer QUIET IMPORTED_TARGET wayland-server>=1.18)
if(NOT TARGET PkgConfig::PkgWaylandServer)
    message(STATUS "libwayland-server was not found, skipping regression test wayland_window")
    return()
endif()

add_library(regress_wayland_window_egl MODULE fake_egl.c)
target_include_directories(regress_wayland_window_egl SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")
target_link_libraries(regress_wayland_window_egl PRIVATE PkgConfig::PkgWaylandClient)

add_sdl_regression_test(wayland_window
    SOURCES regress_wayland_window.c ../wayland_events/compositor.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../wayland_events"
    LIBRARIES PkgConfig::PkgWaylandServer PkgConfig::PkgWaylandClient
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}" FAKE_EGL="$<TARGET_FILE:regress_wayland_window_egl>"
    DEPENDS regress_wayland_window_egl
    CASES
        leave_removed_output
        enter_removed_output
        window_on_removed_output
        exclusive_fullscreen_on_removed_output
        desktop_fullscreen_on_removed_output
        disconnect_with_pending_fullscreen
        disconnect_before_sync
        disconnect_before_show
        disconnect_before_open_url
        disconnect_during_color_request
        icc_profile_files
        move_output_during_recreation
        remove_output_during_recreation
        scale_output_during_recreation
        replace_session_during_recreation
        resize_parent_during_recreation
        show_parent_during_recreation
        client_side_decorations
        icon_with_equal_sizes
        surface_of_huge_window
        surface_without_fallocate
        output_without_size
        fullscreen_output_switch
        emulated_fullscreen_mode
        buffer_scale_after_fullscreen
        tearing_hint_of_second_window
        disconnect_before_swap
        context_without_window
        surfaceless_worker_thread
        unfocusable_popup_of_inactive_app
        interactive_resize_defers_geometry_until_frame
)
