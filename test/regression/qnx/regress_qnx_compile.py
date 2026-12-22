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

"""Compiles QNX code of SDL on the host, against the fake QNX headers.

This is a script because the test should fail, and not the build, if the code doesn't compile.
"""

import os
import pathlib
import shlex
import subprocess
import sys

THIS_DIR = pathlib.Path(__file__).resolve().parent
SOURCE_DIR = THIS_DIR.parents[2]

CASES = {
    "audio": ("SDL_AUDIO_DRIVER_QNX", "src/audio/qnx/SDL_qsa_audio.c"),
}


def main() -> int:
    driver, source = CASES[sys.argv[-1]]
    include_dirs = [str(THIS_DIR / "include")] + os.environ["REGRESSION_INCLUDE_DIRS"].split(":")
    command = [os.environ["REGRESSION_CC"]]
    command += shlex.split(os.environ["REGRESSION_CFLAGS"])
    command += ["-fsyntax-only", f"-D{driver}=1"]
    command += [f"-I{include_dir}" for include_dir in include_dirs]
    command += [str(SOURCE_DIR / source)]
    print(shlex.join(command), flush=True)
    return 0 if subprocess.run(command, check=False).returncode == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
