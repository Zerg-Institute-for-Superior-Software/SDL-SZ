# SDL-SZ — Super Zerged Edition

**SDL-SZ (Super Zerged Edition)** is an independent, supercharged fork of Simple DirectMedia Layer 3 (SDL3).

SDL-SZ is a standalone project with **no intention of merging back upstream**. We exist to **cook hard** and push SDL3 forward without upstream inertia — delivering a cross-platform multimedia, graphics, input, and audio layer that is:

- **More Efficient** — Relentless optimization of hot paths, lower latency across input/audio/rendering/GPU command submission, reduced lock contention and heap allocations, aggressive SIMD/vectorization, and zero-overhead abstractions.
- **More Robust** — Proactive full-codebase bug hunting, mandatory regression tests, strict compiler diagnostics (including `[[nodiscard]]` / `SDL_NODISCARD`, cleaner warning hygiene, and sanitizer coverage), and fixing long-standing platform edge cases instead of deferring them.
- **More Secure** — Defense-in-depth hardening against untrusted input (image/audio/file parsers, HID/USB descriptors, clipboard/URI/drag-and-drop payloads, IPC, and windowing protocols), elimination of use-after-free, integer overflows, out-of-bounds reads/writes, and undefined behavior.

---

## Baseline: 1,653 Hardened Bug Fixes Merged Day One

