if(WIN32)
    add_sdl_regression_test(win_iostream
        SOURCES regress_win_iostream.c
        CASES
            pipe_small_writes
            pipe_record_reads
            pipe_write_after_read
            disk_short_writes
            async_read_at_end
            write_after_read_far
            huge_transfers
            unknown_size
            flush_nothing
            open_preserves_last_error
            dynamic_mem_invalid_chunksize
            dynamic_mem_chunksize_one_and_loadfile_error
    )
endif()
