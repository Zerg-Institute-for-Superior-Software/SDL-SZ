#!/usr/bin/env python3
#
#  Simple DirectMedia Layer
#  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>
#
#  This software is provided 'as-is', without any express or implied
#  warranty.  In no event will the authors be held liable for any damages
#  arising from the use of this software.
#
#  Permission is granted to anyone to use this software for any purpose,
#  including commercial applications, and to alter it and redistribute it
#  freely, subject to the following restrictions:
#
#  1. The origin of this software must not be misrepresented; you must not
#     claim that you wrote the original software. If you use this software
#     in a product, an acknowledgment in the product documentation would be
#     appreciated but is not required.
#  2. Altered source versions must be plainly marked as such, and must not
#     misrepresented as being the original software.
#  3. This notice may not be removed or altered from any source distribution.
#
"""Single-source-of-truth SDL-SZ API metadata & multi-language bindings generator.

Parses public headers under include/SDL3/ (including SDL_NODISCARD annotations,
opaque handles, enums, structs, and SDL-SZ native extensions) and emits:
  - bindings/api_manifest.json
  - bindings/cpp23/sdl_sz.hpp
  - bindings/cpp23/sdl.sz.cppm
  - bindings/rust/sdl-sz-sys/Cargo.toml & src/lib.rs
  - bindings/rust/sdl-sz/Cargo.toml & src/lib.rs
  - bindings/zig/sdl_sz.zig

Use `--check` in CI to fail if generated bindings drift from public headers.
"""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple

SDL_ROOT = pathlib.Path(__file__).resolve().parents[1]
INCLUDE_DIR = SDL_ROOT / "include" / "SDL3"
DEFAULT_OUT_DIR = SDL_ROOT / "bindings"

SKIP_HEADERS = {
    "SDL.h",
    "SDL_begin_code.h",
    "SDL_close_code.h",
    "SDL_egl.h",
    "SDL_intrin.h",
    "SDL_main.h",
    "SDL_main_impl.h",
    "SDL_oldnames.h",
    "SDL_opengl.h",
    "SDL_opengl_glext.h",
    "SDL_opengles.h",
    "SDL_opengles2.h",
    "SDL_opengles2_gl2.h",
    "SDL_opengles2_gl2ext.h",
    "SDL_opengles2_gl2platform.h",
    "SDL_opengles2_khrplatform.h",
    "SDL_platform_defines.h",
    "SDL_revision.h",
    "SDL_test.h",
    "SDL_test_assert.h",
    "SDL_test_common.h",
    "SDL_test_compare.h",
    "SDL_test_crc32.h",
    "SDL_test_font.h",
    "SDL_test_fuzzer.h",
    "SDL_test_harness.h",
    "SDL_test_log.h",
    "SDL_test_md5.h",
    "SDL_test_memory.h",
    "SDL_vulkan.h",
}

NATIVE_SZ_HEADERS = {
    "SDL_audiodsp.h",
    "SDL_automation.h",
    "SDL_flightrecorder.h",
    "SDL_gpu_hotreload.h",
    "SDL_gpu_io.h",
    "SDL_gpu_tier2.h",
    "SDL_latency.h",
    "SDL_sandbox.h",
    "SDL_xray.h",
}

NATIVE_SZ_EXTRA_FUNCS = {
    "SDL_HasAVX512BW",
    "SDL_HasAVX512VL",
    "SDL_HasAVX512VBMI",
    "SDL_HasAVX10",
    "SDL_HasARMSME",
    "SDL_HasRISCVRVV",
    "SDL_GetSIMDDispatchBackend",
}

CORE_FFI_FUNCS = {
    "SDL_Init",
    "SDL_Quit",
    "SDL_GetVersion",
    "SDL_GetError",
    "SDL_ClearError",
    "SDL_free",
    "SDL_CreateProperties",
    "SDL_DestroyProperties",
    "SDL_SetStringProperty",
    "SDL_SetNumberProperty",
    "SDL_SetFloatProperty",
    "SDL_SetBooleanProperty",
    "SDL_GetStringProperty",
    "SDL_GetNumberProperty",
    "SDL_GetFloatProperty",
    "SDL_GetBooleanProperty",
    "SDL_CreateWindow",
    "SDL_DestroyWindow",
    "SDL_CreateRenderer",
    "SDL_DestroyRenderer",
    "SDL_CreateSurface",
    "SDL_DestroySurface",
    "SDL_PumpEvents",
    "SDL_CloseStorage",
    "SDL_GetNumLogicalCPUCores",
    "SDL_GetSIMDAlignment",
    "SDL_HasSSE2",
    "SDL_HasSSE41",
    "SDL_HasAVX2",
    "SDL_HasAVX512F",
    "SDL_HasNEON",
    "SDL_HasSVE2",
}

# Verified single-argument C pointer handle destructors for C++23 RAII aliases.
CURATED_RAII_PAIRS: List[Tuple[str, str, str]] = [
    ("UniqueWindow", "SDL_Window", "SDL_DestroyWindow"),
    ("UniqueRenderer", "SDL_Renderer", "SDL_DestroyRenderer"),
    ("UniqueSurface", "SDL_Surface", "SDL_DestroySurface"),
    ("UniqueTexture", "SDL_Texture", "SDL_DestroyTexture"),
    ("UniquePalette", "SDL_Palette", "SDL_DestroyPalette"),
    ("UniqueCursor", "SDL_Cursor", "SDL_DestroyCursor"),
    ("UniqueGPUDevice", "SDL_GPUDevice", "SDL_DestroyGPUDevice"),
    ("UniqueAudioStream", "SDL_AudioStream", "SDL_DestroyAudioStream"),
    ("UniqueAudioDSPNode", "SDL_AudioDSPNode", "SDL_DestroyAudioDSPNode"),
    ("UniqueAudioGraph", "SDL_AudioGraph", "SDL_DestroyAudioGraph"),
    ("UniqueAudioHapticsBinding", "SDL_AudioHapticsBinding", "SDL_UnbindAudioStreamHaptics"),
    ("UniqueGamepad", "SDL_Gamepad", "SDL_CloseGamepad"),
    ("UniqueJoystick", "SDL_Joystick", "SDL_CloseJoystick"),
    ("UniqueHaptic", "SDL_Haptic", "SDL_CloseHaptic"),
    ("UniqueSensor", "SDL_Sensor", "SDL_CloseSensor"),
    ("UniqueCamera", "SDL_Camera", "SDL_CloseCamera"),
    ("UniqueProcess", "SDL_Process", "SDL_DestroyProcess"),
    ("UniqueMutex", "SDL_Mutex", "SDL_DestroyMutex"),
    ("UniqueCondition", "SDL_Condition", "SDL_DestroyCondition"),
    ("UniqueRWLock", "SDL_RWLock", "SDL_DestroyRWLock"),
    ("UniqueSemaphore", "SDL_Semaphore", "SDL_DestroySemaphore"),
    ("UniqueEnvironment", "SDL_Environment", "SDL_DestroyEnvironment"),
    ("UniqueAsyncIOQueue", "SDL_AsyncIOQueue", "SDL_DestroyAsyncIOQueue"),
    ("UniqueTray", "SDL_Tray", "SDL_DestroyTray"),
]


@dataclass
class Param:
    name: str
    c_type: str


@dataclass
class FunctionDecl:
    name: str
    header: str
    return_type: str
    params: List[Param]
    nodiscard: bool
    is_native_sz: bool
    is_variadic: bool = False


@dataclass
class EnumDecl:
    name: str
    header: str
    values: List[Tuple[str, Optional[str]]] = field(default_factory=list)


@dataclass
class StructDecl:
    name: str
    header: str
    opaque: bool


def strip_comments_and_wiki(text: str) -> str:
    # Drop SDL_WIKI_DOCUMENTATION_SECTION blocks
    text = re.sub(
        r"#ifdef\s+SDL_WIKI_DOCUMENTATION_SECTION.*?#endif[^\n]*",
        "",
        text,
        flags=re.S,
    )
    # Remove block comments and line comments
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def clean_ws(s: str) -> str:
    return re.sub(r"\s+", " ", s).strip()


