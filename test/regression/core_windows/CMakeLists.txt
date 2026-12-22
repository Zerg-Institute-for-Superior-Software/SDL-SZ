if(NOT WIN32)
    return()
endif()

add_sdl_regression_test(core_windows/hid
    SOURCES regress_core_windows_hid.c
    CASES
        xinputhid_filter
)
