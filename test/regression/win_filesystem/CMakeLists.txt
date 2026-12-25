if(NOT WIN32)
    return()
endif()

add_sdl_regression_test(win_filesystem
    SOURCES regress_win_filesystem.c
    CASES
        create_missing_parents
        enumerate_root
        path_info_symlink
        path_info_junction
        realpath_junction
        realpath_long_path
        path_info_junction_nofollow
        create_directory_junction
        glob_junction_cycle
        user_folder_leak
        memory_map_file
)