def strip_sal_macros(s: str) -> str:
    # Remove SDL_OUT_BYTECAP(x), SDL_IN_BYTECAP(x), SDL_PRINTF_FORMAT_STRING, etc.
    s = re.sub(r"\bSDL_(?:IN|OUT|INOUT)_[A-Z0-9_]+\s*\([^)]*\)", "", s)
    s = re.sub(r"\bSDL_(?:PRINTF|SCANF)_(?:FORMAT_STRING|VARARG_FUNC(?:B)?)\s*(?:\([^)]*\))?", "", s)
    s = re.sub(r"\bSDL_MALLOC\b|\bSDL_ALLOC_SIZE2?\s*\([^)]*\)|\bSDL_ACQUIRE\w*\s*\([^)]*\)|\bSDL_RELEASE\w*\s*\([^)]*\)", "", s)
    return clean_ws(s)


def split_params(param_str: str) -> Tuple[List[Param], bool]:
    param_str = strip_sal_macros(param_str)
    if not param_str or param_str == "void":
        return [], False

    parts: List[str] = []
    depth = 0
    start = 0
    for idx, ch in enumerate(param_str):
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        elif ch == "," and depth == 0:
            parts.append(param_str[start:idx].strip())
            start = idx + 1
    parts.append(param_str[start:].strip())

    params: List[Param] = []
    variadic = False
    for i, raw in enumerate(parts):
        if raw == "...":
            variadic = True
            continue
        if not raw:
            continue
        # Handle function pointer parameter e.g. void (SDLCALL *cb)(void *)
        if "(*" in raw or "(* " in raw or "SDLCALL *" in raw:
            m_fp = re.search(r"\(\s*(?:SDLCALL\s*)?\*\s*(\w+)\s*\)", raw)
            pname = m_fp.group(1) if m_fp else f"arg{i}"
            params.append(Param(name=pname, c_type=clean_ws(raw)))
            continue
        # Array suffix e.g. const Uint8 map[4]
        arr_suffix = ""
        m_arr = re.search(r"(\[[^\]]*\])$", raw)
        if m_arr:
            arr_suffix = m_arr.group(1)
            raw = raw[: m_arr.start()].strip()
        m = re.match(r"^(.*?)(\b\w+)$", raw)
        if m:
            ctype = clean_ws(m.group(1))
            pname = m.group(2)
            if arr_suffix:
                ctype = f"{ctype} *"
            params.append(Param(name=pname, c_type=ctype))
        else:
            params.append(Param(name=f"arg{i}", c_type=clean_ws(raw)))
    return params, variadic


FUNC_RE = re.compile(
    r"(?P<nodiscard>\bSDL_NODISCARD\b\s*)?"
    r"extern\s+SDL_DECLSPEC\s+"
    r"(?P<ret>[^;{}]+?)\s*"
    r"\bSDLCALL\s+"
    r"(?P<name>SDL_\w+)\s*"
    r"\((?P<params>[^;{}]*?)\)\s*[^;]*?;",
    flags=re.S,
)

OPAQUE_STRUCT_RE = re.compile(r"typedef\s+struct\s+(SDL_\w+)\s+\1\s*;")
DEF_STRUCT_RE = re.compile(r"typedef\s+struct\s+(?:SDL_\w+\s*)?\{[^}]*\}\s*(SDL_\w+)\s*;", flags=re.S)
ENUM_RE = re.compile(r"typedef\s+enum\s+(?:SDL_\w+\s*)?\{(?P<body>[^}]*)\}\s*(?P<name>SDL_\w+)\s*;", flags=re.S)
SCALAR_TYPEDEF_RE = re.compile(
    r"typedef\s+(Uint8|Uint16|Uint32|Uint64|Sint8|Sint16|Sint32|Sint64|int|unsigned\s+int|size_t|float|double|bool)\s+(SDL_\w+)\s*;"
)
HINT_RE = re.compile(r'#define\s+(SDL_HINT_SZ_\w+)\s+"([^"]+)"')


def parse_headers(
    include_dir: pathlib.Path,
) -> Tuple[List[FunctionDecl], List[EnumDecl], List[StructDecl], Dict[str, str], Dict[str, str]]:
    functions: List[FunctionDecl] = []
    enums: List[EnumDecl] = []
    structs: Dict[str, StructDecl] = {}
    hints: Dict[str, str] = {}
    scalar_typedefs: Dict[str, str] = {}
    seen_funcs = set()

    for hdr in sorted(include_dir.glob("SDL*.h")):
        if hdr.name in SKIP_HEADERS:
            continue
        raw = hdr.read_text(encoding="utf-8", errors="replace")
        for m in HINT_RE.finditer(raw):
            hints[m.group(1)] = m.group(2)

        cleaned = strip_comments_and_wiki(raw)
        is_native_hdr = hdr.name in NATIVE_SZ_HEADERS

        for m in SCALAR_TYPEDEF_RE.finditer(cleaned):
            base_t = clean_ws(m.group(1))
            alias_t = m.group(2)
            scalar_typedefs[alias_t] = base_t

        for m in OPAQUE_STRUCT_RE.finditer(cleaned):
            sname = m.group(1)
            if sname not in structs:
                structs[sname] = StructDecl(name=sname, header=hdr.name, opaque=True)

        for m in DEF_STRUCT_RE.finditer(cleaned):
            sname = m.group(1)
            structs[sname] = StructDecl(name=sname, header=hdr.name, opaque=False)

        for m in ENUM_RE.finditer(cleaned):
            ename = m.group("name")
            body = m.group("body")
            vals: List[Tuple[str, Optional[str]]] = []
            for line in body.split(","):
                item = clean_ws(line)
                if not item or item.startswith("#"):
                    continue
                if "=" in item:
                    k, v = item.split("=", 1)
                    k = clean_ws(k)
                    v = clean_ws(v)
                    if re.match(r"^[A-Za-z_]\w*$", k):
                        vals.append((k, v))
                else:
                    if re.match(r"^[A-Za-z_]\w*$", item):
                        vals.append((item, None))
            enums.append(EnumDecl(name=ename, header=hdr.name, values=vals))

        for m in FUNC_RE.finditer(cleaned):
            fname = m.group("name")
            if fname in seen_funcs:
                continue
            seen_funcs.add(fname)
            ret = strip_sal_macros(m.group("ret"))
            params, variadic = split_params(m.group("params"))
            functions.append(
                FunctionDecl(
                    name=fname,
                    header=hdr.name,
                    return_type=ret,
                    params=params,
                    nodiscard=bool(m.group("nodiscard")),
                    is_native_sz=is_native_hdr or (fname in NATIVE_SZ_EXTRA_FUNCS),
                    is_variadic=variadic,
                )
            )

    return functions, enums, sorted(structs.values(), key=lambda s: s.name), dict(sorted(hints.items())), scalar_typedefs


# ---------------------------------------------------------------------------
# C -> Rust / Zig Type Mapping Helpers
# ---------------------------------------------------------------------------

