# SDL-SZ Engineering & Contribution Guidelines

Welcome to **SDL-SZ (Super Zerged Edition)** — an independent, performance-obsessed, hardened fork of SDL3.

We judge every contribution strictly by its engineering merit: **correctness, performance, security, maintainability, and test verification**. We do not restrict the engineering tools you use to audit, benchmark, test, or write code; we care that every change is rigorously verified and leaves SDL-SZ **more efficient, more robust, and more secure**.

## Core Engineering Pillars

1. **Efficiency**:
   - Eliminate unnecessary allocations, copies, syscalls, and lock contention on hot paths.
   - Prefer cache-friendly data layouts and SIMD paths (SSE/AVX/AVX2/AVX-512/NEON/SVE2) with clean scalar fallbacks.
   - Back performance claims with reproducible benchmarks or profiling data.

2. **Robustness**:
   - Every bug fix should include a targeted regression test (under `test/regression/` or `test/testautomation_*.c`).
   - Handle allocation failures (`OOM`), integer edge cases, re-entrant callbacks/event watchers, and subsystem teardown cleanly.
   - Respect compiler warnings and adopt strict diagnostics (`SDL_NODISCARD`, format checks, thread-safety annotations, static analysis).

3. **Security**:
   - Treat all external data as untrusted: files (BMP, WAV, shaders, mappings), clipboard/drop payloads, HID/USB descriptors, environment variables, IPC/windowing protocol messages, and URIs.
   - Guard all size/stride/pitch/offset arithmetic against signed and unsigned integer overflows before allocating or copying.
   - Eliminate use-after-free, double-free, buffer over-reads/over-writes, and undefined behavior.

## Build & Verification

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSDL_STATIC=ON -DSDL_TESTS=ON -DSDL_TEST_LIBRARY=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure -j 8
```

When modifying core subsystems, run targeted suites directly:

```bash
# Run specific testautomation suites headless
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy ./build/test/testautomation --filter <suite>

# Run specific regression tests
ctest --test-dir build -R "regression/<subsystem>" --output-on-failure
```

Where supported by your platform/toolchain, also test with `-DSDL_ASAN=ON` / `-DSDL_UBSAN=ON`.

## Upstream Benchmarking & README Graph Policy

Tracking verifiable, apples-to-apples performance against upstream `libsdl-org/SDL` (`upstream/main`) is a **standing engineering responsibility for all agents** working on SDL-SZ:

1. **When to Run Upstream Comparisons**:
   - Whenever you ship performance optimizations, SIMD kernels, allocator/lock-contention reductions, hot-path refactors, or substantial multi-subsystem rounds, run the head-to-head A/B benchmark runner:
     ```bash
     python test/bench/compare_upstream.py --update-readme
     ```
   - Use `--fetch` when refreshing against the latest `upstream/main` commit, or `--rounds N` (default `5` ABBA-interleaved rounds) for extra statistical precision.
2. **Keep `test/bench/sdl_bench.c` 100% Upstream-Compatible**:
   - Only call standard public `<SDL3/SDL.h>` APIs inside [test/bench/sdl_bench.c](test/bench/sdl_bench.c) so the exact same harness compiles and links cleanly against both SDL-SZ `main` and `upstream/main` with identical `Release` flags.
   - When optimizing a hot path not yet covered by `sdl_bench.c`, add a deterministic, zero-leak, public-API benchmark case to `sdl_bench.c` before measuring.
3. **Refresh the Embedded GitHub README Graph Honestly**:
   - `compare_upstream.py --update-readme` writes dual-theme GitHub-native SVGs ([docs/benchmarks/sdl_sz_vs_upstream_dark.svg](docs/benchmarks/sdl_sz_vs_upstream_dark.svg) and [docs/benchmarks/sdl_sz_vs_upstream_light.svg](docs/benchmarks/sdl_sz_vs_upstream_light.svg)), the full table ([docs/benchmarks/RESULTS.md](docs/benchmarks/RESULTS.md)), the JSON receipt ([docs/benchmarks/latest.json](docs/benchmarks/latest.json)), and updates the `<!-- BENCHMARKS:START --> ... <!-- BENCHMARKS:END -->` block in [README.md](README.md).
   - Report honest numbers — never hide regressions or cherry-pick benchmarks. If a change regresses a hot path, investigate and fix it before shipping.
   - Keep temporary upstream worktrees and scratch builds strictly inside `.agents/temp/` (gitignored).

## Code Style & Licensing

- Follow the repository `.clang-format` and `.editorconfig` conventions.
- All contributions are licensed under the **zlib license** ([LICENSE.txt](LICENSE.txt)).
- Keep commits atomic, well-scoped, and descriptive, with clear root-cause explanations for fixes.
