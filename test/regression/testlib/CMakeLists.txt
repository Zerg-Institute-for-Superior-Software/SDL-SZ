add_sdl_regression_test(testlib/harness
    SOURCES regress_testlib_harness.c
    CASES
        random_order_of_one_suite
        random_order_of_empty_suite
        destroy_runner
        final_result_of_iterations
        out_of_memory
        timeout_after_failed_setup
        repeated_arguments
)

add_sdl_regression_test(testlib/memory
    SOURCES regress_testlib_memory.c
    DEFINITIONS SDL_ASSERT_LEVEL=2
    CASES
        realloc_of_earlier_block
        realloc_fails
        realloc_address_reused_by_thread
        report_out_of_memory
)

if(NOT WIN32)
    # The code for libunwind before version 1.8, with a fake library
    add_sdl_regression_test(testlib/libunwind
        SOURCES regress_testlib_libunwind.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/fake_unwind"
        DEFINITIONS HAVE_LIBUNWIND_H=1
        CASES
            function_without_symbol
    )
endif()

# Tests in testautomation_video.c, with fake functions that return wrong results
add_sdl_regression_test(testlib/video
    SOURCES regress_testlib_video.c
    CASES
        closest_display_mode
        change_window_while_maximized
)

# The code for Windows, with a fake dbghelp.dll
set(fake_windows "")
if(NOT WIN32)
    set(fake_windows "${CMAKE_CURRENT_SOURCE_DIR}/fake_windows")
endif()
add_sdl_regression_test(testlib/dbghelp
    SOURCES regress_testlib_dbghelp.c
    INCLUDES ${fake_windows}
    CASES
        with_symbols
        without_symbols
)
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    # RtlCaptureStackBackTrace on 32-bit x86 requires frame pointers (/Oy-)
    target_compile_options(regress_testlib_dbghelp PRIVATE /Oy-)
endif()
