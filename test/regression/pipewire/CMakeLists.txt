# This needs the headers of PipeWire. The library is replaced by the fake one in this directory.
if(NOT HAVE_PIPEWIRE)
    return()
endif()

add_sdl_regression_test(pipewire
    SOURCES regress_pipewire.c fakepipewire.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        default_changes_during_open
        daemon_quits_during_init
        daemon_quits_during_preferred_init
        malformed_default_device
        removed_device_is_freed_quickly
        record_large_buffers
        channel_order
        default_format
        sample_rate_negotiation
        playback_quantum_pacing
        stream_gain_control_and_event
)

# Don't show warnings about the headers of PipeWire.
target_include_directories(regress_pipewire SYSTEM PRIVATE "$<TARGET_PROPERTY:PkgConfig::PC_PIPEWIRE,INTERFACE_INCLUDE_DIRECTORIES>")
