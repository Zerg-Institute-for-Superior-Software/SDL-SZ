#
# SDL-SZ Permanent Microbenchmark Suite
#
# Built when -DSDL_BENCHMARKS=ON. Produces the `sdl_bench` runner and
# registers a quick smoke test `bench/sdl_bench_smoke` in CTest.
#

if(CMAKE_CROSSCOMPILING OR ANDROID OR EMSCRIPTEN)
    return()
endif()

add_custom_target(sdl-benchmarks)

if(TARGET SDL3-static)
    set(SDL_BENCH_LINK_TARGET SDL3::SDL3-static)
elseif(TARGET SDL3-shared)
    set(SDL_BENCH_LINK_TARGET SDL3::SDL3-shared)
else()
    message(FATAL_ERROR "SDL_BENCHMARKS requires SDL_STATIC=ON or SDL_SHARED=ON")
endif()

add_executable(sdl_bench sdl_bench.c)
SDL_AddCommonCompilerFlags(sdl_bench)
target_link_libraries(sdl_bench PRIVATE ${SDL_BENCH_LINK_TARGET})
add_dependencies(sdl-benchmarks sdl_bench)

set(bench_timeout 60)
if(DEFINED SDLTEST_TIMEOUT_MULTIPLIER)
    math(EXPR bench_timeout "${bench_timeout}*${SDLTEST_TIMEOUT_MULTIPLIER}")
endif()

add_test(NAME "bench/sdl_bench_smoke"
    COMMAND sdl_bench --quick --json
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

set(bench_env "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
if(WIN32 AND NOT TARGET SDL3-static AND TARGET SDL3-shared)
    list(APPEND bench_env "PATH=$<TARGET_FILE_DIR:SDL3-shared>\;$ENV{PATH}")
endif()
set_tests_properties("bench/sdl_bench_smoke" PROPERTIES
    ENVIRONMENT "${bench_env}"
    TIMEOUT "${bench_timeout}"
)
