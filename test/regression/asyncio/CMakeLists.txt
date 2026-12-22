add_sdl_regression_test(asyncio/generic
    SOURCES regress_asyncio_generic.c
    CASES
        size_during_write
)

if(HAVE_LIBURING_H)
    add_sdl_regression_test(asyncio/liburing
        SOURCES regress_asyncio_liburing.c
        CASES
            flush_close_from_two_threads
            large_transfers
            read_from_ended_thread
    )
endif()
