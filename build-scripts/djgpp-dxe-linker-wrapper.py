#!/usr/bin/env python3

import argparse
import os
import subprocess
import sys


def parse_wrapper_args(args):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--library-paths", nargs="*", default=[], help="Additional DJGPP library paths")
    parser.add_argument("--dxe3gen", default="dxe3gen", help="Path of dxe3gen")
    parser.add_argument("--import-library", help="Import library name")
    return parser.parse_args(args)


def parse_linker_args(args):
    unknown_args = []
    output = None
    i = 1  # args[0] is the original compiler/linker driver executable
    while i < len(args):
        arg = args[i]
        if arg in ("-fPIC", "-shared"):
            consumed = 1
        elif arg.startswith("-Wl,"):
            wl_args = [part for part in arg[4:].split(",") if part]
            unknown_args.extend(wl_args)
            consumed = 1
        elif arg.startswith("-I"):
            consumed = 2 if (arg == "-I" and i + 1 < len(args)) else 1
        elif arg == "-o":
            if i + 1 >= len(args):
                print('Missing argument after "-o"', file=sys.stderr)
                return None, unknown_args
            output = args[i + 1]
            consumed = 2
        elif arg.startswith("-D"):
            consumed = 2 if (arg == "-D" and i + 1 < len(args)) else 1
        elif arg.startswith("-O"):
            consumed = 1
        else:
            unknown_args.append(arg)
            consumed = 1
        i += consumed
    if not output:
        print('Missing "-o" argument', file=sys.stderr)
    return output, unknown_args


def build_dxe3gen_command(argv):
    try:
        pos_double_dash = argv.index("--")
        wrapper_raw = argv[1:pos_double_dash]
        original_args = argv[pos_double_dash + 1:]
    except ValueError:
        wrapper_raw = []
        original_args = argv[1:]

    wrapper_args = parse_wrapper_args(wrapper_raw)
    output_path, original_linker_args = parse_linker_args(original_args)
    if not output_path:
        return None

    dxe3gen_command = [
        wrapper_args.dxe3gen,
        "-o", output_path,
        "-U",
    ]
    if wrapper_args.import_library:
        dxe3gen_command.extend(["-Y", wrapper_args.import_library])
    for libpath in (wrapper_args.library_paths or []):
        if libpath:
            dxe3gen_command.append("-L" + libpath)
    dxe3gen_command.extend(original_linker_args)
    if "-nostdlib" not in original_linker_args and "-nodefaultlibs" not in original_linker_args:
        dxe3gen_command.append("-lgcc")
    return dxe3gen_command


def main(argv=None):
    if argv is None:
        argv = sys.argv
    dxe3gen_command = build_dxe3gen_command(argv)
    if not dxe3gen_command:
        return 2

    env = os.environ.copy()
    env["DXE_LD_LIBRARY_PATH"] = "dontcare"
    env["DJDIR"] = "dontcare"

    process_result = subprocess.run(dxe3gen_command, env=env)
    return process_result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
