# Runs the file dialogs against a message bus, a desktop portal and a zenity program of the test itself
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT HAVE_DBUS OR NOT SDL_DIALOG)
    return()
endif()

pkg_check_modules(PkgDBus QUIET IMPORTED_TARGET dbus-1)
if(NOT TARGET PkgConfig::PkgDBus)
    message(STATUS "libdbus was not found, skipping regression test unixdialog")
    return()
endif()

add_sdl_regression_test(unixdialog
    SOURCES regress_unixdialog.c ../dbus/testbus.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../dbus"
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../dbus" TEST_BIN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/bin"
    CASES
        portal_uris
        portal_response_without_uris
        portal_request_fails
        portal_match_rules
        portal_save_name
        portal_bus_ends
        portal_quit_with_open_dialog
        portal_callback_quits
        driver_hint
        zenity_ignored_filter_count
        zenity_all_files
        zenity_message_box_closed
)
