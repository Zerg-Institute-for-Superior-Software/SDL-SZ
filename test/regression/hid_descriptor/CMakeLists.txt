add_sdl_regression_test(hid_descriptor
    SOURCES regress_hid_descriptor.c
    CASES
        huge_usage_range
        huge_reports
        field_sizes
        field_bounds
        collection_usages
        truncated_collection_bounds
)
