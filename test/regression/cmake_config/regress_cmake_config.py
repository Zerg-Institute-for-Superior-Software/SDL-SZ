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


def soname_resolution(tmp: pathlib.Path) -> None:
    """Verify library_soname_from_path / FindLibraryAndSONAME edge cases across platforms."""
    cmake_dir = pathlib.Path(__file__).resolve().parents[3] / "cmake"
    dummy_static = tmp / "libdummy_soname_test.a"
    dummy_static.write_text("!<arch>\n", encoding="utf-8")
    dummy_script = tmp / "libdummy_script.so"
    dummy_script.write_text("/* GNU ld script */\nGROUP ( /lib/libc.so.6 )\n", encoding="utf-8")

    script = tmp / "test_soname.cmake"
    script.write_text(
        f"""\
cmake_minimum_required(VERSION 3.16)
set(CMAKE_MODULE_PATH "{cmake_dir.as_posix()}")
include(CheckIncludeFile)
include(CheckCSourceCompiles)
include(CheckCXXSourceCompiles)
include(CheckSymbolExists)
include(CMakePushCheckState)
include("{cmake_dir.as_posix()}/macros.cmake")
include("{cmake_dir.as_posix()}/sdlchecks.cmake")

if(WIN32)
  # Non-import static archive must not trigger FATAL_ERROR
  library_soname_from_path(OUT_WIN_STATIC "{dummy_static.as_posix()}")
  if(OUT_WIN_STATIC)
    message(FATAL_ERROR "Expected NOTFOUND for Windows non-import archive, got: '${{OUT_WIN_STATIC}}'")
  endif()
  if(NOT OUT_WIN_STATIC STREQUAL "OUT_WIN_STATIC-NOTFOUND")
    message(FATAL_ERROR "Expected OUT_WIN_STATIC-NOTFOUND, got: '${{OUT_WIN_STATIC}}'")
  endif()
else()
  set(CMAKE_SHARED_LIBRARY_SUFFIX ".so")
  set(CMAKE_STATIC_LIBRARY_SUFFIX ".a")

  # Static archive must return NOTFOUND (never libdummy_soname_test.a)
  library_soname_from_path(OUT_STATIC "{dummy_static.as_posix()}")
  if(OUT_STATIC OR NOT OUT_STATIC STREQUAL "OUT_STATIC-NOTFOUND")
    message(FATAL_ERROR "Expected OUT_STATIC-NOTFOUND for .a archive, got: '${{OUT_STATIC}}'")
  endif()

  # GNU ld script must return NOTFOUND with zero stderr
  if(UNIX AND NOT APPLE)
    elf_read_soname(OUT_SCRIPT "{dummy_script.as_posix()}")
    if(OUT_SCRIPT)
      message(FATAL_ERROR "Expected NOTFOUND for ld script, got: '${{OUT_SCRIPT}}'")
    endif()
    # Verify '+' characters in SONAMEs (e.g. libstdc++.so.6) if present on host
    foreach(cand "/lib/x86_64-linux-gnu/libstdc++.so.6" "/usr/lib/libstdc++.so.6" "/usr/lib64/libstdc++.so.6")
      if(EXISTS "${{cand}}")
        elf_read_soname(OUT_CPP "${{cand}}")
        if(NOT OUT_CPP STREQUAL "libstdc++.so.6")
          message(FATAL_ERROR "Expected libstdc++.so.6 for ${{cand}}, got: '${{OUT_CPP}}'")
        endif()
        break()
      endif()
    endforeach()
  endif()

  # FindLibraryAndSONAME on static archive must not leak 'soname' into parent scope
  unset(soname)
  FindLibraryAndSONAME("dummy_soname_test" LIBDIRS "{tmp.as_posix()}")
  if(DEFINED soname)
    message(FATAL_ERROR "FindLibraryAndSONAME leaked 'soname'='${{soname}}' into parent scope!")
  endif()
  if(DUMMY_SONAME_TEST_SHARED)
    message(FATAL_ERROR "Expected DUMMY_SONAME_TEST_SHARED=FALSE")
  endif()
  if(NOT DUMMY_SONAME_TEST_LIB_SONAME STREQUAL "DUMMY_SONAME_TEST_LIB_SONAME-NOTFOUND")
    message(FATAL_ERROR "Unexpected DUMMY_SONAME_TEST_LIB_SONAME='${{DUMMY_SONAME_TEST_LIB_SONAME}}'")
  endif()
endif()
message(STATUS "SONAME_RESOLUTION_OK")
""",
        encoding="utf-8",
    )

    proc = subprocess.run(
        [os.environ["REGRESSION_CMAKE"], "-P", str(script)],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=False,
    )
    print(proc.stdout)
    if proc.stderr:
        print(proc.stderr, file=sys.stderr)
    check_equal("cmake -P exit code", proc.returncode, 0)
    check_equal("cmake -P stderr empty", proc.stderr.strip(), "")
    check_equal("SONAME_RESOLUTION_OK present", "SONAME_RESOLUTION_OK" in proc.stdout, True)


