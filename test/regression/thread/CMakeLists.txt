if(SDL_THREAD_PTHREAD)
    add_sdl_regression_test(thread/tls
        SOURCES regress_thread_tls.c
        CASES
            no_memory_for_first_error
            no_memory_for_generic_storage
            no_memory_in_new_thread
            storage_cannot_be_set
    )
endif()