C_TO_RUST_SCALAR = {
    "void": "c_void",
    "bool": "bool",
    "char": "c_char",
    "signed char": "i8",
    "unsigned char": "u8",
    "short": "c_short",
    "unsigned short": "c_ushort",
    "int": "c_int",
    "unsigned int": "c_uint",
    "long": "c_long",
    "unsigned long": "c_ulong",
    "float": "f32",
    "double": "f64",
    "size_t": "usize",
    "Sint8": "i8",
    "Uint8": "u8",
    "Sint16": "i16",
    "Uint16": "u16",
    "Sint32": "i32",
    "Uint32": "u32",
    "Sint64": "i64",
    "Uint64": "u64",
    "SDL_PropertiesID": "u32",
    "SDL_WindowID": "u32",
    "SDL_InitFlags": "u32",
    "SDL_WindowFlags": "u64",
    "SDL_PixelFormat": "u32",
    "SDL_AudioFormat": "u16",
    "SDL_GPUShaderFormat": "u32",
    "SDL_GPUUsageFlags": "u32",
    "SDL_GPUBufferUsageFlags": "u32",
    "SDL_GPUTextureUsageFlags": "u32",
    "SDL_FlightRecorderFlags": "u32",
    "SDL_XRayFlags": "u32",
    "SDL_GPUTextureHandle": "u32",
    "SDL_GPUBufferHandle": "u32",
    "SDL_GPUSamplerHandle": "u32",
    "SDL_GPUAccelerationStructureHandle": "u32",
    "SDL_GPUTier2FeatureFlags": "u64",
    "SDL_GPUASBuildFlags": "u32",
    "SDL_GPUIOFlags": "u32",
    "SDL_Time": "i64",
    "SDL_GPUQueueType": "c_int",
    "SDL_GPUIndexElementSize": "c_int",
    "SDL_GPUBindlessResourceType": "c_int",
    "SDL_GPUAccelerationStructureType": "c_int",
    "SDL_GPUAccelerationStructureBuildFlags": "u32",
    "SDL_GPUIOStatus": "c_int",
    "SDL_GPUIOCompression": "c_int",
    "SDL_GPUIOPriority": "c_int",
    "SDL_StorageCapability": "u32",
    "SDL_MemorySubsystem": "c_int",
    "SDL_LatencyMode": "c_int",
    "SDL_LatencyBackend": "c_int",
    "SDL_LatencyMarker": "c_int",
    "SDL_RawInputType": "c_int",
    "SDL_XRayTraceFormat": "c_int",
    "SDL_FlightRecorderMode": "c_int",
    "SDL_AudioDSPNodeType": "c_int",
    "SDL_AudioBiquadType": "c_int",
    "SDL_AudioSpatialModel": "c_int",
    "SDL_AudioHapticsBackend": "c_int",
    "SDL_GamepadID": "u32",
    "SDL_JoystickID": "u32",
    "SDL_AudioDeviceID": "u32",
}

RUST_KEYWORDS = {"type", "mod", "ref", "in", "match", "loop", "move", "use", "fn", "pub", "impl", "where", "as", "self", "super"}
ZIG_KEYWORDS = {"type", "align", "error", "const", "var", "fn", "pub", "test", "and", "or", "union", "struct", "enum", "return", "inline", "export", "extern", "suspend", "resume", "try", "catch", "switch", "opaque", "threadlocal", "comptime"}


def rust_ident(name: str) -> str:
    return f"r#{name}" if name in RUST_KEYWORDS else name


def zig_ident(name: str) -> str:
    return f"@\"{name}\"" if name in ZIG_KEYWORDS else name


def c_type_to_rust(ctype: str, known_opaque: set, scalar_map: Dict[str, str], is_return: bool = False) -> str:
    t = clean_ws(ctype).replace("struct ", "")
    if is_return and t == "void":
        return "()"
    if "(*" in t or "SDLCALL *" in t or t.endswith("Callback") or t.endswith("Func"):
        return "Option<unsafe extern \"C\" fn()>"
    # Count pointers
    ptrs = t.count("*")
    if ptrs >= 2:
        base = clean_ws(t.replace("*", "").replace("const", ""))
        inner = scalar_map.get(base, base if base in known_opaque else "c_void")
        return f"*mut *mut {inner}"
    if ptrs == 1:
        is_const = "const " in t or t.startswith("const ")
        base = clean_ws(t.replace("*", "").replace("const", ""))
        if base in scalar_map:
            inner = scalar_map[base]
        elif base in known_opaque:
            inner = base
        else:
            inner = "c_void"
        return f"*const {inner}" if is_const else f"*mut {inner}"
    base = clean_ws(t.replace("const", ""))
    if base in scalar_map:
        return scalar_map[base]
    if base.startswith("SDL_"):
        return "c_int"
    return "c_int"


C_TO_ZIG_SCALAR = {
    "void": "void",
    "bool": "bool",
    "char": "u8",
    "signed char": "i8",
    "unsigned char": "u8",
    "short": "c_short",
    "unsigned short": "c_ushort",
    "int": "c_int",
    "unsigned int": "c_uint",
    "long": "c_long",
    "unsigned long": "c_ulong",
    "float": "f32",
    "double": "f64",
    "size_t": "usize",
    "Sint8": "i8",
    "Uint8": "u8",
    "Sint16": "i16",
    "Uint16": "u16",
    "Sint32": "i32",
    "Uint32": "u32",
    "Sint64": "i64",
    "Uint64": "u64",
    "SDL_PropertiesID": "u32",
    "SDL_WindowID": "u32",
    "SDL_InitFlags": "u32",
    "SDL_WindowFlags": "u64",
    "SDL_PixelFormat": "u32",
    "SDL_AudioFormat": "u16",
    "SDL_GPUShaderFormat": "u32",
    "SDL_GPUBufferUsageFlags": "u32",
    "SDL_GPUTextureUsageFlags": "u32",
    "SDL_FlightRecorderFlags": "u32",
    "SDL_XRayFlags": "u32",
    "SDL_GPUTextureHandle": "u32",
    "SDL_GPUBufferHandle": "u32",
    "SDL_GPUSamplerHandle": "u32",
    "SDL_GPUAccelerationStructureHandle": "u32",
    "SDL_GPUTier2FeatureFlags": "u64",
    "SDL_GPUASBuildFlags": "u32",
    "SDL_GPUIOFlags": "u32",
    "SDL_Time": "i64",
    "SDL_GPUQueueType": "c_int",
    "SDL_GPUIndexElementSize": "c_int",
    "SDL_GPUBindlessResourceType": "c_int",
    "SDL_GPUAccelerationStructureType": "c_int",
    "SDL_GPUAccelerationStructureBuildFlags": "u32",
    "SDL_GPUIOStatus": "c_int",
    "SDL_GPUIOCompression": "c_int",
    "SDL_GPUIOPriority": "c_int",
    "SDL_StorageCapability": "u32",
    "SDL_MemorySubsystem": "c_int",
    "SDL_LatencyMode": "c_int",
    "SDL_LatencyBackend": "c_int",
    "SDL_LatencyMarker": "c_int",
    "SDL_RawInputType": "c_int",
    "SDL_XRayTraceFormat": "c_int",
    "SDL_FlightRecorderMode": "c_int",
    "SDL_AudioDSPNodeType": "c_int",
    "SDL_AudioBiquadType": "c_int",
    "SDL_AudioSpatialModel": "c_int",
    "SDL_AudioHapticsBackend": "c_int",
    "SDL_GamepadID": "u32",
    "SDL_JoystickID": "u32",
    "SDL_AudioDeviceID": "u32",
}


def c_type_to_zig(ctype: str, known_opaque: set, scalar_map: Dict[str, str], is_return: bool = False) -> str:
    t = clean_ws(ctype).replace("struct ", "")
    if is_return and t == "void":
        return "void"
    if "(*" in t or "SDLCALL *" in t or t.endswith("Callback") or t.endswith("Func"):
        return "?*const anyopaque"
    ptrs = t.count("*")
    if ptrs >= 2:
        base = clean_ws(t.replace("*", "").replace("const", ""))
        if base == "char":
            return "?*?[*:0]u8"
        if base == "Uint8" or base == "unsigned char":
            return "?*?[*]u8"
        return "?*?*anyopaque"
    if ptrs == 1:
        is_const = "const " in t or t.startswith("const ")
        base = clean_ws(t.replace("*", "").replace("const", ""))
        if base == "char":
            return "?[*:0]const u8" if is_const else "?[*]u8"
        if base == "void":
            return "?*const anyopaque" if is_const else "?*anyopaque"
        if base in known_opaque:
            return f"?*const {base}" if is_const else f"?*{base}"
        if base in scalar_map:
            inner = scalar_map[base]
            return f"[*c]const {inner}" if is_const else f"[*c]{inner}"
        return "?*const anyopaque" if is_const else "?*anyopaque"
    base = clean_ws(t.replace("const", ""))
    if base in scalar_map:
        return scalar_map[base]
    return "c_int"


