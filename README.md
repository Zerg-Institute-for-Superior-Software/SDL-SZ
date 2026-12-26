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

> **Headline (`SDL-SZ ab0714c4e9` vs `upstream/main 4bfd37513c`):** **2.49×** geometric mean speedup across all 24 benchmarks (peak **221.4×** on `crc32_64k`, 21 faster / 3 parity / 0 slower, 24/24 zero steady-state allocations). Measured on Windows (MSVC x64, `Release`, 7 ABBA-interleaved rounds).

<details>
<summary><strong>View full head-to-head numbers &amp; reproduction command</strong></summary>

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 136.4 µs | 16.30 µs | **8.37×** | 80 / 0 |
| `render_software_triangles_64` | render | 103.3 µs | 58.70 µs | **1.76×** | 0 / 0 |
| `surface_scale_linear_512` | surface | 560.4 µs | 84.20 µs | **6.66×** | 0 / 0 |
| `surface_scale_nearest_256` | surface | 33.40 µs | 6.60 µs | **5.06×** | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 5.80 µs | 2.10 µs | **2.76×** | 0 / 0 |
| `surface_blit_copy_256` | surface | 13.70 µs | 5.10 µs | **2.69×** | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 350.5 µs | 154.2 µs | **2.27×** | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 19.20 µs | 9.00 µs | **2.13×** | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 10.20 µs | 6.80 µs | **1.50×** | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 1.51 ms | 1.25 ms | **1.21×** | 0 / 0 |
| `surface_blit_alpha_256` | surface | 20.20 µs | 18.80 µs | **1.07×** | 0 / 0 |
| `memset4_64k` | memory | 3.00 µs | 1.10 µs | **2.73×** | 0 / 0 |
| `memset4_1m` | memory | 45.90 µs | 17.60 µs | **2.61×** | 0 / 0 |
| `memcpy_64k` | memory | 1.30 µs | 1.30 µs | 1.00× | 0 / 0 |
| `memset_64k` | memory | 1.00 µs | 1.00 µs | 1.00× | 0 / 0 |
| `memcpy_1m` | memory | 49.00 µs | 51.40 µs | 0.95× | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 900 ns | 400 ns | **2.25×** | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 8.30 µs | 4.50 µs | **1.84×** | 0 / 0 |
| `audio_mix_f32_4096` | audio | 700 ns | 400 ns | **1.75×** | 0 / 0 |
| `events_push_poll_512` | events | 46.10 µs | 35.80 µs | **1.29×** | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 66.10 µs | 40.20 µs | **1.64×** | 0 / 0 |
| `crc32_64k` | stdlib | 487.1 µs | 2.20 µs | **221.4×** | 0 / 0 |
| `snprintf_format_256` | stdlib | 110.8 µs | 30.60 µs | **3.62×** | 0 / 0 |
| `qsort_4096_i32` | stdlib | 274.0 µs | 250.9 µs | **1.09×** | 60 / 0 |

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
- **[GitHub Issues](https://github.com/themuffinator/SDL-SZ/issues)**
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
