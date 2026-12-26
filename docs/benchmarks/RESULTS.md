# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

- **SDL-SZ**: `d7db156986` (2026-12-26)
- **Upstream SDL3**: `upstream/main` @ `4bfd37513c` (2026-12-25)
- **Host**: Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SIMD: SSE2/AVX2
- **Build**: Identical CMake `Release` static build (`MSVC x64`), compiling the exact same public-API `test/bench/sdl_bench.c` against both trees.
- **Protocol**: 7 ABBA-interleaved rounds (`upstream → sdl-sz → sdl-sz → upstream`), pinned to `CPU 0 (High priority, EcoQoS off)`, reporting median of round p50 latencies with `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`.
- **Summary**: **2.87×** geometric mean speedup across 30 benchmarks (**465.5×** peak on `crc32_64k`; 30 faster, 0 parity within ±5%, 0 slower; 30/30 zero steady-state allocations).

## Full Results

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MB/s | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 154.4 µs | 13.50 µs | **11.4×** | 18,518.5 | 80 / 0 |
| `render_software_triangles_64` | render | 102.5 µs | 31.80 µs | **3.22×** | 7,861.6 | 0 / 0 |
| `surface_scale_linear_512` | surface | 436.9 µs | 53.50 µs | **8.17×** | 18,691.6 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 24.00 µs | 4.50 µs | **5.33×** | 55,555.6 | 0 / 0 |
| `surface_fill_rgb24_256` | surface | 25.40 µs | 5.80 µs | **4.38×** | 32,327.6 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 6.10 µs | 1.80 µs | **3.39×** | 69,444.4 | 0 / 0 |
| `surface_blit_copy_256` | surface | 12.40 µs | 4.20 µs | **2.95×** | 59,523.8 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 280.5 µs | 123.3 µs | **2.27×** | 28,512.8 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 16.20 µs | 7.70 µs | **2.10×** | 32,467.5 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 762.2 µs | 382.9 µs | **1.99×** | 20,658.5 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 7.20 µs | 5.30 µs | **1.36×** | 47,169.8 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 17.00 µs | 12.70 µs | **1.34×** | 19,685.0 | 0 / 0 |
| `memset4_64k` | memory | 2.20 µs | 900 ns | **2.44×** | 69,444.4 | 0 / 0 |
| `memset4_1m` | memory | 34.80 µs | 19.80 µs | **1.76×** | 50,505.1 | 0 / 0 |
| `memset4_4m` | memory | 160.9 µs | 114.1 µs | **1.41×** | 35,057.0 | 0 / 0 |
| `memcpy_4m` | memory | 262.9 µs | 199.4 µs | **1.32×** | 20,060.2 | 0 / 0 |
| `memcpy_1m` | memory | 49.00 µs | 43.40 µs | **1.13×** | 23,041.5 | 0 / 0 |
| `memset_64k` | memory | 1.00 µs | 900 ns | **1.11×** | 69,444.4 | 0 / 0 |
| `memcpy_64k` | memory | 1.20 µs | 1.10 µs | **1.09×** | 56,818.2 | 0 / 0 |
| `audio_mix_s16_4096` | audio | 3.10 µs | 500 ns | **6.20×** | 15,625.0 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 5.50 µs | 2.00 µs | **2.75×** | 3,906.2 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 500 ns | 300 ns | **1.67×** | 52,083.3 | 0 / 0 |
| `audio_convert_f32_s16_4096` | audio | 700 ns | 500 ns | **1.40×** | 31,250.0 | 0 / 0 |
| `events_push_poll_512` | events | 37.80 µs | 27.70 µs | **1.36×** | — | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 46.30 µs | 43.20 µs | **1.07×** | — | 0 / 0 |
| `crc32_64k` | stdlib | 465.5 µs | 1.00 µs | **465.5×** | 62,500.0 | 0 / 0 |
| `crc16_64k` | stdlib | 710.2 µs | 28.20 µs | **25.2×** | 2,216.3 | 0 / 0 |
| `snprintf_format_256` | stdlib | 69.70 µs | 22.70 µs | **3.07×** | — | 0 / 0 |
| `qsort_4096_i32` | stdlib | 221.9 µs | 193.7 µs | **1.15×** | 80.7 | 60 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
