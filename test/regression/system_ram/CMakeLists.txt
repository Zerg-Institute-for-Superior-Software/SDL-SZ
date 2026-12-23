# SDL_GetSystemRAM() with the code for other systems, which have no working sysconf()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_system_ram_regression_test SYSTEM)
    string(TOUPPER "${SYSTEM}" system_upper)
    add_sdl_regression_test(system_ram/${SYSTEM}
        SOURCES regress_system_ram.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/${SYSTEM}"
        DEFINITIONS TEST_${system_upper}
        CASES
            mebibytes
    )
endfunction()

add_system_ram_regression_test(vita)
add_system_ram_regression_test(ps2)
add_system_ram_regression_test(haiku)
