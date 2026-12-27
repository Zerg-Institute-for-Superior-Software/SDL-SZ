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

> SDL-SZ `99059a347d` recorded a **4.54×** geometric mean speedup over `upstream/main` `1f7849bc68` across 43 benchmarks. It ran faster in 38, stayed within ±5% in 3, and ran slower in 2. The largest gain was **479.2×** on `crc32_64k`. These results cover 5 alternating rounds on Windows (MSVC x64, `Release`).

<details>
<summary><strong>View full head-to-head numbers &amp; reproduction command</strong></summary>

SDL-SZ made no steady-state allocations in 40 of 43 benchmarks. Allocation totals show the highest count in a timed round for each build.

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | Iterations | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 152.8 µs | 13.10 µs | **11.7×** | 80 | 80 / 0 |
| `render_software_triangles_64` | render | 70.20 µs | 32.00 µs | **2.19×** | 80 | 0 / 0 |
| `surface_clear_yuv_720p` | surface | 3.46 ms | 25.50 µs | **135.9×** | 80 | 160 / 0 |
| `surface_rotate_rgba64_256` | surface | 9.14 ms | 84.90 µs | **107.6×** | 40 | 240 / 80 |
| `surface_premultiply_512` | surface | 23.40 ms | 262.7 µs | **89.1×** | 80 | 640 / 0 |
| `surface_clear_rgba128f_256` | surface | 666.8 µs | 15.70 µs | **42.5×** | 100 | 200 / 0 |
| `surface_blit_premul_256` | surface | 402.2 µs | 10.60 µs | **37.9×** | 100 | 0 / 0 |
| `surface_flip_h_512` | surface | 321.2 µs | 15.60 µs | **20.6×** | 100 | 100 / 0 |
| `surface_rgb_to_yuv_720p` | surface | 2.53 ms | 206.5 µs | **12.2×** | 50 | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 26.00 µs | 2.80 µs | **9.29×** | 200 | 0 / 0 |
| `surface_scale_linear_512` | surface | 439.4 µs | 47.70 µs | **9.21×** | 60 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 33.50 µs | 3.90 µs | **8.59×** | 100 | 0 / 0 |
| `surface_blit_colorkey_256` | surface | 37.50 µs | 4.70 µs | **7.98×** | 100 | 0 / 0 |
| `surface_scale_linear_wide` | surface | 676.9 µs | 226.0 µs | **3.00×** | 40 | 0 / 0 |
| `surface_blit_copy_256` | surface | 11.50 µs | 4.30 µs | **2.67×** | 100 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 4.80 µs | 1.80 µs | **2.67×** | 200 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 277.4 µs | 118.4 µs | **2.34×** | 50 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.40 µs | 7.50 µs | **2.19×** | 100 | 0 / 0 |
| `surface_yuy2_to_rgb_720p` | surface | 344.0 µs | 159.4 µs | **2.16×** | 50 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 18.60 µs | 11.60 µs | **1.60×** | 100 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 496.4 µs | 371.1 µs | **1.34×** | 40 | 0 / 0 |
| `surface_rotate_90_512` | surface | 390.5 µs | 366.0 µs | **1.07×** | 60 | 120 / 120 |
| `surface_nv12_to_iyuv_720p` | surface | 59.20 µs | 58.40 µs | 1.01× | 60 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 5.90 µs | 7.90 µs | 0.75× | 100 | 0 / 0 |
| `memset4_64k` | memory | 2.10 µs | 900 ns | **2.33×** | 200 | 0 / 0 |
| `memset4_1m` | memory | 33.70 µs | 14.80 µs | **2.28×** | 100 | 0 / 0 |
| `memset4_4m` | memory | 153.1 µs | 97.30 µs | **1.57×** | 60 | 0 / 0 |
| `memcpy_4m` | memory | 185.8 µs | 155.8 µs | **1.19×** | 60 | 0 / 0 |
| `memcpy_1m` | memory | 43.00 µs | 42.70 µs | 1.01× | 100 | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 200 | 0 / 0 |
| `memcpy_64k` | memory | 1.10 µs | 1.40 µs | 0.79× | 200 | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.10 µs | 500 ns | **6.20×** | 200 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.40 µs | 2.00 µs | **2.70×** | 100 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 150 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 200 | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 700 ns | 500 ns | **1.40×** | 150 | 0 / 0 |
| `io_load_packets_256k` | io | 201.9 µs | 23.60 µs | **8.56×** | 60 | 123000 / 960 |
| `events_push_poll_512` | events | 38.00 µs | 27.40 µs | **1.39×** | 100 | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 46.90 µs | 25.20 µs | **1.86×** | 100 | 0 / 0 |
| `crc32_64k` | stdlib | 479.2 µs | 1.00 µs | **479.2×** | 200 | 0 / 0 |
| `crc16_64k` | stdlib | 907.5 µs | 27.60 µs | **32.9×** | 200 | 0 / 0 |
| `snprintf_format_256` | stdlib | 69.60 µs | 24.70 µs | **2.82×** | 100 | 0 / 0 |
| `qsort_4096_i32` | stdlib | 223.9 µs | 205.7 µs | **1.09×** | 60 | 60 / 0 |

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
