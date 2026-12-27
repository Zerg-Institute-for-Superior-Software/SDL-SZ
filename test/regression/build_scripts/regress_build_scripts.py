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

"""Tests the Python scripts in build-scripts/."""

import importlib.util
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest.mock
import zipfile

BUILD_SCRIPTS_DIR = pathlib.Path(__file__).resolve().parents[3] / "build-scripts"

failures = 0


def check_equal(what: str, actual, expected) -> None:
    global failures
    if actual != expected:
        failures += 1
        print(f"check failed: {what} is {actual!r}, expected {expected!r}")


def load_build_script(name: str):
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location(name.replace("-", "_")[:-3], BUILD_SCRIPTS_DIR / name)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def stdlib_usage_in_any_path(tmp: pathlib.Path) -> None:
    """check_stdlib_usage.py must report a violation in any of its paths, not only in the last one."""
    def write_source(path: pathlib.Path, function: str) -> None:
        path.parent.mkdir(exist_ok=True)
        path.write_text(f"void f(void *a, void *b)\n{{\n    {function}(a, b, 1);\n}}\n")

    bad_file = tmp / "bad/bad.c"
    good_file = tmp / "good/good.c"
    write_source(bad_file, "memcpy")
    write_source(good_file, "SDL_memcpy")

    def run(*paths: pathlib.Path) -> tuple[int, bool, str]:
        command = [sys.executable, str(BUILD_SCRIPTS_DIR / "check_stdlib_usage.py")] + [str(p) for p in paths]
        process = subprocess.run(command, stdout=subprocess.PIPE, text=True, check=False)
        return process.returncode, f"{bad_file}:3\n" in process.stdout, process.stdout.splitlines()[-1]

    for good, bad in ((good_file, bad_file), (good_file.parent, bad_file.parent)):
        kind = "file" if bad.is_file() else "directory"
        check_equal(f"result for a good {kind}", run(good), (0, False, "OK"))
        check_equal(f"result for a bad {kind}", run(bad), (1, True, "NOT OK"))
        check_equal(f"result for a good and a bad {kind}", run(good, bad), (1, True, "NOT OK"))
        check_equal(f"result for a bad and a good {kind}", run(bad, good), (1, True, "NOT OK"))


def gdk_requested_ref(tmp: pathlib.Path) -> None:
    """setup-gdk-desktop.py must download and extract the release that --ref-edition asks for."""
    gdk = load_build_script("setup-gdk-desktop.py")
    urls = []
    extracted = []

    def fake_urlretrieve(url: str, filename) -> None:
        urls.append(url)
        with zipfile.ZipFile(filename, "w") as zf:
            zf.writestr("SetupScripts/ExtractXboxOneDKs.ps1", url)

    def fake_check_call(command: list[str]) -> None:
        extracted.append(pathlib.Path(command[1]).read_text())

    def run(*args: str) -> None:
        sys.argv = ["setup-gdk-desktop.py", "--no-user-props", f"--temp-folder={tmp}", f"--gdk-path={tmp / 'gdk'}", f"--vs-folder={tmp / 'vs'}", *args]
        gdk.main()

    def url_of(name: str, version: str) -> str:
        return f"https://github.com/microsoft/GDK/releases/download/{name}-v{version}/GDK_{version}.zip"

    default_url = url_of(*gdk.GIT_REF.rsplit("-v", 1))
    other_url = url_of("October-2025", "2510.0.6194")
    other_release = "--ref-edition=October-2025-v2510.0.6194,251000"

    with unittest.mock.patch("urllib.request.urlretrieve", fake_urlretrieve), unittest.mock.patch("subprocess.check_call", fake_check_call):
        run("--download")
        run("--download", f"--ref-edition={gdk.GIT_REF},{gdk.GDK_EDITION}")
        run("--download", other_release)
        check_equal("list of downloads", urls, [default_url, default_url, other_url])

        # The action extracts in a second run
        run("--extract", other_release)
        run("--extract")
        check_equal("list of extracted archives", extracted, [other_url, default_url])


def release_android_api(tmp: pathlib.Path) -> None:
    """Both a platform number and an extension level must select the right Android SDK."""
    parse = load_build_script("build-release.py").AndroidApiVersion.parse
    for value, name, levels in (("34", "android-34", (34,)), ("34.2", "android-34-ext-2", (34, 2))):
        api = parse(value)
        check_equal("SDK directory", api.name, name)
        check_equal("numeric API levels", api.ints, levels)
    for value in ("", "34.", "34.x", "34.2.1"):
        try:
            parse(value)
        except ValueError:
            continue
        raise AssertionError(f"Accepted invalid Android API {value!r}")


