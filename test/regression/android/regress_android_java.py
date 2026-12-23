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

"""Runs SDL's Java code for game controllers on the host, with small stand-ins for the Android classes.

This needs a JDK. The cases are in java/HIDRegression.java.
"""

import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

THIS_DIR = pathlib.Path(__file__).resolve().parent
SOURCE_DIR = THIS_DIR.parents[2]
APP_DIR = SOURCE_DIR / "android-project/app/src/main/java/org/libsdl/app"
APP_SOURCES = (
    "HIDDevice.java",
    "HIDDeviceBLESteamController.java",
    "HIDDeviceManager.java",
    "HIDDeviceUSB.java",
)

EXIT_SKIP = 77


def find_jdk():
    """Returns the paths of javac and java, or None"""
    bin_dirs = []
    if "JAVA_HOME" in os.environ:
        bin_dirs.append(pathlib.Path(os.environ["JAVA_HOME"], "bin"))
    javac = shutil.which("javac")
    if javac:
        bin_dirs.append(pathlib.Path(javac).parent)
    # The JDK of the host can be used in WSL
    bin_dirs += sorted(pathlib.Path("/mnt/c/Program Files/Java").glob("jdk*/bin"), reverse=True)

    for bin_dir in bin_dirs:
        for suffix in ("", ".exe"):
            javac, java = (bin_dir / f"{name}{suffix}" for name in ("javac", "java"))
            try:
                if java.is_file() and subprocess.run([javac, "-version"], check=False).returncode == 0:
                    return javac, java
            except OSError:
                pass
    return None


def split_stubs(text):
    """Yields the name and the text of each source file in android_stubs.java.in"""
    for part in re.split(r"^(?=package )", text, flags=re.MULTILINE)[1:]:
        package = re.match(r"package ([\w.]+);", part).group(1)
        name = re.search(r"^(?:public )?(?:abstract )?(?:class|interface) (\w+)", part, re.MULTILINE).group(1)
        yield f"{package.replace('.', '/')}/{name}.java", part


def replace_native_method(match):
    """Lets a native method call HIDRegression.onNativeCall()"""
    name, parameters = match.groups()
    arguments = "".join(", " + parameter.split()[-1] for parameter in parameters.split(",") if parameter)
    return f'void {name}({parameters}) {{ HIDRegression.onNativeCall("{name}"{arguments}); }}'


def main() -> int:
    jdk = find_jdk()
    if not jdk:
        print("There is no JDK")
        return EXIT_SKIP
    javac, java = jdk

    def java_path(path):
        if javac.suffix == ".exe" and os.name != "nt":
            return subprocess.check_output(["wslpath", "-w", path], text=True).rstrip("\n")
        return str(path)

    with tempfile.TemporaryDirectory() as temp_dir:
        source_dir = pathlib.Path(temp_dir, "src")
        class_dir = pathlib.Path(temp_dir, "classes")
        class_dir.mkdir()

        sources = dict(split_stubs((THIS_DIR / "java/android_stubs.java.in").read_text(encoding="utf-8")))
        sources["org/libsdl/app/HIDRegression.java"] = (THIS_DIR / "java/HIDRegression.java").read_text(encoding="utf-8")
        for name in APP_SOURCES:
            text = (APP_DIR / name).read_text(encoding="utf-8")
            sources[f"org/libsdl/app/{name}"] = re.sub(r"\bnative void (\w+)\(([^)]*)\);", replace_native_method, text)
        for name, text in sources.items():
            path = source_dir / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")

        command = [javac, "-encoding", "UTF-8", "-nowarn", "-Xlint:-options", "-d", java_path(class_dir), "-sourcepath", java_path(source_dir)]
        command.append(java_path(source_dir / "org/libsdl/app/HIDRegression.java"))
        if subprocess.run(command, check=False).returncode != 0:
            return 1
        command = [java, "-cp", java_path(class_dir), "org.libsdl.app.HIDRegression", sys.argv[-1]]
        return 0 if subprocess.run(command, check=False).returncode == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
