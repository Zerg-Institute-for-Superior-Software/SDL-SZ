if(NOT SDL_RENDER)
    return()
endif()

add_sdl_regression_test(render_yuv
    SOURCES regress_render_yuv.c
    ENVIRONMENT
        LIBGL_ALWAYS_SOFTWARE=1
    CASES
        software
        opengl
        opengles2
        vulkan
        gpu
        direct3d
        direct3d11
        direct3d12
)

# Compiling the GLES2 YUV shaders with a cold Mesa cache can take over 30 seconds.
math(EXPR gles2_timeout "90 * ${SDLTEST_TIMEOUT_MULTIPLIER}")
set_tests_properties("regression/render_yuv/opengles2" PROPERTIES TIMEOUT "${gles2_timeout}")

# The Metal shader of the GPU renderer, compiled as C++ for the host
if(UNIX AND CMAKE_CXX_COMPILER)
    set(shader_header "${SDL3_SOURCE_DIR}/src/render/gpu/shaders/texture_advanced.frag.msl.h")
    add_custom_command(
        OUTPUT texture_advanced.frag.msl
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${shader_header}" "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/texture_advanced.frag.msl" -P "${CMAKE_CURRENT_SOURCE_DIR}/msl/extract_shader.cmake"
        DEPENDS "${shader_header}" msl/extract_shader.cmake
        VERBATIM
    )
    add_sdl_regression_test(render_yuv/msl
        SOURCES
            msl/regress_render_yuv_msl.cpp
            texture_advanced.frag.msl
        INCLUDES
            "${CMAKE_CURRENT_SOURCE_DIR}/msl"
            "${CMAKE_CURRENT_BINARY_DIR}"
        CASES
            chroma_position
    )
    # The attributes and unsuffixed float literals of the Metal shading language
    target_compile_options(regress_render_yuv_msl PRIVATE -Wno-attributes -Wno-float-conversion)
endif()
