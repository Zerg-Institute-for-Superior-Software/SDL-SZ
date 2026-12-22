if(NOT WIN32)
    return()
endif()

add_sdl_regression_test(core_windows/hid
    SOURCES regress_core_windows_hid.c
    CASES
        xinputhid_filter
)

add_sdl_regression_test(core_windows/version
    SOURCES regress_core_windows_version.c
    CASES
        without_manifest
)