# ---------------------------------------------------------------------------
# Artifact Emitters
# ---------------------------------------------------------------------------

def emit_manifest(
    functions: List[FunctionDecl],
    enums: List[EnumDecl],
    structs: List[StructDecl],
    hints: Dict[str, str],
) -> str:
    native_funcs = [f for f in functions if f.is_native_sz]
    payload = {
        "schema_version": 1,
        "generator": "build-scripts/gen-bindings.py",
        "summary": {
            "total_functions": len(functions),
            "native_sdl_sz_functions": len(native_funcs),
            "nodiscard_functions": sum(1 for f in functions if f.nodiscard),
            "total_enums": len(enums),
            "total_structs": len(structs),
            "opaque_handles": sum(1 for s in structs if s.opaque),
            "raii_handle_aliases": len(CURATED_RAII_PAIRS) + 1,
        },
        "sdl_sz_hints": hints,
        "raii_pairs": [
            {"alias": alias, "c_type": ctype, "deleter": deleter}
            for alias, ctype, deleter in CURATED_RAII_PAIRS
        ],
        "native_sdl_sz_functions": [
            {
                "name": f.name,
                "header": f.header,
                "return_type": f.return_type,
                "nodiscard": f.nodiscard,
                "params": [{"name": p.name, "type": p.c_type} for p in f.params],
            }
            for f in native_funcs
        ],
    }
    return json.dumps(payload, indent=2) + "\n"


