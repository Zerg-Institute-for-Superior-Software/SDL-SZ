# SDL's Nintendo 3DS code, compiled on the host against a fake libctru.
#
# The tests define the functions and drivers that replace the ones in the static library, so
# the linker takes everything but those from the library.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_n3ds_regression_test NAME)
    add_sdl_regression_test(n3ds/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/libctru"
        ${ARGN}
    )
endfunction()

add_n3ds_regression_test(mutex
    SOURCES
        regress_n3ds_mutex.c
        "${SDL3_SOURCE_DIR}/src/thread/n3ds/SDL_sysmutex.c"
    DEFINITIONS SDL_THREAD_N3DS=1
    CASES
        try_lock
)
