if(NOT WIN32)
    return()
endif()

add_sdl_regression_test(win_render_d3d
    SOURCES regress_win_render_d3d.c
    CASES
        d3d9_update_odd_row
        d3d12_update_nv12_position
        d3d12_update_nv12_odd_size
        d3d11_update_nv12_odd_size
)
