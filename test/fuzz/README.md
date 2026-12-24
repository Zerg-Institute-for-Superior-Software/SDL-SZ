# SDL-SZ Continuous Structure-Aware Fuzzing Suite

This directory contains `libFuzzer`-compatible (`LLVMFuzzerTestOneInput`) fuzz harnesses targeting every untrusted parser and attack surface in SDL-SZ:

| Target | Attack Surface Covered |
|---|---|
| `fuzz_bmp` | `SDL_LoadBMP_IO`, `SDL_IsBMP`, `SDL_LoadBMPSandboxed_IO`, RLE decode & blit |
| `fuzz_png` | `SDL_LoadPNG_IO`, `SDL_IsPNG`, format conversion & RLE |
| `fuzz_wav` | `SDL_LoadWAV_IO`, `SDL_LoadWAVSandboxed_IO`, `SDL_ConvertAudioSamples` |
| `fuzz_gamepad_mapping` | `SDL_AddGamepadMapping`, `SDL_AddGamepadMappingsFromIO`, GUID parsing |
| `fuzz_hid_descriptor` | `SDL_ParseReportDescriptor` & HID usage lookup (bounded memory) |
| `fuzz_string_utf8_fmt` | UTF-8 stepping/copying, casefolding, `SDL_iconv_string`, `SDL_sscanf`/`SDL_snprintf`, CRC/Murmur3 |
| `fuzz_flightrecorder` | `.sdlrec` trace validation (`SDL_ValidateFlightRecordingIO`) & deterministic replay parser |
| `fuzz_sandbox_path` | `SDL_OpenJailedStorage` traversal, ADS, device-name, symlink, and quota confinement |

## Mode 1: Standalone Corpus & Mutation Smoke Runner (All Platforms / Compilers)

Works out of the box on Linux (GCC/Clang), Windows (MSVC/Clang), and macOS (AppleClang):

```bash
cmake -S . -B build -G Ninja -DSDL_STATIC=ON -DSDL_FUZZERS=ON
cmake --build build --target sdl-fuzzers --parallel
ctest --test-dir build -R "^fuzz/" --output-on-failure
```

## Mode 2: Coverage-Guided `libFuzzer` + ASan/UBSan (Linux Clang / OSS-Fuzz / Nightly CI)

```bash
CC=clang CXX=clang++ cmake -S . -B build-fuzz -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TESTS=OFF \
  -DSDL_FUZZERS=ON -DSDL_FUZZERS_LIBFUZZER=ON \
  -DSDL_ASAN=ON -DSDL_UBSAN=ON
cmake --build build-fuzz --target sdl-fuzzers --parallel
./build-fuzz/test/fuzz/fuzz_bmp -max_total_time=60 test/fuzz/corpus/bmp
```
