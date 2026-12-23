# SDL's Haiku code, compiled on the host against a small fake of the Haiku kits, see fakebe.h.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER)
    return()
endif()

foreach(header
    Alert.h
    AppKit.h
    Application.h
    Button.h
    Cursor.h
    Entry.h
    FilePanel.h
    Font.h
    GraphicsDefs.h
    InterfaceDefs.h
    InterfaceKit.h
    Layout.h
    LocaleRoster.h
    Looper.h
    Messenger.h
    OpenGLKit.h
    Path.h
    String.h
    SupportDefs.h
    TextView.h
    TypeConstants.h
    View.h
    Window.h
    kernel/image.h
    opengl/GLView.h
    storage/Directory.h
    storage/Entry.h
    storage/FindDirectory.h
    storage/Path.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kits/${header}" CONTENT "#include \"fakebe.h\"\n")
endforeach()

function(add_haiku_regression_test NAME)
    add_sdl_regression_test(haiku/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/kits"
        DEFINITIONS SDL_VIDEO_DRIVER_HAIKU=1
        ${ARGN}
    )
    # Haiku's message codes are multi-character constants, SDL_BWin.h sets a bool to NULL and
    # has parameters with the names of members, and SDL_haikudialog.cc has an array of variable
    # length and expects a file name in every request to save
    target_compile_options(regress_haiku_${NAME} PRIVATE
        -Wno-multichar -Wno-conversion-null -Wno-shadow -Wno-vla-extension
        $<$<CXX_COMPILER_ID:GNU>:-Wno-maybe-uninitialized>
    )
endfunction()

if(SDL_DUMMYVIDEO)
    add_haiku_regression_test(video
        SOURCES
            regress_haiku_video.cpp
            haiku_modes.cpp
            "${SDL3_SOURCE_DIR}/src/video/haiku/SDL_bclipboard.cc"
            "${SDL3_SOURCE_DIR}/src/video/haiku/SDL_bmessagebox.cc"
            "${SDL3_SOURCE_DIR}/src/video/haiku/SDL_bwindow.cc"
        CASES
            exclusive_fullscreen
            mode_errors
            duplicate_modes
            clipboard_text
            minimum_size
            message_box_buttons
    )
endif()

add_haiku_regression_test(filesystem
    SOURCES
        regress_haiku_filesystem.cpp
    CASES
        pref_path
)

if(SDL_DIALOG)
    # This replaces the dialogs of the host in the library
    add_haiku_regression_test(dialog
        SOURCES
            regress_haiku_dialog.cpp
            "${SDL3_SOURCE_DIR}/src/dialog/haiku/SDL_haikudialog.cc"
        CASES
            all_files_filter
            errors
    )
endif()
