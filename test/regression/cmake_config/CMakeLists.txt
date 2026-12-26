add_sdl_regression_script(cmake_config
    SCRIPT regress_cmake_config.py
    ENVIRONMENT
        "REGRESSION_CMAKE=${CMAKE_COMMAND}"
        "REGRESSION_GENERATOR=${CMAKE_GENERATOR}"
        "REGRESSION_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
    CASES
        framework_components
        soname_resolution
        shared_library_availability
        msvc_flag_idempotency
        omnios_x11_and_gameinput_checks
)
