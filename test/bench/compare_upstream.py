#!/usr/bin/env python3
"""
SDL-SZ vs Upstream SDL3 Head-to-Head Benchmark Runner & Dual-Theme SVG Graph Generator.

Builds both upstream SDL3 (in an isolated git worktree under .agents/temp/) and
SDL-SZ using identical CMake/compiler flags and the exact same public-API
`test/bench/sdl_bench.c` harness, runs ABBA-interleaved multi-round trials to
eliminate CPU thermal/turbo bias, and generates:

  - docs/benchmarks/sdl_sz_vs_upstream_dark.svg   (GitHub dark-mode vector chart)
  - docs/benchmarks/sdl_sz_vs_upstream_light.svg  (GitHub light-mode vector chart)
  - docs/benchmarks/RESULTS.md                    (full Markdown benchmark table)
  - docs/benchmarks/latest.json                   (raw + aggregated JSON receipt)

Pass --update-readme to refresh the embedded benchmark section in README.md.
Zero third-party Python dependencies (pure Python 3 standard library).
"""

from __future__ import annotations

import argparse
import ctypes
import datetime
import html
import json
import math
import os
import platform
import shutil
import statistics
import subprocess
import sys
from pathlib import Path
from typing import Any


CATEGORY_ORDER = [
    ("render", "Software Renderer"),
    ("surface", "Surface, Blit & YUV"),
    ("memory", "Memory & SIMD"),
    ("audio", "Audio & DSP"),
    ("io", "I/O Streams"),
    ("events", "Events"),
    ("hashtable", "Hash Table & Properties"),
    ("stdlib", "Stdlib"),
]

BENCH_WRAPPER_CMAKE = """\
cmake_minimum_required(VERSION 3.16)
project(sdl_ab_bench C)

set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(SDL_FUZZERS OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_WERROR OFF CACHE BOOL "" FORCE)

add_subdirectory("${SDL_SRC_DIR}" sdl_target EXCLUDE_FROM_ALL)

add_executable(sdl_bench "${BENCH_SOURCE}")
target_link_libraries(sdl_bench PRIVATE SDL3::SDL3-static)
"""


def run_cmd(
    cmd: list[str],
    cwd: Path | None = None,
    env: dict[str, str] | None = None,
    capture: bool = False,
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        env=env,
        text=True,
        capture_output=capture,
        check=True,
    )


def get_git_info(repo_root: Path, ref: str) -> dict[str, str]:
    sha = run_cmd(["git", "rev-parse", "--short=10", ref], cwd=repo_root, capture=True).stdout.strip()
    full_sha = run_cmd(["git", "rev-parse", ref], cwd=repo_root, capture=True).stdout.strip()
    date = run_cmd(["git", "show", "-s", "--format=%cs", ref], cwd=repo_root, capture=True).stdout.strip()
    subject = run_cmd(["git", "show", "-s", "--format=%s", ref], cwd=repo_root, capture=True).stdout.strip()
    return {"ref": ref, "sha": sha, "full_sha": full_sha, "date": date, "subject": subject}


