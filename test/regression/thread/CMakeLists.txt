add_sdl_regression_test(thread/condition
    SOURCES regress_thread_condition.c
    CASES
        signal_before_late_waiter
        broadcast_before_late_waiter
        signal_after_timeout
        broadcast_with_polling_threads
)

if(SDL_THREAD_PTHREAD)
    add_sdl_regression_test(thread/attributes
        SOURCES regress_thread_attributes.c
        CASES
            freed_after_use
    )

    add_sdl_regression_test(thread/tls
        SOURCES regress_thread_tls.c
        CASES
            no_memory_for_first_error
            no_memory_for_generic_storage
            no_memory_in_new_thread
            storage_cannot_be_set
            key_deleted_by_quit
            no_memory_for_error_text
    )
endif()

if(WIN32)
    add_sdl_regression_test(thread/windows
        SOURCES regress_thread_windows.c
        CASES
            try_wait_during_change
            semaphore_timeout
            kernel_semaphore_timeout
            condition_timeout
            null_before_first_semaphore
    )

    add_sdl_regression_test(thread/windows_names
        SOURCES regress_thread_windows_names.c
        CASES
            two_new_threads
            other_thread_during_exception
    )
endif()
