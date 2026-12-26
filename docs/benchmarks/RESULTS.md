# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

- **SDL-SZ**: `371735c714` (2026-12-26)
- **Upstream SDL3**: `upstream/main` @ `4bfd37513c` (2026-12-25)
- **Host**: Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SIMD: SSE2/AVX2
- **Build**: Identical CMake `Release` static build (`MSVC x64`), compiling the exact same public-API `test/bench/sdl_bench.c` against both trees.
- **Protocol**: 5 ABBA-interleaved rounds (`upstream → sdl-sz → sdl-sz → upstream`), pinned to `CPU 0 (High priority, EcoQoS off)`, reporting median of round p50 latencies with `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`.
- **Summary**: **3.85×** geometric mean speedup across 41 benchmarks (**470.8×** peak on `crc32_64k`; 35 faster, 3 parity within ±5%, 3 slower; 40/41 zero steady-state allocations).

## Full Results

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MB/s | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 138.9 µs | 13.30 µs | **10.4×** | 18,797.0 | 80 / 0 |
| `render_software_triangles_64` | render | 74.90 µs | 31.20 µs | **2.40×** | 8,012.8 | 0 / 0 |
| `surface_clear_yuv_720p` | surface | 2.91 ms | 22.10 µs | **131.8×** | 59,654.3 | 160 / 0 |
| `surface_premultiply_512` | surface | 19.36 ms | 244.3 µs | **79.2×** | 4,093.3 | 640 / 0 |
| `surface_clear_rgba128f_256` | surface | 587.0 µs | 18.10 µs | **32.4×** | 55,248.6 | 200 / 0 |
| `surface_blit_premul_256` | surface | 250.2 µs | 9.60 µs | **26.1×** | 26,041.7 | 0 / 0 |
| `surface_flip_h_512` | surface | 310.1 µs | 14.00 µs | **22.1×** | 71,428.6 | 100 / 0 |
| `surface_rgb_to_yuv_720p` | surface | 2.29 ms | 197.0 µs | **11.6×** | 17,845.8 | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 25.40 µs | 2.70 µs | **9.41×** | 69,444.4 | 0 / 0 |
| `surface_scale_linear_512` | surface | 422.3 µs | 46.40 µs | **9.10×** | 21,551.7 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 20.00 µs | 3.90 µs | **5.13×** | 64,102.6 | 0 / 0 |
| `surface_blit_colorkey_256` | surface | 21.70 µs | 4.40 µs | **4.93×** | 56,818.2 | 0 / 0 |
| `surface_scale_linear_wide` | surface | 637.7 µs | 213.8 µs | **2.98×** | 7,015.9 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 271.5 µs | 112.9 µs | **2.40×** | 31,139.3 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.10 µs | 7.30 µs | **2.21×** | 34,246.6 | 0 / 0 |
| `surface_yuy2_to_rgb_720p` | surface | 328.9 µs | 152.6 µs | **2.16×** | 23,038.2 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 3.60 µs | 1.80 µs | **2.00×** | 69,444.4 | 0 / 0 |
| `surface_blit_copy_256` | surface | 8.10 µs | 4.10 µs | **1.98×** | 60,975.6 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 6.30 µs | 4.40 µs | **1.43×** | 56,818.2 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 12.40 µs | 10.40 µs | **1.19×** | 24,038.5 | 0 / 0 |
| `surface_rotate_90_512` | surface | 342.0 µs | 300.7 µs | **1.14×** | 3,325.6 | 120 / 120 |
| `surface_nv12_to_iyuv_720p` | surface | 58.90 µs | 58.20 µs | 1.01× | 22,652.2 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 307.6 µs | 335.7 µs | 0.92× | 23,563.2 | 0 / 0 |
| `memset4_64k` | memory | 2.10 µs | 900 ns | **2.33×** | 69,444.4 | 0 / 0 |
| `memset4_1m` | memory | 32.90 µs | 14.90 µs | **2.21×** | 67,114.1 | 0 / 0 |
| `memset4_4m` | memory | 146.5 µs | 94.90 µs | **1.54×** | 42,149.6 | 0 / 0 |
| `memcpy_1m` | memory | 42.80 µs | 42.60 µs | 1.00× | 23,474.2 | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 69,444.4 | 0 / 0 |
| `memcpy_4m` | memory | 149.3 µs | 173.1 µs | 0.86× | 23,108.0 | 0 / 0 |
| `memcpy_64k` | memory | 1.10 µs | 1.40 µs | 0.79× | 44,642.9 | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.00 µs | 500 ns | **6.00×** | 15,625.0 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.40 µs | 2.00 µs | **2.70×** | 3,906.2 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 700 ns | 500 ns | **1.40×** | 31,250.0 | 0 / 0 |
| `events_push_poll_512` | events | 37.90 µs | 27.20 µs | **1.39×** | — | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 46.20 µs | 24.70 µs | **1.87×** | — | 0 / 0 |
| `crc32_64k` | stdlib | 470.8 µs | 1.00 µs | **470.8×** | 62,500.0 | 0 / 0 |
| `crc16_64k` | stdlib | 707.8 µs | 27.60 µs | **25.6×** | 2,264.5 | 0 / 0 |
| `snprintf_format_256` | stdlib | 68.30 µs | 23.90 µs | **2.86×** | — | 0 / 0 |
| `qsort_4096_i32` | stdlib | 218.8 µs | 197.6 µs | **1.11×** | 79.1 | 60 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
