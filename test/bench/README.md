# SDL-SZ Permanent Microbenchmark Suite

Structured, reproducible microbenchmarks measuring latency (`min`/`p50`/`p95`/`mean` ns), throughput (`MB/s`, `ops/s`), and steady-state heap allocation counts across SDL-SZ hot paths.

> **Upstream Compatibility Rule:** `sdl_bench.c` strictly uses standard public `<SDL3/SDL.h>` APIs so the exact same source compiles cleanly against both SDL-SZ `main` and upstream `libsdl-org/SDL` (`upstream/main`) for apples-to-apples comparisons.

## Quick Local Run

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSDL_STATIC=ON -DSDL_BENCHMARKS=ON
cmake --build build --target sdl-benchmarks --parallel

# Human-readable table
./build/test/bench/sdl_bench

# Machine-parseable JSON output (with system/SIMD metadata)
./build/test/bench/sdl_bench --json

# Filter to specific benchmarks or categories
./build/test/bench/sdl_bench --filter surface --iterations 200

# Quick CI smoke pass via CTest
ctest --test-dir build -R "^bench/" --output-on-failure
```

## Head-to-Head Comparison vs. Upstream SDL3 (with GitHub Dark/Light SVG Charts)

Run the zero-dependency Python A/B harness to build both `upstream/main` (in an isolated worktree under `.agents/temp/bench-compare/`) and SDL-SZ `main` with identical CMake `Release` flags, execute ABBA-interleaved rounds, and regenerate the dual-theme GitHub SVG charts + Markdown report:

```bash
# Run 5 ABBA-interleaved rounds vs upstream/main and update README.md + docs/benchmarks/*
python test/bench/compare_upstream.py --update-readme

# Fetch latest upstream/main first and run 7 rounds for higher precision (pinned to P-core 0 by default; pass --pin-cpu -1 to disable)
python test/bench/compare_upstream.py --fetch --rounds 7 --update-readme

# Re-render SVGs and Markdown from an existing JSON receipt without rebuilding
python test/bench/compare_upstream.py --render-only docs/benchmarks/latest.json --update-readme
```

### Generated Artifacts
- `docs/benchmarks/sdl_sz_vs_upstream_dark.svg` — GitHub dark-mode vector chart
- `docs/benchmarks/sdl_sz_vs_upstream_light.svg` — GitHub light-mode vector chart
- `docs/benchmarks/RESULTS.md` — Full benchmark table and methodology
- `docs/benchmarks/latest.json` — Complete raw + aggregated JSON receipt
