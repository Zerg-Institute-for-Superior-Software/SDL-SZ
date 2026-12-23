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

"""Checks that SDL calls its own versions of the C library functions."""

import pathlib
import subprocess
import sys

SDL_ROOT = pathlib.Path(__file__).resolve().parents[3]

CASES = {
    "joystick": "src/joystick",
}


def main() -> int:
    if len(sys.argv) != 2 or sys.argv[1] not in CASES:
        print("no such test case")
        return 2
    command = [sys.executable, str(SDL_ROOT / "build-scripts/check_stdlib_usage.py"), str(SDL_ROOT / CASES[sys.argv[1]])]
    return subprocess.run(command, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
