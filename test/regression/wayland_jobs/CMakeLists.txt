# The thread that the Wayland backend uses for blocking work
if(NOT HAVE_WAYLAND)
    return()
endif()

add_sdl_regression_test(wayland_jobs
    SOURCES regress_wayland_jobs.c
    CASES
        cancel_starting_job
        early_wakeup
)

# Don't show warnings about the generated headers.
target_include_directories(regress_wayland_jobs SYSTEM PRIVATE "${SDL3_BINARY_DIR}/wayland-generated-protocols")
