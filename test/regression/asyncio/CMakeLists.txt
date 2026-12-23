add_sdl_regression_test(asyncio/frontend
    SOURCES regress_asyncio_frontend.c
    CASES
        destroy_queue_of_later_close
        load_large_file
        results_after_load
)

add_sdl_regression_test(asyncio/generic
    SOURCES regress_asyncio_generic.c
    CASES
        results_in_order
        size_during_write
)

if(HAVE_LIBURING_H)
    add_sdl_regression_test(asyncio/liburing
        SOURCES regress_asyncio_liburing.c
        CASES
            failed_submit
            flush_close_from_two_threads
            large_transfers
            read_from_ended_thread
            results_after_flush
            signal_all_threads
    )
endif()