def detect_build_env() -> dict[str, str]:
    env = os.environ.copy()
    if platform.system() != "Windows":
        return env
    if shutil.which("cl.exe", path=env.get("PATH", "")):
        return env

    vcvars_candidates: list[Path] = []
    vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if vswhere.is_file():
        try:
            res = run_cmd(
                [
                    str(vswhere),
                    "-latest",
                    "-products",
                    "*",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                ],
                capture=True,
            )
            install_path = res.stdout.strip()
            if install_path:
                vcvars_candidates.append(Path(install_path) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat")
        except subprocess.CalledProcessError:
            pass

    for edition in ("Enterprise", "Professional", "Community", "BuildTools"):
        vcvars_candidates.append(
            Path(rf"C:\Program Files\Microsoft Visual Studio\2022\{edition}\VC\Auxiliary\Build\vcvars64.bat")
        )

    for vcvars in vcvars_candidates:
        if vcvars.is_file():
            cmd_str = f'cmd.exe /d /s /c "call "{vcvars}" >nul && set"'
            res = subprocess.run(
                cmd_str,
                text=True,
                capture_output=True,
                check=True,
            )
            new_env: dict[str, str] = {}
            for line in res.stdout.splitlines():
                if "=" in line:
                    k, v = line.split("=", 1)
                    if k:
                        new_env[k] = v
            return new_env
    return env


def detect_cpu_name() -> str:
    sys_name = platform.system()
    if sys_name == "Windows":
        try:
            res = run_cmd(
                [
                    "powershell",
                    "-NoProfile",
                    "-Command",
                    "(Get-CimInstance Win32_Processor | Select-Object -First 1 -ExpandProperty Name).Trim()",
                ],
                capture=True,
            )
            name = res.stdout.strip()
            if name:
                return " ".join(name.split())
        except Exception:
            pass
    elif sys_name == "Linux":
        try:
            for line in Path("/proc/cpuinfo").read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.lower().startswith("model name") and ":" in line:
                    return " ".join(line.split(":", 1)[1].strip().split())
        except Exception:
            pass
    elif sys_name == "Darwin":
        try:
            res = run_cmd(["sysctl", "-n", "machdep.cpu.brand_string"], capture=True)
            if res.stdout.strip():
                return " ".join(res.stdout.strip().split())
        except Exception:
            pass
    return platform.processor() or platform.machine()


def detect_compiler_label(build_dir: Path) -> str:
    cache_path = build_dir / "CMakeCache.txt"
    if not cache_path.is_file():
        return "C compiler"
    compiler_id = ""
    compiler_path = ""
    for line in cache_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        if line.startswith("CMAKE_C_COMPILER:FILEPATH="):
            compiler_path = line.split("=", 1)[1].strip()
        elif line.startswith("CMAKE_C_COMPILER_ID:"):
            compiler_id = line.split("=", 1)[1].strip()
    lower = compiler_path.lower()
    if "cl.exe" in lower or compiler_id == "MSVC":
        return "MSVC x64"
    if "clang" in lower or "Clang" in compiler_id:
        return "AppleClang" if platform.system() == "Darwin" else "Clang"
    if "gcc" in lower or compiler_id == "GNU":
        return "GCC"
    return compiler_id or "C compiler"


def ensure_upstream_worktree(repo_root: Path, worktree_dir: Path, upstream_ref: str) -> None:
    target_sha = run_cmd(["git", "rev-parse", upstream_ref], cwd=repo_root, capture=True).stdout.strip()
    if worktree_dir.exists():
        try:
            cur_sha = run_cmd(["git", "rev-parse", "HEAD"], cwd=worktree_dir, capture=True).stdout.strip()
            if cur_sha == target_sha:
                return
            print(f"[bench] Updating upstream worktree {worktree_dir} -> {target_sha[:10]}")
            run_cmd(["git", "checkout", "--detach", target_sha], cwd=worktree_dir)
            return
        except subprocess.CalledProcessError:
            shutil.rmtree(worktree_dir, ignore_errors=True)
            try:
                run_cmd(["git", "worktree", "prune"], cwd=repo_root)
            except subprocess.CalledProcessError:
                pass

    worktree_dir.parent.mkdir(parents=True, exist_ok=True)
    print(f"[bench] Creating detached upstream worktree at {worktree_dir} ({upstream_ref} = {target_sha[:10]})")
    run_cmd(["git", "worktree", "add", "--detach", str(worktree_dir), target_sha], cwd=repo_root)


def build_bench_binary(
    label: str,
    sdl_src_dir: Path,
    bench_source: Path,
    wrapper_dir: Path,
    build_dir: Path,
    build_type: str,
    build_env: dict[str, str],
) -> Path:
    wrapper_dir.mkdir(parents=True, exist_ok=True)
    cmake_lists = wrapper_dir / "CMakeLists.txt"
    if not cmake_lists.is_file() or cmake_lists.read_text(encoding="utf-8") != BENCH_WRAPPER_CMAKE:
        cmake_lists.write_text(BENCH_WRAPPER_CMAKE, encoding="utf-8")

    generator = "Ninja" if shutil.which("ninja", path=build_env.get("PATH", "")) else None
    configure_cmd = [
        "cmake",
        "-S",
        str(wrapper_dir),
        "-B",
        str(build_dir),
        f"-DCMAKE_BUILD_TYPE={build_type}",
        f"-DSDL_SRC_DIR={sdl_src_dir.as_posix()}",
        f"-DBENCH_SOURCE={bench_source.as_posix()}",
    ]
    if generator:
        configure_cmd.extend(["-G", generator])

    print(f"[bench] Configuring {label} ({build_type})...")
    run_cmd(configure_cmd, env=build_env)
    print(f"[bench] Building {label} sdl_bench...")
    run_cmd(["cmake", "--build", str(build_dir), "--target", "sdl_bench", "--parallel"], env=build_env)

    exe_name = "sdl_bench.exe" if platform.system() == "Windows" else "sdl_bench"
    candidates = [
        build_dir / exe_name,
        build_dir / build_type / exe_name,
    ]
    for cand in candidates:
        if cand.is_file():
            return cand
    raise FileNotFoundError(f"Could not find built {exe_name} in {build_dir}")


def apply_benchmark_pinning(pin_cpu: int) -> str:
    """Pin current process (and inherited child processes) to a single performance core
    and disable Windows EcoQoS throttling to eliminate hybrid P-core/E-core jitter."""
    if pin_cpu < 0:
        return "unpinned"
    sys_name = platform.system()
    if sys_name == "Windows":
        try:
            kernel32 = ctypes.windll.kernel32
            hproc = kernel32.GetCurrentProcess()
            mask = ctypes.c_size_t(1 << pin_cpu)
            kernel32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            kernel32.SetProcessAffinityMask.restype = ctypes.c_int
            ok = kernel32.SetProcessAffinityMask(hproc, mask)

            # Disable Windows 11 EcoQoS (ProcessPowerThrottling = 4)
            class PROCESS_POWER_THROTTLING_STATE(ctypes.Structure):
                _fields_ = [
                    ("Version", ctypes.c_uint32),
                    ("ControlMask", ctypes.c_uint32),
                    ("StateMask", ctypes.c_uint32),
                ]

            state = PROCESS_POWER_THROTTLING_STATE(1, 1, 0)  # Version=1, ControlMask=EXECUTION_SPEED, StateMask=0
            kernel32.SetProcessInformation.argtypes = [
                ctypes.c_void_p,
                ctypes.c_int,
                ctypes.c_void_p,
                ctypes.c_uint32,
            ]
            kernel32.SetProcessInformation.restype = ctypes.c_int
            kernel32.SetProcessInformation(hproc, 4, ctypes.byref(state), ctypes.sizeof(state))
            return f"CPU {pin_cpu} (High priority, EcoQoS off)" if ok else "unpinned"
        except Exception:
            return "unpinned"
    elif hasattr(os, "sched_setaffinity"):
        try:
            os.sched_setaffinity(0, {pin_cpu})
            return f"CPU {pin_cpu}"
        except Exception:
            return "unpinned"
    return "unpinned"


def run_single_pass(
    exe: Path,
    iterations: int,
    warmup: int,
    bench_filter: str | None,
    quick: bool,
    high_priority: bool = True,
) -> dict[str, Any]:
    cmd = [str(exe), "--json", "--warmup", str(warmup)]
    if quick:
        cmd.append("--quick")
    if iterations > 0:
        cmd.extend(["--iterations", str(iterations)])
    if bench_filter:
        cmd.extend(["--filter", bench_filter])

    env = os.environ.copy()
    env["SDL_VIDEODRIVER"] = "dummy"
    env["SDL_AUDIODRIVER"] = "dummy"
    env["SDL_VIDEO_DRIVER"] = "dummy"
    env["SDL_AUDIO_DRIVER"] = "dummy"

    creationflags = 0
    if high_priority and platform.system() == "Windows":
        creationflags = getattr(subprocess, "HIGH_PRIORITY_CLASS", 0)

    res = subprocess.run(
        cmd,
        env=env,
        text=True,
        capture_output=True,
        check=True,
        creationflags=creationflags,
    )
    return json.loads(res.stdout)


def aggregate_rounds(rounds_data: list[dict[str, Any]]) -> dict[str, dict[str, Any]]:
    by_name: dict[str, list[dict[str, Any]]] = {}
    order: list[str] = []
    for rd in rounds_data:
        for b in rd.get("benchmarks", []):
            name = b["name"]
            if name not in by_name:
                by_name[name] = []
                order.append(name)
            by_name[name].append(b)

    agg: dict[str, dict[str, Any]] = {}
    for name in order:
        samples = by_name[name]
        p50s = [s["p50_ns"] for s in samples]
        p95s = [s["p95_ns"] for s in samples]
        mins = [s["min_ns"] for s in samples]
        means = [s["mean_ns"] for s in samples]
        mbs = [s["throughput_mbs"] for s in samples]
        ops = [s["ops_per_sec"] for s in samples]
        allocs = [s["allocs"] for s in samples]
        agg[name] = {
            "name": name,
            "category": samples[0]["category"],
            "iterations": samples[0]["iterations"],
            "rounds": len(samples),
            "min_ns": min(mins),
            "p50_ns": statistics.median(p50s),
            "p50_rounds_ns": p50s,
            "p95_ns": statistics.median(p95s),
            "mean_ns": statistics.median(means),
            "throughput_mbs": statistics.median(mbs),
            "ops_per_sec": statistics.median(ops),
            "allocs": max(allocs),
        }
    return agg


def compute_comparison(
    upstream_rounds: list[dict[str, Any]],
    sz_rounds: list[dict[str, Any]],
) -> dict[str, Any]:
    up_agg = aggregate_rounds(upstream_rounds)
    sz_agg = aggregate_rounds(sz_rounds)

    entries: list[dict[str, Any]] = []
    for name, sz in sz_agg.items():
        if name not in up_agg:
            continue
        up = up_agg[name]
        up_p50 = max(up["p50_ns"], 1.0)
        sz_p50 = max(sz["p50_ns"], 1.0)
        speedup = up_p50 / sz_p50
        delta_pct = ((sz_p50 - up_p50) / up_p50) * 100.0
        entries.append(
            {
                "name": name,
                "category": sz["category"],
                "iterations": sz["iterations"],
                "rounds": sz["rounds"],
                "upstream_min_ns": up["min_ns"],
                "upstream_p50_ns": up["p50_ns"],
                "upstream_p95_ns": up["p95_ns"],
                "upstream_mbs": up["throughput_mbs"],
                "upstream_allocs": up["allocs"],
                "sz_min_ns": sz["min_ns"],
                "sz_p50_ns": sz["p50_ns"],
                "sz_p95_ns": sz["p95_ns"],
                "sz_mbs": sz["throughput_mbs"],
                "sz_allocs": sz["allocs"],
                "speedup": speedup,
                "delta_pct": delta_pct,
            }
        )

    cat_rank = {c: idx for idx, (c, _) in enumerate(CATEGORY_ORDER)}
    entries.sort(key=lambda e: (cat_rank.get(e["category"], 99), -e["speedup"], e["name"]))

    speedups = [e["speedup"] for e in entries if e["speedup"] > 0]
    geomean = math.exp(sum(math.log(x) for x in speedups) / len(speedups)) if speedups else 1.0
    peak = max(entries, key=lambda e: e["speedup"]) if entries else None
    faster_count = sum(1 for e in entries if e["speedup"] >= 1.05)
    parity_count = sum(1 for e in entries if 0.95 < e["speedup"] < 1.05)
    slower_count = sum(1 for e in entries if e["speedup"] <= 0.95)
    zero_alloc_count = sum(1 for e in entries if e["sz_allocs"] == 0)

    return {
        "summary": {
            "total": len(entries),
            "geomean_speedup": geomean,
            "peak_speedup": peak["speedup"] if peak else 1.0,
            "peak_name": peak["name"] if peak else "",
            "faster_count": faster_count,
            "parity_count": parity_count,
            "slower_count": slower_count,
            "zero_alloc_count": zero_alloc_count,
        },
        "entries": entries,
    }


def fmt_ns(ns: float) -> str:
    if ns >= 1_000_000.0:
        return f"{ns / 1_000_000.0:.2f} ms"
    if ns >= 1_000.0:
        val = ns / 1_000.0
        return f"{val:.1f} µs" if val >= 100.0 else f"{val:.2f} µs"
    return f"{ns:.0f} ns"


def fmt_speedup(s: float) -> str:
    if s >= 10.0:
        return f"{s:.1f}×"
    return f"{s:.2f}×"


def render_svg(report: dict[str, Any], theme: str) -> str:
    dark = theme == "dark"
    p = (
        {
            "bg": "#0d1117",
            "card": "#161b22",
            "border": "#30363d",
            "divider": "#21262d",
            "grid": "#21262d",
            "baseline": "#8b949e",
            "title": "#f0f6fc",
            "text": "#e6edf3",
            "muted": "#8b949e",
            "cat_bg": "#161b22",
            "cat_text": "#79c0ff",
            "win_hi_a": "#10b981",
            "win_hi_b": "#22d3ee",
            "win_lo_a": "#059669",
            "win_lo_b": "#34d399",
            "win_text": "#3fb950",
            "win_hi_text": "#39d3d3",
            "parity_bar": "#484f58",
            "parity_text": "#8b949e",
            "slow_a": "#da3633",
            "slow_b": "#f85149",
            "slow_text": "#f85149",
            "badge_bg": "#1f2937",
            "kpi_accent": "#22d3ee",
        }
        if dark
        else {
            "bg": "#ffffff",
            "card": "#f6f8fa",
            "border": "#d0d7de",
            "divider": "#eaeef2",
            "grid": "#eaeef2",
            "baseline": "#57606a",
            "title": "#1f2328",
            "text": "#1f2328",
            "muted": "#57606a",
            "cat_bg": "#f6f8fa",
            "cat_text": "#0969da",
            "win_hi_a": "#059669",
            "win_hi_b": "#0891b2",
            "win_lo_a": "#1a7f37",
            "win_lo_b": "#2da44e",
            "win_text": "#1a7f37",
            "win_hi_text": "#057a85",
            "parity_bar": "#afb8c1",
            "parity_text": "#57606a",
            "slow_a": "#cf222e",
            "slow_b": "#fa4549",
            "slow_text": "#cf222e",
            "badge_bg": "#eef2f6",
            "kpi_accent": "#0969da",
        }
    )

    entries: list[dict[str, Any]] = report["entries"]
    summary = report["summary"]
    meta = report["meta"]

    # Group entries by category in display order
    cat_titles = dict(CATEGORY_ORDER)
    grouped: list[tuple[str, list[dict[str, Any]]]] = []
    seen: dict[str, list[dict[str, Any]]] = {}
    for e in entries:
        c = e["category"]
        if c not in seen:
            seen[c] = []
            grouped.append((cat_titles.get(c, c.title()), seen[c]))
        seen[c].append(e)

    # Compute log2 x-axis bounds cleanly
    max_s = max((e["speedup"] for e in entries), default=2.0)
    min_s = min((e["speedup"] for e in entries), default=1.0)
    max_exp = max(2, math.ceil(math.log2(max(max_s * 1.15, 2.0))))
    min_exp = -1 if min_s < 0.75 else -0.5

    width = 920
    pad_x = 28
    label_x = pad_x
    plot_left = 256
    plot_right = 656
    plot_w = plot_right - plot_left
    readout_speedup_x = 730
    readout_time_x = width - pad_x

    def x_for(speedup: float) -> float:
        clamped = max(2.0**min_exp, min(2.0**max_exp, speedup))
        frac = (math.log2(clamped) - min_exp) / (max_exp - min_exp)
        return plot_left + frac * plot_w

    base_x = x_for(1.0)

    # Vertical layout
    header_h = 158
    axis_h = 26
    cat_h = 26
    row_h = 26
    cat_gap = 6
    footer_h = 46

    total_rows_h = sum(cat_h + len(items) * row_h + cat_gap for _, items in grouped)
    plot_top = header_h + axis_h
    plot_bottom = plot_top + total_rows_h
    height = plot_bottom + footer_h

    font_sans = "-apple-system, BlinkMacSystemFont, 'Segoe UI', Helvetica, Arial, sans-serif"
    font_mono = "ui-monospace, SFMono-Regular, 'SF Mono', Menlo, Consolas, monospace"

    out: list[str] = []
    out.append(
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
        f'viewBox="0 0 {width} {height}" role="img" '
        f'aria-label="SDL-SZ vs Upstream SDL3 Performance Benchmarks">'
    )
    out.append("  <defs>")
    out.append(
        f'    <linearGradient id="gradWinHi" x1="0%" y1="0%" x2="100%" y2="0%">'
        f'<stop offset="0%" stop-color="{p["win_hi_a"]}"/>'
        f'<stop offset="100%" stop-color="{p["win_hi_b"]}"/></linearGradient>'
    )
    out.append(
        f'    <linearGradient id="gradWinLo" x1="0%" y1="0%" x2="100%" y2="0%">'
        f'<stop offset="0%" stop-color="{p["win_lo_a"]}"/>'
        f'<stop offset="100%" stop-color="{p["win_lo_b"]}"/></linearGradient>'
    )
    out.append(
        f'    <linearGradient id="gradSlow" x1="100%" y1="0%" x2="0%" y2="0%">'
        f'<stop offset="0%" stop-color="{p["slow_a"]}"/>'
        f'<stop offset="100%" stop-color="{p["slow_b"]}"/></linearGradient>'
    )
    out.append("  </defs>")

    # Background card
    out.append(
        f'  <rect x="0.5" y="0.5" width="{width - 1}" height="{height - 1}" rx="12" '
        f'fill="{p["bg"]}" stroke="{p["border"]}" stroke-width="1"/>'
    )

    # Title & subtitle
    sz_sha = html.escape(meta["sdl_sz"]["sha"])
    up_sha = html.escape(meta["upstream"]["sha"])
    cpu_short = meta["cpu"]
    if len(cpu_short) > 42:
        cpu_short = cpu_short[:41] + "…"
    subtitle = (
        f"SDL-SZ ({sz_sha}) vs upstream/main ({up_sha}) · "
        f"{meta['platform']} · {meta['compiler']} · {meta['build_type']} · {cpu_short}"
    )
    out.append(
        f'  <text x="{pad_x}" y="36" fill="{p["title"]}" font-family="{font_sans}" '
        f'font-size="19" font-weight="700">SDL-SZ vs. Upstream SDL3 — Performance Benchmarks</text>'
    )
    out.append(
        f'  <text x="{pad_x}" y="57" fill="{p["muted"]}" font-family="{font_sans}" '
        f'font-size="12">{html.escape(subtitle)}</text>'
    )

    # 4 KPI Cards
    kpi_y = 74
    kpi_h = 64
    kpi_gap = 12
    kpi_w = (width - 2 * pad_x - 3 * kpi_gap) / 4.0

    kpis = [
        (
            "GEOMEAN SPEEDUP",
            fmt_speedup(summary["geomean_speedup"]),
            f"across {summary['total']} hot-path benchmarks",
            p["win_hi_text"] if summary["geomean_speedup"] >= 1.05 else p["title"],
        ),
        (
            "PEAK SPEEDUP",
            fmt_speedup(summary["peak_speedup"]),
            summary["peak_name"],
            p["win_hi_text"],
        ),
        (
            "WIN / PARITY / SLOWER",
            f"{summary['faster_count']} / {summary['parity_count']} / {summary['slower_count']}",
            "±5% parity band (median p50)",
            p["win_text"] if summary["slower_count"] == 0 else p["title"],
        ),
        (
            "STEADY-STATE ALLOCS",
            f"{summary['zero_alloc_count']}/{summary['total']} zero",
            f"{meta['rounds']} ABBA rounds · headless dummy",
            p["kpi_accent"],
        ),
    ]

    for i, (k_label, k_val, k_sub, k_col) in enumerate(kpis):
        kx = pad_x + i * (kpi_w + kpi_gap)
        out.append(
            f'  <rect x="{kx:.1f}" y="{kpi_y}" width="{kpi_w:.1f}" height="{kpi_h}" rx="8" '
            f'fill="{p["card"]}" stroke="{p["border"]}" stroke-width="1"/>'
        )
        out.append(
            f'  <text x="{kx + 14:.1f}" y="{kpi_y + 19}" fill="{p["muted"]}" font-family="{font_sans}" '
            f'font-size="10" font-weight="600" letter-spacing="0.6">{html.escape(k_label)}</text>'
        )
        out.append(
            f'  <text x="{kx + 14:.1f}" y="{kpi_y + 42}" fill="{k_col}" font-family="{font_mono}" '
            f'font-size="18" font-weight="700">{html.escape(k_val)}</text>'
        )
        sub_disp = k_sub if len(k_sub) <= 30 else k_sub[:29] + "…"
        out.append(
            f'  <text x="{kx + 14:.1f}" y="{kpi_y + 56}" fill="{p["muted"]}" font-family="{font_sans}" '
            f'font-size="10.5">{html.escape(sub_disp)}</text>'
        )

    # Axis ticks & vertical gridlines (log2 scale).
    # Keep subtle gridlines at every power of two, but thin tick labels when the
    # log2 span is wide (>= 7, e.g. 256x..1024x peaks) so adjacent labels never overlap.
    exp_step = 2 if max_exp >= 7 else 1
    ticks: list[tuple[float, str, bool]] = []
    if min_exp <= -1:
        ticks.append((0.5, "0.5×", True))
    for exp in range(0, max_exp + 1):
        val = float(2**exp)
        show_lbl = (exp == 0) or (exp == max_exp) or (exp % exp_step == 0 and (max_exp - exp) >= exp_step)
        if exp == 0:
            lbl = "1× (Upstream)" if exp_step == 1 else "1×"
        else:
            lbl = f"{int(val)}×"
        ticks.append((val, lbl, show_lbl))

    out.append(
        f'  <text x="{label_x}" y="{header_h + 16}" fill="{p["muted"]}" font-family="{font_sans}" '
        f'font-size="11" font-weight="600">BENCHMARK</text>'
    )
    out.append(
        f'  <text x="{readout_speedup_x}" y="{header_h + 16}" text-anchor="end" fill="{p["muted"]}" '
        f'font-family="{font_sans}" font-size="11" font-weight="600">SPEEDUP</text>'
    )
    out.append(
        f'  <text x="{readout_time_x}" y="{header_h + 16}" text-anchor="end" fill="{p["muted"]}" '
        f'font-family="{font_sans}" font-size="11" font-weight="600">SDL-SZ vs UPSTREAM (p50)</text>'
    )

    for val, lbl, show_lbl in ticks:
        tx = x_for(val)
        is_base = abs(val - 1.0) < 1e-6
        stroke = p["baseline"] if is_base else p["grid"]
        dash = ' stroke-dasharray="4,3"' if is_base else ""
        sw = "1.25" if is_base else "1"
        out.append(
            f'  <line x1="{tx:.1f}" y1="{plot_top - 4}" x2="{tx:.1f}" y2="{plot_bottom - 4}" '
            f'stroke="{stroke}" stroke-width="{sw}"{dash}/>'
        )
        if show_lbl:
            anchor = "middle"
            if val == ticks[-1][0]:
                anchor = "end"
            out.append(
                f'  <text x="{tx:.1f}" y="{header_h + 16}" text-anchor="{anchor}" '
                f'fill="{p["text"] if is_base else p["muted"]}" font-family="{font_mono}" '
                f'font-size="10.5" font-weight="{"600" if is_base else "400"}">{html.escape(lbl)}</text>'
            )

    out.append(
        f'  <line x1="{pad_x}" y1="{plot_top - 4}" x2="{width - pad_x}" y2="{plot_top - 4}" '
        f'stroke="{p["border"]}" stroke-width="1"/>'
    )

    # Category sections & bars
    y = float(plot_top)
    for cat_name, items in grouped:
        out.append(
            f'  <rect x="{pad_x}" y="{y + 2:.1f}" width="{width - 2 * pad_x}" height="{cat_h - 4}" '
            f'rx="4" fill="{p["cat_bg"]}" opacity="0.85"/>'
        )
        out.append(
            f'  <text x="{label_x + 8}" y="{y + 17:.1f}" fill="{p["cat_text"]}" '
            f'font-family="{font_sans}" font-size="11" font-weight="700" letter-spacing="0.4">'
            f'{html.escape(cat_name.upper())}</text>'
        )
        y += cat_h

        for e in items:
            s = e["speedup"]
            bar_x = x_for(s)
            bar_y = y + 5.0
            bar_h = 15.0

            if s >= 2.0:
                fill = "url(#gradWinHi)"
                sp_col = p["win_hi_text"]
            elif s >= 1.05:
                fill = "url(#gradWinLo)"
                sp_col = p["win_text"]
            elif s <= 0.95:
                fill = "url(#gradSlow)"
                sp_col = p["slow_text"]
            else:
                fill = p["parity_bar"]
                sp_col = p["parity_text"]

            # Row label
            out.append(
                f'  <text x="{label_x + 8}" y="{y + 16.5:.1f}" fill="{p["text"]}" '
                f'font-family="{font_mono}" font-size="11.5">{html.escape(e["name"])}</text>'
            )

            # Bar anchored at 1.0x baseline
            if abs(bar_x - base_x) < 3.0:
                # Parity marker pill centered at 1.0x
                out.append(
                    f'  <rect x="{base_x - 3.0:.1f}" y="{bar_y + 2.0:.1f}" width="6.0" height="{bar_h - 4.0:.1f}" '
                    f'rx="3" fill="{fill}"/>'
                )
            elif bar_x > base_x:
                bw = bar_x - base_x
                out.append(
                    f'  <rect x="{base_x:.1f}" y="{bar_y:.1f}" width="{bw:.1f}" height="{bar_h:.1f}" '
                    f'rx="3.5" fill="{fill}"/>'
                )
            else:
                bw = base_x - bar_x
                out.append(
                    f'  <rect x="{bar_x:.1f}" y="{bar_y:.1f}" width="{bw:.1f}" height="{bar_h:.1f}" '
                    f'rx="3.5" fill="{fill}"/>'
                )

            # Speedup readout + exact timing comparison
            out.append(
                f'  <text x="{readout_speedup_x}" y="{y + 16.5:.1f}" text-anchor="end" '
                f'fill="{sp_col}" font-family="{font_mono}" font-size="12" font-weight="700">'
                f'{html.escape(fmt_speedup(s))}</text>'
            )
            timing_str = f"{fmt_ns(e['sz_p50_ns'])} vs {fmt_ns(e['upstream_p50_ns'])}"
            out.append(
                f'  <text x="{readout_time_x}" y="{y + 16.5:.1f}" text-anchor="end" '
                f'fill="{p["muted"]}" font-family="{font_mono}" font-size="11">'
                f'{html.escape(timing_str)}</text>'
            )
            y += row_h

        y += cat_gap

    # Footer
    footer_y = plot_bottom + 8
    out.append(
        f'  <line x1="{pad_x}" y1="{footer_y - 8}" x2="{width - pad_x}" y2="{footer_y - 8}" '
        f'stroke="{p["divider"]}" stroke-width="1"/>'
    )
    left_foot = (
        f"Log₂ scale (1× = upstream, >1× = SDL-SZ faster) · Median p50 over {meta['rounds']} rounds · "
        f"{meta['generated_utc'][:10]}"
    )
    right_foot = "Reproduce: python test/bench/compare_upstream.py"
    out.append(
        f'  <text x="{pad_x}" y="{footer_y + 16}" fill="{p["muted"]}" font-family="{font_sans}" '
        f'font-size="10.5">{html.escape(left_foot)}</text>'
    )
    out.append(
        f'  <text x="{width - pad_x}" y="{footer_y + 16}" text-anchor="end" fill="{p["muted"]}" '
        f'font-family="{font_mono}" font-size="10.5">{html.escape(right_foot)}</text>'
    )

    out.append("</svg>\n")
    return "\n".join(out)


def describe_outcomes(summary: dict[str, Any]) -> str:
    faster, parity, slower = summary["faster_count"], summary["parity_count"], summary["slower_count"]
    if not slower:
        if not parity:
            return "SDL-SZ ran faster in every benchmark."
        if not faster:
            return "All results were within ±5% of upstream."
        return f"It ran faster in {faster} and stayed within ±5% of upstream in the remaining {parity}."
    return f"It ran faster in {faster}, stayed within ±5% in {parity}, and ran slower in {slower}."


def render_results_markdown(report: dict[str, Any]) -> str:
    meta = report["meta"]
    summary = report["summary"]
    lines = [
        "# SDL-SZ vs. Upstream SDL3 — Benchmark Results",
        "",
        '<p align="center">',
        "  <picture>",
        '    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">',
        '    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">',
        '    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">',
        "  </picture>",
        "</p>",
        "",
        "## Environment & Methodology",
        "",
        f"SDL-SZ `{meta['sdl_sz']['sha']}` ({meta['sdl_sz']['date']}) vs. `{meta['upstream']['ref']}` "
        f"`{meta['upstream']['sha']}` ({meta['upstream']['date']})",
        "",
        f"- **Host** · {meta['platform']} · {meta['cpu']} ({meta['cpu_cores']} logical cores) · {meta['simd_summary']} · {meta.get('pinned_cpu', 'unpinned')}",
        f"- **Build** · Both static libraries used CMake `{meta['build_type']}` with {meta['compiler']} and the same public-API harness, `test/bench/sdl_bench.c`.",
        f"- **Timing** · Each of the {meta['rounds']} rounds ran both builds with dummy video and audio drivers. "
        "The order alternated each round. The table reports the median of each build's per-round p50 times.",
        "- **Allocations** · Counts include allocation and reallocation calls across all timed iterations in a round. "
        "The table shows the highest count for each build, excluding setup and warmup.",
        "",
        "## Full Results",
        "",
        f"SDL-SZ recorded a **{fmt_speedup(summary['geomean_speedup'])}** geometric mean speedup across {summary['total']} benchmarks. "
        f"{describe_outcomes(summary)} "
        f"SDL-SZ made no steady-state allocations in {summary['zero_alloc_count']} benchmarks.",
        "",
        "| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MiB/s | Iterations | Allocs (Up / SZ) |",
        "| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    for e in report["entries"]:
        mbs_str = f"{e['sz_mbs']:,.1f}" if e["sz_mbs"] > 0 else "—"
        sp_str = f"**{fmt_speedup(e['speedup'])}**" if e["speedup"] >= 1.05 else fmt_speedup(e["speedup"])
        lines.append(
            f"| `{e['name']}` | {e['category']} | {fmt_ns(e['upstream_p50_ns'])} | "
            f"{fmt_ns(e['sz_p50_ns'])} | {sp_str} | {mbs_str} | "
            f"{e['iterations']} | {e['upstream_allocs']} / {e['sz_allocs']} |"
        )
    lines.extend(
        [
            "",
            "## Reproducing Locally",
            "",
            "```bash",
            "python test/bench/compare_upstream.py --update-readme",
            "```",
            "",
        ]
    )
    return "\n".join(lines)


def render_readme_block(report: dict[str, Any]) -> str:
    meta = report["meta"]
    summary = report["summary"]

    lines = [
        "<!-- BENCHMARKS:START -->",
        '<p align="center">',
        "  <picture>",
        '    <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/sdl_sz_vs_upstream_dark.svg">',
        '    <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/sdl_sz_vs_upstream_light.svg">',
        '    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="docs/benchmarks/sdl_sz_vs_upstream_light.svg" width="100%">',
        "  </picture>",
        "</p>",
        "",
        f"> SDL-SZ `{meta['sdl_sz']['sha']}` recorded a **{fmt_speedup(summary['geomean_speedup'])}** geometric mean speedup "
        f"over `{meta['upstream']['ref']}` `{meta['upstream']['sha']}` across {summary['total']} benchmarks. "
        f"{describe_outcomes(summary)} "
        f"The largest gain was **{fmt_speedup(summary['peak_speedup'])}** on `{summary['peak_name']}`. "
        f"These results cover {meta['rounds']} alternating rounds on {meta['platform']} ({meta['compiler']}, `{meta['build_type']}`).",
        "",
        "<details>",
        "<summary><strong>View full head-to-head numbers &amp; reproduction command</strong></summary>",
        "",
        f"SDL-SZ made no steady-state allocations in {summary['zero_alloc_count']} of {summary['total']} benchmarks. "
        "Allocation totals show the highest count in a timed round for each build.",
        "",
        "| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | Iterations | Allocs (Up / SZ) |",
        "| --- | --- | ---: | ---: | ---: | ---: | ---: |",
    ]
    for e in report["entries"]:
        sp_str = f"**{fmt_speedup(e['speedup'])}**" if e["speedup"] >= 1.05 else fmt_speedup(e["speedup"])
        lines.append(
            f"| `{e['name']}` | {e['category']} | {fmt_ns(e['upstream_p50_ns'])} | "
            f"{fmt_ns(e['sz_p50_ns'])} | {sp_str} | {e['iterations']} | {e['upstream_allocs']} / {e['sz_allocs']} |"
        )
    lines.extend(
        [
            "",
            "[Methodology and full results](docs/benchmarks/RESULTS.md) · [Benchmark data (JSON)](docs/benchmarks/latest.json)",
            "",
            "```bash",
            "# Run an apples-to-apples ABBA-interleaved comparison against upstream/main and refresh the charts",
            "python test/bench/compare_upstream.py --update-readme",
            "```",
            "",
            "</details>",
            "<!-- BENCHMARKS:END -->",
        ]
    )
    return "\n".join(lines)


def update_readme(readme_path: Path, report: dict[str, Any]) -> None:
    content = readme_path.read_text(encoding="utf-8")
    block = render_readme_block(report)
    start_marker = "<!-- BENCHMARKS:START -->"
    end_marker = "<!-- BENCHMARKS:END -->"
    if start_marker in content and end_marker in content:
        before = content.split(start_marker, 1)[0]
        after = content.split(end_marker, 1)[1]
        new_content = before + block + after
    else:
        raise RuntimeError(
            f"Could not find {start_marker} .. {end_marker} markers in {readme_path}"
        )
    readme_path.write_text(new_content, encoding="utf-8", newline="\n")
    print(f"[bench] Updated embedded benchmark section in {readme_path}")


def write_outputs(out_dir: Path, report: dict[str, Any]) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "latest.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
    (out_dir / "sdl_sz_vs_upstream_dark.svg").write_text(render_svg(report, "dark"), encoding="utf-8", newline="\n")
    (out_dir / "sdl_sz_vs_upstream_light.svg").write_text(render_svg(report, "light"), encoding="utf-8", newline="\n")
    (out_dir / "RESULTS.md").write_text(render_results_markdown(report), encoding="utf-8", newline="\n")
    print(f"[bench] Wrote charts and reports to {out_dir}")


def print_console_summary(report: dict[str, Any]) -> None:
    summary = report["summary"]
    print("\n" + "=" * 98)
    print(
        f"SDL-SZ ({report['meta']['sdl_sz']['sha']}) vs Upstream ({report['meta']['upstream']['sha']}) | "
        f"Geomean: {fmt_speedup(summary['geomean_speedup'])} | Peak: {fmt_speedup(summary['peak_speedup'])} ({summary['peak_name']})"
    )
    print("=" * 98)
    print(f"{'Benchmark':<28} {'Category':<10} {'Upstream p50':>13} {'SDL-SZ p50':>13} {'Speedup':>9} {'Allocs':>9}")
    print("-" * 98)
    for e in report["entries"]:
        print(
            f"{e['name']:<28} {e['category']:<10} {fmt_ns(e['upstream_p50_ns']):>13} "
            f"{fmt_ns(e['sz_p50_ns']):>13} {fmt_speedup(e['speedup']):>9} "
            f"{e['upstream_allocs']:>4}/{e['sz_allocs']:<4}"
        )
    print("-" * 98)


def main() -> int:
    parser = argparse.ArgumentParser(description="Benchmark SDL-SZ head-to-head against upstream SDL3.")
    parser.add_argument("--upstream-ref", default="upstream/main", help="Git ref for upstream SDL3 (default: upstream/main)")
    parser.add_argument("--fetch", action="store_true", help="Run `git fetch upstream` before benchmarking")
    parser.add_argument("--build-type", default="Release", help="CMake build type for both trees (default: Release)")
    parser.add_argument("--rounds", type=int, default=5, help="Number of ABBA-interleaved rounds (default: 5)")
    parser.add_argument("--pin-cpu", type=int, default=0, help="Pin benchmark processes to logical CPU N (default: 0 = P-core 0; -1 disables)")
    parser.add_argument("--iterations", type=int, default=0, help="Override per-benchmark iterations (0 = tuned defaults)")
    parser.add_argument("--warmup", type=int, default=8, help="Warmup iterations per benchmark (default: 8)")
    parser.add_argument("--filter", dest="bench_filter", default=None, help="Run only benchmarks matching substring")
    parser.add_argument("--quick", action="store_true", help="Quick pass (2 rounds, --quick iterations)")
    parser.add_argument("--clean", action="store_true", help="Wipe cached .agents/temp/bench-compare builds before running")
    parser.add_argument("--out-dir", default="docs/benchmarks", help="Output directory for SVGs, RESULTS.md, latest.json")
    parser.add_argument("--update-readme", action="store_true", help="Update <!-- BENCHMARKS:START..END --> in README.md")
    parser.add_argument("--render-only", default=None, help="Re-render SVGs/Markdown from an existing JSON file")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parents[2]
    out_dir = (repo_root / args.out_dir).resolve()

    if args.render_only:
        report = json.loads(Path(args.render_only).read_text(encoding="utf-8"))
        write_outputs(out_dir, report)
        print_console_summary(report)
        if args.update_readme:
            update_readme(repo_root / "README.md", report)
        return 0

    if args.fetch:
        print("[bench] Fetching upstream...")
        run_cmd(["git", "fetch", "upstream"], cwd=repo_root)

    temp_root = repo_root / ".agents" / "temp" / "bench-compare"
    if args.clean and temp_root.exists():
        wt = temp_root / "upstream-src"
        if wt.exists():
            try:
                run_cmd(["git", "worktree", "remove", "--force", str(wt)], cwd=repo_root)
            except subprocess.CalledProcessError:
                pass
        shutil.rmtree(temp_root, ignore_errors=True)

    upstream_src = temp_root / "upstream-src"
    ensure_upstream_worktree(repo_root, upstream_src, args.upstream_ref)

    build_env = detect_build_env()
    bench_c = repo_root / "test" / "bench" / "sdl_bench.c"

    up_build = temp_root / f"build-upstream-{args.build_type.lower()}"
    sz_build = temp_root / f"build-sz-{args.build_type.lower()}"

    up_exe = build_bench_binary(
        "upstream",
        upstream_src,
        bench_c,
        temp_root / "wrapper-upstream",
        up_build,
        args.build_type,
        build_env,
    )
    sz_exe = build_bench_binary(
        "SDL-SZ",
        repo_root,
        bench_c,
        temp_root / "wrapper-sz",
        sz_build,
        args.build_type,
        build_env,
    )

    rounds = 2 if args.quick else max(1, args.rounds)
    upstream_rounds: list[dict[str, Any]] = []
    sz_rounds: list[dict[str, Any]] = []

    pin_desc = apply_benchmark_pinning(args.pin_cpu)
    print(f"[bench] Running {rounds} ABBA-interleaved rounds ({pin_desc})...")
    for r in range(rounds):
        order = [("upstream", up_exe, upstream_rounds), ("sdl-sz", sz_exe, sz_rounds)]
        if r % 2 == 1:
            order.reverse()
        for label, exe, sink in order:
            print(f"  round {r + 1}/{rounds}: {label}")
            sink.append(
                run_single_pass(
                    exe,
                    args.iterations,
                    args.warmup,
                    args.bench_filter,
                    args.quick,
                    high_priority=(args.pin_cpu >= 0),
                )
            )

    comp = compute_comparison(upstream_rounds, sz_rounds)
    sz_meta = sz_rounds[0].get("meta", {})
    simd = sz_meta.get("simd", {})
    simd_flags = [k.upper() for k in ("sse2", "avx2", "avx512f", "neon") if simd.get(k)]

    report = {
        "meta": {
            "generated_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "sdl_sz": get_git_info(repo_root, "HEAD"),
            "upstream": get_git_info(repo_root, args.upstream_ref),
            "platform": sz_meta.get("platform") or platform.system(),
            "arch": platform.machine(),
            "cpu": detect_cpu_name(),
            "cpu_cores": sz_meta.get("cpu_cores") or (os.cpu_count() or 0),
            "simd": simd,
            "simd_summary": "/".join(simd_flags) if simd_flags else "Scalar",
            "compiler": detect_compiler_label(sz_build),
            "build_type": args.build_type,
            "rounds": rounds,
            "pinned_cpu": pin_desc,
            "iterations_override": args.iterations,
            "warmup": args.warmup,
        },
        "summary": comp["summary"],
        "entries": comp["entries"],
    }

    write_outputs(out_dir, report)
    print_console_summary(report)

    if args.update_readme:
        update_readme(repo_root / "README.md", report)

    return 0


if __name__ == "__main__":
    sys.exit(main())
