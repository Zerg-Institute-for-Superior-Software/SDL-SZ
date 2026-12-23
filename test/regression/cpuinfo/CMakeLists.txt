if(UNIX)
    set(cpuinfo_fork_cases first_detection_in_all_threads)
    set(cpuinfo_definitions TEST_USES_FORK=1)
endif()

add_sdl_regression_test(cpuinfo
    SOURCES regress_cpuinfo.c
    DEFINITIONS ${cpuinfo_definitions}
    CASES
        interrupted_detection
        ${cpuinfo_fork_cases}
)
