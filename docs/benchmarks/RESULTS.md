# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

SDL-SZ `99059a347d` (2026-12-27) vs. `upstream/main` `1f7849bc68` (2026-12-26)

- **Host** · Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SSE2/AVX2 · CPU 0 (High priority, EcoQoS off)
- **Build** · Both static libraries used CMake `Release` with MSVC x64 and the same public-API harness, `test/bench/sdl_bench.c`.
- **Timing** · Each of the 5 rounds ran both builds with dummy video and audio drivers. The order alternated each round. The table reports the median of each build's per-round p50 times.
- **Allocations** · Counts include allocation and reallocation calls across all timed iterations in a round. The table shows the highest count for each build, excluding setup and warmup.

## Full Results

SDL-SZ recorded a **4.54×** geometric mean speedup across 43 benchmarks. It ran faster in 38, stayed within ±5% in 3, and ran slower in 2. SDL-SZ made no steady-state allocations in 40 benchmarks.

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MiB/s | Iterations | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 152.8 µs | 13.10 µs | **11.7×** | 19,084.0 | 80 | 80 / 0 |
| `render_software_triangles_64` | render | 70.20 µs | 32.00 µs | **2.19×** | 7,812.5 | 80 | 0 / 0 |
| `surface_clear_yuv_720p` | surface | 3.46 ms | 25.50 µs | **135.9×** | 51,700.4 | 80 | 160 / 0 |
| `surface_rotate_rgba64_256` | surface | 9.14 ms | 84.90 µs | **107.6×** | 5,889.3 | 40 | 240 / 80 |
| `surface_premultiply_512` | surface | 23.40 ms | 262.7 µs | **89.1×** | 3,806.6 | 80 | 640 / 0 |
| `surface_clear_rgba128f_256` | surface | 666.8 µs | 15.70 µs | **42.5×** | 63,694.3 | 100 | 200 / 0 |
| `surface_blit_premul_256` | surface | 402.2 µs | 10.60 µs | **37.9×** | 23,584.9 | 100 | 0 / 0 |
| `surface_flip_h_512` | surface | 321.2 µs | 15.60 µs | **20.6×** | 64,102.6 | 100 | 100 / 0 |
| `surface_rgb_to_yuv_720p` | surface | 2.53 ms | 206.5 µs | **12.2×** | 17,024.8 | 50 | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 26.00 µs | 2.80 µs | **9.29×** | 66,964.3 | 200 | 0 / 0 |
| `surface_scale_linear_512` | surface | 439.4 µs | 47.70 µs | **9.21×** | 20,964.4 | 60 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 33.50 µs | 3.90 µs | **8.59×** | 64,102.6 | 100 | 0 / 0 |
| `surface_blit_colorkey_256` | surface | 37.50 µs | 4.70 µs | **7.98×** | 53,191.5 | 100 | 0 / 0 |
| `surface_scale_linear_wide` | surface | 676.9 µs | 226.0 µs | **3.00×** | 6,637.2 | 40 | 0 / 0 |
| `surface_blit_copy_256` | surface | 11.50 µs | 4.30 µs | **2.67×** | 58,139.5 | 100 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 4.80 µs | 1.80 µs | **2.67×** | 69,444.4 | 200 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 277.4 µs | 118.4 µs | **2.34×** | 29,692.8 | 50 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.40 µs | 7.50 µs | **2.19×** | 33,333.3 | 100 | 0 / 0 |
| `surface_yuy2_to_rgb_720p` | surface | 344.0 µs | 159.4 µs | **2.16×** | 22,055.4 | 50 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 18.60 µs | 11.60 µs | **1.60×** | 21,551.7 | 100 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 496.4 µs | 371.1 µs | **1.34×** | 21,315.4 | 40 | 0 / 0 |
| `surface_rotate_90_512` | surface | 390.5 µs | 366.0 µs | **1.07×** | 2,732.2 | 60 | 120 / 120 |
| `surface_nv12_to_iyuv_720p` | surface | 59.20 µs | 58.40 µs | 1.01× | 22,574.7 | 60 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 5.90 µs | 7.90 µs | 0.75× | 31,645.6 | 100 | 0 / 0 |
| `memset4_64k` | memory | 2.10 µs | 900 ns | **2.33×** | 69,444.4 | 200 | 0 / 0 |
| `memset4_1m` | memory | 33.70 µs | 14.80 µs | **2.28×** | 67,567.6 | 100 | 0 / 0 |
| `memset4_4m` | memory | 153.1 µs | 97.30 µs | **1.57×** | 41,110.0 | 60 | 0 / 0 |
| `memcpy_4m` | memory | 185.8 µs | 155.8 µs | **1.19×** | 25,673.9 | 60 | 0 / 0 |
| `memcpy_1m` | memory | 43.00 µs | 42.70 µs | 1.01× | 23,419.2 | 100 | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 69,444.4 | 200 | 0 / 0 |
| `memcpy_64k` | memory | 1.10 µs | 1.40 µs | 0.79× | 44,642.9 | 200 | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.10 µs | 500 ns | **6.20×** | 15,625.0 | 200 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.40 µs | 2.00 µs | **2.70×** | 3,906.2 | 100 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 150 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 200 | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 700 ns | 500 ns | **1.40×** | 31,250.0 | 150 | 0 / 0 |
| `io_load_packets_256k` | io | 201.9 µs | 23.60 µs | **8.56×** | 10,593.2 | 60 | 123000 / 960 |
| `events_push_poll_512` | events | 38.00 µs | 27.40 µs | **1.39×** | — | 100 | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 46.90 µs | 25.20 µs | **1.86×** | — | 100 | 0 / 0 |
| `crc32_64k` | stdlib | 479.2 µs | 1.00 µs | **479.2×** | 62,500.0 | 200 | 0 / 0 |
| `crc16_64k` | stdlib | 907.5 µs | 27.60 µs | **32.9×** | 2,264.5 | 200 | 0 / 0 |
| `snprintf_format_256` | stdlib | 69.60 µs | 24.70 µs | **2.82×** | — | 100 | 0 / 0 |
| `qsort_4096_i32` | stdlib | 223.9 µs | 205.7 µs | **1.09×** | 76.0 | 60 | 60 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
