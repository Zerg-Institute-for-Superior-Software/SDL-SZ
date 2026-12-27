# SDL's macOS and iOS code, compiled on the host against small fakes of Apple's frameworks.
#
# This needs an Objective-C compiler with automatic reference counting, but no Objective-C
# runtime, see fakeobjc.c.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    return()
endif()

file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/frameworks/Foundation/Foundation.h" CONTENT "#include \"fakefoundation.h\"\n")
foreach(header
    ApplicationServices/ApplicationServices.h
    Carbon/Carbon.h
    Cocoa/Cocoa.h
    IOKit/pwr_mgt/IOPMLib.h
    UniformTypeIdentifiers/UniformTypeIdentifiers.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/frameworks/${header}" CONTENT "#include \"fakecocoa.h\"\n")
endforeach()

foreach(header
    CoreVideo/CVBase.h
    CoreVideo/CVDisplayLink.h
    IOKit/graphics/IOGraphicsLib.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/frameworks/${header}" CONTENT "#include \"fakedisplay.h\"\n")
endforeach()

foreach(header
    Metal/Metal.h
    OpenGLES/EAGL.h
    OpenGLES/ES3/gl.h
    QuartzCore/CAMetalLayer.h
    UIKit/UIKit.h
)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/frameworks/${header}" CONTENT "#include \"fakeuikit.h\"\n")
endforeach()

# _NSGetExecutablePath() is in the test that needs it
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/frameworks/mach-o/dyld.h" CONTENT "#include <stdint.h>\n")

# Makes a header with some functions of a source file. The tests that include it have to list it in their sources.
function(extract_functions HEADER SOURCE FUNCTIONS)
    add_custom_command(
        OUTPUT "${HEADER}"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${SDL3_SOURCE_DIR}/${SOURCE}" "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/${HEADER}" "-DFUNCTIONS=${FUNCTIONS}" -P "${CMAKE_CURRENT_SOURCE_DIR}/extract_functions.cmake"
        DEPENDS "${SDL3_SOURCE_DIR}/${SOURCE}" extract_functions.cmake
        VERBATIM
    )
endfunction()

function(add_cocoa_regression_test NAME)
    cmake_parse_arguments(ACT "" "" "SOURCES;CASES" ${ARGN})
    set(sources regress_cocoa_${NAME}.m fakefoundation.m)
    if(NAME MATCHES "^uikit")
        list(APPEND sources fakeuikit.m)
    else()
        list(APPEND sources fakecocoa.m)
    endif()
    set_source_files_properties(${sources} PROPERTIES
        LANGUAGE C
        COMPILE_OPTIONS "-xobjective-c;-std=gnu11;-Wno-nullability-completeness;-fobjc-runtime=objfw;-fobjc-arc;-fblocks"
    )
    add_sdl_regression_test(cocoa/${NAME}
        SOURCES ${sources} ${ACT_SOURCES} fakeobjc.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/frameworks"
        CASES ${ACT_CASES}
    )
endfunction()

# This one is C, but the EGL headers of SDL define some types twice, which C99 doesn't allow
set_source_files_properties(regress_cocoa_fullscreen_space.c PROPERTIES COMPILE_OPTIONS "-std=gnu11")
add_sdl_regression_test(cocoa/fullscreen_space
    SOURCES regress_cocoa_fullscreen_space.c
    CASES
        desktop_change
        remove_display_while_changing_mode
        remove_display_while_leaving_space
)

add_cocoa_regression_test(filesystem
    CASES
        cache_path
        failed_directory
)

set(clipboard_cases)
if(SDL_DUMMYVIDEO)
    set(clipboard_cases pump_in_cleanup windowless_mime_types)
endif()
add_cocoa_regression_test(clipboard
    CASES
        text_userdata
        uri_list_size
        file_urls
        ${clipboard_cases}
)

add_cocoa_regression_test(keyboard
    CASES
        option_as_alt_hint
        ime_cjk_reconversion
)

add_cocoa_regression_test(messagebox
    CASES
        sheet
        no_buttons
)

add_cocoa_regression_test(openurl
    CASES
        invalid_url
)

add_cocoa_regression_test(tray
    CASES
        entry_enabled
        entry_checked
        null_label
        separator_label
        menu_objects
        destroy_with_open_menu
        status_item
        destroy_when_clicked
        create_with_full_object_table
)

# The rest of this file needs almost everything that Cocoa has
extract_functions(cocoawindow_functions.h src/video/cocoa/SDL_cocoawindow.m
    SqDistanceToRect,ScreenForPoint,ScreenForRect,ConvertNSRect,GetWindowWindowedStyle,GetWindowStyle,Cocoa_CreateWindow
)
extract_functions(cocoawindow_keydown.h src/video/cocoa/SDL_cocoawindow.m "SDL3Window.keyDown:")
add_cocoa_regression_test(window
    SOURCES
        cocoawindow_functions.h
        cocoawindow_keydown.h
    CASES
        window_key_down
        popup_position
        nearest_screen
)

if(SDL_DUMMYVIDEO)
    extract_functions(cocoamouse_functions.h src/video/cocoa/SDL_cocoamouse.m
        Cocoa_GetMouseFocus,Cocoa_ClearMouseFocusForWindow,Cocoa_ReconcileButtonState,Cocoa_HandleMouseEvent,Cocoa_HandleMouseWarp
    )
    extract_functions(cocoaevents_functions.h src/video/cocoa/SDL_cocoaevents.m
        Cocoa_ActivateApplication
    )
    extract_functions(cocoawindow_sync_functions.h src/video/cocoa/SDL_cocoawindow.m
        Cocoa_ShowWindow,Cocoa_SyncWindow
    )
    add_cocoa_regression_test(mouse_focus
        SOURCES
            cocoamouse_functions.h
            cocoaevents_functions.h
            cocoawindow_sync_functions.h
        CASES
            mouse_event_and_sync_guards
            show_window_activates_startup_app
    )

    extract_functions(cocoapopup_functions.h src/video/cocoa/SDL_cocoawindow.m
        GetParentToplevelWindow,Cocoa_SetKeyboardFocus,Cocoa_SetWindowFocusable
    )
    add_cocoa_regression_test(popup
        SOURCES
            cocoapopup_functions.h
        CASES
            unfocusable_popup_of_inactive_app
    )

    add_cocoa_regression_test(modes
        CASES
            desktop_mode_change
            fullscreen_mode_change
            removed_display
            remove_display_while_changing_mode
            add_display_without_memory
    )

    extract_functions(uikitwindow_functions.h src/video/uikit/SDL_uikitwindow.m
        UIKit_CreateWindow,UIKit_GetDisplayForWindow
    )
    add_cocoa_regression_test(uikit_video
        SOURCES
            uikitwindow_functions.h
        CASES
            remove_display
            rotate_current_mode
            rotate_fullscreen
            standby_display_mode
    )

    add_cocoa_regression_test(uikit_opengles
        CASES
            srgb_hint
    )

    add_cocoa_regression_test(uikit_visionos
        CASES
            display_defaults
    )
    set_property(SOURCE regress_cocoa_uikit_visionos.m APPEND PROPERTY COMPILE_OPTIONS "-ftrivial-auto-var-init=pattern;-Wno-unused-variable")

    add_cocoa_regression_test(uikit_keyboard
        CASES
            hardware_keyboard_mid_string_edit
            software_keyboard_autocorrect_preserved
    )

    add_cocoa_regression_test(uikit_scene
        CASES
            scene_delegate_window_and_activation
    )

    add_cocoa_regression_test(uikit_dialog
        CASES
            uikit_document_picker_open_save_folder_and_cancel
    )
endif()

if(SDL_VULKAN)
    add_cocoa_regression_test(vulkan
        SOURCES
            uikit_vulkan_application.c
        CASES
            library_paths
            default_names
            application_symbol
    )

    add_cocoa_regression_test(uikit_vulkan
        SOURCES
            uikit_vulkan_application.c
        CASES
            bundled_library
            unusable_library
            default_names
            application_symbol
    )
endif()

add_cocoa_regression_test(uikit_messagebox
    CASES
        no_buttons
)