def shared_library_availability(tmp: pathlib.Path) -> None:
    """Verify TARGET_SUPPORTS_SHARED_LIBS detection preserves static-only cross-toolchain overrides."""
    top_cmake = (pathlib.Path(__file__).resolve().parents[3] / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(
        r"(get_cmake_property\(SDL_SHARED_AVAILABLE TARGET_SUPPORTS_SHARED_LIBS\).*?if\(VITA OR PSP OR PS2 OR N3DS OR RISCOS OR NGAGE\)\r?\n\s*set\(SDL_SHARED_AVAILABLE OFF\)\r?\nendif\(\))",
        top_cmake,
        re.S,
    )
    check_equal("CMakeLists.txt contains TARGET_SUPPORTS_SHARED_LIBS block", m is not None, True)
    if not m:
        return
    snippet = m.group(1)

    def run_case(name: str, setup_cmake: str, expected_shared: bool) -> None:
        script = tmp / f"test_shared_{name}.cmake"
        script.write_text(
            f"""\
cmake_minimum_required(VERSION 3.16)
{setup_cmake}
{snippet}
if(SDL_SHARED_AVAILABLE)
  message(STATUS "SHARED_RESULT: ON")
else()
  message(STATUS "SHARED_RESULT: OFF")
endif()
""",
            encoding="utf-8",
        )
        proc = subprocess.run(
            [os.environ["REGRESSION_CMAKE"], "-P", str(script)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            check=False,
        )
        print(f"[{name}]\n{proc.stdout}")
        if proc.stderr:
            print(proc.stderr, file=sys.stderr)
        check_equal(f"{name} exit code", proc.returncode, 0)
        want = "SHARED_RESULT: ON" if expected_shared else "SHARED_RESULT: OFF"
        check_equal(f"{name} expected {want}", want in proc.stdout, True)

    run_case("prop_true", "set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS TRUE)", True)
    run_case("prop_false", "set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS FALSE)", False)
    run_case("prop_unset", "", True)
    run_case("override_emscripten", "set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS TRUE)\nset(EMSCRIPTEN ON)", False)
    run_case("override_n3ds", "set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS TRUE)\nset(N3DS ON)", False)
    run_case("override_riscos", "set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS TRUE)\nset(RISCOS ON)", False)


def msvc_flag_idempotency(tmp: pathlib.Path) -> None:
    """Verify sdl_normalize_msvc_flags is idempotent across repeated CMake configures with delayed CXX."""
    top_cmake = (pathlib.Path(__file__).resolve().parents[3] / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"(macro\(sdl_normalize_msvc_flags LANG\).*?endmacro\(\))", top_cmake, re.S)
    check_equal("CMakeLists.txt contains sdl_normalize_msvc_flags macro", m is not None, True)
    if not m:
        return
    macro_def = m.group(1)
    check_equal("CMakeLists.txt calls sdl_normalize_msvc_flags(C)", "sdl_normalize_msvc_flags(C)" in top_cmake, True)
    check_equal("CMakeLists.txt calls sdl_normalize_msvc_flags(CXX) after CXX load", "sdl_normalize_msvc_flags(CXX)" in top_cmake, True)

    proj = tmp / "idempotent_proj"
    proj.mkdir()
    (proj / "CMakeLists.txt").write_text(
        f"""\
cmake_minimum_required(VERSION 3.16)
project(idempotent_proj LANGUAGES NONE)
set(MSVC TRUE)
set(MSVC_CLANG TRUE)
set(SDL_LIBC OFF)
set(CMAKE_C_FLAGS "/DWIN32 /W4 /RTC1" CACHE STRING "C flags")
set(CMAKE_C_FLAGS_DEBUG "/Zi /Ob0 /Od /RTC1" CACHE STRING "C debug flags")
{macro_def}
sdl_normalize_msvc_flags(C)
# Simulate delayed enable_language(CXX) populating cache after C normalization
set(CMAKE_CXX_FLAGS "/DWIN32 /W4 /RTC1" CACHE STRING "CXX flags")
set(CMAKE_CXX_FLAGS_DEBUG "/Zi /Ob0 /Od /RTCsu" CACHE STRING "CXX debug flags")
set(CMAKE_CXX_COMPILER_LOADED TRUE)
sdl_normalize_msvc_flags(CXX)
message(STATUS "OUT_C=${{CMAKE_C_FLAGS}}")
message(STATUS "OUT_CD=${{CMAKE_C_FLAGS_DEBUG}}")
message(STATUS "OUT_CXX=${{CMAKE_CXX_FLAGS}}")
message(STATUS "OUT_CXXD=${{CMAKE_CXX_FLAGS_DEBUG}}")
message(STATUS "OUT_RTC=${{CMAKE_MSVC_RUNTIME_CHECKS}}")
""",
        encoding="utf-8",
    )

    build_dir = tmp / "idempotent_build"
    outputs = []
    for run_idx in range(2):
        proc = subprocess.run(
            [os.environ["REGRESSION_CMAKE"], "-S", str(proj), "-B", str(build_dir), "-G", os.environ["REGRESSION_GENERATOR"]],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            check=False,
        )
        print(f"[pass {run_idx + 1}]\n{proc.stdout}")
        check_equal(f"pass {run_idx + 1} exit code", proc.returncode, 0)
        vals = dict(re.findall(r"^-- (OUT_\w+)=(.*)$", proc.stdout, flags=re.M))
        outputs.append(vals)

    check_equal("pass 1 vs pass 2 flags identical", outputs[0], outputs[1])
    check_equal("OUT_C stripped /RTC1 and mapped /W4->/W3", outputs[0].get("OUT_C"), "/DWIN32 /W3")
    check_equal("OUT_CD stripped /RTC1", outputs[0].get("OUT_CD"), "/Zi /Ob0 /Od")
    check_equal("OUT_CXX stripped /RTC1 and mapped /W4->/W3", outputs[0].get("OUT_CXX"), "/DWIN32 /W3")
    check_equal("OUT_CXXD stripped /RTCsu", outputs[0].get("OUT_CXXD"), "/Zi /Ob0 /Od")
    check_equal("OUT_RTC cleared", outputs[0].get("OUT_RTC"), "")


def omnios_x11_and_gameinput_checks(tmp: pathlib.Path) -> None:
    """Verify OmniOS /opt/local/include X11 discovery and GameInput header compilation probe."""
    root = pathlib.Path(__file__).resolve().parents[3]
    sdlchecks = (root / "cmake/sdlchecks.cmake").read_text(encoding="utf-8")
    top_cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")

    check_equal("sdlchecks includes /opt/local/include for OmniOS pkgsrc", "/opt/local/include" in sdlchecks, True)
    check_equal("sdlchecks includes HAVE_XGENERICEVENT_HEADER fallback", "HAVE_XGENERICEVENT_HEADER" in sdlchecks, True)
    check_equal("CMakeLists probes gameinput.h via check_cxx_source_compiles", "HAVE_GAMEINPUT_H" in top_cmake and "#include <gameinput.h>" in top_cmake, True)
    check_equal("CMakeLists does not unconditionally force HAVE_GAMEINPUT_H", "set(HAVE_GAMEINPUT_H 1)" not in top_cmake, True)


CASES = {
    "framework_components": framework_components,
    "soname_resolution": soname_resolution,
    "shared_library_availability": shared_library_availability,
    "msvc_flag_idempotency": msvc_flag_idempotency,
    "omnios_x11_and_gameinput_checks": omnios_x11_and_gameinput_checks,
}


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        CASES[sys.argv[-1]](pathlib.Path(tmp))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
