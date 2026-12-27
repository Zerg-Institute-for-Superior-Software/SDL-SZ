# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

SDL-SZ `cf0f0258dd` (2026-12-27) vs. `upstream/main` `1f7849bc68` (2026-12-26)

- **Host** · Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SSE2/AVX2 · CPU 0 (High priority, EcoQoS off)
- **Build** · Both static libraries used CMake `Release` with MSVC x64 and the same public-API harness, `test/bench/sdl_bench.c`.
- **Timing** · Each of the 5 rounds ran both builds with dummy video and audio drivers. The order alternated each round. The table reports the median of each build's per-round p50 times.
- **Allocations** · Counts include allocation and reallocation calls across all timed iterations in a round. The table shows the highest count for each build, excluding setup and warmup.

## Full Results

SDL-SZ recorded a **4.53×** geometric mean speedup across 43 benchmarks. It ran faster in 38 and stayed within ±5% of upstream in the remaining 5. SDL-SZ made no steady-state allocations in 40 benchmarks.

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MiB/s | Iterations | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 152.2 µs | 13.50 µs | **11.3×** | 18,518.5 | 80 | 80 / 0 |
| `render_software_triangles_64` | render | 73.60 µs | 31.50 µs | **2.34×** | 7,936.5 | 80 | 0 / 0 |
| `surface_clear_yuv_720p` | surface | 3.45 ms | 22.30 µs | **154.9×** | 59,119.2 | 80 | 160 / 0 |
| `surface_rotate_rgba64_256` | surface | 10.22 ms | 86.70 µs | **117.8×** | 5,767.0 | 40 | 240 / 80 |
| `surface_premultiply_512` | surface | 21.60 ms | 276.5 µs | **78.1×** | 3,616.6 | 80 | 640 / 0 |
| `surface_clear_rgba128f_256` | surface | 688.6 µs | 16.10 µs | **42.8×** | 62,111.8 | 100 | 200 / 0 |
| `surface_blit_premul_256` | surface | 279.1 µs | 10.40 µs | **26.8×** | 24,038.5 | 100 | 0 / 0 |
| `surface_flip_h_512` | surface | 363.1 µs | 17.10 µs | **21.2×** | 58,479.5 | 100 | 100 / 0 |
| `surface_rgb_to_yuv_720p` | surface | 2.59 ms | 204.5 µs | **12.7×** | 17,191.3 | 50 | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 25.50 µs | 2.70 µs | **9.44×** | 69,444.4 | 200 | 0 / 0 |
| `surface_scale_linear_512` | surface | 436.5 µs | 47.50 µs | **9.19×** | 21,052.6 | 60 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 19.40 µs | 4.00 µs | **4.85×** | 62,500.0 | 100 | 0 / 0 |
| `surface_blit_colorkey_256` | surface | 22.00 µs | 4.80 µs | **4.58×** | 52,083.3 | 100 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 5.80 µs | 1.80 µs | **3.22×** | 69,444.4 | 200 | 0 / 0 |
| `surface_scale_linear_wide` | surface | 672.9 µs | 224.2 µs | **3.00×** | 6,690.4 | 40 | 0 / 0 |
| `surface_blit_copy_256` | surface | 11.90 µs | 4.20 µs | **2.83×** | 59,523.8 | 100 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 285.1 µs | 117.3 µs | **2.43×** | 29,971.2 | 50 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.40 µs | 7.40 µs | **2.22×** | 33,783.8 | 100 | 0 / 0 |
| `surface_yuy2_to_rgb_720p` | surface | 346.4 µs | 160.8 µs | **2.15×** | 21,863.3 | 50 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 777.7 µs | 499.5 µs | **1.56×** | 15,836.1 | 40 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 15.80 µs | 12.90 µs | **1.22×** | 19,379.8 | 100 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 6.10 µs | 5.20 µs | **1.17×** | 48,076.9 | 100 | 0 / 0 |
| `surface_nv12_to_iyuv_720p` | surface | 62.10 µs | 60.50 µs | 1.03× | 21,791.1 | 60 | 0 / 0 |
| `surface_rotate_90_512` | surface | 394.2 µs | 397.8 µs | 0.99× | 2,513.8 | 60 | 120 / 120 |
| `memset4_1m` | memory | 35.80 µs | 15.00 µs | **2.39×** | 66,666.7 | 100 | 0 / 0 |
| `memset4_64k` | memory | 2.10 µs | 900 ns | **2.33×** | 69,444.4 | 200 | 0 / 0 |
| `memset4_4m` | memory | 158.8 µs | 100.6 µs | **1.58×** | 39,761.4 | 60 | 0 / 0 |
| `memcpy_1m` | memory | 45.90 µs | 42.70 µs | **1.07×** | 23,419.2 | 100 | 0 / 0 |
| `memcpy_64k` | memory | 1.30 µs | 1.30 µs | 1.00× | 48,076.9 | 200 | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 69,444.4 | 200 | 0 / 0 |
| `memcpy_4m` | memory | 208.0 µs | 213.9 µs | 0.97× | 18,700.3 | 60 | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.10 µs | 500 ns | **6.20×** | 15,625.0 | 200 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.50 µs | 2.00 µs | **2.75×** | 3,906.2 | 100 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 600 ns | 300 ns | **2.00×** | 52,083.3 | 150 | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 900 ns | 500 ns | **1.80×** | 31,250.0 | 150 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 200 | 0 / 0 |
| `io_load_packets_256k` | io | 215.7 µs | 22.30 µs | **9.67×** | 11,210.8 | 60 | 123000 / 960 |
| `events_push_poll_512` | events | 38.00 µs | 27.20 µs | **1.40×** | — | 100 | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 48.10 µs | 25.60 µs | **1.88×** | — | 100 | 0 / 0 |
| `crc32_64k` | stdlib | 483.3 µs | 1.00 µs | **483.3×** | 62,500.0 | 200 | 0 / 0 |
| `crc16_64k` | stdlib | 753.6 µs | 27.70 µs | **27.2×** | 2,256.3 | 200 | 0 / 0 |
| `snprintf_format_256` | stdlib | 73.00 µs | 25.00 µs | **2.92×** | — | 100 | 0 / 0 |
| `qsort_4096_i32` | stdlib | 225.3 µs | 195.6 µs | **1.15×** | 79.9 | 60 | 60 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
