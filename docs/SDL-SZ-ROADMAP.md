# SDL-SZ Roadmap & Upstream Triage

**SDL-SZ (Super Zerged Edition)** is an independent, supercharged fork of SDL3 focused on delivering a library that is **more efficient, more robust, and more secure**.

## Day-One Baseline: 1,653 Bug Fixes Merged

SDL-SZ begins with upstream SDL3 `main` (`1c9049e0e8`) cleanly merged with **Vittorio Romeo's** [`audit/bugfixes`](https://github.com/vittorioromeo/SDL/tree/audit/bugfixes) branch (**1,653 bugs fixed**, each with a dedicated regression test, full git history and authorship preserved).

- Full bug audit report: [Vittorio Romeo — SDL3 Bug Audit Gist](https://gist.github.com/vittorioromeo/a4eb67f05dfab4ae24a9774fe738032a)

## Upstream Audit Summary

We audited **1,336 upstream `libsdl-org/SDL` items** (all 102 open PRs, all 573 open issues, and 661 SDL3-era / high-engagement closed-unmerged PRs):

| Metric | Count |
|---|---:|
| Total upstream items audited | 1,336 |
| Worthwhile unique items identified for SDL-SZ | **383** |
| — Open upstream PRs worth pursuing | 76 |
| — Open upstream issues worth pursuing | 259 |
| — Closed/rejected upstream PR gems revived | 48 |
| — Duplicate PR/issue pairs consolidated | 13 |
| Upstream items already resolved by merged `audit/bugfixes` | 8 |
| Standalone high-signal GitHub Issues filed on SDL-SZ | **150** |
| Subsystem backlog tracking epics filed on SDL-SZ | **16** (covering 233 items) |

### Priority Breakdown (383 Unique Worthwhile Items)

| Priority | Count |
|---|---:|
| `critical` (memory safety, UAF, OOB, UB, escaping) | 9 |
| `high` (major crashes, perf/safety wins, flagship APIs) | 66 |
| `medium` (solid bugs, optimizations, platform features) | 241 |
| `low` (targeted fixes and polish) | 67 |

---

## Already Fixed Day One by Merged `audit/bugfixes`

These upstream `libsdl-org/SDL` issues and PRs are **already resolved** in SDL-SZ by Vittorio Romeo's merged commits:

| Upstream | Merged Commit | Notes |
|---|---|---|
| [libsdl-org/SDL#17015](https://github.com/libsdl-org/SDL/issues/17015) | `86802f4eed` | Audit commit 'Don't open audio devices with more than 8 channels' prevents opening sinks like 12-channel PipeWire interfaces with >8 channels, avoiding the ConvertAudio SDL_IsSupportedChannelCount assertion failure and crash. |
| [libsdl-org/SDL#16369](https://github.com/libsdl-org/SDL/issues/16369) | `a878dc329d` | Audit commit a878dc329d ('Don't write past the end of D3D12 descriptor heaps') and ddee02f918 ('Fix buffer overflow after a failed D3D12 batch') directly fix the D3D12_INTERNAL_WriteGPUDescriptors batch heap overflow crash; worth verifying the secondary heap-switch path mentioned in comments remains safe. |
| [libsdl-org/SDL#16771](https://github.com/libsdl-org/SDL/issues/16771) | `f8ddf52455` | Audit commit f8ddf52455 ("Fix Wii Remotes lost when their extension changes") directly resolves Wii Remote disconnection/disappearance when plugging in an extension. |
| [libsdl-org/SDL#10857](https://github.com/libsdl-org/SDL/issues/10857) | `e33f03f1ea` | BatBadBut batch-file argument escaping and path edge cases on Windows were addressed by audit commits e33f03f1ea, be2e2a1189, 8761662f24, 632bfb138b, and 0a719f7392. |
| [libsdl-org/SDL#14905](https://github.com/libsdl-org/SDL/issues/14905) | `02e2627130` | Commit 02e2627130 ("kmsdrm: Report the orientation of rotated panels") already resolves reporting DRM panel orientation quirks in the KMSDRM video backend. |
| [libsdl-org/SDL#16892](https://github.com/libsdl-org/SDL/issues/16892) | `957bdb7d9f` | Audit commit 957bdb7d9f ("Destroy the swapchain of a lost Vulkan surface") already fixes the swapchain destruction ordering crash in VULKAN_INTERNAL_AcquireSwapchainImage addressed by #16892. |
| [libsdl-org/SDL#16710](https://github.com/libsdl-org/SDL/issues/16710) | `6f88d31a6a` | Upstream merged 6f88d31a6a ("Run PS2 threads with SDL_RunThread()") to address the main thread-wrapper bug after closing this PR under contribution guidelines; if PS2 thread priority inheritance is needed, verify whether ReferThreadStatus() >= 0 was also fixed. |
| [libsdl-org/SDL#13973](https://github.com/libsdl-org/SDL/issues/13973) | `64c5c4cf37` | PR #13973 fixed synchronous Windows EOF detection in windows_file_read (using synchronous 0-byte read completion rather than async ERROR_HANDLE_EOF); this is already addressed by 64c5c4cf37 ("Report the end of the file after short reads on Windows") alongside 9749f16a82 ("Don't fail async reads at the end of a file"). |

---

## Critical & Security Priority Queue (23)

Memory safety, use-after-free, out-of-bounds access, undefined behavior, argument escaping, and security hardening targets.

| SDL-SZ Issue | Upstream | Priority | Pillars | Subsystem | Title |
|---|---|---|---|---|---|
| [#1](https://github.com/themuffinator/SDL-SZ/issues/1) | [#16217](https://github.com/libsdl-org/SDL/issues/16217) | `critical` | `security`, `robustness` | `platform-win32` | Fix remaining Windows SDL_CreateProcess argument escaping and argv[0] bugs |
| [#2](https://github.com/themuffinator/SDL-SZ/issues/2) | [#16105](https://github.com/libsdl-org/SDL/issues/16105) | `critical` | `robustness`, `security` | `platform-apple` | Fix segfault in Cocoa_HandleMouseEvent during SDL_SetWindowSize on macOS |
| [#3](https://github.com/themuffinator/SDL-SZ/issues/3) | [#15422](https://github.com/libsdl-org/SDL/issues/15422) | `critical` | `robustness`, `security` | `input` | Eliminate unaligned struct-cast UB and endian assumptions in Steam Controller driver |
| [#4](https://github.com/themuffinator/SDL-SZ/issues/4) | [#14856](https://github.com/libsdl-org/SDL/issues/14856) | `critical` | `security`, `robustness` | `audio` | Audit and fix use-after-free race in DestroyLogicalAudioDevice |
| [#5](https://github.com/themuffinator/SDL-SZ/issues/5) | [#14709](https://github.com/libsdl-org/SDL/issues/14709) | `critical` | `security`, `robustness` | `render` | Validate slot_index bounds in SDL_SetGPURenderStateFragmentUniforms |
| [#6](https://github.com/themuffinator/SDL-SZ/issues/6) | [#10278](https://github.com/libsdl-org/SDL/issues/10278) | `critical` | `robustness`, `security` | `platform-android` | Fix JNI Modified UTF-8 vs standard UTF-8 conversion in Android backend |
| [#7](https://github.com/themuffinator/SDL-SZ/issues/7) | [#16573](https://github.com/libsdl-org/SDL/pull/16573) | `critical` | `robustness`, `security` | `core` | Fix uninitialized pre-CPUID return and AMD64 red-zone clobber in CPU_haveCPUID |
| [#8](https://github.com/themuffinator/SDL-SZ/issues/8) | [#13822](https://github.com/libsdl-org/SDL/pull/13822) + [#13806](https://github.com/libsdl-org/SDL/issues/13806) | `critical` | `efficiency`, `feature`, `robustness`, `security` | `core` | Add relaxed and explicit memory-ordering variants for SDL atomics |
| [#9](https://github.com/themuffinator/SDL-SZ/issues/9) | [#4867](https://github.com/libsdl-org/SDL/pull/4867) | `critical` | `robustness`, `security`, `efficiency` | `video` | Fix OOB and unaligned pixel reads/writes via inline helpers |
| [#67](https://github.com/themuffinator/SDL-SZ/issues/67) | [#9834](https://github.com/libsdl-org/SDL/pull/9834) + [#9819](https://github.com/libsdl-org/SDL/pull/9819) | `high` | `robustness`, `security` | `core` | Add SDL_NODISCARD to resource creation and initialization functions |
| [#74](https://github.com/themuffinator/SDL-SZ/issues/74) | [#10723](https://github.com/libsdl-org/SDL/pull/10723) | `high` | `efficiency`, `robustness`, `security` | `core` | Add struct alignment/padding validation test and optimize struct layouts |
| [#76](https://github.com/themuffinator/SDL-SZ/issues/76) | [#15728](https://github.com/libsdl-org/SDL/issues/15728) | `medium` | `feature`, `security` | `filesystem` | Add cross-platform SDL_realpath() with symlink resolution |
| [#77](https://github.com/themuffinator/SDL-SZ/issues/77) | [#13775](https://github.com/libsdl-org/SDL/issues/13775) | `medium` | `robustness`, `security` | `platform-linux` | Guard D-Bus message allocations against NULL dereferences on Linux |
| [#78](https://github.com/themuffinator/SDL-SZ/issues/78) | [#13142](https://github.com/libsdl-org/SDL/issues/13142) | `medium` | `robustness`, `security` | `input` | Open evdev during init for Landlock compatibility and report permission errors |
| [#79](https://github.com/themuffinator/SDL-SZ/issues/79) | [#12755](https://github.com/libsdl-org/SDL/issues/12755) | `medium` | `feature`, `security` | `filesystem` | Add SDL_GetPathInfoWithProperties with option to not follow symlinks |
| [#80](https://github.com/themuffinator/SDL-SZ/issues/80) | [#12049](https://github.com/libsdl-org/SDL/issues/12049) | `medium` | `robustness`, `security` | `gpu` | Add debug-mode resource usage flag validation across SDL_GPU bindings |
| [#81](https://github.com/themuffinator/SDL-SZ/issues/81) | [#11411](https://github.com/libsdl-org/SDL/issues/11411) | `medium` | `robustness`, `security` | `platform-android` | Prevent Android OOM process kill on huge SDL_CreateSurface pixel allocations |
| [#82](https://github.com/themuffinator/SDL-SZ/issues/82) | [#9745](https://github.com/libsdl-org/SDL/issues/9745) | `medium` | `robustness`, `security` | `platform-apple` | Audit macOS Cocoa invisible cursor creation to eliminate ImageIO GIF parsing crashes |
| [#110](https://github.com/themuffinator/SDL-SZ/issues/110) | [#15018](https://github.com/libsdl-org/SDL/pull/15018) | `medium` | `robustness`, `security` | `core` | Fix printf-family format string specifiers and argument casts |
| [#112](https://github.com/themuffinator/SDL-SZ/issues/112) | [#14244](https://github.com/libsdl-org/SDL/pull/14244) | `medium` | `robustness`, `security` | `core` | Check and propagate errors from SDL_CreateProperties and property setters |
| [#114](https://github.com/themuffinator/SDL-SZ/issues/114) | [#10966](https://github.com/libsdl-org/SDL/pull/10966) + [#10841](https://github.com/libsdl-org/SDL/issues/10841) | `medium` | `security`, `feature` | `filesystem` | Add secure SDL_SYS_CreateSafeTempFile and temporary folder APIs |
| [#124](https://github.com/themuffinator/SDL-SZ/issues/124) | [#15812](https://github.com/libsdl-org/SDL/pull/15812) | `medium` | `security` | `build` | ci: add least-privilege permissions and pin GitHub Action SHAs |
| [#131](https://github.com/themuffinator/SDL-SZ/issues/131) | [#14299](https://github.com/libsdl-org/SDL/pull/14299) | `medium` | `security`, `efficiency` | `core` | Strip SDL_FILE source paths from release builds to prevent path leakage |

---

## High-Priority Open Upstream PRs & Issues (57)

High-impact efficiency, robustness, and platform capability workstreams tracked as standalone SDL-SZ issues.

| SDL-SZ Issue | Upstream | Priority | Pillars | Subsystem | Title |
|---|---|---|---|---|---|
| [#10](https://github.com/themuffinator/SDL-SZ/issues/10) | [#12791](https://github.com/libsdl-org/SDL/issues/12791) | `high` | `robustness` | `platform-win32` | Prevent Win11 OpenGL borderless windows from entering exclusive fullscreen |
| [#11](https://github.com/themuffinator/SDL-SZ/issues/11) | [#15656](https://github.com/libsdl-org/SDL/issues/15656) | `high` | `efficiency`, `feature` | `gpu` | Add opt-in low-latency swapchain pacing to SDL_GPU |
| [#12](https://github.com/themuffinator/SDL-SZ/issues/12) | [#14763](https://github.com/libsdl-org/SDL/issues/14763) | `high` | `robustness`, `efficiency` | `render` | Fix live window resize glitches and sluggishness in Vulkan and GPU renderers |
| [#13](https://github.com/themuffinator/SDL-SZ/issues/13) | [#12200](https://github.com/libsdl-org/SDL/issues/12200) | `high` | `robustness`, `efficiency` | `gpu` | Set StructureByteStride on D3D12 SDL_GPUBuffer views to fix AMD StructuredBuffer reads |
| [#14](https://github.com/themuffinator/SDL-SZ/issues/14) | [#17020](https://github.com/libsdl-org/SDL/issues/17020) | `high` | `robustness` | `video` | Fix washed-out OpenGL colors caused by WGL attribute check on Windows |
| [#15](https://github.com/themuffinator/SDL-SZ/issues/15) | [#16547](https://github.com/libsdl-org/SDL/issues/16547) | `high` | `efficiency` | `gpu` | Avoid creating the Vulkan instance twice in SDL_CreateGPUDevice |
| [#16](https://github.com/themuffinator/SDL-SZ/issues/16) | [#15799](https://github.com/libsdl-org/SDL/issues/15799) | `high` | `robustness`, `efficiency` | `render` | Fix unbounded memory growth in GPU renderer without SDL_RenderPresent |
| [#17](https://github.com/themuffinator/SDL-SZ/issues/17) | [#14173](https://github.com/libsdl-org/SDL/issues/14173) | `high` | `robustness` | `platform-android` | Fix black screen and crash on Android background/foreground with Vulkan renderer |
| [#18](https://github.com/themuffinator/SDL-SZ/issues/18) | [#11438](https://github.com/libsdl-org/SDL/issues/11438) | `high` | `efficiency`, `robustness` | `render` | Fix severe resize and presentation lag in Windows D3D11 renderer |
| [#19](https://github.com/themuffinator/SDL-SZ/issues/19) | [#11293](https://github.com/libsdl-org/SDL/issues/11293) | `high` | `efficiency`, `feature` | `gpu` | Offload Vulkan vkQueuePresentKHR to a background thread in SDL_GPU |
| [#20](https://github.com/themuffinator/SDL-SZ/issues/20) | [#10279](https://github.com/libsdl-org/SDL/issues/10279) | `high` | `robustness` | `platform-android` | Fix Android SDL_Renderer Vulkan swapchain recreation failure on app resume |
| [#21](https://github.com/themuffinator/SDL-SZ/issues/21) | [#17034](https://github.com/libsdl-org/SDL/issues/17034) | `high` | `efficiency` | `gpu` | Eliminate redundant texture view in WebGPU swapchain acquisition |
| [#22](https://github.com/themuffinator/SDL-SZ/issues/22) | [#16951](https://github.com/libsdl-org/SDL/issues/16951) | `high` | `efficiency`, `robustness` | `input` | Prevent controller hotplug enumeration from stalling connected input updates |
| [#23](https://github.com/themuffinator/SDL-SZ/issues/23) | [#16704](https://github.com/libsdl-org/SDL/issues/16704) | `high` | `robustness` | `audio` | Fix audio device->hidden lifecycle race exposed by redundant null checks |
| [#24](https://github.com/themuffinator/SDL-SZ/issues/24) | [#16392](https://github.com/libsdl-org/SDL/issues/16392) | `high` | `robustness` | `gpu` | D3D12/Vulkan GPU: deduplicate subresource barriers for 3D texture slices |
| [#25](https://github.com/themuffinator/SDL-SZ/issues/25) | [#16141](https://github.com/libsdl-org/SDL/issues/16141) | `high` | `robustness` | `platform-win32` | Fix Windows 11 periodic screen flicker and focus loss regression since SDL 3.4.2 |
| [#26](https://github.com/themuffinator/SDL-SZ/issues/26) | [#16078](https://github.com/libsdl-org/SDL/issues/16078) | `high` | `robustness` | `platform-android` | Prevent fatal Android exception in SDL_ShowSimpleMessageBox during SDL_AppQuit |
| [#27](https://github.com/themuffinator/SDL-SZ/issues/27) | [#15999](https://github.com/libsdl-org/SDL/issues/15999) | `high` | `robustness` | `platform-android` | Android: fix window creation race during activity recreation |
| [#28](https://github.com/themuffinator/SDL-SZ/issues/28) | [#15829](https://github.com/libsdl-org/SDL/issues/15829) | `high` | `efficiency` | `render` | Optimize SDL_Renderer GPU backend streaming texture upload throughput |
| [#29](https://github.com/themuffinator/SDL-SZ/issues/29) | [#15438](https://github.com/libsdl-org/SDL/issues/15438) | `high` | `robustness` | `platform-apple` | Fix iOS hardware keyboard text input corruption on cursor movement |
| [#30](https://github.com/themuffinator/SDL-SZ/issues/30) | [#15284](https://github.com/libsdl-org/SDL/issues/15284) | `high` | `robustness` | `input` | Fix corrupt pen pressure and proximity events with X11 evdev tablet drivers |
| [#31](https://github.com/themuffinator/SDL-SZ/issues/31) | [#15094](https://github.com/libsdl-org/SDL/issues/15094) | `high` | `robustness` | `input` | Fix X11 XInput2 touch event regression dropping UP/DOWN/MOTION events |
| [#32](https://github.com/themuffinator/SDL-SZ/issues/32) | [#15069](https://github.com/libsdl-org/SDL/issues/15069) | `high` | `efficiency`, `robustness` | `gpu` | Eliminate periodic frame-pacing stutters in Linux Vulkan SDL_GPU |
| [#33](https://github.com/themuffinator/SDL-SZ/issues/33) | [#14925](https://github.com/libsdl-org/SDL/issues/14925) | `high` | `robustness` | `platform-android` | Marshal Android SDLActivity native callbacks and events to main SDL C thread |
| [#34](https://github.com/themuffinator/SDL-SZ/issues/34) | [#14914](https://github.com/libsdl-org/SDL/issues/14914) | `high` | `robustness`, `efficiency` | `gpu` | Fix Vulkan SDL_GPU virtual memory reservation leak on Windows with SPIR-V only |
| [#35](https://github.com/themuffinator/SDL-SZ/issues/35) | [#14809](https://github.com/libsdl-org/SDL/issues/14809) | `high` | `efficiency`, `robustness` | `gpu` | Fix SDL_GPU STORAGE_READ vs SAMPLER validation errors and Vulkan layout overhead |
| [#36](https://github.com/themuffinator/SDL-SZ/issues/36) | [#14791](https://github.com/libsdl-org/SDL/issues/14791) | `high` | `efficiency`, `robustness` | `gpu` | Eliminate extra frame of VSync latency in SDL_GPU D3D12 and Vulkan backends |
| [#37](https://github.com/themuffinator/SDL-SZ/issues/37) | [#14754](https://github.com/libsdl-org/SDL/issues/14754) | `high` | `robustness` | `gpu` | Fix Vulkan GPU barriers for indirect draw buffers and compute-to-compute textures |
| [#38](https://github.com/themuffinator/SDL-SZ/issues/38) | [#14413](https://github.com/libsdl-org/SDL/issues/14413) | `high` | `robustness`, `feature` | `platform-linux` | Support surfaceless SDL_GL_MakeCurrent for worker threads on Wayland Mesa 25+ |
| [#39](https://github.com/themuffinator/SDL-SZ/issues/39) | [#14251](https://github.com/libsdl-org/SDL/issues/14251) | `high` | `robustness` | `platform-android` | Fix Android onDestroy() hang when app is terminated while SDLThread is running |
| [#40](https://github.com/themuffinator/SDL-SZ/issues/40) | [#13920](https://github.com/libsdl-org/SDL/issues/13920) | `high` | `robustness` | `platform-apple` | Fix macOS windows intermittently failing to gain input focus at startup |
| [#41](https://github.com/themuffinator/SDL-SZ/issues/41) | [#13777](https://github.com/libsdl-org/SDL/issues/13777) | `high` | `robustness` | `platform-win32` | Fix Windows keyboard events dispatched with windowID 0 and lost focus |
| [#42](https://github.com/themuffinator/SDL-SZ/issues/42) | [#13279](https://github.com/libsdl-org/SDL/issues/13279) | `high` | `robustness` | `platform-apple` | Fix black screen on iOS 18 with SDL_MAIN_USE_CALLBACKS outside the debugger |
| [#43](https://github.com/themuffinator/SDL-SZ/issues/43) | [#13177](https://github.com/libsdl-org/SDL/issues/13177) | `high` | `robustness` | `input` | Fix Xbox Series/Elite input loss after Bluetooth reconnection on Linux |
| [#44](https://github.com/themuffinator/SDL-SZ/issues/44) | [#13001](https://github.com/libsdl-org/SDL/issues/13001) | `high` | `efficiency` | `render` | Eliminate 100% CPU thread spin in Vulkan SDL_Renderer with VSync |
| [#45](https://github.com/themuffinator/SDL-SZ/issues/45) | [#12750](https://github.com/libsdl-org/SDL/issues/12750) | `high` | `robustness` | `platform-win32` | Fix Win32 borderless window resize stall when text input is active |
| [#46](https://github.com/themuffinator/SDL-SZ/issues/46) | [#12732](https://github.com/libsdl-org/SDL/issues/12732) | `high` | `robustness` | `audio` | Fix PulseAudio SinkInfoCallback audio device memory leak |
| [#47](https://github.com/themuffinator/SDL-SZ/issues/47) | [#12647](https://github.com/libsdl-org/SDL/issues/12647) | `high` | `robustness`, `efficiency` | `audio` | Fix intermittent WASAPI audio dropouts and brief silence under load |
| [#48](https://github.com/themuffinator/SDL-SZ/issues/48) | [#12560](https://github.com/libsdl-org/SDL/issues/12560) | `high` | `robustness` | `audio` | Fix SIGFPE crash on overflow in SDL_Convert_F32_to_S16_NEON on ARM64 Linux |
| [#49](https://github.com/themuffinator/SDL-SZ/issues/49) | [#12511](https://github.com/libsdl-org/SDL/issues/12511) | `high` | `robustness`, `efficiency` | `input` | Stop SDL_DINPUT_HapticUpdateEffect from sending redundant DirectInput flags |
| [#50](https://github.com/themuffinator/SDL-SZ/issues/50) | [#12506](https://github.com/libsdl-org/SDL/issues/12506) | `high` | `efficiency` | `render` | Eliminate double-copy of locked textures in GPU 2D renderer |
| [#51](https://github.com/themuffinator/SDL-SZ/issues/51) | [#12487](https://github.com/libsdl-org/SDL/issues/12487) | `high` | `robustness` | `gpu` | Fix Vulkan SDL_UploadToGPUTexture cubemap upload validation and granularity bug |
| [#52](https://github.com/themuffinator/SDL-SZ/issues/52) | [#12269](https://github.com/libsdl-org/SDL/issues/12269) | `high` | `robustness`, `efficiency` | `audio` | Fix PipeWire sample rate negotiation, xruns, and callback pacing |
| [#53](https://github.com/themuffinator/SDL-SZ/issues/53) | [#12204](https://github.com/libsdl-org/SDL/issues/12204) | `high` | `robustness`, `efficiency` | `platform-android` | Eliminate Android ANR lock contention between SDL_LockJoysticks and USB HID close/open |
| [#54](https://github.com/themuffinator/SDL-SZ/issues/54) | [#11843](https://github.com/libsdl-org/SDL/issues/11843) | `high` | `robustness` | `platform-win32` | Fix undefined behavior in Windows WM_POINTER pen event handling |
| [#55](https://github.com/themuffinator/SDL-SZ/issues/55) | [#11725](https://github.com/libsdl-org/SDL/issues/11725) | `high` | `robustness` | `render` | Clamp Metal scissor rects to render pass bounds on macOS window resize |
| [#56](https://github.com/themuffinator/SDL-SZ/issues/56) | [#11673](https://github.com/libsdl-org/SDL/issues/11673) | `high` | `robustness` | `platform-apple` | Fix CFRunLoop PAC crash in SDL_hid_enumerate on macOS 15.2 |
| [#57](https://github.com/themuffinator/SDL-SZ/issues/57) | [#11552](https://github.com/libsdl-org/SDL/issues/11552) | `high` | `robustness` | `gpu` | Fix X11 BadMatch crash in SDL_CreateGPUDevice under prime-run |
| [#58](https://github.com/themuffinator/SDL-SZ/issues/58) | [#11343](https://github.com/libsdl-org/SDL/issues/11343) | `high` | `robustness` | `gpu` | Fix diverging and broken integer color target clears across SDL_GPU backends |
| [#59](https://github.com/themuffinator/SDL-SZ/issues/59) | [#10702](https://github.com/libsdl-org/SDL/issues/10702) | `high` | `robustness`, `feature` | `gpu` | Support timeout on GPU fence waits and swapchain texture acquisition |
| [#60](https://github.com/themuffinator/SDL-SZ/issues/60) | [#10432](https://github.com/libsdl-org/SDL/issues/10432) | `high` | `robustness` | `audio` | Fix macOS CoreAudio -66681 error when reopening replugged recording devices |
| [#61](https://github.com/themuffinator/SDL-SZ/issues/61) | [#10412](https://github.com/libsdl-org/SDL/issues/10412) | `high` | `efficiency` | `input` | Eliminate blocking GameInput and haptic latency in SDL_Init |
| [#62](https://github.com/themuffinator/SDL-SZ/issues/62) | [#10031](https://github.com/libsdl-org/SDL/issues/10031) | `high` | `robustness` | `platform-apple` | Fix multiple OpenGL ES context switching and sharing on iOS |
| [#63](https://github.com/themuffinator/SDL-SZ/issues/63) | [#9409](https://github.com/libsdl-org/SDL/issues/9409) | `high` | `efficiency`, `robustness` | `input` | Fix Windows raw input MsgWaitForMultipleObjects busy loop and hotkey capture |
| [#64](https://github.com/themuffinator/SDL-SZ/issues/64) | [#14157](https://github.com/libsdl-org/SDL/pull/14157) + [#14077](https://github.com/libsdl-org/SDL/issues/14077) | `high` | `feature`, `efficiency` | `gpu` | Support creating GPU textures shared with external graphics APIs |
| [#65](https://github.com/themuffinator/SDL-SZ/issues/65) | [#11629](https://github.com/libsdl-org/SDL/pull/11629) | `high` | `efficiency`, `feature` | `gpu` | Add SDL_GPUPipelineCache for persistent GPU pipeline caching |
| [#66](https://github.com/themuffinator/SDL-SZ/issues/66) | [#15992](https://github.com/libsdl-org/SDL/pull/15992) | `high` | `robustness` | `platform-apple` | Prevent destroyed Cocoa windows from lingering when runloop stops pumping |

---

## Revived Closed/Rejected Upstream PR Gems (40)

High-merit safety, performance, and API improvements that were rejected or closed unmerged upstream due to conservatism, policy, or review staleness.

| SDL-SZ Issue | Upstream | Priority | Pillars | Subsystem | Title |
|---|---|---|---|---|---|
| [#68](https://github.com/themuffinator/SDL-SZ/issues/68) | [#16983](https://github.com/libsdl-org/SDL/pull/16983) | `high` | `robustness` | `platform-win32` | win32: Pump non-WM_INPUT messages in raw input thread to prevent hangs |
| [#69](https://github.com/themuffinator/SDL-SZ/issues/69) | [#16840](https://github.com/libsdl-org/SDL/pull/16840) | `high` | `efficiency`, `robustness` | `render` | render: Detach destroyed target textures from cached GL/GLES FBOs |
| [#70](https://github.com/themuffinator/SDL-SZ/issues/70) | [#16724](https://github.com/libsdl-org/SDL/pull/16724) | `high` | `robustness` | `platform-win32` | win32: guard WIN_OpenClipboard against uninitialized window internal data |
| [#71](https://github.com/themuffinator/SDL-SZ/issues/71) | [#16614](https://github.com/libsdl-org/SDL/pull/16614) | `high` | `robustness` | `input` | dinput: Assign DIJOFS_X/DIJOFS_Y axis offsets for rumble effects |
| [#72](https://github.com/themuffinator/SDL-SZ/issues/72) | [#15160](https://github.com/libsdl-org/SDL/pull/15160) | `high` | `robustness` | `gpu` | gpu/d3d12: Initialize Texture2DArray.PlaneSlice to 0 for UAV creation |
| [#73](https://github.com/themuffinator/SDL-SZ/issues/73) | [#13943](https://github.com/libsdl-org/SDL/pull/13943) | `high` | `efficiency`, `robustness` | `core` | Configurable parameter validation and object validity check hints |
| [#75](https://github.com/themuffinator/SDL-SZ/issues/75) | [#10447](https://github.com/libsdl-org/SDL/pull/10447) | `high` | `feature`, `robustness` | `platform-win32` | Replace WM_DROPFILES with COM IDropTarget on Windows |
| [#116](https://github.com/themuffinator/SDL-SZ/issues/116) | [#7303](https://github.com/libsdl-org/SDL/pull/7303) | `medium` | `feature` | `video` | wayland: Add wlr_layer_shell protocol support via hints |
| [#117](https://github.com/themuffinator/SDL-SZ/issues/117) | [#4467](https://github.com/libsdl-org/SDL/pull/4467) | `medium` | `feature`, `efficiency` | `platform-linux` | Revive atomic KMSDRM backend for hardware fullscreen scaling |
| [#118](https://github.com/themuffinator/SDL-SZ/issues/118) | [#16680](https://github.com/libsdl-org/SDL/pull/16680) | `medium` | `feature` | `input` | hidapi: support raw HD rumble on Switch 2 via SDL_SendGamepadEffect |
| [#119](https://github.com/themuffinator/SDL-SZ/issues/119) | [#16623](https://github.com/libsdl-org/SDL/pull/16623) | `medium` | `efficiency` | `platform-linux` | udev: Skip redundant initial device scan before callbacks register |
| [#120](https://github.com/themuffinator/SDL-SZ/issues/120) | [#16405](https://github.com/libsdl-org/SDL/pull/16405) | `medium` | `robustness` | `platform-linux` | wayland: Prevent text/plain MIME from shadowing text/uri-list in file DnD |
| [#121](https://github.com/themuffinator/SDL-SZ/issues/121) | [#16321](https://github.com/libsdl-org/SDL/pull/16321) | `medium` | `robustness` | `platform-android` | android: Use application context for controller and audio lifecycle |
| [#122](https://github.com/themuffinator/SDL-SZ/issues/122) | [#16175](https://github.com/libsdl-org/SDL/pull/16175) | `medium` | `robustness`, `feature` | `platform-apple` | ios: Skip attaching UIWindow to AirPlay Screen Mirroring scenes |
| [#123](https://github.com/themuffinator/SDL-SZ/issues/123) | [#16153](https://github.com/libsdl-org/SDL/pull/16153) | `medium` | `robustness` | `platform-apple` | cocoa: Convert popup window origin to global coords in macOS 26 motion fix |
| [#125](https://github.com/themuffinator/SDL-SZ/issues/125) | [#15736](https://github.com/libsdl-org/SDL/pull/15736) | `medium` | `efficiency` | `video` | Expose SDL_CreateSurfaceNoInit() to skip redundant pixel zero-initialization |
| [#126](https://github.com/themuffinator/SDL-SZ/issues/126) | [#15721](https://github.com/libsdl-org/SDL/pull/15721) | `medium` | `robustness`, `efficiency` | `platform-linux` | ibus: drop compile-time ibus header dependency for D-Bus IME |
| [#127](https://github.com/themuffinator/SDL-SZ/issues/127) | [#15574](https://github.com/libsdl-org/SDL/pull/15574) | `medium` | `efficiency` | `video` | video: generalize best pixel format selection for intermediate scaled surfaces |
| [#128](https://github.com/themuffinator/SDL-SZ/issues/128) | [#14757](https://github.com/libsdl-org/SDL/pull/14757) | `medium` | `efficiency` | `platform-apple` | cocoa: Use @autoreleasepool per event in Cocoa_PumpEventsUntilDate |
| [#129](https://github.com/themuffinator/SDL-SZ/issues/129) | [#14547](https://github.com/libsdl-org/SDL/pull/14547) | `medium` | `efficiency` | `gpu` | gpu: Replace busy-wait polling in SDL_GPUFence with condition wait |
| [#130](https://github.com/themuffinator/SDL-SZ/issues/130) | [#14540](https://github.com/libsdl-org/SDL/pull/14540) + [#14456](https://github.com/libsdl-org/SDL/issues/14456) | `medium` | `efficiency`, `feature`, `robustness` | `gpu` | metal: Add CVDisplayLink frame pacing to reduce GPU swapchain latency |
| [#132](https://github.com/themuffinator/SDL-SZ/issues/132) | [#14253](https://github.com/libsdl-org/SDL/pull/14253) | `medium` | `efficiency`, `feature` | `events` | Add SDL_GetWindowIDFromEvent() to avoid O(n) window lookup |
| [#133](https://github.com/themuffinator/SDL-SZ/issues/133) | [#13839](https://github.com/libsdl-org/SDL/pull/13839) | `medium` | `efficiency` | `build` | Enable x86 and NEON SIMD in Apple multi-arch CMake builds |
| [#134](https://github.com/themuffinator/SDL-SZ/issues/134) | [#13719](https://github.com/libsdl-org/SDL/pull/13719) | `medium` | `robustness` | `filesystem` | Fix generic asyncio read completion when buffer exceeds file size |
| [#135](https://github.com/themuffinator/SDL-SZ/issues/135) | [#12225](https://github.com/libsdl-org/SDL/pull/12225) | `medium` | `robustness` | `platform-linux` | Fix Unix GTK tray icons without a menu not appearing in tray |
| [#136](https://github.com/themuffinator/SDL-SZ/issues/136) | [#11659](https://github.com/libsdl-org/SDL/pull/11659) | `medium` | `robustness` | `input` | Fix inverted Xbox 360 wired left stick Y-axis on macOS Sequoia+ |
| [#137](https://github.com/themuffinator/SDL-SZ/issues/137) | [#11498](https://github.com/libsdl-org/SDL/pull/11498) | `medium` | `robustness` | `input` | Lock joysticks on add/remove in Emscripten backend |
| [#138](https://github.com/themuffinator/SDL-SZ/issues/138) | [#10676](https://github.com/libsdl-org/SDL/pull/10676) | `medium` | `efficiency`, `robustness` | `core` | Respect SDL_HINT_MAIN_CALLBACK_RATE when windows exist |
| [#139](https://github.com/themuffinator/SDL-SZ/issues/139) | [#10500](https://github.com/libsdl-org/SDL/pull/10500) | `medium` | `feature`, `robustness` | `platform-win32` | Pass SDL_Window and LRESULT to SDL_WindowsMessageHook during dispatch |
| [#140](https://github.com/themuffinator/SDL-SZ/issues/140) | [#10301](https://github.com/libsdl-org/SDL/pull/10301) | `medium` | `robustness` | `core` | Enforce strict zero-arg (void) C function prototypes |
| [#141](https://github.com/themuffinator/SDL-SZ/issues/141) | [#8946](https://github.com/libsdl-org/SDL/pull/8946) | `medium` | `efficiency`, `feature` | `core` | Support external runloop for SDL main callbacks API |
| [#142](https://github.com/themuffinator/SDL-SZ/issues/142) | [#8848](https://github.com/libsdl-org/SDL/pull/8848) | `medium` | `feature`, `robustness`, `efficiency` | `video` | Add atomic SDL_SetWindowRect/SDL_GetWindowRect API and unified SetWindowRect backend hook |
| [#143](https://github.com/themuffinator/SDL-SZ/issues/143) | [#8651](https://github.com/libsdl-org/SDL/pull/8651) | `medium` | `robustness` | `core` | Avoid heap allocations when logging SDL_OutOfMemory errors |
| [#144](https://github.com/themuffinator/SDL-SZ/issues/144) | [#8347](https://github.com/libsdl-org/SDL/pull/8347) | `medium` | `robustness` | `other` | Fix testautomation high iteration counts, audio close bug, and driver coverage |
| [#145](https://github.com/themuffinator/SDL-SZ/issues/145) | [#8158](https://github.com/libsdl-org/SDL/pull/8158) | `medium` | `feature`, `efficiency` | `video` | Add single-channel 16/32-bit int and float pixel formats |
| [#146](https://github.com/themuffinator/SDL-SZ/issues/146) | [#7894](https://github.com/libsdl-org/SDL/pull/7894) | `medium` | `robustness`, `feature` | `input` | evdev: Scale ABS_X/ABS_Y absolute mouse coordinates using device axis bounds |
| [#147](https://github.com/themuffinator/SDL-SZ/issues/147) | [#7760](https://github.com/libsdl-org/SDL/pull/7760) | `medium` | `robustness` | `video` | video: Preserve actual window position when SetWindowPosition fails or is unsupported |
| [#148](https://github.com/themuffinator/SDL-SZ/issues/148) | [#7023](https://github.com/libsdl-org/SDL/pull/7023) | `medium` | `robustness`, `efficiency` | `core` | Eliminate spinlock priority inversion via native wait/mutex backing |
| [#149](https://github.com/themuffinator/SDL-SZ/issues/149) | [#5089](https://github.com/libsdl-org/SDL/pull/5089) | `medium` | `efficiency` | `render` | Use streaming VBOs instead of client-side arrays in OpenGL renderer |
| [#150](https://github.com/themuffinator/SDL-SZ/issues/150) | [#4909](https://github.com/libsdl-org/SDL/pull/4909) | `medium` | `efficiency`, `feature` | `render` | OpenGLES2: Support zero-copy DMA-BUF texture import |

---

## Medium-Priority Open Upstream PRs (30)

Actionable open upstream PRs tracked individually for review, rebasing, and landing into SDL-SZ.

| SDL-SZ Issue | Upstream | Priority | Pillars | Subsystem | Title |
|---|---|---|---|---|---|
| [#83](https://github.com/themuffinator/SDL-SZ/issues/83) | [#13752](https://github.com/libsdl-org/SDL/pull/13752) | `medium` | `feature` | `video` | Add native menu bar API and implementations for Windows and macOS |
| [#84](https://github.com/themuffinator/SDL-SZ/issues/84) | [#15581](https://github.com/libsdl-org/SDL/pull/15581) | `medium` | `feature` | `platform-web` | Add WebHID-based hidapi joystick driver for Emscripten |
| [#85](https://github.com/themuffinator/SDL-SZ/issues/85) | [#10254](https://github.com/libsdl-org/SDL/pull/10254) + [#4156](https://github.com/libsdl-org/SDL/issues/4156) | `medium` | `feature`, `efficiency` | `render` | Add SDL_GenerateTextureMipmap to the renderer API |
| [#86](https://github.com/themuffinator/SDL-SZ/issues/86) | [#17030](https://github.com/libsdl-org/SDL/pull/17030) + [#15241](https://github.com/libsdl-org/SDL/issues/15241) | `medium` | `robustness` | `gpu` | Reject Metal compute pipelines exceeding maxTotalThreadsPerThreadgroup |
| [#87](https://github.com/themuffinator/SDL-SZ/issues/87) | [#14962](https://github.com/libsdl-org/SDL/pull/14962) | `medium` | `efficiency`, `robustness` | `platform-android` | Defer SDLActivity calls to SDL main thread via ALooper RPC commands |
| [#88](https://github.com/themuffinator/SDL-SZ/issues/88) | [#14314](https://github.com/libsdl-org/SDL/pull/14314) | `medium` | `feature`, `efficiency`, `robustness` | `platform-win32` | Add SDL_SetPreferredTheme and modernize Windows dark mode detection |
| [#89](https://github.com/themuffinator/SDL-SZ/issues/89) | [#11829](https://github.com/libsdl-org/SDL/pull/11829) | `medium` | `feature`, `efficiency` | `render` | Allow SDL_Renderer to use an existing SDL_GPUDevice |
| [#90](https://github.com/themuffinator/SDL-SZ/issues/90) | [#11720](https://github.com/libsdl-org/SDL/pull/11720) | `medium` | `feature` | `core` | Add system preferences and accessibility query APIs |
| [#91](https://github.com/themuffinator/SDL-SZ/issues/91) | [#10549](https://github.com/libsdl-org/SDL/pull/10549) | `medium` | `feature`, `efficiency` | `platform-apple` | Add SDL_macOSSetAnimationCallback for macOS display link callbacks |
| [#92](https://github.com/themuffinator/SDL-SZ/issues/92) | [#17023](https://github.com/libsdl-org/SDL/pull/17023) + [#17024](https://github.com/libsdl-org/SDL/issues/17024) | `medium` | `robustness` | `platform-win32` | Fix Win32 borderless window top gap when restoring from minimized to maximized |
| [#93](https://github.com/themuffinator/SDL-SZ/issues/93) | [#17021](https://github.com/libsdl-org/SDL/pull/17021) | `medium` | `feature` | `video` | Add native Android, iOS, and macOS backends for SDL_WGPU_CreateSurface |
| [#94](https://github.com/themuffinator/SDL-SZ/issues/94) | [#17012](https://github.com/libsdl-org/SDL/pull/17012) | `medium` | `robustness` | `build` | Disable versioned SONAME for SDL3 shared library on OpenHarmony |
| [#95](https://github.com/themuffinator/SDL-SZ/issues/95) | [#16989](https://github.com/libsdl-org/SDL/pull/16989) + [#17025](https://github.com/libsdl-org/SDL/issues/17025) | `medium` | `robustness` | `platform-win32` | Clamp maximized borderless Win32 WM_GETMINMAXINFO to monitor work area |
| [#96](https://github.com/themuffinator/SDL-SZ/issues/96) | [#16903](https://github.com/libsdl-org/SDL/pull/16903) + [#15013](https://github.com/libsdl-org/SDL/issues/15013) | `medium` | `efficiency`, `feature` | `platform-android` | Use Android native AChoreographer for SDLMain callback pacing |
| [#97](https://github.com/themuffinator/SDL-SZ/issues/97) | [#16752](https://github.com/libsdl-org/SDL/pull/16752) | `medium` | `efficiency` | `build` | Preseed common POSIX CMake checks to speed up Unix configure times |
| [#98](https://github.com/themuffinator/SDL-SZ/issues/98) | [#16739](https://github.com/libsdl-org/SDL/pull/16739) | `medium` | `efficiency`, `robustness` | `video` | Detect optimal pixel format for intermediate surfaces in more cases |
| [#99](https://github.com/themuffinator/SDL-SZ/issues/99) | [#16620](https://github.com/libsdl-org/SDL/pull/16620) | `medium` | `efficiency` | `input` | Skip non-force-feedback Linux input devices via sysfs EV_FF check |
| [#100](https://github.com/themuffinator/SDL-SZ/issues/100) | [#16534](https://github.com/libsdl-org/SDL/pull/16534) | `medium` | `robustness` | `build` | Fix type conversion warnings, leaks, and subsystem-disabled build failures |
| [#101](https://github.com/themuffinator/SDL-SZ/issues/101) | [#16494](https://github.com/libsdl-org/SDL/pull/16494) | `medium` | `efficiency`, `robustness` | `core` | Migrate internal ad-hoc hash tables to generic SDL_hashtable_template.h |
| [#102](https://github.com/themuffinator/SDL-SZ/issues/102) | [#16379](https://github.com/libsdl-org/SDL/pull/16379) + [#16047](https://github.com/libsdl-org/SDL/issues/16047) | `medium` | `feature`, `robustness` | `events` | Add scancodes and keycodes for common application launcher keys |
| [#103](https://github.com/themuffinator/SDL-SZ/issues/103) | [#15984](https://github.com/libsdl-org/SDL/pull/15984) | `medium` | `robustness` | `video` | Skip desktop mode restoration on pure VGA DOS hardware to fix exit crash |
| [#104](https://github.com/themuffinator/SDL-SZ/issues/104) | [#15691](https://github.com/libsdl-org/SDL/pull/15691) | `medium` | `feature` | `filesystem` | Support Android content:// directory traversal and SDL_PathInfo |
| [#105](https://github.com/themuffinator/SDL-SZ/issues/105) | [#15680](https://github.com/libsdl-org/SDL/pull/15680) | `medium` | `efficiency` | `render` | Add SDL_memset2 and use it in software line and fill routines |
| [#106](https://github.com/themuffinator/SDL-SZ/issues/106) | [#15424](https://github.com/libsdl-org/SDL/pull/15424) | `medium` | `efficiency` | `video` | Extend color-key blit fast paths for matching 2bpp and 4bpp formats |
| [#107](https://github.com/themuffinator/SDL-SZ/issues/107) | [#15342](https://github.com/libsdl-org/SDL/pull/15342) | `medium` | `feature` | `filesystem` | Add cross-platform file watcher API with Linux inotify backend |
| [#108](https://github.com/themuffinator/SDL-SZ/issues/108) | [#15308](https://github.com/libsdl-org/SDL/pull/15308) + [#8620](https://github.com/libsdl-org/SDL/issues/8620) | `medium` | `robustness` | `build` | Use readelf and import libraries to resolve dependency SONAMEs |
| [#109](https://github.com/themuffinator/SDL-SZ/issues/109) | [#15251](https://github.com/libsdl-org/SDL/pull/15251) | `medium` | `feature`, `robustness` | `input` | Track uncommitted IME composition text for CJK reconversion |
| [#111](https://github.com/themuffinator/SDL-SZ/issues/111) | [#14983](https://github.com/libsdl-org/SDL/pull/14983) + [#13786](https://github.com/libsdl-org/SDL/issues/13786) | `medium` | `feature` | `gpu` | Add dual-source blending support to SDL_GPU |
| [#113](https://github.com/themuffinator/SDL-SZ/issues/113) | [#11448](https://github.com/libsdl-org/SDL/pull/11448) | `medium` | `robustness` | `platform-android` | Fix SDL_StartTextInputWithProperties ignoring updated type on Android |
| [#115](https://github.com/themuffinator/SDL-SZ/issues/115) | [#7599](https://github.com/libsdl-org/SDL/pull/7599) | `medium` | `robustness` | `input` | Improve Linux evdev device classification heuristics |

---

## Subsystem Backlog Epics (16 Epics / 233 Items)

All remaining worthwhile medium- and low-priority upstream items are tracked in per-subsystem GitHub epic issues with interactive checklists:

| SDL-SZ Epic | Subsystem | Items | Pillars |
|---|---|---:|---|
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | `input` | 42 | `feature`, `robustness` |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | `gpu` | 25 | `efficiency`, `feature`, `robustness` |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | `platform-win32` | 21 | `efficiency`, `feature`, `robustness` |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | `video` | 20 | `efficiency`, `feature`, `robustness` |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | `platform-linux` | 19 | `efficiency`, `feature`, `robustness` |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | `platform-apple` | 15 | `efficiency`, `feature`, `robustness` |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | `render` | 14 | `efficiency`, `feature`, `robustness` |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | `build` | 13 | `efficiency`, `feature`, `robustness` |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | `audio` | 13 | `efficiency`, `feature`, `robustness` |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | `platform-web` | 12 | `efficiency`, `feature`, `robustness` |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | `filesystem` | 11 | `efficiency`, `feature`, `robustness` |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | `platform-android` | 9 | `efficiency`, `feature`, `robustness` |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | `events` | 8 | `efficiency`, `feature`, `robustness` |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | `core` | 7 | `efficiency`, `feature`, `robustness` |
| [#165](https://github.com/themuffinator/SDL-SZ/issues/165) | `process` | 2 | `feature`, `robustness` |
| [#166](https://github.com/themuffinator/SDL-SZ/issues/166) | `other` | 2 | `feature` |

<details>
<summary>Complete Appendix: All 233 Subsystem Backlog Items</summary>

| SDL-SZ Epic | Upstream | Kind | Priority | Pillars | Title |
|---|---|---|---|---|---|
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16603](https://github.com/libsdl-org/SDL/issues/16603) | `open-issue` | `medium` | feature | Pass surrounding text and cursor position to IME backends |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16571](https://github.com/libsdl-org/SDL/issues/16571) | `open-issue` | `medium` | robustness | evdev: initialize touchscreen slot coordinates to avoid first-touch zeroing |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15974](https://github.com/libsdl-org/SDL/issues/15974) | `open-issue` | `medium` | feature | Support trackpad as touch device on Windows and Linux via SDL_HINT_TRACKPAD_IS_TOUCH_ONLY |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15963](https://github.com/libsdl-org/SDL/issues/15963) | `open-issue` | `medium` | feature | Add Bluetooth support for Nintendo Switch 2 Pro Controller and Joy-Cons |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15713](https://github.com/libsdl-org/SDL/issues/15713) | `open-issue` | `medium` | robustness | Stop DualShock 4 HIDAPI driver from overwriting LED light bar color on rumble |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15638](https://github.com/libsdl-org/SDL/issues/15638) | `open-issue` | `medium` | robustness | Add touch jitter filtering for Steam Controller touchpads |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15602](https://github.com/libsdl-org/SDL/issues/15602) | `open-issue` | `medium` | feature | Add SDL_GetMousePowerInfo and SDL_GetKeyboardPowerInfo battery APIs |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15245](https://github.com/libsdl-org/SDL/issues/15245) | `open-issue` | `medium` | robustness | Fix Nintendo Switch 2 Pro Controller Linux udev/HIDAPI handling |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#14361](https://github.com/libsdl-org/SDL/issues/14361) | `open-issue` | `medium` | robustness | Fix KMSDRM evdev treating laptop touchpads as touchscreens |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#14044](https://github.com/libsdl-org/SDL/issues/14044) | `open-issue` | `medium` | robustness | Fix Linux hid-nintendo evdev mapping for Switch charging grip dual Joy-Con nodes |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#13144](https://github.com/libsdl-org/SDL/issues/13144) | `open-issue` | `medium` | robustness | Fix HIDAPI HORIPAD failing to reopen after close on Windows 11 |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#12920](https://github.com/libsdl-org/SDL/issues/12920) | `open-issue` | `medium` | robustness | Preserve per-device KEY_UP events for simultaneous releases in Windows raw input |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#12688](https://github.com/libsdl-org/SDL/issues/12688) | `open-issue` | `medium` | feature, robustness | Add API to query key state for a specific SDL_KeyboardID |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#12391](https://github.com/libsdl-org/SDL/issues/12391) | `open-issue` | `medium` | feature | Expose trackpad aspect ratio for SDL_TouchFingerEvent coordinates |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#12249](https://github.com/libsdl-org/SDL/issues/12249) | `open-issue` | `medium` | robustness | Fix DirectInput trigger axis jumping to 50-100% range on Windows |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#11807](https://github.com/libsdl-org/SDL/issues/11807) | `open-issue` | `medium` | robustness | Prevent child windows from stealing focus during relative mouse mode |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#11471](https://github.com/libsdl-org/SDL/issues/11471) | `open-issue` | `medium` | robustness | Fix lossy joystick axis scaling causing off-by-one deadband steps near center |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#11246](https://github.com/libsdl-org/SDL/issues/11246) | `open-issue` | `medium` | robustness | Preserve mouse button state in relative-mode motion events on Wayland |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#10138](https://github.com/libsdl-org/SDL/issues/10138) | `open-issue` | `medium` | feature | Implement SDL_EVENT_TEXT_EDITING_CANDIDATES for fcitx and ibus IMEs |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#5738](https://github.com/libsdl-org/SDL/issues/5738) | `open-issue` | `medium` | robustness | Respect SDL_HINT_TOUCH_MOUSE_EVENTS in SDL_GetGlobalMouseState |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16986](https://github.com/libsdl-org/SDL/issues/16986) | `open-issue` | `low` | feature | Support evdev sysfs LEDs and battery reporting in Linux joystick backend |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16882](https://github.com/libsdl-org/SDL/issues/16882) | `open-issue` | `low` | feature | Combine Joy-Con pairs into one joystick in the generic joystick layer |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16781](https://github.com/libsdl-org/SDL/issues/16781) | `open-issue` | `low` | feature | Expose helpers to convert between SDL_Scancode and native scancodes |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16719](https://github.com/libsdl-org/SDL/issues/16719) | `open-issue` | `low` | feature | Expose Switch 2 HD Rumble 2 frequency control and 3-slot packets via SDL_SendGamepadEffect |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16221](https://github.com/libsdl-org/SDL/issues/16221) | `open-issue` | `low` | feature | Add SInput HIDAPI hint to override or whitelist custom VID:PID devices |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16066](https://github.com/libsdl-org/SDL/issues/16066) | `open-issue` | `low` | feature | iOS: support built-in Taptic Engine haptics via Core Haptics |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16022](https://github.com/libsdl-org/SDL/issues/16022) | `open-issue` | `low` | feature | Support extra libusb devices via configurable VID/PID whitelist hint |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#12167](https://github.com/libsdl-org/SDL/issues/12167) | `open-issue` | `low` | feature | Expose Switch Joy-Con and Pro Controller colors via HIDAPI properties |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#17038](https://github.com/libsdl-org/SDL/pull/17038) | `open-pr` | `low` | robustness | Increase Flydigi HIDAPI reply polling timeout for Vader 5 Pro |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16834](https://github.com/libsdl-org/SDL/pull/16834) | `open-pr` | `low` | feature | Add HIDAPI driver for Santroller rhythm-game controllers |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16732](https://github.com/libsdl-org/SDL/pull/16732) | `open-pr` | `low` | robustness | Add enum deprecation macro and deprecate SDL_SCANCODE_NONUSHASH |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16697](https://github.com/libsdl-org/SDL/pull/16697) | `open-pr` | `low` | feature | Add auxiliary instrument control bindings for specialized joysticks |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16651](https://github.com/libsdl-org/SDL/pull/16651) | `open-pr` | `low` | feature | Read Santroller and xpad controller subtypes via Linux sysfs |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16433](https://github.com/libsdl-org/SDL/pull/16433) | `open-pr` | `low` | feature | Expose Wii Remote IR pointer input as a mouse via HIDAPI |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#16006](https://github.com/libsdl-org/SDL/pull/16006) | `open-pr` | `low` | feature, robustness | Parse Collection-level HID Usage items for gamepad detection |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15637](https://github.com/libsdl-org/SDL/pull/15637) | `open-pr` | `low` | feature | Extend SDL_GamepadCapSenseType definitions for additional touch surfaces |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#14758](https://github.com/libsdl-org/SDL/pull/14758) | `open-pr` | `low` | feature | Add Linux EV_BTN support for >80-button joysticks |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#14719](https://github.com/libsdl-org/SDL/pull/14719) | `open-pr` | `low` | feature | Add PlayStation Move controller HID support |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#14353](https://github.com/libsdl-org/SDL/pull/14353) | `open-pr` | `low` | feature | Add Cemuhook DSU UDP client joystick driver with motion and touch support |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#14325](https://github.com/libsdl-org/SDL/pull/14325) | `open-pr` | `low` | feature | Add DSU (UDP) joystick driver with motion and touchpad support |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#10345](https://github.com/libsdl-org/SDL/pull/10345) | `open-pr` | `low` | feature | Add Bluetooth and USB gamepad mappings for Nvidia controller (2019) |
| [#151](https://github.com/themuffinator/SDL-SZ/issues/151) | [#15120](https://github.com/libsdl-org/SDL/pull/15120) | `rejected-pr` | `low` | robustness, feature | hidapi/switch2: Add native WinUSB support without requiring libusb |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#16930](https://github.com/libsdl-org/SDL/issues/16930) | `open-issue` | `medium` | feature | Allow opt-in SDL_GPU Metal initialization on iOS Simulator |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#16895](https://github.com/libsdl-org/SDL/issues/16895) | `open-issue` | `medium` | feature | Expose D3D12 swapchain pointer property in SDL_GPU for DXGI diagnostics |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#16215](https://github.com/libsdl-org/SDL/issues/16215) | `open-issue` | `medium` | feature, efficiency | Add multiview rendering support to SDL_GPU |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#16203](https://github.com/libsdl-org/SDL/issues/16203) | `open-issue` | `medium` | efficiency, feature | Support MTLStorageModeMemoryless for transient Metal GPU textures |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#15253](https://github.com/libsdl-org/SDL/issues/15253) | `open-issue` | `medium` | feature | Add OpenXR support to the SDL_GPU Metal backend |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#15240](https://github.com/libsdl-org/SDL/issues/15240) | `open-issue` | `medium` | robustness, feature | Integrate VK_KHR_device_fault and VK_ERROR_DEVICE_LOST handling in GPU Vulkan |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#15181](https://github.com/libsdl-org/SDL/issues/15181) | `open-issue` | `medium` | feature | Enable transparent window support in SDL_GPU across backends |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#14560](https://github.com/libsdl-org/SDL/issues/14560) | `open-issue` | `medium` | feature, efficiency | Add unorm10-10-10-2 vertex input format to SDL_GPU |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#14342](https://github.com/libsdl-org/SDL/issues/14342) | `open-issue` | `medium` | efficiency, feature | Add GPU resource preallocation and cycle limit properties to prevent frame hitches |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#14158](https://github.com/libsdl-org/SDL/issues/14158) | `open-issue` | `medium` | feature | Support specifying and querying the adapter LUID in SDL_GPU device creation |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#13871](https://github.com/libsdl-org/SDL/issues/13871) | `open-issue` | `medium` | robustness | Support mip-level and read-only depth-sampler bindings in SDL_GPU validation |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#12825](https://github.com/libsdl-org/SDL/issues/12825) | `open-issue` | `medium` | robustness, feature | Support pitch-0 constant vertex step function in Metal GPU backend |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#12539](https://github.com/libsdl-org/SDL/issues/12539) | `open-issue` | `medium` | robustness, efficiency | Respect Vulkan minImageCount/maxImageCount for MAILBOX and avoid redundant swapchain rebuilds |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#12311](https://github.com/libsdl-org/SDL/issues/12311) | `open-issue` | `medium` | feature, efficiency | Make fragment shader optional in SDL_gpu graphics pipelines |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#12028](https://github.com/libsdl-org/SDL/issues/12028) | `open-issue` | `medium` | feature, robustness | Add device creation property for GPU-based validation in SDL_GPU |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#11545](https://github.com/libsdl-org/SDL/issues/11545) | `open-issue` | `medium` | feature | Expose GPU adapter LUID, VID/PID, and UUID properties on SDL_DisplayID |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#11452](https://github.com/libsdl-org/SDL/issues/11452) | `open-issue` | `medium` | feature, efficiency | Add GPU profiler integration hooks and backend handle queries to SDL_GPU |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#11363](https://github.com/libsdl-org/SDL/issues/11363) | `open-issue` | `medium` | robustness | Prevent SDL_BlitGPUTexture from clobbering fragment uniform slot 0 |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#10876](https://github.com/libsdl-org/SDL/issues/10876) | `open-issue` | `medium` | feature | Expose underlying native handles via SDL_gpu properties for interop and profiling |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#10849](https://github.com/libsdl-org/SDL/issues/10849) | `open-issue` | `medium` | feature | Support fragment shader storage buffer writes in SDL_gpu |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#16380](https://github.com/libsdl-org/SDL/issues/16380) | `open-issue` | `low` | feature | Support configuring primitive restart in SDL_GPU Vulkan backend |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#15017](https://github.com/libsdl-org/SDL/issues/15017) | `open-issue` | `low` | feature | Expose native backend device handles via SDL_GetGPUDeviceProperties |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#14939](https://github.com/libsdl-org/SDL/issues/14939) | `open-issue` | `low` | feature, efficiency | Add ETC1/ETC2 compressed texture format support to SDL_GPU and pixel formats |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#12655](https://github.com/libsdl-org/SDL/issues/12655) | `open-issue` | `low` | feature | Add inline size and element helpers for SDL_GPUVertexElementFormat |
| [#152](https://github.com/themuffinator/SDL-SZ/issues/152) | [#11932](https://github.com/libsdl-org/SDL/pull/11932) | `open-pr` | `low` | robustness | Assign GPU debug names to command pools and command buffers |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#16276](https://github.com/libsdl-org/SDL/issues/16276) | `open-issue` | `medium` | feature | Allow SDL_HitTest to yield to DefWindowProc or return HTTRANSPARENT on Windows |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#15908](https://github.com/libsdl-org/SDL/issues/15908) | `open-issue` | `medium` | robustness, feature | Expose default extension and overwrite prompt options in SDL_ShowSaveFileDialog |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#15498](https://github.com/libsdl-org/SDL/issues/15498) | `open-issue` | `medium` | robustness | Restore default Ctrl-C termination in Win32 console applications using SDL3 |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#15490](https://github.com/libsdl-org/SDL/issues/15490) | `open-issue` | `medium` | robustness | Fix SDL_CreateColorCursor rendering all-zero alpha surfaces as opaque on Windows |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#15259](https://github.com/libsdl-org/SDL/issues/15259) | `open-issue` | `medium` | robustness, efficiency | Fix visual artifacts and frame drops during Win32 window resizing |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#15237](https://github.com/libsdl-org/SDL/issues/15237) | `open-issue` | `medium` | efficiency | Avoid 64 Hz callback cap during Windows move/resize modal loop |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#15037](https://github.com/libsdl-org/SDL/issues/15037) | `open-issue` | `medium` | robustness | Fix starved SDL_EVENT_WINDOW_EXPOSED events during Win32 window drags |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#15036](https://github.com/libsdl-org/SDL/issues/15036) | `open-issue` | `medium` | efficiency, robustness, feature | Integrate WGL_NV_DX_interop2 for OpenGL on DXGI swapchains on Windows |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#14512](https://github.com/libsdl-org/SDL/issues/14512) | `open-issue` | `medium` | robustness | Fix task queue, runtime, and argv leaks on GDK SDL_RunApp error path |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#14498](https://github.com/libsdl-org/SDL/issues/14498) | `open-issue` | `medium` | feature, robustness | Implement runtime-loaded WinTab pen API support on Windows |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#14153](https://github.com/libsdl-org/SDL/issues/14153) | `open-issue` | `medium` | robustness | Restore hidden cursor state after Windows-key focus loss without mouse movement |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#13474](https://github.com/libsdl-org/SDL/issues/13474) | `open-issue` | `medium` | robustness, efficiency | Enforce SDL_HINT_MAIN_CALLBACK_RATE during Windows modal move/resize loops |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#13076](https://github.com/libsdl-org/SDL/issues/13076) | `open-issue` | `medium` | robustness | Fix Windows 10 backbuffer offset after secondary display resolution change |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#12528](https://github.com/libsdl-org/SDL/issues/12528) | `open-issue` | `medium` | robustness, efficiency | Fix Win32 stutter and background flicker during window move and resize |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#12299](https://github.com/libsdl-org/SDL/issues/12299) | `open-issue` | `medium` | robustness, efficiency | Fix Windows 11 window resize freeze and stutter during rendering |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#11336](https://github.com/libsdl-org/SDL/issues/11336) | `open-issue` | `medium` | robustness, efficiency, feature | Handle Windows raw keyboard input on the main thread and enable it by default |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#5797](https://github.com/libsdl-org/SDL/issues/5797) | `open-issue` | `medium` | efficiency, robustness | Synchronize windowed Windows OpenGL VSync with DWM to eliminate stutter |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#5210](https://github.com/libsdl-org/SDL/issues/5210) | `open-issue` | `medium` | efficiency, feature | Use DXGI EnumAdapterByGpuPreference for Windows GPU selection |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#14585](https://github.com/libsdl-org/SDL/issues/14585) | `open-issue` | `low` | feature | Support native-like wider resize borders for Win32 borderless windows |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#12697](https://github.com/libsdl-org/SDL/issues/12697) | `open-issue` | `low` | feature | Add text/html MIME type support to Windows clipboard |
| [#153](https://github.com/themuffinator/SDL-SZ/issues/153) | [#11227](https://github.com/libsdl-org/SDL/pull/11227) | `rejected-pr` | `low` | robustness | Preserve GetLastError across allocation in windows_file_open |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#16807](https://github.com/libsdl-org/SDL/issues/16807) | `open-issue` | `medium` | feature | Add SDL_GL_CreateSharedContext for simpler multithreaded OpenGL setup |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#16786](https://github.com/libsdl-org/SDL/issues/16786) | `open-issue` | `medium` | feature | Add cross-platform unique window tag support (Wayland, Cocoa, X11) |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#16778](https://github.com/libsdl-org/SDL/issues/16778) | `open-issue` | `medium` | efficiency, feature | Allow uncapping or configuring live-resize framerate on Windows and macOS |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#15684](https://github.com/libsdl-org/SDL/issues/15684) | `open-issue` | `medium` | robustness | Avoid calling eglBindAPI(0) during window creation on ANGLE/EGL |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#14180](https://github.com/libsdl-org/SDL/issues/14180) | `open-issue` | `medium` | feature, efficiency | Support creating OpenGL contexts without an SDL_Window |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#13873](https://github.com/libsdl-org/SDL/issues/13873) | `open-issue` | `medium` | feature | Allow per-window light/dark theme control instead of forcing system theme |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#13232](https://github.com/libsdl-org/SDL/issues/13232) | `open-issue` | `medium` | robustness | Emit SDL_EVENT_WINDOW_FOCUS_GAINED reliably with SDL_HINT_FORCE_RAISEWINDOW |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#12788](https://github.com/libsdl-org/SDL/issues/12788) | `open-issue` | `medium` | feature, efficiency | Allow creating OpenGL contexts detached from windows |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#12787](https://github.com/libsdl-org/SDL/issues/12787) | `open-issue` | `medium` | robustness | Fix shared OpenGL context without stencil bits breaking stencil in window contexts |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#12683](https://github.com/libsdl-org/SDL/issues/12683) | `open-issue` | `medium` | feature | Add window click-through (mouse input passthrough) support |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#12213](https://github.com/libsdl-org/SDL/issues/12213) | `open-issue` | `medium` | robustness | Support display migration via SDL_SetWindowPosition on KMSDRM |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#10148](https://github.com/libsdl-org/SDL/issues/10148) | `open-issue` | `medium` | efficiency, feature | Add SDL_ConvertSurfaceToPixels to convert directly into caller buffers |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#9826](https://github.com/libsdl-org/SDL/issues/9826) | `open-issue` | `medium` | efficiency, feature | Expose camera frame interop properties for zero-copy GPU texture import |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#9559](https://github.com/libsdl-org/SDL/issues/9559) | `open-issue` | `medium` | feature, efficiency | Add Wayland presentation-time and X11 XPresent frame presentation feedback support |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#16599](https://github.com/libsdl-org/SDL/issues/16599) | `open-issue` | `low` | feature | Support alternate multi-resolution window icons on Windows, X11, and Emscripten |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#15854](https://github.com/libsdl-org/SDL/issues/15854) | `open-issue` | `low` | feature | Support changing SDL_HINT_ORIENTATIONS dynamically after initialization |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#11636](https://github.com/libsdl-org/SDL/issues/11636) | `open-issue` | `low` | feature | Expose OS accessibility preferences like reduced motion and high contrast |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#16432](https://github.com/libsdl-org/SDL/pull/16432) | `open-pr` | `low` | feature | Add cross-platform dockable windows drag-and-drop support |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#11480](https://github.com/libsdl-org/SDL/pull/11480) | `open-pr` | `low` | feature | Add 3D stereoscopic rendering support for Nintendo 3DS |
| [#154](https://github.com/themuffinator/SDL-SZ/issues/154) | [#10478](https://github.com/libsdl-org/SDL/pull/10478) | `rejected-pr` | `low` | robustness | KMSDRM: Fall back to drmModeAddFB() when drmModeAddFB2() fails |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#16947](https://github.com/libsdl-org/SDL/issues/16947) | `open-issue` | `medium` | robustness | Fall back to current display mode in KMSDRM Vulkan surface creation |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#15380](https://github.com/libsdl-org/SDL/issues/15380) | `open-issue` | `medium` | robustness | Prevent SDL_WaitEventTimeout from blocking indefinitely on Wayland cursor updates |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#14904](https://github.com/libsdl-org/SDL/issues/14904) | `open-issue` | `medium` | robustness | Fix X11 SDL_ShowSimpleMessageBox posix_spawn failure and infinite loop |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#14673](https://github.com/libsdl-org/SDL/issues/14673) | `open-issue` | `medium` | feature | Support XEmbed window embedding on X11 via creation property |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#13851](https://github.com/libsdl-org/SDL/issues/13851) | `open-issue` | `medium` | feature | Add Linux IIO sensor backend support to SDL_SENSORS |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#13379](https://github.com/libsdl-org/SDL/issues/13379) | `open-issue` | `medium` | feature | Support Wayland content-type-v1 protocol for compositor VRR and scaling hints |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#13019](https://github.com/libsdl-org/SDL/issues/13019) | `open-issue` | `medium` | robustness | Fix V4L2 camera backend failing to enumerate valid legacy webcams |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#12904](https://github.com/libsdl-org/SDL/issues/12904) | `open-issue` | `medium` | robustness | Fix SDL_GetCurrentDisplayMode after SDL_SetWindowFullscreenMode on Linux |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#12671](https://github.com/libsdl-org/SDL/issues/12671) | `open-issue` | `medium` | robustness | Clamp out-of-bounds cursor into X11 mouse rect for platform parity |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#12473](https://github.com/libsdl-org/SDL/issues/12473) | `open-issue` | `medium` | efficiency, feature | Add libei fallback for efficient mouse warping on Linux compositors |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#11618](https://github.com/libsdl-org/SDL/issues/11618) | `open-issue` | `medium` | robustness | Fix Linux OpenGL and Vulkan content jitter during vertical window resize |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#11473](https://github.com/libsdl-org/SDL/issues/11473) | `open-issue` | `medium` | robustness | Fix PipeWire camera backend returning NULL frames for loopback/capture devices |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#11407](https://github.com/libsdl-org/SDL/issues/11407) | `open-issue` | `medium` | robustness | Fix SDL_GetDisplayUsableBounds returning zeroed bounds on multi-monitor X11 |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#11239](https://github.com/libsdl-org/SDL/issues/11239) | `open-issue` | `medium` | robustness | Fix X11 SDL_SyncWindow timeouts during fullscreen state transitions |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#9989](https://github.com/libsdl-org/SDL/issues/9989) | `open-issue` | `medium` | robustness | Fix SDL_GetCameraPermissionState remaining 0 on PipeWire backend |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#6561](https://github.com/libsdl-org/SDL/issues/6561) | `open-issue` | `medium` | efficiency, robustness, feature | Support DRM dumb-buffer software framebuffers in KMSDRM without OpenGL/EGL |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#5128](https://github.com/libsdl-org/SDL/issues/5128) | `open-issue` | `medium` | robustness | Handle X11 clipboard selection events while MessageBox is displayed |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#14292](https://github.com/libsdl-org/SDL/pull/14292) | `open-pr` | `low` | feature | Add Wayland experimental xx-zones-v1 window positioning support |
| [#155](https://github.com/themuffinator/SDL-SZ/issues/155) | [#7849](https://github.com/libsdl-org/SDL/pull/7849) | `open-pr` | `low` | feature | Add SDL Location API with Linux DBus portal implementation |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#16859](https://github.com/libsdl-org/SDL/issues/16859) | `open-issue` | `medium` | efficiency, robustness | Reduce macOS VSync latency during rapid window snapping and resizing |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#16792](https://github.com/libsdl-org/SDL/issues/16792) | `open-issue` | `medium` | robustness | UIKit: replace deprecated UIScreen.mainScreen usage for multi-screen iOS |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#16241](https://github.com/libsdl-org/SDL/issues/16241) | `open-issue` | `medium` | robustness | Fix Cocoa dropping synthetic NSEvent mouse clicks when GCMouse is connected |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#15899](https://github.com/libsdl-org/SDL/issues/15899) | `open-issue` | `medium` | robustness | macOS: fix Metal viewport/bounds mismatch when using SDL_WINDOW_EXTERNAL |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#15310](https://github.com/libsdl-org/SDL/issues/15310) | `open-issue` | `medium` | feature, robustness | Add internal ANGLE (EGL-over-Metal) support on iOS |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#15105](https://github.com/libsdl-org/SDL/issues/15105) | `open-issue` | `medium` | robustness, efficiency | Implement DisplayLink VSync for macOS EGL/ANGLE when SDL_GL_SetSwapInterval(1) |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#14738](https://github.com/libsdl-org/SDL/issues/14738) | `open-issue` | `medium` | robustness | Fix SDL_GetClipboardMimeTypes returning empty on macOS without an open window |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#13297](https://github.com/libsdl-org/SDL/issues/13297) | `open-issue` | `medium` | efficiency, robustness | Use clock_gettime_nsec_np(CLOCK_UPTIME_RAW) for Apple performance counter |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#12856](https://github.com/libsdl-org/SDL/issues/12856) | `open-issue` | `medium` | efficiency | Fix frame-delay spike on first key press on macOS |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#12008](https://github.com/libsdl-org/SDL/issues/12008) | `open-issue` | `medium` | robustness | Replace deprecated vfork and Cocoa display/touch APIs on macOS |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#9057](https://github.com/libsdl-org/SDL/issues/9057) | `open-issue` | `medium` | efficiency, robustness | Eliminate 1-second macOS main-thread stall on Metal/Vulkan window occlusion |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#7690](https://github.com/libsdl-org/SDL/issues/7690) | `open-issue` | `medium` | efficiency, robustness | Eliminate macOS trackpad SDL_TouchFingerEvent clumping at gesture start |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#13745](https://github.com/libsdl-org/SDL/issues/13745) | `open-issue` | `low` | robustness | Dismiss macOS assertion dialog window before breaking into debugger |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#12726](https://github.com/libsdl-org/SDL/issues/12726) | `open-issue` | `low` | feature | Add macOS compact window decoration flag preserving fullSizeContentView across transitions |
| [#156](https://github.com/themuffinator/SDL-SZ/issues/156) | [#16300](https://github.com/libsdl-org/SDL/pull/16300) | `open-pr` | `low` | robustness | Silence Apple deprecation warnings and modernize target checks |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#16038](https://github.com/libsdl-org/SDL/issues/16038) | `open-issue` | `medium` | robustness | Fix stale D3D12 SDL_Renderer scissor rect after SDL_SetRenderViewport changes |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#15964](https://github.com/libsdl-org/SDL/issues/15964) | `open-issue` | `medium` | robustness | GPU renderer: fix inconsistent SRGB_LINEAR draw colors between X11 and Wayland |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#15448](https://github.com/libsdl-org/SDL/issues/15448) | `open-issue` | `medium` | robustness | Fix D3D11 multi-window crash on resize/maximize with Smooth Motion enabled |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#15361](https://github.com/libsdl-org/SDL/issues/15361) | `open-issue` | `medium` | feature | Add MSAA anti-aliasing support across SDL_Renderer backends |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#13072](https://github.com/libsdl-org/SDL/issues/13072) | `open-issue` | `medium` | robustness | Fix MSAA configuration with OpenGL SDL_Renderer backend |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#12966](https://github.com/libsdl-org/SDL/issues/12966) | `open-issue` | `medium` | feature | Support vertex shaders and transform uniforms in SDL_Renderer GPU state |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#12803](https://github.com/libsdl-org/SDL/issues/12803) | `open-issue` | `medium` | efficiency | Use DXGI_SWAP_EFFECT_FLIP_DISCARD on UWP when DXGI 1.4 is available |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#11102](https://github.com/libsdl-org/SDL/issues/11102) | `open-issue` | `medium` | robustness | Fix stale backbuffer size stretched on resize in gpu and software renderers |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#9847](https://github.com/libsdl-org/SDL/issues/9847) | `open-issue` | `medium` | efficiency, feature | Add single-channel 8-bit alpha pixel formats for surfaces and renderers |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#9521](https://github.com/libsdl-org/SDL/issues/9521) | `open-issue` | `medium` | robustness | Invalidate window surface and software framebuffer on pixel format change |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#6742](https://github.com/libsdl-org/SDL/issues/6742) | `open-issue` | `medium` | feature, efficiency | Support sharing SDL_Texture resources across SDL_Renderer instances |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#14078](https://github.com/libsdl-org/SDL/issues/14078) | `open-issue` | `low` | efficiency, robustness | Unify D3D12, Metal, and Vulkan 2D renderers onto the SDL_GPU renderer |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#13370](https://github.com/libsdl-org/SDL/issues/13370) | `open-issue` | `low` | feature | Add CLAMP_TO_BORDER texture address mode to SDL_Render backends |
| [#157](https://github.com/themuffinator/SDL-SZ/issues/157) | [#15411](https://github.com/libsdl-org/SDL/pull/15411) | `open-pr` | `low` | feature, efficiency | Support additional texture formats and BGRA extension in GLES2 renderer |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#16481](https://github.com/libsdl-org/SDL/issues/16481) | `open-issue` | `medium` | robustness | Fix Windows ARM64 clang-cl build failure on /forceInterlockedFunctions- |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#13021](https://github.com/libsdl-org/SDL/issues/13021) | `open-issue` | `medium` | robustness | Detect gameinput.h availability in CMake before enabling GameInput |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#11792](https://github.com/libsdl-org/SDL/issues/11792) | `open-issue` | `medium` | efficiency | Make CMake MSVC flag configuration idempotent to prevent spurious full rebuilds |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#11329](https://github.com/libsdl-org/SDL/issues/11329) | `open-issue` | `medium` | robustness | Remove hard libEGL.so.1 link dependency from libSDL3.so |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#9949](https://github.com/libsdl-org/SDL/issues/9949) | `open-issue` | `medium` | efficiency | Eliminate slow CMake check_symbol_exists probes during configuration |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#11446](https://github.com/libsdl-org/SDL/issues/11446) | `open-issue` | `low` | robustness | Allow SDL3.xcframework Xcode build to skip uninstalled platform SDKs |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#16535](https://github.com/libsdl-org/SDL/pull/16535) | `open-pr` | `low` | feature | Add Swift Package Manager support for Apple platforms |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#15795](https://github.com/libsdl-org/SDL/pull/15795) | `open-pr` | `low` | robustness | Query CMake target properties to detect shared library support |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#15531](https://github.com/libsdl-org/SDL/pull/15531) | `open-pr` | `low` | robustness | Fix CMake detection for static CRT builds without dlopen support |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#15459](https://github.com/libsdl-org/SDL/pull/15459) | `open-pr` | `low` | feature | Add CMake support for building shared SDL3 DOS DXE modules |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#15454](https://github.com/libsdl-org/SDL/pull/15454) | `open-pr` | `low` | robustness | Fix CMake X11 include path detection on OmniOS pkgsrc |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#14677](https://github.com/libsdl-org/SDL/pull/14677) | `open-pr` | `low` | robustness | Extend testatomic CTest timeout to 120 seconds |
| [#158](https://github.com/themuffinator/SDL-SZ/issues/158) | [#7257](https://github.com/libsdl-org/SDL/pull/7257) | `rejected-pr` | `low` | efficiency, feature | Add VisualC static library configurations and shared .props refactoring |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#16964](https://github.com/libsdl-org/SDL/issues/16964) | `open-issue` | `medium` | robustness, efficiency | Replace per-device pw_thread_loop in PipeWire audio backend |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#16536](https://github.com/libsdl-org/SDL/issues/16536) | `open-issue` | `medium` | efficiency, feature | Add ultra-low-latency ASIO audio backend on Windows |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#16236](https://github.com/libsdl-org/SDL/issues/16236) | `open-issue` | `medium` | robustness | Preserve audio recording device enumeration after microphone permission revocation |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#15811](https://github.com/libsdl-org/SDL/issues/15811) | `open-issue` | `medium` | feature, efficiency | Implement per-open audio device streams and audio roles across backends |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#15705](https://github.com/libsdl-org/SDL/issues/15705) | `open-issue` | `medium` | robustness, efficiency | PipeWire: investigate and fix audio stutter/echo at large quantum sizes |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#14462](https://github.com/libsdl-org/SDL/issues/14462) | `open-issue` | `medium` | robustness | Fix stale Android recording device enumeration and hotplug default switching |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#13769](https://github.com/libsdl-org/SDL/issues/13769) | `open-issue` | `medium` | robustness | Recover SDL3 audio callback output after process suspension or debugger pause |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#13024](https://github.com/libsdl-org/SDL/issues/13024) | `open-issue` | `medium` | feature | Extend SDL audio interface for controller-attached headsets |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#11930](https://github.com/libsdl-org/SDL/issues/11930) | `open-issue` | `medium` | robustness | Fix constant audio crackling in Emscripten playback callback |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#10887](https://github.com/libsdl-org/SDL/issues/10887) | `open-issue` | `medium` | feature | Add per-channel gain and panning map support to SDL_AudioStream |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#9635](https://github.com/libsdl-org/SDL/issues/9635) | `open-issue` | `medium` | robustness | Fix iOS CoreAudio ignoring requested sample rate in COREAUDIO_OpenDevice |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#15764](https://github.com/libsdl-org/SDL/issues/15764) | `open-issue` | `low` | robustness | Guarantee reliable sample_frames reporting in SDL_GetAudioDeviceFormat |
| [#159](https://github.com/themuffinator/SDL-SZ/issues/159) | [#15731](https://github.com/libsdl-org/SDL/pull/15731) | `open-pr` | `low` | feature | Sync application audio volume with OS mixer via physical device gain APIs |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#15134](https://github.com/libsdl-org/SDL/issues/15134) | `open-issue` | `medium` | feature | Add WebHID/WebUSB extended gamepad support on Emscripten |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#13985](https://github.com/libsdl-org/SDL/issues/13985) | `open-issue` | `medium` | feature | Implement SDL_ShowOpenFileDialog and related file dialogs on Emscripten |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#13785](https://github.com/libsdl-org/SDL/issues/13785) | `open-issue` | `medium` | feature, robustness | Fix or add async clipboard text support on Emscripten |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#12770](https://github.com/libsdl-org/SDL/issues/12770) | `open-issue` | `medium` | robustness | Fix SDL_GetGlobalMouseState and SDL_GetWindowPosition mismatch on Emscripten |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#12678](https://github.com/libsdl-org/SDL/issues/12678) | `open-issue` | `medium` | robustness | Fix hidden SDL_Window creation for shared GL contexts on Emscripten |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#12512](https://github.com/libsdl-org/SDL/issues/12512) | `open-issue` | `medium` | robustness, feature | Support multiple windows and canvases on Emscripten |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#10326](https://github.com/libsdl-org/SDL/issues/10326) | `open-issue` | `medium` | robustness, efficiency | Guard Emscripten WebGL references when OpenGL and renderers are disabled |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#9880](https://github.com/libsdl-org/SDL/issues/9880) | `open-issue` | `medium` | robustness | Fix Emscripten TypeError when switching from opengles2 to software renderer |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#7348](https://github.com/libsdl-org/SDL/issues/7348) | `open-issue` | `medium` | feature, robustness | Emscripten: implement SDL_StartTextInput and on-screen keyboard via hidden input |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#5260](https://github.com/libsdl-org/SDL/issues/5260) | `open-issue` | `medium` | feature, robustness | Allow configuring target canvas selector in Emscripten video backend |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#11264](https://github.com/libsdl-org/SDL/issues/11264) | `open-issue` | `low` | feature | Support running SDL applications inside an Emscripten Web Worker |
| [#160](https://github.com/themuffinator/SDL-SZ/issues/160) | [#14048](https://github.com/libsdl-org/SDL/pull/14048) | `open-pr` | `low` | feature | Add Emscripten clipboard support prototype with cross-browser fixes |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#15893](https://github.com/libsdl-org/SDL/issues/15893) | `open-issue` | `medium` | feature | Add SDL_IOStream constructors backed by stdin, stdout, and stderr |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#15070](https://github.com/libsdl-org/SDL/issues/15070) | `open-issue` | `medium` | feature | Add a cross-platform filesystem watcher API for hot-reloading |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#14612](https://github.com/libsdl-org/SDL/issues/14612) | `open-issue` | `medium` | feature, robustness | Implement generic copy and rename fallbacks for storage backends |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#12124](https://github.com/libsdl-org/SDL/issues/12124) | `open-issue` | `medium` | feature, efficiency | Integrate SDL_AsyncIO with SDL_Storage for asynchronous asset I/O |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#11588](https://github.com/libsdl-org/SDL/issues/11588) | `open-issue` | `medium` | efficiency, feature | Make SDL_AsyncIOFromFile asynchronous via io_uring and worker queues |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#11570](https://github.com/libsdl-org/SDL/issues/11570) | `open-issue` | `medium` | feature | Add cross-platform file system watcher events API |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#11547](https://github.com/libsdl-org/SDL/issues/11547) | `open-issue` | `medium` | efficiency, feature | Add streaming file and IOStream support to SDL_Storage |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#11368](https://github.com/libsdl-org/SDL/issues/11368) | `open-issue` | `medium` | feature | Support relative subpaths in SDL_OpenTitleStorage and SDL_OpenUserStorage |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#9657](https://github.com/libsdl-org/SDL/issues/9657) | `open-issue` | `medium` | feature | Implement native file and folder pickers on UIKit and Android |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#11340](https://github.com/libsdl-org/SDL/issues/11340) | `open-issue` | `low` | feature | Add recursive ** globbing support to SDL_GlobDirectory |
| [#161](https://github.com/themuffinator/SDL-SZ/issues/161) | [#10960](https://github.com/libsdl-org/SDL/pull/10960) | `open-pr` | `low` | feature, efficiency | Add cross-platform read-only SDL_MemoryMapFile API |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#16524](https://github.com/libsdl-org/SDL/issues/16524) | `open-issue` | `medium` | robustness | Stop colliding Android controller keycodes from mapping to identical joystick buttons |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#16233](https://github.com/libsdl-org/SDL/issues/16233) | `open-issue` | `medium` | robustness | Fix missing pen proximity-out events on Android when pen lifts while down |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#15541](https://github.com/libsdl-org/SDL/issues/15541) | `open-issue` | `medium` | feature, robustness | Support Android content:// URIs in SDL_EnumerateDirectory |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#11890](https://github.com/libsdl-org/SDL/issues/11890) | `open-issue` | `medium` | feature | Refactor Android SDLActivity into a composable delegate |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#11782](https://github.com/libsdl-org/SDL/issues/11782) | `open-issue` | `medium` | robustness | Handle unknown permissions gracefully on older Android API levels |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#11324](https://github.com/libsdl-org/SDL/issues/11324) | `open-issue` | `medium` | robustness | Fix broken first SDL_RenderPresent after resize/rotation on Android GLES2 |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#8887](https://github.com/libsdl-org/SDL/issues/8887) | `open-issue` | `medium` | robustness | Replace deprecated Android Java APIs in SDL Android bindings |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#11404](https://github.com/libsdl-org/SDL/issues/11404) | `open-issue` | `low` | robustness | Replace deprecated ASensorManager_getInstance on Android API 26+ |
| [#162](https://github.com/themuffinator/SDL-SZ/issues/162) | [#16515](https://github.com/libsdl-org/SDL/pull/16515) | `open-pr` | `low` | feature, efficiency | Add Android NativeActivity backend prototype to reduce Java glue |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#16655](https://github.com/libsdl-org/SDL/issues/16655) | `open-issue` | `medium` | robustness | Unify KEY_UP and MOUSE_BUTTON_UP emission on window destruction across platforms |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#15850](https://github.com/libsdl-org/SDL/issues/15850) | `open-issue` | `medium` | feature, robustness | Emit an event when switching between desktop and exclusive fullscreen modes |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#12687](https://github.com/libsdl-org/SDL/issues/12687) | `open-issue` | `medium` | efficiency, feature | Emit an event when system power or battery state changes |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#10448](https://github.com/libsdl-org/SDL/issues/10448) | `open-issue` | `medium` | feature | Add interactive drag-and-drop hit-test callback for per-region drop acceptance |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#9351](https://github.com/libsdl-org/SDL/issues/9351) | `open-issue` | `medium` | feature | Expose native platform accessibility callbacks and events |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#8559](https://github.com/libsdl-org/SDL/issues/8559) | `open-issue` | `medium` | feature | Add MIME-type negotiation and drag-source initiation to drag-and-drop |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#13331](https://github.com/libsdl-org/SDL/pull/13331) | `open-pr` | `low` | feature, robustness | Add FIRST and LAST category boundary aliases to SDL_EventType |
| [#163](https://github.com/themuffinator/SDL-SZ/issues/163) | [#10435](https://github.com/libsdl-org/SDL/pull/10435) | `open-pr` | `low` | feature | Add SDL_EVENT_DRAG_ENTER and SDL_EVENT_DRAG_EXIT events |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | [#16522](https://github.com/libsdl-org/SDL/issues/16522) | `open-issue` | `medium` | efficiency | Reduce SDL_HashTable code bloat and overhead with shared key hashers |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | [#12943](https://github.com/libsdl-org/SDL/issues/12943) | `open-issue` | `medium` | robustness | Dispatch message boxes to the main thread when initialized |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | [#10160](https://github.com/libsdl-org/SDL/issues/10160) | `open-issue` | `medium` | efficiency, feature | Add standardized frame pacing and present-timing subsystem |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | [#9771](https://github.com/libsdl-org/SDL/issues/9771) | `open-issue` | `medium` | feature | Add generated namespaced C++ wrapper headers and optional C++20 module support |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | [#2974](https://github.com/libsdl-org/SDL/issues/2974) | `open-issue` | `medium` | efficiency, robustness | Audit strict-aliasing compliance and remove -fno-strict-aliasing |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | [#15918](https://github.com/libsdl-org/SDL/pull/15918) | `open-pr` | `low` | robustness | Return bool and report errors from SDL_UnloadObject |
| [#164](https://github.com/themuffinator/SDL-SZ/issues/164) | [#14824](https://github.com/libsdl-org/SDL/pull/14824) | `open-pr` | `low` | feature, robustness | Improve locale country code detection on Nintendo 3DS |
| [#165](https://github.com/themuffinator/SDL-SZ/issues/165) | [#16177](https://github.com/libsdl-org/SDL/issues/16177) | `open-issue` | `medium` | feature, robustness | Add process-group and tree-lifetime management to SDL_Process API |
| [#165](https://github.com/themuffinator/SDL-SZ/issues/165) | [#12666](https://github.com/libsdl-org/SDL/pull/12666) | `open-pr` | `low` | feature | Add APIs to query current process ID and name |
| [#166](https://github.com/themuffinator/SDL-SZ/issues/166) | [#16665](https://github.com/libsdl-org/SDL/pull/16665) | `open-pr` | `low` | feature | Add PumpkinOS platform support |
| [#166](https://github.com/themuffinator/SDL-SZ/issues/166) | [#16171](https://github.com/libsdl-org/SDL/pull/16171) | `open-pr` | `low` | feature | Add PlayStation 3 (psl1ght/RSX) platform and renderer support |

</details>
