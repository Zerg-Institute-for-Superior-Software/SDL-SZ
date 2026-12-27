#
# White-box regression tests, see README.md
#

if((CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR) OR NOT (WIN32 OR UNIX) OR ANDROID OR EMSCRIPTEN)
    return()
endif()

if(NOT TARGET SDL3-static)
    message(STATUS "SDL_STATIC is disabled, skipping the regression tests (they need access to SDL internals)")
    return()
endif()

add_custom_target(regression-tests)

set(SDL_REGRESSION_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# The 32-bit platform mocks pass pointers through native integer registers.
if(CMAKE_C_COMPILER_ID STREQUAL "Intel")
    set(SDL_TEST_NO_POINTER_TO_INT_CAST "-diag-disable=810")
else()
    set(SDL_TEST_NO_POINTER_TO_INT_CAST "-Wno-pointer-to-int-cast")
endif()

# Registers a CTest test called "regression/<NAME>/<case>" for every listed case.
function(sdl_register_regression_cases NAME)
    cmake_parse_arguments(ARC "" "TIMEOUT" "CASES;COMMAND;ENVIRONMENT" ${ARGN})
    if(NOT ARC_CASES)
        message(FATAL_ERROR "Regression test ${NAME} needs at least one case")
    endif()
    if(NOT ARC_TIMEOUT)
        set(ARC_TIMEOUT 30)
    endif()
    math(EXPR ARC_TIMEOUT "${ARC_TIMEOUT}*${SDLTEST_TIMEOUT_MULTIPLIER}")
    foreach(case IN LISTS ARC_CASES)
        set(test "regression/${NAME}/${case}")
        add_test(NAME "${test}" COMMAND ${ARC_COMMAND} "${case}" WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        set_tests_properties("${test}" PROPERTIES
            ENVIRONMENT "${TESTS_ENVIRONMENT};${ARC_ENVIRONMENT}"
            TIMEOUT "${ARC_TIMEOUT}"
            SKIP_RETURN_CODE 77
        )
    endforeach()
endfunction()

# add_sdl_regression_test(<name> SOURCES ... CASES ...
#     [LIBRARIES ...] [INCLUDES ...] [DEFINITIONS ...] [ENVIRONMENT VAR=value ...] [DEPENDS ...] [TIMEOUT seconds])
#
# The executable links to the static SDL library, so it can call internal functions, and it can also
# #include SDL source files to reach static functions or to build them against fake system headers.
# INCLUDES come first in the search path, before SDL's own directories.
function(add_sdl_regression_test NAME)
    cmake_parse_arguments(ART "" "TIMEOUT" "SOURCES;CASES;LIBRARIES;INCLUDES;DEFINITIONS;ENVIRONMENT;DEPENDS" ${ARGN})
    if(ART_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unknown argument(s): ${ART_UNPARSED_ARGUMENTS}")
    endif()
    string(REPLACE "/" "_" target "regress_${NAME}")
    add_executable(${target} ${ART_SOURCES})
    SDL_AddCommonCompilerFlags(${target})
    target_include_directories(${target} PRIVATE
        ${ART_INCLUDES}
        "${SDL_REGRESSION_DIR}"
        "${SDL3_BINARY_DIR}/include-config-$<LOWER_CASE:$<CONFIG>>/build_config"
        "${SDL3_BINARY_DIR}/include-revision"
        "${SDL3_SOURCE_DIR}/include"
        "${SDL3_SOURCE_DIR}/src"
    )
    target_include_directories(${target} SYSTEM PRIVATE
        "$<FILTER:$<TARGET_PROPERTY:SDL3-static,INCLUDE_DIRECTORIES>,EXCLUDE,wayland-generated-protocols|include-config-|include-revision>"
        "${SDL3_SOURCE_DIR}/src/video/khronos"
    )
    if(EXISTS "${SDL3_BINARY_DIR}/wayland-generated-protocols")
        target_include_directories(${target} SYSTEM PRIVATE "${SDL3_BINARY_DIR}/wayland-generated-protocols")
    endif()
    if(APPLE)
        if(COMPILER_SUPPORTS_WNO_ERROR_DEPRECATED_DECLARATIONS)
            target_compile_options(${target} PRIVATE "-Wno-error=deprecated-declarations")
        endif()
        if(COMPILER_SUPPORTS_WNO_DEPRECATED_DECLARATIONS)
            target_compile_options(${target} PRIVATE "-Wno-deprecated-declarations")
        endif()
    endif()
    target_compile_definitions(${target} PRIVATE SDL_DISABLE_ANALYZE_MACROS ${ART_DEFINITIONS})
    target_link_libraries(${target} PRIVATE ${ART_LIBRARIES} SDL3::SDL3_test SDL3::SDL3-static)
    if(ART_DEPENDS)
        add_dependencies(${target} ${ART_DEPENDS})
    endif()
    add_dependencies(regression-tests ${target})
    sdl_register_regression_cases(${NAME} TIMEOUT "${ART_TIMEOUT}" CASES ${ART_CASES} ENVIRONMENT ${ART_ENVIRONMENT} COMMAND ${target})
endfunction()

# add_sdl_regression_script(<name> SCRIPT file.py CASES ... [ENVIRONMENT VAR=value ...] [TIMEOUT seconds])
#
# For regressions in things that are not compiled into the library. The script gets the case name as its
# last argument and exits with 0 on success, 77 to skip and anything else on failure.
function(add_sdl_regression_script NAME)
    cmake_parse_arguments(ARS "" "SCRIPT;TIMEOUT" "CASES;ENVIRONMENT" ${ARGN})
    if(ARS_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unknown argument(s): ${ARS_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET Python3::Interpreter)
        message(STATUS "Python 3 was not found, skipping regression test ${NAME}")
        return()
    endif()
    get_filename_component(script "${ARS_SCRIPT}" ABSOLUTE)
    sdl_register_regression_cases(${NAME} TIMEOUT "${ARS_TIMEOUT}" CASES ${ARS_CASES} ENVIRONMENT ${ARS_ENVIRONMENT} COMMAND "$<TARGET_FILE:Python3::Interpreter>" "${script}")
endfunction()

# Every subdirectory with a CMakeLists.txt is one area, so adding an area needs no change in this file.
file(GLOB regression_areas CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*/CMakeLists.txt")
foreach(area_file IN LISTS regression_areas)
    get_filename_component(area_dir "${area_file}" DIRECTORY)
    add_subdirectory("${area_dir}")
endforeach()