def emit_cpp23_body(functions: List[FunctionDecl]) -> str:
    native_count = sum(1 for f in functions if f.is_native_sz)
    raii_lines = "\n".join(
        f"using {alias} = UniqueHandle<{ctype}, &{deleter}>;"
        for alias, ctype, deleter in CURATED_RAII_PAIRS
    )
    return f"""inline constexpr std::size_t kTotalApiCount = {len(functions)}u;
inline constexpr std::size_t kNativeApiCount = {native_count}u;

using Error = std::string_view;

#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
template <typename T>
using Result = std::expected<T, Error>;

[[nodiscard]] inline std::unexpected<Error> last_error() noexcept
{{
    const char *err = SDL_GetError();
    return std::unexpected<Error>(err ? Error(err) : Error("unknown SDL error"));
}}
#else
struct UnexpectedError
{{
    Error error;
}};

template <typename T>
class Result
{{
public:
    constexpr Result(T val) noexcept(std::is_nothrow_move_constructible_v<T>)
        : ok_(true), val_(std::move(val)) {{}}
    constexpr Result(UnexpectedError err) noexcept : ok_(false), err_(err.error) {{}}

    [[nodiscard]] constexpr explicit operator bool() const noexcept {{ return ok_; }}
    [[nodiscard]] constexpr bool has_value() const noexcept {{ return ok_; }}
    [[nodiscard]] constexpr T &value() noexcept {{ return val_; }}
    [[nodiscard]] constexpr const T &value() const noexcept {{ return val_; }}
    [[nodiscard]] constexpr T *operator->() noexcept {{ return &val_; }}
    [[nodiscard]] constexpr const T *operator->() const noexcept {{ return &val_; }}
    [[nodiscard]] constexpr T &operator*() noexcept {{ return val_; }}
    [[nodiscard]] constexpr const T &operator*() const noexcept {{ return val_; }}
    [[nodiscard]] constexpr Error error() const noexcept {{ return err_; }}

private:
    bool ok_ = false;
    T val_{{}};
    Error err_{{}};
}};

template <>
class Result<void>
{{
public:
    constexpr Result() noexcept : ok_(true) {{}}
    constexpr Result(UnexpectedError err) noexcept : ok_(false), err_(err.error) {{}}

    [[nodiscard]] constexpr explicit operator bool() const noexcept {{ return ok_; }}
    [[nodiscard]] constexpr bool has_value() const noexcept {{ return ok_; }}
    [[nodiscard]] constexpr Error error() const noexcept {{ return err_; }}

private:
    bool ok_ = false;
    Error err_{{}};
}};

[[nodiscard]] inline UnexpectedError last_error() noexcept
{{
    const char *err = SDL_GetError();
    return UnexpectedError{{err ? Error(err) : Error("unknown SDL error")}};
}}
#endif

/**
 * Zero-overhead move-only RAII unique handle for SDL pointer resources.
 */
template <typename T, void (*Deleter)(T *)>
class UniqueHandle
{{
public:
    constexpr UniqueHandle() noexcept = default;
    constexpr explicit UniqueHandle(T *ptr) noexcept : ptr_(ptr) {{}}
    ~UniqueHandle() noexcept {{ reset(); }}

    UniqueHandle(const UniqueHandle &) = delete;
    UniqueHandle &operator=(const UniqueHandle &) = delete;

    constexpr UniqueHandle(UniqueHandle &&other) noexcept : ptr_(std::exchange(other.ptr_, nullptr)) {{}}
    constexpr UniqueHandle &operator=(UniqueHandle &&other) noexcept
    {{
        if (this != &other) {{
            reset();
            ptr_ = std::exchange(other.ptr_, nullptr);
        }}
        return *this;
    }}

    [[nodiscard]] constexpr T *get() const noexcept {{ return ptr_; }}
    [[nodiscard]] constexpr explicit operator bool() const noexcept {{ return ptr_ != nullptr; }}
    [[nodiscard]] constexpr T *operator->() const noexcept {{ return ptr_; }}
    [[nodiscard]] constexpr T &operator*() const noexcept {{ return *ptr_; }}

    [[nodiscard]] constexpr T *release() noexcept {{ return std::exchange(ptr_, nullptr); }}
    void reset(T *next = nullptr) noexcept
    {{
        if (ptr_) {{
            Deleter(ptr_);
        }}
        ptr_ = next;
    }}

private:
    T *ptr_ = nullptr;
}};

/**
 * Zero-overhead RAII handle for SDL_PropertiesID.
 */
class UniqueProperties
{{
public:
    constexpr UniqueProperties() noexcept = default;
    constexpr explicit UniqueProperties(SDL_PropertiesID id) noexcept : id_(id) {{}}
    ~UniqueProperties() noexcept {{ reset(); }}

    UniqueProperties(const UniqueProperties &) = delete;
    UniqueProperties &operator=(const UniqueProperties &) = delete;
    constexpr UniqueProperties(UniqueProperties &&other) noexcept : id_(std::exchange(other.id_, 0u)) {{}}
    constexpr UniqueProperties &operator=(UniqueProperties &&other) noexcept
    {{
        if (this != &other) {{
            reset();
            id_ = std::exchange(other.id_, 0u);
        }}
        return *this;
    }}

    [[nodiscard]] static Result<UniqueProperties> create() noexcept
    {{
        const SDL_PropertiesID id = SDL_CreateProperties();
        if (id == 0u) {{
            return last_error();
        }}
        return UniqueProperties(id);
    }}

    [[nodiscard]] constexpr SDL_PropertiesID id() const noexcept {{ return id_; }}
    [[nodiscard]] constexpr explicit operator bool() const noexcept {{ return id_ != 0u; }}
    void reset(SDL_PropertiesID next = 0u) noexcept
    {{
        if (id_ != 0u) {{
            SDL_DestroyProperties(id_);
        }}
        id_ = next;
    }}

private:
    SDL_PropertiesID id_ = 0u;
}};

/**
 * Zero-overhead RAII handle for SDL_Storage (including jailed SDL-SZ storage).
 */
class UniqueStorage
{{
public:
    constexpr UniqueStorage() noexcept = default;
    constexpr explicit UniqueStorage(SDL_Storage *s) noexcept : ptr_(s) {{}}
    ~UniqueStorage() noexcept {{ reset(); }}

    UniqueStorage(const UniqueStorage &) = delete;
    UniqueStorage &operator=(const UniqueStorage &) = delete;
    constexpr UniqueStorage(UniqueStorage &&other) noexcept : ptr_(std::exchange(other.ptr_, nullptr)) {{}}
    constexpr UniqueStorage &operator=(UniqueStorage &&other) noexcept
    {{
        if (this != &other) {{
            reset();
            ptr_ = std::exchange(other.ptr_, nullptr);
        }}
        return *this;
    }}

    [[nodiscard]] constexpr SDL_Storage *get() const noexcept {{ return ptr_; }}
    [[nodiscard]] constexpr explicit operator bool() const noexcept {{ return ptr_ != nullptr; }}
    void reset(SDL_Storage *next = nullptr) noexcept
    {{
        if (ptr_) {{
            (void)SDL_CloseStorage(ptr_);
        }}
        ptr_ = next;
    }}

private:
    SDL_Storage *ptr_ = nullptr;
}};

{raii_lines}

inline constexpr SDL_InitFlags kInitEvents = SDL_INIT_EVENTS;
inline constexpr SDL_InitFlags kInitVideo = SDL_INIT_VIDEO;
inline constexpr SDL_InitFlags kInitAudio = SDL_INIT_AUDIO;
inline constexpr SDL_InitFlags kInitGamepad = SDL_INIT_GAMEPAD;

[[nodiscard]] inline Result<void> init(SDL_InitFlags flags) noexcept
{{
    return SDL_Init(flags) ? Result<void>{{}} : last_error();
}}
inline void quit() noexcept {{ SDL_Quit(); }}

class ScopedInit
{{
public:
    ScopedInit() noexcept = default;
    ~ScopedInit() noexcept
    {{
        if (initialized_) {{
            SDL_Quit();
        }}
    }}
    ScopedInit(const ScopedInit &) = delete;
    ScopedInit &operator=(const ScopedInit &) = delete;
    ScopedInit(ScopedInit &&other) noexcept : initialized_(std::exchange(other.initialized_, false)) {{}}
    ScopedInit &operator=(ScopedInit &&other) noexcept
    {{
        if (this != &other) {{
            if (initialized_) {{
                SDL_Quit();
            }}
            initialized_ = std::exchange(other.initialized_, false);
        }}
        return *this;
    }}

    [[nodiscard]] static Result<ScopedInit> create(SDL_InitFlags flags) noexcept
    {{
        if (!SDL_Init(flags)) {{
            return last_error();
        }}
        ScopedInit s;
        s.initialized_ = true;
        return s;
    }}

private:
    bool initialized_ = false;
}};

namespace cpu
{{
[[nodiscard]] inline std::string_view simd_backend() noexcept
{{
    const char *s = SDL_GetSIMDDispatchBackend();
    return s ? std::string_view(s) : std::string_view("Scalar");
}}
[[nodiscard]] inline bool has_avx512bw() noexcept {{ return SDL_HasAVX512BW(); }}
[[nodiscard]] inline bool has_avx512vl() noexcept {{ return SDL_HasAVX512VL(); }}
[[nodiscard]] inline bool has_avx512vbmi() noexcept {{ return SDL_HasAVX512VBMI(); }}
[[nodiscard]] inline bool has_avx10() noexcept {{ return SDL_HasAVX10(); }}
[[nodiscard]] inline bool has_arm_sve2() noexcept {{ return SDL_HasSVE2(); }}
[[nodiscard]] inline bool has_arm_sme() noexcept {{ return SDL_HasARMSME(); }}
[[nodiscard]] inline bool has_riscv_rvv() noexcept {{ return SDL_HasRISCVRVV(); }}
}} // namespace cpu

namespace xray
{{
[[nodiscard]] inline Result<void> enable(SDL_XRayFlags flags = SDL_XRAY_FLAG_ALL) noexcept
{{
    return SDL_XRayEnable(flags) ? Result<void>{{}} : last_error();
}}
inline void disable() noexcept {{ SDL_XRayDisable(); }}
[[nodiscard]] inline Result<SDL_XRayFrameStats> stats() noexcept
{{
    SDL_XRayFrameStats out{{}};
    if (!SDL_XRayGetStats(&out)) {{
        return last_error();
    }}
    return out;
}}
inline void mark_frame() noexcept {{ SDL_XRayMarkFrame(); }}

class ScopedTrace
{{
public:
    ScopedTrace(const char *category, const char *name) noexcept
        : category_(category), name_(name), token_(SDL_TraceZoneBegin(category, name)) {{}}
    ~ScopedTrace() noexcept {{ SDL_TraceZoneEnd(token_, category_, name_); }}
    ScopedTrace(const ScopedTrace &) = delete;
    ScopedTrace &operator=(const ScopedTrace &) = delete;
private:
    const char *category_ = nullptr;
    const char *name_ = nullptr;
    Uint64 token_ = 0u;
}};
}} // namespace xray

namespace flight_recorder
{{
[[nodiscard]] inline SDL_FlightRecorderMode mode() noexcept {{ return SDL_GetFlightRecorderMode(); }}
[[nodiscard]] inline Result<void> start_ring_buffer(const SDL_FlightRecorderConfig *cfg = nullptr) noexcept
{{
    return SDL_StartFlightRingBuffer(cfg) ? Result<void>{{}} : last_error();
}}
[[nodiscard]] inline Result<void> stop() noexcept
{{
    return SDL_StopFlightRecorder() ? Result<void>{{}} : last_error();
}}
[[nodiscard]] inline Result<void> add_marker(const char *label) noexcept
{{
    return SDL_AddFlightRecorderMarker(label) ? Result<void>{{}} : last_error();
}}
}} // namespace flight_recorder

namespace sandbox
{{
[[nodiscard]] inline Result<UniqueStorage> open_jailed_storage(const char *root, const SDL_JailedStorageConfig *cfg = nullptr) noexcept
{{
    SDL_Storage *s = SDL_OpenJailedStorage(root, cfg);
    if (!s) {{
        return last_error();
    }}
    return UniqueStorage(s);
}}
[[nodiscard]] inline Result<void> set_memory_budget(SDL_MemorySubsystem sub, Uint64 max_bytes) noexcept
{{
    return SDL_SetSubsystemMemoryBudget(sub, max_bytes) ? Result<void>{{}} : last_error();
}}
[[nodiscard]] inline Result<SDL_SubsystemMemoryStats> memory_stats(SDL_MemorySubsystem sub) noexcept
{{
    SDL_SubsystemMemoryStats st{{}};
    if (!SDL_GetSubsystemMemoryStats(sub, &st)) {{
        return last_error();
    }}
    return st;
}}
}} // namespace sandbox

namespace latency
{{
[[nodiscard]] inline Result<void> enable_raw_input_history(Uint32 capacity = 4096u) noexcept
{{
    return SDL_SetRawInputHistoryEnabled(true, capacity) ? Result<void>{{}} : last_error();
}}
inline void disable_raw_input_history() noexcept {{ (void)SDL_SetRawInputHistoryEnabled(false, 0u); }}
[[nodiscard]] inline Uint32 read_raw_input_history(std::span<SDL_RawInputPacket> dst) noexcept
{{
    return SDL_ReadRawInputHistory(dst.data(), static_cast<Uint32>(dst.size()));
}}
}} // namespace latency

namespace audiodsp
{{
[[nodiscard]] inline Result<UniqueAudioDSPNode> create_node(SDL_AudioDSPNodeType type, int sample_rate, int channels = 2) noexcept
{{
    SDL_AudioDSPNode *node = SDL_CreateAudioDSPNode(type, sample_rate, channels);
    if (!node) {{
        return last_error();
    }}
    return UniqueAudioDSPNode(node);
}}
[[nodiscard]] inline Result<UniqueAudioGraph> create_graph(int sample_rate, int output_channels) noexcept
{{
    SDL_AudioGraph *g = SDL_CreateAudioGraph(sample_rate, output_channels);
    if (!g) {{
        return last_error();
    }}
    return UniqueAudioGraph(g);
}}
[[nodiscard]] inline Result<void> process_graph(SDL_AudioGraph *graph, std::span<const float> input, int in_channels, std::span<float> output, Uint32 num_frames) noexcept
{{
    if (!graph) {{
        SDL_SetError("null graph");
        return last_error();
    }}
    if (in_channels <= 0) {{
        SDL_SetError("in_channels must be positive");
        return last_error();
    }}
    const std::size_t frames = static_cast<std::size_t>(num_frames);
    const std::size_t in_ch = static_cast<std::size_t>(in_channels);
    if (frames == 0u) {{
        float dummy = 0.0f;
        return SDL_ProcessAudioGraph(graph, &dummy, in_channels, &dummy, 0u) ? Result<void>{{}} : last_error();
    }}
    if (in_ch > input.size() / frames || output.size() < frames) {{
        SDL_SetError("input or output span too small for num_frames");
        return last_error();
    }}
    return SDL_ProcessAudioGraph(graph, input.data(), in_channels, output.data(), num_frames) ? Result<void>{{}} : last_error();
}}

class AudioGraph
{{
public:
    AudioGraph() noexcept = default;
    AudioGraph(UniqueAudioGraph handle, int output_channels) noexcept
        : handle_(std::move(handle)), output_channels_(output_channels) {{}}

    [[nodiscard]] static Result<AudioGraph> create(int sample_rate, int output_channels) noexcept
    {{
        auto g = create_graph(sample_rate, output_channels);
        if (!g) {{
            return last_error();
        }}
        return AudioGraph(std::move(*g), output_channels);
    }}

    [[nodiscard]] SDL_AudioGraph *get() const noexcept {{ return handle_.get(); }}
    [[nodiscard]] int output_channels() const noexcept {{ return output_channels_; }}

    [[nodiscard]] Result<void> process(std::span<const float> input, int in_channels, std::span<float> output, Uint32 num_frames) noexcept
    {{
        if (!handle_) {{
            SDL_SetError("null graph");
            return last_error();
        }}
        if (in_channels <= 0 || output_channels_ <= 0) {{
            SDL_SetError("channels must be positive");
            return last_error();
        }}
        const std::size_t frames = static_cast<std::size_t>(num_frames);
        const std::size_t in_ch = static_cast<std::size_t>(in_channels);
        const std::size_t out_ch = static_cast<std::size_t>(output_channels_);
        if (frames == 0u) {{
            float dummy = 0.0f;
            return SDL_ProcessAudioGraph(handle_.get(), &dummy, in_channels, &dummy, 0u) ? Result<void>{{}} : last_error();
        }}
        if (in_ch > input.size() / frames || out_ch > output.size() / frames) {{
            SDL_SetError("input or output span too small for num_frames * channels");
            return last_error();
        }}
        return SDL_ProcessAudioGraph(handle_.get(), input.data(), in_channels, output.data(), num_frames) ? Result<void>{{}} : last_error();
    }}

private:
    UniqueAudioGraph handle_{{}};
    int output_channels_ = 0;
}};
}} // namespace audiodsp

namespace automation
{{
[[nodiscard]] inline bool is_compiled_in() noexcept {{ return SDL_AutomationIsCompiledIn(); }}
[[nodiscard]] inline bool is_active() noexcept {{ return SDL_AutomationIsActive(); }}

class ScopedBridge
{{
public:
    ScopedBridge() noexcept = default;
    ~ScopedBridge() noexcept
    {{
        if (owned_) {{
            SDL_StopAutomationBridge();
        }}
    }}
    ScopedBridge(const ScopedBridge &) = delete;
    ScopedBridge &operator=(const ScopedBridge &) = delete;
    ScopedBridge(ScopedBridge &&other) noexcept : owned_(std::exchange(other.owned_, false)) {{}}
    ScopedBridge &operator=(ScopedBridge &&other) noexcept
    {{
        if (this != &other) {{
            if (owned_) {{
                SDL_StopAutomationBridge();
            }}
            owned_ = std::exchange(other.owned_, false);
        }}
        return *this;
    }}

    [[nodiscard]] static Result<ScopedBridge> start(const SDL_AutomationBridgeConfig &cfg) noexcept
    {{
        if (!SDL_StartAutomationBridge(&cfg)) {{
            return last_error();
        }}
        ScopedBridge b;
        b.owned_ = true;
        return b;
    }}

private:
    bool owned_ = false;
}};

[[nodiscard]] inline Result<std::string> execute(const char *token, const char *request_json)
{{
    char *raw = nullptr;
    if (!SDL_ExecuteAutomationCommand(token, request_json, &raw)) {{
        SDL_free(raw);
        return last_error();
    }}
    std::string out(raw ? raw : "");
    SDL_free(raw);
    return out;
}}
}} // namespace automation
"""


