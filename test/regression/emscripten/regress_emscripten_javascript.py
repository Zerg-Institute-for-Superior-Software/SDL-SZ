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

"""Runs the JavaScript code of SDL's Emscripten sources in Node.js, against a small fake of a web page.

The C preprocessor turns the code into strings, just like in a real build. The test cases
are in regress_emscripten_javascript.js.
"""

import json
import os
import pathlib
import re
import shlex
import subprocess
import sys

THIS_DIR = pathlib.Path(__file__).resolve().parent
SOURCE_DIR = THIS_DIR.parents[2]

SOURCES = {
    "src/SDL.c": [],
    "src/audio/dummy/SDL_dummyaudio.c": [],
    "src/audio/emscripten/SDL_emscriptenaudio.c": ["-DSDL_AUDIO_DRIVER_EMSCRIPTEN=1"],
    "src/dialog/emscripten/SDL_emscriptendialog.c": [],
    "src/hidapi/emscripten/hid.c": [],
    "src/main/emscripten/SDL_sysmain_runapp.c": ['-DSDL_EMSCRIPTEN_PERSISTENT_PATH_STRING="/saves"'],
    "src/video/emscripten/SDL_emscriptenevents.c": ["-DSDL_VIDEO_DRIVER_EMSCRIPTEN=1"],
    "src/video/emscripten/SDL_emscriptenmouse.c": ["-DSDL_VIDEO_DRIVER_EMSCRIPTEN=1"],
    "src/video/emscripten/SDL_emscriptenclipboard.c": ["-DSDL_VIDEO_DRIVER_EMSCRIPTEN=1"],
}

RE_CODE = re.compile(r'fake_em_asm\(("(?:[^"\\]|\\.)*")')
RE_FUNCTION = re.compile(r"^\w[^;{}()]*\b(\w+)\([^;{}]*\)\s*\{", re.MULTILINE)


def preprocess(source: str, defines: list) -> str:
    include_dirs = [str(THIS_DIR / "include")] + os.environ["REGRESSION_INCLUDE_DIRS"].split(":")
    command = [os.environ["REGRESSION_CC"]]
    command += shlex.split(os.environ["REGRESSION_CFLAGS"])
    command += ["-E", "-P", "-w", "-DSDL_PLATFORM_EMSCRIPTEN=1"] + defines
    command += [f"-I{include_dir}" for include_dir in include_dirs]
    command += [str(SOURCE_DIR / source)]
    return subprocess.run(command, check=True, stdout=subprocess.PIPE, encoding="utf-8").stdout


def split_arguments(text: str) -> list:
    """Splits the text after the first argument of a call, up to the closing parenthesis."""
    arguments = [""]
    depth = 0
    for c in text:
        if c == ")" and depth == 0:
            break
        depth += (c in "([{") - (c in ")]}")
        if c == "," and depth == 0:
            arguments.append("")
        else:
            arguments[-1] += c
    return [argument.strip() for argument in arguments[1:]]


def find_javascript(text: str) -> list:
    """Returns the function, the code and the C arguments of each block of JavaScript."""
    functions = [(m.start(), m.group(1)) for m in RE_FUNCTION.finditer(text)]
    return [
        {
            "function": [name for start, name in functions if start < m.start()][-1],
            "code": json.loads(m.group(1)),
            "arguments": split_arguments(text[m.end():]),
        }
        for m in RE_CODE.finditer(text)
    ]


def main() -> int:
    nodejs = os.environ.get("REGRESSION_NODEJS")
    if not nodejs:
        print("skipped: Node.js was not found")
        return 77

    blocks = {
        platform: [
            block
            for source, defines in SOURCES.items()
            for block in find_javascript(preprocess(source, defines + [f"-D__{platform}__=1"]))
        ]
        for platform in ("wasm32", "wasm64")
    }
    script = f"const BLOCKS = {json.dumps(blocks)};\n"
    script += (THIS_DIR / "regress_emscripten_javascript.js").read_text(encoding="utf-8")
    script += f"runCase({json.dumps(sys.argv[-1])});\n"
    return subprocess.run([nodejs, "-"], check=False, input=script, encoding="utf-8").returncode


if __name__ == "__main__":
    sys.exit(main())
