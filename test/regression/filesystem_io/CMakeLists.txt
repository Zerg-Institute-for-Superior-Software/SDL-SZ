add_sdl_regression_test(filesystem_io
    SOURCES regress_filesystem_io.c
    CASES
        stdio_iostreams
        recursive_double_star_glob
        storage_copy_and_rename_fallbacks
        storage_relative_subpaths
        storage_streaming_io
        storage_asyncio_generic_and_custom
        asyncio_open_file_async
)
