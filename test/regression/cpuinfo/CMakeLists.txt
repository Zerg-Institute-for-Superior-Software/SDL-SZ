if(UNIX)
    set(cpuinfo_fork_cases first_detection_in_all_threads)
    set(cpuinfo_definitions TEST_USES_FORK=1)
endif()

add_sdl_regression_test(cpuinfo
    SOURCES regress_cpuinfo.c
    DEFINITIONS ${cpuinfo_definitions}
    CASES
        sve2_detection
        interrupted_detection
        cpuid_preserves_state
        ${cpuinfo_fork_cases}
)

add_sdl_regression_test(cpuinfo/type
    SOURCES regress_cpuinfo_type.c
    CASES
        interrupted_type
)
