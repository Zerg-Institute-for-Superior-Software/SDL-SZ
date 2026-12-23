if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_sdl_regression_test(huge_fill
        SOURCES regress_huge_fill.c
        CASES
            fill_4gb_with_32_bits_per_pixel
            fill_4gb_with_16_bits_per_pixel
    )
endif()
