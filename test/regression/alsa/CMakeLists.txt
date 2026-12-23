if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_AUDIO)
    return()
endif()

# The driver is built against the fake libasound in this directory, so this doesn't need ALSA.
add_sdl_regression_test(alsa
    SOURCES regress_alsa.c fakealsa.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}"
    DEFINITIONS SDL_ASSERT_LEVEL=2
    CASES
        suspend
        card_unplugged_during_scan
        card_list_fails
        scan_without_memory
        replug_while_open
        subdevices
        unsupported_channel_count
        unsupported_channel_map
        channel_map_order
        channel_map_rejected
)
