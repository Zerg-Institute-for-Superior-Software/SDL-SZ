# SDL-SZ vs. Upstream SDL3 — Benchmark Results

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="sdl_sz_vs_upstream_dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="sdl_sz_vs_upstream_light.svg">
    <img alt="SDL-SZ vs Upstream SDL3 Performance Benchmarks" src="sdl_sz_vs_upstream_light.svg" width="100%">
  </picture>
</p>

## Environment & Methodology

- **SDL-SZ**: `56807c8ede` (2026-12-25)
- **Upstream SDL3**: `upstream/main` @ `4bfd37513c` (2026-12-25)
- **Host**: Windows · 13th Gen Intel(R) Core(TM) i7-13700H (20 logical cores) · SIMD: SSE2/AVX2
- **Build**: Identical CMake `Release` static build (`MSVC x64`), compiling the exact same public-API `test/bench/sdl_bench.c` against both trees.
- **Protocol**: 7 ABBA-interleaved rounds (`upstream → sdl-sz → sdl-sz → upstream`), pinned to `CPU 0 (High priority, EcoQoS off)`, reporting median of round p50 latencies with `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`.
- **Summary**: **1.42×** geometric mean speedup across 22 benchmarks (**7.66×** peak on `render_software_batch_64`; 9 faster, 10 parity within ±5%, 3 slower; 22/22 zero steady-state allocations).

## Full Results

| Benchmark | Category | Upstream p50 | SDL-SZ p50 | Speedup | SDL-SZ MB/s | Allocs (Up / SZ) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `render_software_batch_64` | render | 171.6 µs | 22.40 µs | **7.66×** | 11,160.7 | 80 / 0 |
| `surface_scale_nearest_256` | surface | 47.70 µs | 8.00 µs | **5.96×** | 31,250.0 | 0 / 0 |
| `surface_blit_copy_256` | surface | 15.80 µs | 7.20 µs | **2.19×** | 34,722.2 | 0 / 0 |
| `surface_fill_rgb565_256` | surface | 5.30 µs | 3.20 µs | **1.66×** | 39,062.5 | 0 / 0 |
| `surface_blit_copy_1080p` | surface | 650.3 µs | 462.2 µs | **1.41×** | 17,114.1 | 0 / 0 |
| `surface_blit_alpha_256` | surface | 22.70 µs | 22.20 µs | 1.02× | 11,261.3 | 0 / 0 |
| `surface_scale_linear_512` | surface | 729.2 µs | 728.3 µs | 1.00× | 1,373.1 | 0 / 0 |
| `surface_nv12_to_rgb_720p` | surface | 465.6 µs | 468.9 µs | 0.99× | 7,497.6 | 0 / 0 |
| `surface_yuv_to_rgb_256` | surface | 27.90 µs | 28.30 µs | 0.99× | 8,833.9 | 0 / 0 |
| `surface_blit_swizzle_256` | surface | 8.10 µs | 10.90 µs | 0.74× | 22,935.8 | 0 / 0 |
| `memset4_1m` | memory | 57.00 µs | 14.60 µs | **3.90×** | 68,493.1 | 0 / 0 |
| `memset4_64k` | memory | 2.20 µs | 900 ns | **2.44×** | 69,444.4 | 0 / 0 |
| `memcpy_64k` | memory | 1.40 µs | 1.10 µs | **1.27×** | 56,818.2 | 0 / 0 |
| `memset_64k` | memory | 900 ns | 900 ns | 1.00× | 69,444.4 | 0 / 0 |
| `memcpy_1m` | memory | 71.50 µs | 73.00 µs | 0.98× | 13,698.6 | 0 / 0 |
| `audio_convert_s16_f32_4096` | audio | 900 ns | 700 ns | **1.29×** | 22,321.4 | 0 / 0 |
| `audio_mix_f32_4096` | audio | 800 ns | 800 ns | 1.00× | 19,531.2 | 0 / 0 |
| `audio_resample_44k_to_48k` | audio | 9.20 µs | 9.20 µs | 1.00× | 849.2 | 0 / 0 |
| `events_push_poll_512` | events | 65.40 µs | 69.60 µs | 0.94× | — | 0 / 0 |
| `properties_hash_lookup_1024` | hashtable | 81.10 µs | 88.60 µs | 0.92× | — | 0 / 0 |
| `snprintf_format_256` | stdlib | 119.8 µs | 117.6 µs | 1.02× | — | 0 / 0 |
| `qsort_4096_i32` | stdlib | 374.2 µs | 378.7 µs | 0.99× | 41.3 | 60 / 0 |

## Reproducing Locally

```bash
python test/bench/compare_upstream.py --update-readme
```