def release_library_paths(tmp: pathlib.Path) -> None:
    """build-release.py must add the library directories of the dependencies to LIB for MSBuild."""
    build_release = load_build_script("build-release.py")
    vsdevcmd = tmp / "Common7/Tools/vsdevcmd.bat"
    msbuild = tmp / "MSBuild.exe"
    for tool in (vsdevcmd, msbuild):
        tool.parent.mkdir(parents=True, exist_ok=True)
        tool.touch()

    class FakeExecuter(build_release.Executer):
        def check_output(self, cmd, **kwargs) -> str:
            return f"{msbuild if '-find' in cmd else tmp}\n"

        def run(self, cmd, **kwargs) -> None:
            self.script = pathlib.Path(cmd[-1].removeprefix("CALL ")).read_text()

    def environment(include_paths: list[str], lib_paths: list[str]) -> dict[str, str]:
        executer = FakeExecuter(tmp)
        config = build_release.VsArchPlatformConfig(arch="x64", platform="x64", configuration="Release")
        build_release.VisualStudio(executer).build(config, [pathlib.Path("SDL.sln")], include_paths, lib_paths)
        return dict(re.findall(r" && set (\w+)=(.*?)(?= && )", executer.script))

    with unittest.mock.patch("tempfile.tempdir", str(tmp)):
        check_equal("environment without dependencies", environment([], []),
                    {"INCLUDE": "%INCLUDE%", "LIB": "%LIB%"})
        check_equal("environment with one dependency", environment(["C:/a/include"], ["C:/a/lib"]),
                    {"INCLUDE": "C:/a/include;%INCLUDE%", "LIB": "C:/a/lib;%LIB%"})
        check_equal("environment with two dependencies", environment(["C:/a/include", "C:/b/include"], ["C:/a/lib", "C:/b/lib"]),
                    {"INCLUDE": "C:/a/include;C:/b/include;%INCLUDE%", "LIB": "C:/a/lib;C:/b/lib;%LIB%"})


def djgpp_dxe_linker_wrapper(tmp: pathlib.Path) -> None:
    """djgpp-dxe-linker-wrapper.py must safely parse -Wl, flags, missing --/-o, omitted library paths, and -nostdlib."""
    wrapper = load_build_script("djgpp-dxe-linker-wrapper.py")

    # -Wl, as the first linker flag must advance the loop and split flags without UnboundLocalError or skipping args
    cmd = wrapper.build_dxe3gen_command([
        "djgpp-dxe-linker-wrapper.py",
        "--dxe3gen=/usr/bin/dxe3gen",
        "--import-library", "libSDL3.dxe.a",
        "--library-paths", "/djgpp/lib", "/djgpp/i586/lib",
        "--",
        "i586-pc-msdosdjgpp-gcc",
        "-Wl,--whole-archive,-z,now",
        "-shared", "-fPIC", "-O2",
        "-I", "/include/dir", "-I/other/inc",
        "-D", "FOO=1", "-DBAR=2",
        "-o", "SDL3.dxe",
        "a.o", "b.o",
    ])
    check_equal("full dxe3gen command", cmd, [
        "/usr/bin/dxe3gen",
        "-o", "SDL3.dxe",
        "-U",
        "-Y", "libSDL3.dxe.a",
        "-L/djgpp/lib",
        "-L/djgpp/i586/lib",
        "--whole-archive", "-z", "now",
        "a.o", "b.o",
        "-lgcc",
    ])

    # Omitting -- and --library-paths must not raise ValueError or TypeError
    cmd_no_sep = wrapper.build_dxe3gen_command([
        "djgpp-dxe-linker-wrapper.py",
        "gcc",
        "-o", "out.dxe",
        "foo.o",
    ])
    check_equal("command without -- separator", cmd_no_sep, [
        "dxe3gen", "-o", "out.dxe", "-U", "foo.o", "-lgcc",
    ])

    # -nostdlib and -nodefaultlibs must suppress appending -lgcc
    cmd_nostdlib = wrapper.build_dxe3gen_command([
        "djgpp-dxe-linker-wrapper.py", "--",
        "gcc", "-nostdlib", "-o", "out.dxe", "foo.o",
    ])
    check_equal("command with -nostdlib", cmd_nostdlib, [
        "dxe3gen", "-o", "out.dxe", "-U", "-nostdlib", "foo.o",
    ])

    # Missing -o or dangling -o must fail cleanly with return code 2 instead of crashing subprocess.run
    check_equal("missing -o returns None", wrapper.build_dxe3gen_command([
        "djgpp-dxe-linker-wrapper.py", "--", "gcc", "foo.o",
    ]), None)
    check_equal("dangling -o returns None", wrapper.build_dxe3gen_command([
        "djgpp-dxe-linker-wrapper.py", "--", "gcc", "foo.o", "-o",
    ]), None)
    check_equal("missing -o main rc", wrapper.main([
        "djgpp-dxe-linker-wrapper.py", "--", "gcc", "foo.o",
    ]), 2)


CASES = {
    "djgpp_dxe_linker_wrapper": djgpp_dxe_linker_wrapper,
    "gdk_requested_ref": gdk_requested_ref,
    "release_android_api": release_android_api,
    "release_library_paths": release_library_paths,
    "stdlib_usage_in_any_path": stdlib_usage_in_any_path,
}


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        CASES[sys.argv[-1]](pathlib.Path(tmp))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
