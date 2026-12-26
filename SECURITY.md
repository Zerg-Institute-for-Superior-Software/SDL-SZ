# Security Policy — SDL-SZ

Security is a first-class engineering pillar of **SDL-SZ (Super Zerged Edition)**.

## Security Priorities

SDL-SZ actively hardens all attack surfaces reachable from untrusted or semi-trusted inputs, including:

- **Media & data parsers**: BMP/surface loaders, WAV/audio decoders, pixel/YUV converters, and gamepad mapping strings.
- **OS & IPC boundaries**: clipboard data, drag-and-drop URIs, Wayland/X11/Win32/Cocoa protocol handlers, environment variables, and process spawning.
- **Hardware & device inputs**: HIDAPI/USB/Bluetooth descriptors, joystick/gamepad/sensor packets, and camera streams.
- **Memory & arithmetic safety**: integer overflow checks in pitch/buffer/allocation math, bounds checks, reference-count/lifetime hardening against use-after-free and double-free, and elimination of undefined behavior.

## Reporting a Vulnerability

Please report suspected security vulnerabilities via GitHub Security Advisories on `Zerg-Institute-for-Superior-Software/SDL-SZ` (preferred for sensitive issues) or open an issue tagged `security` at:

https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ/issues

When reporting, please include:

- A minimal reproducer (or malformed input / fuzzing testcase).
- Affected subsystem, platform, and sanitizer/backtrace output (ASan/UBSan/TSan/MSan) if available.
- Expected vs. actual behavior and potential impact.

Every confirmed security fix in SDL-SZ is paired with a regression test.
