# SDL's macOS and iOS code, compiled on the host against small fakes of Apple's frameworks.
#
# This needs an Objective-C compiler with automatic reference counting, but no Objective-C
# runtime, see fakeobjc.c.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    return()
endif()

foreach(header Cocoa/Cocoa.h Foundation/Foundation.h)
    get_filename_component(framework "${header}" DIRECTORY)
    string(TOLOWER "${framework}" framework)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/frameworks/${header}" CONTENT "#include \"fake${framework}.h\"\n")
endforeach()

function(add_cocoa_regression_test NAME)
    set(sources regress_cocoa_${NAME}.m fakecocoa.m fakefoundation.m)
    set_source_files_properties(${sources} PROPERTIES
        LANGUAGE C
        COMPILE_OPTIONS "-xobjective-c;-fobjc-runtime=objfw;-fobjc-arc;-fblocks"
    )
    add_sdl_regression_test(cocoa/${NAME}
        SOURCES ${sources} fakeobjc.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/frameworks"
        ${ARGN}
    )
endfunction()

add_cocoa_regression_test(filesystem
    CASES
        cache_path
)

add_cocoa_regression_test(tray
    CASES
        entry_enabled
        entry_checked
        null_label
        separator_label
        menu_objects
)
