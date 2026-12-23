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

import pathlib
import subprocess
import sys
import tempfile

BUILD_SCRIPTS_DIR = pathlib.Path(__file__).resolve().parents[3] / "build-scripts"

failures = 0


def check_equal(what: str, actual, expected) -> None:
    global failures
    if actual != expected:
        failures += 1
        print(f"check failed: {what} is {actual!r}, expected {expected!r}")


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


CASES = {
    "stdlib_usage_in_any_path": stdlib_usage_in_any_path,
}


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        CASES[sys.argv[-1]](pathlib.Path(tmp))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
