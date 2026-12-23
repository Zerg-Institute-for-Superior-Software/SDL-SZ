#!/usr/bin/env python3
#
# Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>
#
# This software is provided 'as-is', without any express or implied
# warranty.  In no event will the authors be held liable for any damages
# arising from the use of this software.
#
# Permission is granted to anyone to use this software for any purpose,
# including commercial applications, and to alter it and redistribute it
# freely.

"""Tests cmake/SDL3Config.cmake.in with a project that uses the installed package."""

import os
import pathlib
import re
import subprocess
import sys
import tempfile

TEMPLATE = pathlib.Path(__file__).resolve().parents[3] / "cmake/SDL3Config.cmake.in"

FRAMEWORK_CONSUMER = """\
cmake_minimum_required(VERSION 3.16)
project(framework_consumer LANGUAGES NONE)

# Install the framework like SDL's CMakeLists.txt, with stubs in the place of the exported targets
include(CMakePackageConfigHelpers)
set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_BINARY_DIR}/prefix")
set(SDL_FRAMEWORK ON)
set(SDL_LINKER_LANGUAGE_CXX FALSE)
set(SDL_FIND_PKG_CONFIG_COMMANDS "${FIND_STATIC_DEPENDENCIES}")
set(SDL3_DIR "${CMAKE_INSTALL_PREFIX}/SDL3.framework/Resources/CMake")
configure_package_config_file("${TEMPLATE}" "${SDL3_DIR}/SDL3Config.cmake"
  NO_SET_AND_CHECK_MACRO
  PATH_VARS CMAKE_INSTALL_PREFIX
  INSTALL_DESTINATION "SDL3.framework/Resources/CMake"
)
file(WRITE "${SDL3_DIR}/SDL3headersTargets.cmake" "add_library(SDL3::Headers INTERFACE IMPORTED)")
file(WRITE "${SDL3_DIR}/SDL3sharedTargets.cmake" "add_library(SDL3::SDL3-shared SHARED IMPORTED)")
set(SDL3-static_DIR "${CMAKE_INSTALL_PREFIX}/static")
if(HAVE_STATIC_LIBRARY)
  file(WRITE "${SDL3-static_DIR}/SDL3-staticConfig.cmake" "add_library(SDL3::SDL3-static STATIC IMPORTED)")
endif()

find_package(SDL3 CONFIG COMPONENTS ${COMPONENT})
foreach(variable IN ITEMS SDL3_FOUND SDL3_${COMPONENT}_FOUND)
  if(${variable})
    message(STATUS "${variable}: found")
  else()
    message(STATUS "${variable}: missing")
  endif()
endforeach()
"""

failures = 0


def check_equal(what: str, actual, expected) -> None:
    global failures
    if actual != expected:
        failures += 1
        print(f"check failed: {what} is {actual!r}, expected {expected!r}")


def framework_components(tmp: pathlib.Path) -> None:
    """A component of the framework is only found if its library is there."""
    (tmp / "CMakeLists.txt").write_text(FRAMEWORK_CONSUMER)

    def find(component: str, *defines: str) -> list[str]:
        build_dir = tempfile.mkdtemp(dir=tmp)
        command = [os.environ["REGRESSION_CMAKE"], "-S", str(tmp), "-B", build_dir, "-G", os.environ["REGRESSION_GENERATOR"]]
        command += [f"-DCMAKE_MAKE_PROGRAM={os.environ['REGRESSION_MAKE_PROGRAM']}", f"-DTEMPLATE={TEMPLATE.as_posix()}"]
        command += [f"-DCOMPONENT={component}"] + [f"-D{define}" for define in defines]
        process = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        print(process.stdout)
        return [f"exit code {process.returncode}"] + re.findall(r"^-- SDL3_\S*FOUND: (\w+)$", process.stdout, flags=re.M)

    found = ["exit code 0", "found", "found"]
    missing = ["exit code 0", "missing", "missing"]
    check_equal("result for the shared library", find("SDL3-shared"), found)
    check_equal("result for a missing static library", find("SDL3-static"), missing)
    check_equal("result for the static library", find("SDL3-static", "HAVE_STATIC_LIBRARY=ON"), found)
    check_equal("result for the static library with a missing dependency",
                find("SDL3-static", "HAVE_STATIC_LIBRARY=ON", "FIND_STATIC_DEPENDENCIES=set(SDL3_SDL3-static_FOUND OFF)"), missing)


CASES = {
    "framework_components": framework_components,
}


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        CASES[sys.argv[-1]](pathlib.Path(tmp))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