def emit_cpp23_header(functions: List[FunctionDecl]) -> str:
    body = emit_cpp23_body(functions)
    return f"""// Auto-generated by build-scripts/gen-bindings.py — DO NOT EDIT MANUALLY.
// Licensed under the zlib license (see LICENSE.txt).
#ifndef SDL_SZ_CPP23_HPP_
#define SDL_SZ_CPP23_HPP_

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <version>
#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
#include <expected>
#endif
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace sdl::sz
{{
{body}
}} // namespace sdl::sz

#endif // SDL_SZ_CPP23_HPP_
"""


def emit_cpp23_module(functions: List[FunctionDecl]) -> str:
    body = emit_cpp23_body(functions)
    return f"""// Auto-generated by build-scripts/gen-bindings.py — DO NOT EDIT MANUALLY.
// Licensed under the zlib license (see LICENSE.txt).
module;

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <version>
#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
#include <expected>
#endif
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

export module sdl.sz;

export namespace sdl::sz
{{
{body}
}} // namespace sdl::sz
"""


def emit_rust_sys_cargo() -> str:
    return """# Auto-generated by build-scripts/gen-bindings.py — DO NOT EDIT MANUALLY.
[package]
name = "sdl-sz-sys"
version = "3.6.0"
edition = "2021"
license = "Zlib"
description = "Raw FFI bindings for SDL-SZ (Super Zerged Edition)"

[lib]
name = "sdl_sz_sys"
path = "src/lib.rs"
"""


def emit_rust_sys_lib(
    functions: List[FunctionDecl],
    structs: List[StructDecl],
    hints: Dict[str, str],
    scalar_typedefs: Dict[str, str],
) -> str:
    selected = [f for f in functions if (f.is_native_sz or f.name in CORE_FFI_FUNCS) and not f.is_variadic]
    opaque_names = sorted({s.name for s in structs if s.opaque})
    known_opaque = set(opaque_names)
    scalar_map = dict(C_TO_RUST_SCALAR)
    for alias, base in scalar_typedefs.items():
        if alias not in scalar_map and base in C_TO_RUST_SCALAR:
            scalar_map[alias] = C_TO_RUST_SCALAR[base]

    extern_lines = ['extern "C" {']
    for f in selected:
        rparams = []
        for idx, p in enumerate(f.params):
            pname = rust_ident(p.name if p.name else f"arg{idx}")
            ptype = c_type_to_rust(p.c_type, known_opaque, scalar_map, is_return=False)
            rparams.append(f"{pname}: {ptype}")
        ret = c_type_to_rust(f.return_type, known_opaque, scalar_map, is_return=True)
        ret_sig = "" if ret == "()" else f" -> {ret}"
        if f.nodiscard and ret != "()":
            extern_lines.append("    #[must_use]")
        extern_lines.append(f"    pub fn {f.name}({', '.join(rparams)}){ret_sig};")
    extern_lines.append("}")

    ffi_types = sorted(
        set(
            re.findall(
                r"\b(c_char|c_int|c_long|c_short|c_uint|c_ulong|c_ushort|c_void)\b",
                "\n".join(extern_lines),
            )
        )
    )

    lines = [
        "// Auto-generated by build-scripts/gen-bindings.py — DO NOT EDIT MANUALLY.",
        "// Licensed under the zlib license (see LICENSE.txt).",
        "#![allow(non_camel_case_types, non_snake_case, non_upper_case_globals, dead_code)]",
        "",
    ]
    if len(ffi_types) == 1:
        lines.append(f"use core::ffi::{ffi_types[0]};")
        lines.append("")
    elif len(ffi_types) > 1:
        lines.append(f"use core::ffi::{{{', '.join(ffi_types)}}};")
        lines.append("")

    lines.extend([
        f"pub const SDL_SZ_TOTAL_API_COUNT: usize = {len(functions)};",
        f"pub const SDL_SZ_NATIVE_API_COUNT: usize = {sum(1 for f in functions if f.is_native_sz)};",
        "",
    ])

    for k, v in hints.items():
        lines.append(f'pub const {k}: &[u8] = b"{v}\\0";')
    lines.append("")

    for oname in opaque_names:
        lines.append("#[repr(C)]")
        lines.append(f"pub struct {oname} {{ _private: [u8; 0] }}")
    lines.append("")

    lines.extend(extern_lines)
    lines.append("")
    return "\n".join(lines)


