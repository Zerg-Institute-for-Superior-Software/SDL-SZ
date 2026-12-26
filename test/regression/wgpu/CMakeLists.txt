if(NOT CMAKE_CXX_COMPILER)
    return()
endif()

add_sdl_regression_test(wgpu
    SOURCES regress_wgpu_surface.cpp
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/fake_apple"
    CASES
        public_api_validation
        android_backend_surface
        cocoa_backend_surface
        uikit_backend_surface
)
