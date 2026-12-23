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


CASES = {
    "gdk_requested_ref": gdk_requested_ref,
    "stdlib_usage_in_any_path": stdlib_usage_in_any_path,
}


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        CASES[sys.argv[-1]](pathlib.Path(tmp))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
