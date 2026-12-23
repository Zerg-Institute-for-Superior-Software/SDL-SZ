if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

add_sdl_regression_test(ubuntu_touch
    SOURCES regress_ubuntu_touch.c
    CASES
        malformed_app_id
)
