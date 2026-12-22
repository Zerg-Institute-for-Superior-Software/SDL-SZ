# The conversion is built with a fake <lsxintrin.h>. LoongArch has the real one, testautomation covers it there.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^loongarch")
    return()
endif()

add_sdl_regression_test(yuv_lsx
    SOURCES regress_yuv_lsx.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        clamp_colors
)