def emit_rust_safe_cargo() -> str:
    return """# Auto-generated by build-scripts/gen-bindings.py — DO NOT EDIT MANUALLY.
[package]
name = "sdl-sz"
version = "3.6.0"
edition = "2021"
license = "Zlib"
description = "Safe idiomatic Rust bindings for SDL-SZ (Super Zerged Edition)"

[dependencies]
sdl-sz-sys = { path = "../sdl-sz-sys" }

[lib]
name = "sdl_sz"
path = "src/lib.rs"
"""


def emit_rust_safe_lib() -> str:
    return """// Auto-generated by build-scripts/gen-bindings.py — DO NOT EDIT MANUALLY.
// Licensed under the zlib license (see LICENSE.txt).

use core::ffi::CStr;
use std::ffi::CString;
use std::fmt;

pub use sdl_sz_sys as sys;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Error(pub String);

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.0)
    }
}

impl std::error::Error for Error {}

pub type Result<T> = std::result::Result<T, Error>;

pub fn last_error() -> Error {
    unsafe {
        let ptr = sys::SDL_GetError();
        if ptr.is_null() {
            Error("unknown SDL error".to_string())
        } else {
            Error(CStr::from_ptr(ptr).to_string_lossy().into_owned())
        }
    }
}

pub mod cpu {
    use super::*;

    pub fn simd_backend() -> &'static str {
        unsafe {
            let ptr = sys::SDL_GetSIMDDispatchBackend();
            if ptr.is_null() {
                "Scalar"
            } else {
                CStr::from_ptr(ptr).to_str().unwrap_or("Scalar")
            }
        }
    }

    pub fn has_avx512bw() -> bool { unsafe { sys::SDL_HasAVX512BW() } }
    pub fn has_avx512vl() -> bool { unsafe { sys::SDL_HasAVX512VL() } }
    pub fn has_avx512vbmi() -> bool { unsafe { sys::SDL_HasAVX512VBMI() } }
    pub fn has_avx10() -> bool { unsafe { sys::SDL_HasAVX10() } }
    pub fn has_arm_sve2() -> bool { unsafe { sys::SDL_HasSVE2() } }
    pub fn has_arm_sme() -> bool { unsafe { sys::SDL_HasARMSME() } }
    pub fn has_riscv_rvv() -> bool { unsafe { sys::SDL_HasRISCVRVV() } }
}

pub struct Properties {
    id: u32,
}

impl Properties {
    pub fn new() -> Result<Self> {
        let id = unsafe { sys::SDL_CreateProperties() };
        if id == 0 {
            Err(last_error())
        } else {
            Ok(Self { id })
        }
    }

    pub fn id(&self) -> u32 {
        self.id
    }

    pub fn set_number(&mut self, key: &str, value: i64) -> Result<()> {
        let ckey = CString::new(key).map_err(|_| Error("interior NUL byte".to_string()))?;
        let ok = unsafe { sys::SDL_SetNumberProperty(self.id, ckey.as_ptr(), value) };
        if ok { Ok(()) } else { Err(last_error()) }
    }
}

impl Drop for Properties {
    fn drop(&mut self) {
        if self.id != 0 {
            unsafe { sys::SDL_DestroyProperties(self.id) };
            self.id = 0;
        }
    }
}

pub struct AudioGraph {
    ptr: *mut sys::SDL_AudioGraph,
    output_channels: usize,
}

impl AudioGraph {
    pub fn new(sample_rate: i32, output_channels: i32) -> Result<Self> {
        if output_channels <= 0 {
            return Err(Error("output_channels must be positive".to_string()));
        }
        let ptr = unsafe { sys::SDL_CreateAudioGraph(sample_rate, output_channels) };
        if ptr.is_null() {
            Err(last_error())
        } else {
            Ok(Self {
                ptr,
                output_channels: output_channels as usize,
            })
        }
    }

    pub fn as_ptr(&self) -> *mut sys::SDL_AudioGraph {
        self.ptr
    }

    pub fn output_channels(&self) -> usize {
        self.output_channels
    }

    pub fn process(&mut self, input: &[f32], in_channels: i32, out_interleaved: &mut [f32], num_frames: u32) -> Result<()> {
        if in_channels <= 0 {
            return Err(Error("in_channels must be positive".to_string()));
        }
        let frames = num_frames as usize;
        let needed_in = frames
            .checked_mul(in_channels as usize)
            .ok_or_else(|| Error("input sample count overflow".to_string()))?;
        let needed_out = frames
            .checked_mul(self.output_channels)
            .ok_or_else(|| Error("output sample count overflow".to_string()))?;
        if input.len() < needed_in {
            return Err(Error("input slice shorter than num_frames * in_channels".to_string()));
        }
        if out_interleaved.len() < needed_out {
            return Err(Error("output slice shorter than num_frames * output_channels".to_string()));
        }
        let ok = if num_frames == 0 {
            let mut dummy = [0.0f32; 1];
            unsafe {
                sys::SDL_ProcessAudioGraph(
                    self.ptr,
                    dummy.as_ptr(),
                    in_channels,
                    dummy.as_mut_ptr(),
                    0,
                )
            }
        } else {
            unsafe {
                sys::SDL_ProcessAudioGraph(
                    self.ptr,
                    input.as_ptr(),
                    in_channels,
                    out_interleaved.as_mut_ptr(),
                    num_frames,
                )
            }
        };
        if ok { Ok(()) } else { Err(last_error()) }
    }
}

impl Drop for AudioGraph {
    fn drop(&mut self) {
        if !self.ptr.is_null() {
            unsafe { sys::SDL_DestroyAudioGraph(self.ptr) };
            self.ptr = core::ptr::null_mut();
        }
    }
}

pub struct XRayScope {
    category: CString,
    name: CString,
    token: u64,
}

impl XRayScope {
    pub fn begin(category: &str, name: &str) -> Result<Self> {
        let ccat = CString::new(category).map_err(|_| Error("interior NUL".to_string()))?;
        let cname = CString::new(name).map_err(|_| Error("interior NUL".to_string()))?;
        let token = unsafe { sys::SDL_TraceZoneBegin(ccat.as_ptr(), cname.as_ptr()) };
        Ok(Self { category: ccat, name: cname, token })
    }
}

impl Drop for XRayScope {
    fn drop(&mut self) {
        unsafe { sys::SDL_TraceZoneEnd(self.token, self.category.as_ptr(), self.name.as_ptr()) };
    }
}

pub mod automation {
    use core::ffi::{c_char, c_void};
    use super::*;

    pub fn is_compiled_in() -> bool {
        unsafe { sys::SDL_AutomationIsCompiledIn() }
    }

    pub fn is_active() -> bool {
        unsafe { sys::SDL_AutomationIsActive() }
    }

    pub fn execute_command(token: &str, request_json: &str) -> Result<String> {
        let ctok = CString::new(token).map_err(|_| Error("interior NUL".to_string()))?;
        let creq = CString::new(request_json).map_err(|_| Error("interior NUL".to_string()))?;
        let mut resp_ptr: *mut c_char = core::ptr::null_mut();
        let ok = unsafe {
            sys::SDL_ExecuteAutomationCommand(
                ctok.as_ptr(),
                creq.as_ptr(),
                &mut resp_ptr as *mut *mut c_char,
            )
        };
        if !ok {
            if !resp_ptr.is_null() {
                unsafe { sys::SDL_free(resp_ptr as *mut c_void) };
            }
            return Err(last_error());
        }
        let s = if resp_ptr.is_null() {
            String::new()
        } else {
            let owned = unsafe { CStr::from_ptr(resp_ptr).to_string_lossy().into_owned() };
            unsafe { sys::SDL_free(resp_ptr as *mut c_void) };
            owned
        };
        Ok(s)
    }
}
"""


