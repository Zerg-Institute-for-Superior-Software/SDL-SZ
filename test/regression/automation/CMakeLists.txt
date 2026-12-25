add_sdl_regression_test(automation
    SOURCES regress_automation.c
    TIMEOUT 60
    CASES
        compile_time_gate_and_endpoint_validation
        in_process_auth_introspect_input_and_capture
        local_ipc_pipe_or_unix_socket_e2e
        reentrant_capture_and_large_ipc_response
)

# Smoke-compile and execute the auto-generated C++23 bindings header when a C++23 compiler is available.
if(CMAKE_CXX_COMPILER_LOADED)
    include(CheckCXXCompilerFlag)
    set(SZ_CPP23_FLAG "")
    if(MSVC)
        check_cxx_compiler_flag("/std:c++latest" HAVE_CXX23_MSVC)
        if(HAVE_CXX23_MSVC)
            set(SZ_CPP23_FLAG "/std:c++latest")
        endif()
    else()
        check_cxx_compiler_flag("-std=c++23" HAVE_CXX23_FLAG)
        if(HAVE_CXX23_FLAG)
            set(SZ_CPP23_FLAG "-std=c++23")
        endif()
    endif()

    if(SZ_CPP23_FLAG)
        add_executable(regress_cpp23_bindings smoke_cpp23.cpp)
        target_link_libraries(regress_cpp23_bindings PRIVATE SDL3::SDL3-static)
        target_include_directories(regress_cpp23_bindings PRIVATE
            "${SDL3_SOURCE_DIR}/include"
            "${SDL3_SOURCE_DIR}/bindings/cpp23"
        )
        target_compile_options(regress_cpp23_bindings PRIVATE "${SZ_CPP23_FLAG}")
        add_test(NAME "regression/bindings/cpp23_header_smoke" COMMAND regress_cpp23_bindings)
        set_tests_properties("regression/bindings/cpp23_header_smoke" PROPERTIES
            TIMEOUT 30
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;SDL_ASSERT=abort"
        )
        add_dependencies(regression-tests regress_cpp23_bindings)
    endif()
endif()
