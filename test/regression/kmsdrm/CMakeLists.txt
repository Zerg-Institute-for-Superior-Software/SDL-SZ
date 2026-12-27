# This needs the headers of libdrm and libgbm. The libraries are replaced by the fake ones in this directory.
# The cases for Vulkan and for virtual terminals need the code in the driver that depends on these options.
if(NOT LINUX OR NOT HAVE_KMSDRM OR NOT HAVE_VULKAN OR NOT SDL_INPUT_LINUXEV)
    return()
endif()

add_sdl_regression_test(kmsdrm
    SOURCES regress_kmsdrm.c fakekms.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        second_window
        large_cursor
        windows_on_two_displays
        flip_of_destroyed_window
        vt_switch_with_plain_window
        failed_window_creation
        cursor_with_two_windows
        unshown_window
        current_window_stays_current
        failed_frames
        frames_on_other_vt
        fence_of_failed_swap
        panel_orientation
        drm_objects_are_freed
        mode_blobs_are_destroyed
        hidden_cursor
        vulkan_displays
        vulkan_modes
        vulkan_planes
        vulkan_planes_in_use
        windows_of_different_sizes
        cursor_hot_spot
        cursor_after_vt_switch
        reconfigured_window_properties
        shared_planes
        unusable_displays
        focus_after_destroyed_window
        displays_that_are_off
        vulkan_surface_without_memory
        vulkan_and_other_windows
        missing_properties
        atomic_hardware_fullscreen_scaling
)

# Don't show warnings about the headers of the libraries.
target_include_directories(regress_kmsdrm SYSTEM PRIVATE
    "$<TARGET_PROPERTY:PkgConfig::PC_LIBDRM,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:PkgConfig::PC_GBM,INTERFACE_INCLUDE_DIRECTORIES>"
    "${SDL3_SOURCE_DIR}/src/video/khronos"
)
