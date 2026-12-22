# SDL's Emscripten code, compiled on the host against fake Emscripten headers.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_emscripten_regression_test NAME)
    add_sdl_regression_test(emscripten/${NAME}
        SOURCES regress_emscripten_${NAME}.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        ${ARGN}
    )
endfunction()

add_emscripten_regression_test(power
    CASES
        percentage
        unknown_time
)

add_emscripten_regression_test(timer
    CASES
        remove_from_callback
        finished_timer
)
