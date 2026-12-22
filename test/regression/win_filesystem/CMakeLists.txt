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
        create_directory_junction
        user_folder_leak
)
