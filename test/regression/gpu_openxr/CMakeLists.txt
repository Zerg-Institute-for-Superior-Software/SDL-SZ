add_sdl_regression_test(gpu_openxr
    SOURCES regress_gpu_openxr.c
    INCLUDES
        "${CMAKE_CURRENT_SOURCE_DIR}/../gpu_vulkan_desc"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gpu_vulkan_no_alloca"
    CASES
        library_without_functions
        validation_layer
        instance_functions_without_memory
)