SDL-SZ starts from upstream SDL3 `main` (`1c9049e0e8`) with the full **`audit/bugfixes`** branch from [**Vittorio Romeo**](https://github.com/vittorioromeo/SDL/tree/audit/bugfixes) merged cleanly with full commit history and authorship preserved:

- **1,653 bugs fixed** (1 Critical, 30 High, 595 Medium, 1,027 Low — including 160 fixes reachable from untrusted input), each paired with a minimal fix and dedicated regression test.
- Full audit report by Vittorio Romeo: [SDL3 Bug Audit Gist](https://gist.github.com/vittorioromeo/a4eb67f05dfab4ae24a9774fe738032a).

---

## Performance vs. Upstream SDL3

SDL-SZ tracks head-to-head performance against upstream `libsdl-org/SDL` (`upstream/main`) using identical compiler/CMake flags, the exact same public-API benchmark harness ([test/bench/sdl_bench.c](test/bench/sdl_bench.c)), and ABBA-interleaved multi-round trials:

<!-- BENCHMARKS:START -->
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="docs/benchmarks/sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

> SDL-SZ `cf0f0258dd` recorded a **4.53×** geometric mean speedup over `upstream/main` `1f7849bc68` across 43 benchmarks. It ran faster in 38 and stayed within ±5% of upstream in the remaining 5. The largest gain was **483.3×** on `crc32_64k`. These results cover 5 alternating rounds on Windows (MSVC x64, `Release`).

<details>
<summary><strong>View full head-to-head numbers &amp; reproduction command</strong></summary>

SDL-SZ made no steady-state allocations in 40 of 43 benchmarks. Allocation totals show the highest count in a timed round for each build.

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | Iterations | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 152.2 µs | 13.50 µs | **11.3×** | 80 | 80 / 0 |
| `render_software_triangles_64` | render | 73.60 µs | 31.50 µs | **2.34×** | 80 | 0 / 0 |
| `surface_clear_yuv_720p` | surface | 3.45 ms | 22.30 µs | **154.9×** | 80 | 160 / 0 |
| `surface_rotate_rgba64_256` | surface | 10.22 ms | 86.70 µs | **117.8×** | 40 | 240 / 80 |
| `surface_premultiply_512` | surface | 21.60 ms | 276.5 µs | **78.1×** | 80 | 640 / 0 |
| `surface_clear_rgba128f_256` | surface | 688.6 µs | 16.10 µs | **42.8×** | 100 | 200 / 0 |
| `surface_blit_premul_256` | surface | 279.1 µs | 10.40 µs | **26.8×** | 100 | 0 / 0 |
| `surface_flip_h_512` | surface | 363.1 µs | 17.10 µs | **21.2×** | 100 | 100 / 0 |
| `surface_rgb_to_yuv_720p` | surface | 2.59 ms | 204.5 µs | **12.7×** | 50 | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 25.50 µs | 2.70 µs | **9.44×** | 200 | 0 / 0 |
| `surface_scale_linear_512` | surface | 436.5 µs | 47.50 µs | **9.19×** | 60 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 19.40 µs | 4.00 µs | **4.85×** | 100 | 0 / 0 |
| `surface_blit_colorkey_256` | surface | 22.00 µs | 4.80 µs | **4.58×** | 100 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 5.80 µs | 1.80 µs | **3.22×** | 200 | 0 / 0 |
| `surface_scale_linear_wide` | surface | 672.9 µs | 224.2 µs | **3.00×** | 40 | 0 / 0 |
| `surface_blit_copy_256` | surface | 11.90 µs | 4.20 µs | **2.83×** | 100 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 285.1 µs | 117.3 µs | **2.43×** | 50 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.40 µs | 7.40 µs | **2.22×** | 100 | 0 / 0 |
| `surface_yuy2_to_rgb_720p` | surface | 346.4 µs | 160.8 µs | **2.15×** | 50 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 777.7 µs | 499.5 µs | **1.56×** | 40 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 15.80 µs | 12.90 µs | **1.22×** | 100 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 6.10 µs | 5.20 µs | **1.17×** | 100 | 0 / 0 |
| `surface_nv12_to_iyuv_720p` | surface | 62.10 µs | 60.50 µs | 1.03× | 60 | 0 / 0 |
| `surface_rotate_90_512` | surface | 394.2 µs | 397.8 µs | 0.99× | 60 | 120 / 120 |
| `memset4_1m` | memory | 35.80 µs | 15.00 µs | **2.39×** | 100 | 0 / 0 |
| `memset4_64k` | memory | 2.10 µs | 900 ns | **2.33×** | 200 | 0 / 0 |
| `memset4_4m` | memory | 158.8 µs | 100.6 µs | **1.58×** | 60 | 0 / 0 |
| `memcpy_1m` | memory | 45.90 µs | 42.70 µs | **1.07×** | 100 | 0 / 0 |
| `memcpy_64k` | memory | 1.30 µs | 1.30 µs | 1.00× | 200 | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 200 | 0 / 0 |
| `memcpy_4m` | memory | 208.0 µs | 213.9 µs | 0.97× | 60 | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.10 µs | 500 ns | **6.20×** | 200 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.50 µs | 2.00 µs | **2.75×** | 100 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 600 ns | 300 ns | **2.00×** | 150 | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 900 ns | 500 ns | **1.80×** | 150 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 200 | 0 / 0 |
| `io_load_packets_256k` | io | 215.7 µs | 22.30 µs | **9.67×** | 60 | 123000 / 960 |
| `events_push_poll_512` | events | 38.00 µs | 27.20 µs | **1.40×** | 100 | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 48.10 µs | 25.60 µs | **1.88×** | 100 | 0 / 0 |
| `crc32_64k` | stdlib | 483.3 µs | 1.00 µs | **483.3×** | 200 | 0 / 0 |
| `crc16_64k` | stdlib | 753.6 µs | 27.70 µs | **27.2×** | 200 | 0 / 0 |
| `snprintf_format_256` | stdlib | 73.00 µs | 25.00 µs | **2.92×** | 100 | 0 / 0 |
| `qsort_4096_i32` | stdlib | 225.3 µs | 195.6 µs | **1.15×** | 60 | 60 / 0 |

[Methodology and full results](docs/benchmarks/RESULTS.md) · [Benchmark data (JSON)](docs/benchmarks/latest.json)

```bash
# Run an apples-to-apples ABBA-interleaved comparison against upstream/main and refresh the charts
python test/bench/compare_upstream.py --update-readme
```

</details>
<!-- BENCHMARKS:END -->

---

## Engineering Philosophy

1. **Correctness & Performance First** — Code is judged strictly on verifiable correctness, measurable performance, security properties, and regression test coverage.
2. **Pragmatic Modern Engineering** — We embrace modern compilers, sanitizers (ASan/UBSan/TSan/MSan), fuzzers, static analyzers, and modern tooling whenever they produce demonstrably better C/C++ code.
3. **Independent Velocity** — We are not constrained by upstream conservatism or gatekeeping. High-value safety, diagnostic, performance, and platform improvements (including worthwhile upstream PRs and previously rejected improvements like `[[nodiscard]]`) are actively tracked, evaluated, and shipped.
4. **Drop-In Pragmatism** — While SDL-SZ is independent, we maintain practical SDL3 CMake/API ergonomics unless a deliberate safety, correctness, or performance improvement justifies an intentional extension or tightening.

---

## Roadmap & Upstream Triage

We maintain a comprehensive, actively triaged roadmap of worthwhile upstream PRs, open issues, rejected-but-valuable improvements, and SDL-SZ-native optimization/hardening workstreams:

- **[SDL-SZ Roadmap & Upstream Triage](docs/SDL-SZ-ROADMAP.md)**
- **[GitHub Issues](https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ/issues)**
- **[Security Policy](SECURITY.md)**
- **[Engineering & Contribution Guide](AGENTS.md)**

---

## Building & Testing

SDL-SZ builds with CMake (see [INSTALL.md](INSTALL.md) for platform-specific details).

```bash
# Configure with shared + static libraries and the full test & regression suite
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSDL_STATIC=ON -DSDL_TESTS=ON -DSDL_TEST_LIBRARY=ON

# Build
cmake --build build --parallel

# Run test suite (including regression tests)
ctest --test-dir build --output-on-failure -j 8
```

> **Note:** Enable `-DSDL_STATIC=ON` alongside `-DSDL_TESTS=ON` to build and run the internal regression test suite (`test/regression/`).

---

## Credits & License

SDL-SZ is distributed under the terms of the **zlib license**, available in [LICENSE.txt](LICENSE.txt).

- Built upon Simple DirectMedia Layer by Sam Lantinga and the upstream SDL contributors — see [CREDITS.md](CREDITS.md).
- Incorporates the 1,653-bugfix audit and regression test suite by **Vittorio Romeo** (`vittorioromeo/SDL@audit/bugfixes`, [audit report](https://gist.github.com/vittorioromeo/a4eb67f05dfab4ae24a9774fe738032a)).
