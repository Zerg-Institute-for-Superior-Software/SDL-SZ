add_sdl_regression_test(system_preferences
    SOURCES regress_system_preferences.c
    CASES
        dummy_driver_and_validation
        native_platform_queries
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND HAVE_DBUS)
    pkg_check_modules(PkgDBusSysPref QUIET IMPORTED_TARGET dbus-1)
    if(TARGET PkgConfig::PkgDBusSysPref)
        add_sdl_regression_test(system_preferences/dbus
            SOURCES regress_system_preferences_dbus.c
            LIBRARIES PkgConfig::PkgDBusSysPref
            CASES
                type_confusion_and_malformed_signals
                valid_portal_and_a11y_signals
        )
    endif()
endif()
