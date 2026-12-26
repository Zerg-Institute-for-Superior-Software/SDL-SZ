# This needs the headers of PipeWire. The library is replaced by a fake one in this test.
if(NOT SDL_CAMERA OR NOT SDL_CAMERA_DRIVER_PIPEWIRE)
    return()
endif()

add_sdl_regression_test(camera_pipewire
    SOURCES regress_camera_pipewire.c
    CASES
        capture
        daemon_quits_during_init
        daemon_quits_while_open
        failed_connect
        open_second_camera
        open_unplugged_camera
        param_changed_updates_buffers
        properties_are_freed
        stream_restarts
        unplug
        unplug_before_quit
        unplug_while_open
)

# Don't show warnings about the headers of PipeWire.
target_include_directories(regress_camera_pipewire SYSTEM PRIVATE "$<TARGET_PROPERTY:PkgConfig::PC_PIPEWIRE,INTERFACE_INCLUDE_DIRECTORIES>")