def emit_zig_bindings(
    functions: List[FunctionDecl],
    structs: List[StructDecl],
    hints: Dict[str, str],
    scalar_typedefs: Dict[str, str],
) -> str:
    selected = [f for f in functions if (f.is_native_sz or f.name in CORE_FFI_FUNCS) and not f.is_variadic]
    opaque_names = sorted({s.name for s in structs if s.opaque})
    known_opaque = set(opaque_names)
    scalar_map = dict(C_TO_ZIG_SCALAR)
    for alias, base in scalar_typedefs.items():
        if alias not in scalar_map and base in C_TO_ZIG_SCALAR:
            scalar_map[alias] = C_TO_ZIG_SCALAR[base]

    lines = [
        "// Auto-generated by build-scripts/gen-bindings.py — DO NOT EDIT MANUALLY.",
        "// Licensed under the zlib license (see LICENSE.txt).",
        "const std = @import(\"std\");",
        "",
        f"pub const total_api_count: usize = {len(functions)};",
        f"pub const native_api_count: usize = {sum(1 for f in functions if f.is_native_sz)};",
        "",
        "pub const Error = error{ SdlError, InvalidBufferLength };",
        "",
    ]

    for k, v in hints.items():
        lines.append(f'pub const {k}: [:0]const u8 = "{v}";')
    lines.append("")

    for oname in opaque_names:
        lines.append(f"pub const {oname} = opaque {{}};")
    lines.append("")

    for f in selected:
        zparams = []
        for idx, p in enumerate(f.params):
            pname = zig_ident(p.name if p.name else f"arg{idx}")
            ptype = c_type_to_zig(p.c_type, known_opaque, scalar_map, is_return=False)
            zparams.append(f"{pname}: {ptype}")
        ret = c_type_to_zig(f.return_type, known_opaque, scalar_map, is_return=True)
        lines.append(f'pub extern fn {f.name}({", ".join(zparams)}) {ret};')

    lines.append("")
    lines.append(
        """pub fn lastError() []const u8 {
    const ptr = SDL_GetError() orelse return "unknown SDL error";
    return std.mem.span(ptr);
}

pub fn simdBackend() []const u8 {
    const ptr = SDL_GetSIMDDispatchBackend() orelse return "Scalar";
    return std.mem.span(ptr);
}

pub const Properties = struct {
    id: u32,

    pub fn init() Error!Properties {
        const id = SDL_CreateProperties();
        if (id == 0) return Error.SdlError;
        return .{ .id = id };
    }

    pub fn deinit(self: *Properties) void {
        if (self.id != 0) {
            SDL_DestroyProperties(self.id);
            self.id = 0;
        }
    }

    pub fn setNumber(self: *Properties, key: [:0]const u8, value: i64) Error!void {
        if (!SDL_SetNumberProperty(self.id, key.ptr, value)) return Error.SdlError;
    }
};

pub const AudioGraph = struct {
    ptr: ?*SDL_AudioGraph,
    output_channels: usize,

    pub fn init(sample_rate: c_int, output_channels: c_int) Error!AudioGraph {
        if (output_channels <= 0) return Error.InvalidBufferLength;
        const p = SDL_CreateAudioGraph(sample_rate, output_channels) orelse return Error.SdlError;
        return .{ .ptr = p, .output_channels = @intCast(output_channels) };
    }

    pub fn deinit(self: *AudioGraph) void {
        if (self.ptr) |p| {
            SDL_DestroyAudioGraph(p);
            self.ptr = null;
        }
    }

    pub fn process(self: *AudioGraph, input: []const f32, in_channels: c_int, out_samples: []f32, num_frames: u32) Error!void {
        const p = self.ptr orelse return Error.SdlError;
        if (in_channels <= 0) return Error.InvalidBufferLength;
        const frames: usize = @intCast(num_frames);
        const needed_in = std.math.mul(usize, frames, @intCast(in_channels)) catch return Error.InvalidBufferLength;
        const needed_out = std.math.mul(usize, frames, self.output_channels) catch return Error.InvalidBufferLength;
        if (input.len < needed_in or out_samples.len < needed_out) return Error.InvalidBufferLength;
        if (frames == 0) {
            var dummy = [1]f32{0.0};
            if (!SDL_ProcessAudioGraph(p, &dummy, in_channels, &dummy, 0)) return Error.SdlError;
            return;
        }
        if (!SDL_ProcessAudioGraph(p, input.ptr, in_channels, out_samples.ptr, num_frames)) return Error.SdlError;
    }
};
"""
    )
    return "\n".join(lines)


def build_artifacts(include_dir: pathlib.Path) -> Dict[pathlib.Path, str]:
    functions, enums, structs, hints, scalar_typedefs = parse_headers(include_dir)
    return {
        pathlib.Path("api_manifest.json"): emit_manifest(functions, enums, structs, hints),
        pathlib.Path("cpp23/sdl_sz.hpp"): emit_cpp23_header(functions),
        pathlib.Path("cpp23/sdl.sz.cppm"): emit_cpp23_module(functions),
        pathlib.Path("rust/sdl-sz-sys/Cargo.toml"): emit_rust_sys_cargo(),
        pathlib.Path("rust/sdl-sz-sys/src/lib.rs"): emit_rust_sys_lib(functions, structs, hints, scalar_typedefs),
        pathlib.Path("rust/sdl-sz/Cargo.toml"): emit_rust_safe_cargo(),
        pathlib.Path("rust/sdl-sz/src/lib.rs"): emit_rust_safe_lib(),
        pathlib.Path("zig/sdl_sz.zig"): emit_zig_bindings(functions, structs, hints, scalar_typedefs),
    }


def main(argv: List[str]) -> int:
    parser = argparse.ArgumentParser(description="Generate or verify SDL-SZ C++23, Rust, and Zig bindings.")
    parser.add_argument("--include-dir", type=pathlib.Path, default=INCLUDE_DIR)
    parser.add_argument("--output-dir", type=pathlib.Path, default=DEFAULT_OUT_DIR)
    parser.add_argument("--check", action="store_true", help="Verify generated files are up to date without writing.")
    args = parser.parse_args(argv)

    artifacts = build_artifacts(args.include_dir)
    drifted: List[pathlib.Path] = []

    for rel, content in artifacts.items():
        target = args.output_dir / rel
        if args.check:
            if not target.exists():
                drifted.append(rel)
            else:
                existing = target.read_text(encoding="utf-8").replace("\r\n", "\n")
                if existing != content:
                    drifted.append(rel)
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            with open(target, "w", encoding="utf-8", newline="\n") as fp:
                fp.write(content)

    if args.check:
        if drifted:
            print("Bindings out of date:", file=sys.stderr)
            for rel in drifted:
                print(f"  - {rel}", file=sys.stderr)
            print("Run `python3 build-scripts/gen-bindings.py` to regenerate.", file=sys.stderr)
            return 1
        print(f"OK: {len(artifacts)} generated binding artifacts are up to date.")
        return 0

    print(f"Generated {len(artifacts)} binding artifacts in {args.output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
