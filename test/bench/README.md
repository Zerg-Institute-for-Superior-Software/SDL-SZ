# SDL-SZ Permanent Microbenchmark Suite

Structured, reproducible microbenchmarks measuring latency (`min`/`p50`/`p95`/`mean` ns), throughput (`MB/s`, `ops/s`), and steady-state heap allocation counts across SDL-SZ hot paths.

## Build & Run

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSDL_STATIC=ON -DSDL_BENCHMARKS=ON
cmake --build build --target sdl-benchmarks --parallel

# Human-readable table
./build/test/bench/sdl_bench

# Machine-parseable JSON output for CI regression tracking
./build/test/bench/sdl_bench --json

# Quick CI smoke pass via CTest
ctest --test-dir build -R "^bench/" --output-on-failure
```
