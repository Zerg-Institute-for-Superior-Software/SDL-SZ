#
# SDL-SZ Continuous Structure-Aware Fuzzing Suite
#
# Supports two build modes:
#   1. Standalone deterministic corpus + mutation smoke runner (default):
#        cmake -DSDL_FUZZERS=ON ...
#      Works on Linux (GCC/Clang), Windows (MSVC/Clang), and macOS (AppleClang).
#      Registers CTest targets `fuzz/<name>` for PR CI gates.
#   2. Coverage-guided libFuzzer (Clang / OSS-Fuzz / ClusterFuzzLite):
#        cmake -DSDL_FUZZERS=ON -DSDL_FUZZERS_LIBFUZZER=ON -DSDL_ASAN=ON -DSDL_UBSAN=ON ...
#

if(CMAKE_CROSSCOMPILING OR ANDROID OR EMSCRIPTEN)
    return()
endif()

add_custom_target(sdl-fuzzers)

if(TARGET SDL3-static)
    set(SDL_FUZZ_LINK_TARGET SDL3::SDL3-static)
elseif(TARGET SDL3-shared)
    set(SDL_FUZZ_LINK_TARGET SDL3::SDL3-shared)
else()
    message(FATAL_ERROR "SDL_FUZZERS requires SDL_STATIC=ON or SDL_SHARED=ON")
endif()

set(SDL_FUZZ_CORPUS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/corpus")
set(SDL_FUZZ_TIMEOUT 60)
if(DEFINED SDLTEST_TIMEOUT_MULTIPLIER)
    math(EXPR SDL_FUZZ_TIMEOUT "${SDL_FUZZ_TIMEOUT}*${SDLTEST_TIMEOUT_MULTIPLIER}")
endif()

function(add_sdl_fuzzer NAME SOURCE)
    cmake_parse_arguments(ASF "INTERNAL" "" "" ${ARGN})

    if(ASF_INTERNAL AND NOT TARGET SDL3-static)
        message(STATUS "Skipping internal fuzzer ${NAME} (requires SDL_STATIC=ON)")
        return()
    endif()

    set(target "fuzz_${NAME}")
    set(sources "${SOURCE}")
    if(NOT SDL_FUZZERS_LIBFUZZER)
        list(APPEND sources "${CMAKE_CURRENT_SOURCE_DIR}/fuzz_main.c")
    endif()

    add_executable(${target} ${sources})
    SDL_AddCommonCompilerFlags(${target})

    if(ASF_INTERNAL)
        target_include_directories(${target} PRIVATE
            "$<FILTER:$<TARGET_PROPERTY:SDL3-static,INCLUDE_DIRECTORIES>,EXCLUDE,wayland-generated-protocols>"
            "${SDL3_SOURCE_DIR}/src"
        )
        target_compile_definitions(${target} PRIVATE SDL_DISABLE_ANALYZE_MACROS)
        target_link_libraries(${target} PRIVATE SDL3::SDL3-static)
    else()
        target_link_libraries(${target} PRIVATE ${SDL_FUZZ_LINK_TARGET})
    endif()

    if(SDL_FUZZERS_LIBFUZZER)
        target_compile_options(${target} PRIVATE "-fsanitize=fuzzer")
        target_link_options(${target} PRIVATE "-fsanitize=fuzzer")
    endif()

    add_dependencies(sdl-fuzzers ${target})

    set(corpus_dir "${SDL_FUZZ_CORPUS_ROOT}/${NAME}")
    if(SDL_FUZZERS_LIBFUZZER)
        add_test(NAME "fuzz/${NAME}"
            COMMAND ${target} -max_total_time=3 -runs=512 "${corpus_dir}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    else()
        add_test(NAME "fuzz/${NAME}"
            COMMAND ${target} --mutations 256 "${corpus_dir}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    endif()

    set(fuzz_env "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
    if(WIN32 AND NOT TARGET SDL3-static AND TARGET SDL3-shared)
        list(APPEND fuzz_env "PATH=$<TARGET_FILE_DIR:SDL3-shared>\;$ENV{PATH}")
    endif()
    set_tests_properties("fuzz/${NAME}" PROPERTIES
        ENVIRONMENT "${fuzz_env}"
        TIMEOUT "${SDL_FUZZ_TIMEOUT}"
    )
endfunction()

add_sdl_fuzzer(bmp fuzz_bmp.c)
add_sdl_fuzzer(png fuzz_png.c)
add_sdl_fuzzer(wav fuzz_wav.c)
add_sdl_fuzzer(gamepad_mapping fuzz_gamepad_mapping.c)
add_sdl_fuzzer(hid_descriptor fuzz_hid_descriptor.c INTERNAL)
add_sdl_fuzzer(string_utf8_fmt fuzz_string_utf8_fmt.c)
add_sdl_fuzzer(flightrecorder fuzz_flightrecorder.c)
add_sdl_fuzzer(sandbox_path fuzz_sandbox_path.c)
