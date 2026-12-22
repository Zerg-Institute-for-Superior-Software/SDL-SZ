if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_AUDIO)
    return()
endif()

# The driver is built against the fake libjack in this directory, so this doesn't need JACK.
add_sdl_regression_test(jack
    SOURCES regress_jack.c fakejack.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        open_fails
        open_without_memory
        buffer_size_changes
        buffer_size_changes_without_memory
)
