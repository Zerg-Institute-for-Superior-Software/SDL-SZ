# SDL's QNX code, compiled on the host against fake QNX headers and libraries.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

add_sdl_regression_script(qnx/compile
    SCRIPT regress_qnx_compile.py
    ENVIRONMENT
        "REGRESSION_CC=${CMAKE_C_COMPILER}"
        "REGRESSION_CFLAGS=${CMAKE_C_FLAGS}"
        "REGRESSION_INCLUDE_DIRS=$<JOIN:$<TARGET_PROPERTY:SDL3-static,INCLUDE_DIRECTORIES>,:>"
    CASES
        audio
)
