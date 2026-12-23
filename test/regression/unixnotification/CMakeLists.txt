# Runs the notification code against a message bus and services of the test itself
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT HAVE_DBUS)
    return()
endif()

pkg_check_modules(PkgDBus QUIET IMPORTED_TARGET dbus-1)
if(NOT TARGET PkgConfig::PkgDBus)
    message(STATUS "libdbus was not found, skipping regression test unixnotification")
    return()
endif()

add_sdl_regression_test(unixnotification
    SOURCES regress_unixnotification.c ../dbus/testbus.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../dbus"
    LIBRARIES PkgConfig::PkgDBus
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../dbus"
    CASES
        core_without_message
        core_malformed_reply
        core_many_updates
        core_desktop_file
        portal_without_message
        portal_refuses
        portal_action
        portal_activation_token
        portal_sound_without_fallocate
        portal_sound_files_closed
)
