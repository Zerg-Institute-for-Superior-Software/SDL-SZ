# SDL's Haiku code, compiled on the host against a small fake of the Haiku kits, see fakebe.h.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER)
    return()
endif()

foreach(header
    AppKit.h
    Cursor.h
    InterfaceKit.h
    LocaleRoster.h
    OpenGLKit.h
    Path.h
    SupportDefs.h
    opengl/GLView.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kits/${header}" CONTENT "#include \"fakebe.h\"\n")
endforeach()

function(add_haiku_regression_test NAME)
    add_sdl_regression_test(haiku/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/kits"
        DEFINITIONS SDL_VIDEO_DRIVER_HAIKU=1
        ${ARGN}
    )
    # Haiku's message codes are multi-character constants, and SDL_BWin.h sets a bool to NULL
    target_compile_options(regress_haiku_${NAME} PRIVATE -Wno-multichar -Wno-conversion-null)
endfunction()

if(SDL_DUMMYVIDEO)
    add_haiku_regression_test(video
        SOURCES
            regress_haiku_video.cpp
            haiku_modes.cpp
            "${SDL3_SOURCE_DIR}/src/video/haiku/SDL_bwindow.cc"
        CASES
            exclusive_fullscreen
    )
endif()
