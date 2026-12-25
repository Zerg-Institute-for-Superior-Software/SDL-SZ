# The IoRing backend is only compiled for the Windows 11 SDK, which isn't the default for every toolchain.
if(NOT WIN32)
    return()
endif()

include(CheckCSourceCompiles)
include(CMakePushCheckState)

set(IORING_DEFINITIONS NTDDI_VERSION=0x0A00000C _WIN32_WINNT=0x0A00 WINVER=0x0A00)

cmake_push_check_state()
list(TRANSFORM IORING_DEFINITIONS PREPEND "-D" OUTPUT_VARIABLE CMAKE_REQUIRED_DEFINITIONS)
check_c_source_compiles("
    #include <windows.h>
    #include <ioringapi.h>
    int main(void) { IORING_INFO info; info.CompletionQueueSize = IORING_VERSION_3; return (int)info.CompletionQueueSize; }"
    SDL_REGRESSION_HAVE_IORING
)
cmake_pop_check_state()

if(SDL_REGRESSION_HAVE_IORING)
    add_sdl_regression_test(win_asyncio
        SOURCES regress_win_asyncio.c
        DEFINITIONS ${IORING_DEFINITIONS}
        CASES
            restart
            restart_without_ioring
            many_reads
            many_files
            submit_failure
            missing_file
            read_at_end
            wait_in_several_threads
            wait_after_result_is_taken
            wait_after_submit_failure
            signal_wakes_all_waiting_threads
            wait_result_skips_oneshot_close_task
    )
endif()
