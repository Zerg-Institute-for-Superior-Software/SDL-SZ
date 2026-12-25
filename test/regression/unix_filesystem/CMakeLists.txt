if(NOT SDL_FILESYSTEM_UNIX)
    return()
endif()

add_sdl_regression_test(unix_filesystem
    SOURCES regress_unix_filesystem.c
    CASES
        relative_xdg_paths
        user_folder_out_of_memory
        memory_map_file
)
