# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

- **SDL-SZ**: `0835a046d7` (2026-12-27)
- **Upstream SDL3**: `upstream/main` @ `1f7849bc68` (2026-12-26)
- **Host**: Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SIMD: SSE2/AVX2
- **Build**: Identical CMake `Release` static build (`MSVC x64`), compiling the exact same public-API `test/bench/sdl_bench.c` against both trees.
- **Protocol**: 5 ABBA-interleaved rounds (`upstream → sdl-sz → sdl-sz → upstream`), pinned to `CPU 0 (High priority, EcoQoS off)`, reporting median of round p50 latencies with `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`.
- **Summary**: **4.00×** geometric mean speedup across 41 benchmarks (**489.9×** peak on `crc32_64k`; 35 faster, 5 parity within ±5%, 1 slower; 40/41 zero steady-state allocations).

## Full Results

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MB/s | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 152.0 µs | 13.40 µs | **11.3×** | 18,656.7 | 80 / 0 |
| `render_software_triangles_64` | render | 77.30 µs | 31.30 µs | **2.47×** | 7,987.2 | 0 / 0 |
| `surface_clear_yuv_720p` | surface | 3.38 ms | 21.00 µs | **161.1×** | 62,779.0 | 160 / 0 |
| `surface_premultiply_512` | surface | 21.04 ms | 277.4 µs | **75.8×** | 3,604.9 | 640 / 0 |
| `surface_clear_rgba128f_256` | surface | 640.3 µs | 18.20 µs | **35.2×** | 54,945.1 | 200 / 0 |
| `surface_flip_h_512` | surface | 330.5 µs | 14.60 µs | **22.6×** | 68,493.1 | 100 / 0 |
| `surface_blit_premul_256` | surface | 259.2 µs | 11.50 µs | **22.5×** | 21,739.1 | 0 / 0 |
| `surface_rgb_to_yuv_720p` | surface | 2.49 ms | 198.8 µs | **12.5×** | 17,684.2 | 0 / 0 |
| `surface_scale_linear_512` | surface | 466.0 µs | 47.60 µs | **9.79×** | 21,008.4 | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 25.40 µs | 2.70 µs | **9.41×** | 69,444.4 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 20.00 µs | 3.90 µs | **5.13×** | 64,102.6 | 0 / 0 |
| `surface_blit_colorkey_256` | surface | 21.70 µs | 5.30 µs | **4.09×** | 47,169.8 | 0 / 0 |
| `surface_scale_linear_wide` | surface | 671.2 µs | 215.1 µs | **3.12×** | 6,973.5 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 5.60 µs | 1.80 µs | **3.11×** | 69,444.4 | 0 / 0 |
| `surface_blit_copy_256` | surface | 12.60 µs | 4.40 µs | **2.86×** | 56,818.2 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 275.2 µs | 115.1 µs | **2.39×** | 30,544.1 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.20 µs | 7.30 µs | **2.22×** | 34,246.6 | 0 / 0 |
| `surface_yuy2_to_rgb_720p` | surface | 335.4 µs | 154.4 µs | **2.17×** | 22,769.6 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 676.3 µs | 492.7 µs | **1.37×** | 16,054.7 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 7.00 µs | 5.80 µs | **1.21×** | 43,103.4 | 0 / 0 |
| `surface_rotate_90_512` | surface | 379.2 µs | 370.1 µs | 1.02× | 2,702.0 | 120 / 120 |
| `surface_blit_alpha_256` | surface | 15.10 µs | 15.00 µs | 1.01× | 16,666.7 | 0 / 0 |
| `surface_nv12_to_iyuv_720p` | surface | 58.40 µs | 58.90 µs | 0.99× | 22,383.0 | 0 / 0 |
| `memset4_64k` | memory | 2.20 µs | 900 ns | **2.44×** | 69,444.4 | 0 / 0 |
| `memset4_1m` | memory | 33.70 µs | 14.90 µs | **2.26×** | 67,114.1 | 0 / 0 |
| `memset4_4m` | memory | 150.3 µs | 97.10 µs | **1.55×** | 41,194.6 | 0 / 0 |
| `memcpy_64k` | memory | 1.40 µs | 1.10 µs | **1.27×** | 56,818.2 | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 69,444.4 | 0 / 0 |
| `memcpy_1m` | memory | 42.70 µs | 43.30 µs | 0.99× | 23,094.7 | 0 / 0 |
| `memcpy_4m` | memory | 229.6 µs | 265.0 µs | 0.87× | 15,094.3 | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.00 µs | 500 ns | **6.00×** | 15,625.0 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.40 µs | 2.00 µs | **2.70×** | 3,906.2 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 700 ns | 500 ns | **1.40×** | 31,250.0 | 0 / 0 |
| `events_push_poll_512` | events | 38.00 µs | 27.40 µs | **1.39×** | — | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 46.50 µs | 25.70 µs | **1.81×** | — | 0 / 0 |
| `crc32_64k` | stdlib | 489.9 µs | 1.00 µs | **489.9×** | 62,500.0 | 0 / 0 |
| `crc16_64k` | stdlib | 720.6 µs | 27.60 µs | **26.1×** | 2,264.5 | 0 / 0 |
| `snprintf_format_256` | stdlib | 69.10 µs | 25.00 µs | **2.76×** | — | 0 / 0 |
| `qsort_4096_i32` | stdlib | 222.4 µs | 193.5 µs | **1.15×** | 80.8 | 60 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
