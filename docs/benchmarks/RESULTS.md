# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

- **SDL-SZ**: `ab0714c4e9` (2026-12-26)
- **Upstream SDL3**: `upstream/main` @ `4bfd37513c` (2026-12-25)
- **Host**: Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SIMD: SSE2/AVX2
- **Build**: Identical CMake `Release` static build (`MSVC x64`), compiling the exact same public-API `test/bench/sdl_bench.c` against both trees.
- **Protocol**: 7 ABBA-interleaved rounds (`upstream → sdl-sz → sdl-sz → upstream`), pinned to `CPU 0 (High priority, EcoQoS off)`, reporting median of round p50 latencies with `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`.
- **Summary**: **2.49×** geometric mean speedup across 24 benchmarks (**221.4×** peak on `crc32_64k`; 21 faster, 3 parity within ±5%, 0 slower; 24/24 zero steady-state allocations).

## Full Results

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MB/s | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 136.4 µs | 16.30 µs | **8.37×** | 15,337.4 | 80 / 0 |
| `render_software_triangles_64` | render | 103.3 µs | 58.70 µs | **1.76×** | 4,258.9 | 0 / 0 |
| `surface_scale_linear_512` | surface | 560.4 µs | 84.20 µs | **6.66×** | 11,876.5 | 0 / 0 |
| `surface_scale_nearest_256` | surface | 33.40 µs | 6.60 µs | **5.06×** | 37,878.8 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 5.80 µs | 2.10 µs | **2.76×** | 59,523.8 | 0 / 0 |
| `surface_blit_copy_256` | surface | 13.70 µs | 5.10 µs | **2.69×** | 49,019.6 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 350.5 µs | 154.2 µs | **2.27×** | 22,799.1 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 19.20 µs | 9.00 µs | **2.13×** | 27,777.8 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 10.20 µs | 6.80 µs | **1.50×** | 36,764.7 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 1.51 ms | 1.25 ms | **1.21×** | 6,303.9 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 20.20 µs | 18.80 µs | **1.07×** | 13,297.9 | 0 / 0 |
| `memset4_64k` | memory | 3.00 µs | 1.10 µs | **2.73×** | 56,818.2 | 0 / 0 |
| `memset4_1m` | memory | 45.90 µs | 17.60 µs | **2.61×** | 56,818.2 | 0 / 0 |
| `memcpy_64k` | memory | 1.30 µs | 1.30 µs | 1.00× | 48,076.9 | 0 / 0 |
| `memset_64k` | memory | 1.00 µs | 1.00 µs | 1.00× | 62,500.0 | 0 / 0 |
| `memcpy_1m` | memory | 49.00 µs | 51.40 µs | 0.95× | 19,455.2 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 900 ns | 400 ns | **2.25×** | 39,062.5 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 8.30 µs | 4.50 µs | **1.84×** | 1,736.1 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 700 ns | 400 ns | **1.75×** | 39,062.5 | 0 / 0 |
| `events_push_poll_512` | events | 46.10 µs | 35.80 µs | **1.29×** | — | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 66.10 µs | 40.20 µs | **1.64×** | — | 0 / 0 |
| `crc32_64k` | stdlib | 487.1 µs | 2.20 µs | **221.4×** | 28,409.1 | 0 / 0 |
| `snprintf_format_256` | stdlib | 110.8 µs | 30.60 µs | **3.62×** | — | 0 / 0 |
| `qsort_4096_i32` | stdlib | 274.0 µs | 250.9 µs | **1.09×** | 62.3 | 60 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
