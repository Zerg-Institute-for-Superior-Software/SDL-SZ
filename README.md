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

> **Headline (`SDL-SZ 371735c714` vs `upstream/main 4bfd37513c`):** **3.85×** geometric mean speedup across all 41 benchmarks (peak **470.8×** on `crc32_64k`, 35 faster / 3 parity / 3 slower, 40/41 zero steady-state allocations). Measured on Windows (MSVC x64, `Release`, 5 ABBA-interleaved rounds).

<details>
<summary><strong>View full head-to-head numbers &amp; reproduction command</strong></summary>

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 138.9 µs | 13.30 µs | **10.4×** | 80 / 0 |
| `render_software_triangles_64` | render | 74.90 µs | 31.20 µs | **2.40×** | 0 / 0 |
| `surface_clear_yuv_720p` | surface | 2.91 ms | 22.10 µs | **131.8×** | 160 / 0 |
| `surface_premultiply_512` | surface | 19.36 ms | 244.3 µs | **79.2×** | 640 / 0 |
| `surface_clear_rgba128f_256` | surface | 587.0 µs | 18.10 µs | **32.4×** | 200 / 0 |
| `surface_blit_premul_256` | surface | 250.2 µs | 9.60 µs | **26.1×** | 0 / 0 |
| `surface_flip_h_512` | surface | 310.1 µs | 14.00 µs | **22.1×** | 100 / 0 |
| `surface_rgb_to_yuv_720p` | surface | 2.29 ms | 197.0 µs | **11.6×** | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 25.40 µs | 2.70 µs | **9.41×** | 0 / 0 |
| `surface_scale_linear_512` | surface | 422.3 µs | 46.40 µs | **9.10×** | 0 / 0 |
| `surface_scale_nearest_256` | surface | 20.00 µs | 3.90 µs | **5.13×** | 0 / 0 |
| `surface_blit_colorkey_256` | surface | 21.70 µs | 4.40 µs | **4.93×** | 0 / 0 |
| `surface_scale_linear_wide` | surface | 637.7 µs | 213.8 µs | **2.98×** | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 271.5 µs | 112.9 µs | **2.40×** | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.10 µs | 7.30 µs | **2.21×** | 0 / 0 |
| `surface_yuy2_to_rgb_720p` | surface | 328.9 µs | 152.6 µs | **2.16×** | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 3.60 µs | 1.80 µs | **2.00×** | 0 / 0 |
| `surface_blit_copy_256` | surface | 8.10 µs | 4.10 µs | **1.98×** | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 6.30 µs | 4.40 µs | **1.43×** | 0 / 0 |
| `surface_blit_alpha_256` | surface | 12.40 µs | 10.40 µs | **1.19×** | 0 / 0 |
| `surface_rotate_90_512` | surface | 342.0 µs | 300.7 µs | **1.14×** | 120 / 120 |
| `surface_nv12_to_iyuv_720p` | surface | 58.90 µs | 58.20 µs | 1.01× | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 307.6 µs | 335.7 µs | 0.92× | 0 / 0 |
| `memset4_64k` | memory | 2.10 µs | 900 ns | **2.33×** | 0 / 0 |
| `memset4_1m` | memory | 32.90 µs | 14.90 µs | **2.21×** | 0 / 0 |
| `memset4_4m` | memory | 146.5 µs | 94.90 µs | **1.54×** | 0 / 0 |
| `memcpy_1m` | memory | 42.80 µs | 42.60 µs | 1.00× | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 0 / 0 |
| `memcpy_4m` | memory | 149.3 µs | 173.1 µs | 0.86× | 0 / 0 |
| `memcpy_64k` | memory | 1.10 µs | 1.40 µs | 0.79× | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.00 µs | 500 ns | **6.00×** | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.40 µs | 2.00 µs | **2.70×** | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 700 ns | 500 ns | **1.40×** | 0 / 0 |
| `events_push_poll_512` | events | 37.90 µs | 27.20 µs | **1.39×** | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 46.20 µs | 24.70 µs | **1.87×** | 0 / 0 |
| `crc32_64k` | stdlib | 470.8 µs | 1.00 µs | **470.8×** | 0 / 0 |
| `crc16_64k` | stdlib | 707.8 µs | 27.60 µs | **25.6×** | 0 / 0 |
| `snprintf_format_256` | stdlib | 68.30 µs | 23.90 µs | **2.86×** | 0 / 0 |
| `qsort_4096_i32` | stdlib | 218.8 µs | 197.6 µs | **1.11×** | 60 / 0 |

Full table & JSON receipt: [docs/benchmarks/RESULTS.md](docs/benchmarks/RESULTS.md) · [docs/benchmarks/latest.json](docs/benchmarks/latest.json).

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
