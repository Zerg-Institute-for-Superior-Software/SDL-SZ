# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

- **SDL-SZ**: `1edc25acfc` (2026-12-26)
- **Upstream SDL3**: `upstream/main` @ `4bfd37513c` (2026-12-25)
- **Host**: Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SIMD: SSE2/AVX2
- **Build**: Identical CMake `Release` static build (`MSVC x64`), compiling the exact same public-API `test/bench/sdl_bench.c` against both trees.
- **Protocol**: 7 ABBA-interleaved rounds (`upstream → sdl-sz → sdl-sz → upstream`), pinned to `CPU 0 (High priority, EcoQoS off)`, reporting median of round p50 latencies with `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`.
- **Summary**: **1.86×** geometric mean speedup across 22 benchmarks (**9.29×** peak on `render_software_batch_64`; 19 faster, 3 parity within ±5%, 0 slower; 22/22 zero steady-state allocations).

## Full Results

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MB/s | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 207.2 µs | 22.30 µs | **9.29×** | 11,210.8 | 80 / 0 |
| `surface_scale_linear_512` | surface | 727.2 µs | 80.20 µs | **9.07×** | 12,468.8 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 40.00 µs | 8.10 µs | **4.94×** | 30,864.2 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 468.4 µs | 194.9 µs | **2.40×** | 18,038.1 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 27.90 µs | 12.50 µs | **2.23×** | 20,000.0 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 5.00 µs | 3.20 µs | **1.56×** | 39,062.5 | 0 / 0 |
| `surface_blit_copy_256` | surface | 11.40 µs | 7.70 µs | **1.48×** | 32,467.5 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 531.0 µs | 476.8 µs | **1.11×** | 16,590.1 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 23.50 µs | 22.10 µs | **1.06×** | 11,312.2 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 8.40 µs | 8.10 µs | 1.04× | 30,864.2 | 0 / 0 |
| `memset4_64k` | memory | 3.80 µs | 900 ns | **4.22×** | 69,444.4 | 0 / 0 |
| `memset4_1m` | memory | 59.20 µs | 26.20 µs | **2.26×** | 38,167.9 | 0 / 0 |
| `memset_64k` | memory | 1.60 µs | 900 ns | **1.78×** | 69,444.4 | 0 / 0 |
| `memcpy_64k` | memory | 1.90 µs | 1.40 µs | **1.36×** | 44,642.9 | 0 / 0 |
| `memcpy_1m` | memory | 73.10 µs | 74.00 µs | 0.99× | 13,513.5 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 800 ns | 400 ns | **2.00×** | 39,062.5 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 9.30 µs | 6.60 µs | **1.41×** | 1,183.7 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 900 ns | 700 ns | **1.29×** | 22,321.4 | 0 / 0 |
| `events_push_poll_512` | events | 65.70 µs | 56.20 µs | **1.17×** | — | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 80.80 µs | 66.40 µs | **1.22×** | — | 0 / 0 |
| `qsort_4096_i32` | stdlib | 374.7 µs | 331.8 µs | **1.13×** | 47.1 | 60 / 0 |
| `snprintf_format_256` | stdlib | 117.1 µs | 116.8 µs | 1.00× | — | 0 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
