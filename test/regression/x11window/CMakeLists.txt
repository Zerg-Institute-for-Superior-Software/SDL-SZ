if(NOT SDL_X11 OR NOT HAVE_X11)
    return()
endif()

add_sdl_regression_test(x11window
    SOURCES regress_x11window.c
    CASES
        framebuffer_rects
        framebuffer_rects_shm
        framebuffer_memory_functions
        workarea_format
        workarea_non_intersecting_preserves_display_bounds
        window_icon
        net_wm_state_format
        destroy_confined_window
        mouse_rect_without_xfixes
        set_bordered_while_minimized
        maximum_size_in_one_direction
        aspect_ratio_without_maximum
        parent_of_former_modal_window
        parent_of_recreated_window
        window_without_visual
        colormap_is_freed
        colormap_for_glx_is_freed
        settings_manager_starts_late
        sync_window_with_child_windows
        sync_destroyed_window
        icc_profile_without_memory
        displays_without_memory
        fullscreen_on_unplugged_monitor
        fullscreen_on_unplugged_monitor_without_wm
        minimize_on_unplugged_monitor
        minimize_with_pending_changes
        fullscreen_instead_of_other_window
        mode_of_unplugged_monitor
        mode_switch_timeout
)

# The cases change the input focus and the settings of the X server, so they can't run at the same time
get_property(x11window_tests DIRECTORY PROPERTY TESTS)
set_tests_properties(${x11window_tests} PROPERTIES RESOURCE_LOCK x11_server)
