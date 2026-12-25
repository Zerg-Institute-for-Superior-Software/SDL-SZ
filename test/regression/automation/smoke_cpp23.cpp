/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "sdl_sz.hpp"

#include <array>
#include <cstdio>

int main()
{
    static_assert(sdl::sz::kTotalApiCount >= 1000u);
    static_assert(sdl::sz::kNativeApiCount >= 100u);

    auto init_guard = sdl::sz::ScopedInit::create(sdl::sz::kInitEvents);
    if (!init_guard) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    /* 1. CPU & SIMD Dispatch queries */
    const auto backend = sdl::sz::cpu::simd_backend();
    if (backend.empty()) {
        std::fprintf(stderr, "Empty SIMD backend name\n");
        SDL_Quit();
        return 1;
    }
    (void)sdl::sz::cpu::has_avx512bw();
    (void)sdl::sz::cpu::has_avx512vl();
    (void)sdl::sz::cpu::has_avx512vbmi();
    (void)sdl::sz::cpu::has_avx10();
    (void)sdl::sz::cpu::has_arm_sve2();
    (void)sdl::sz::cpu::has_arm_sme();
    (void)sdl::sz::cpu::has_riscv_rvv();

    /* 2. RAII Properties & Surface handles */
    {
        auto props = sdl::sz::UniqueProperties::create();
        if (!props || !SDL_SetNumberProperty(props->id(), "answer", 42)) {
            std::fprintf(stderr, "UniqueProperties failed\n");
            SDL_Quit();
            return 1;
        }
        sdl::sz::UniqueSurface surf(SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_RGBA32));
        if (!surf) {
            std::fprintf(stderr, "UniqueSurface failed\n");
            SDL_Quit();
            return 1;
        }
    }

    /* 3. X-Ray std::expected + RAII ScopedTrace (tolerates -DSDL_SZ_XRAY=OFF compile-out) */
    {
        auto en = sdl::sz::xray::enable(SDL_XRAY_FLAG_ALL);
        if (en) {
            {
                sdl::sz::xray::ScopedTrace trace("bindings", "cpp23_smoke");
                sdl::sz::xray::mark_frame();
            }
            auto st = sdl::sz::xray::stats();
            if (!st || st->frame_number < 1u) {
                std::fprintf(stderr, "xray::stats failed\n");
                return 1;
            }
            sdl::sz::xray::disable();
        } else if (en.error().find("disabled at compile time") == std::string_view::npos) {
            std::fprintf(stderr, "xray::enable failed unexpectedly\n");
            return 1;
        }
    }

    /* 4. AudioDSP Graph + std::span + bounds validation */
    {
        auto graph = sdl::sz::audiodsp::AudioGraph::create(48000, 2);
        auto node = sdl::sz::audiodsp::create_node(SDL_AUDIO_DSP_LIMITER, 48000, 2);
        if (!graph || !node) {
            std::fprintf(stderr, "audiodsp creation failed\n");
            return 1;
        }
        if (!SDL_AddAudioGraphNode(graph->get(), node->get())) {
            std::fprintf(stderr, "SDL_AddAudioGraphNode failed\n");
            return 1;
        }
        std::array<float, 64> in{};
        std::array<float, 64> out{};
        in.fill(0.25f);
        auto res = graph->process(in, 2, out, 32u);
        if (!res) {
            std::fprintf(stderr, "AudioGraph::process failed\n");
            return 1;
        }
        /* Regression: zero-frame empty spans (data() == nullptr) MUST succeed cleanly */
        if (!graph->process(std::span<const float>{}, 2, std::span<float>{}, 0u)) {
            std::fprintf(stderr, "AudioGraph::process rejected valid zero-frame empty spans\n");
            return 1;
        }
        if (!sdl::sz::audiodsp::process_graph(graph->get(), std::span<const float>{}, 2, std::span<float>{}, 0u)) {
            std::fprintf(stderr, "process_graph rejected valid zero-frame empty spans\n");
            return 1;
        }
        /* Regression: undersized input or output spans MUST be rejected before FFI call */
        std::array<float, 8> tiny{};
        if (graph->process(tiny, 2, out, 32u)) {
            std::fprintf(stderr, "AudioGraph::process accepted undersized input\n");
            return 1;
        }
        if (graph->process(in, 2, tiny, 32u)) {
            std::fprintf(stderr, "AudioGraph::process accepted undersized output\n");
            return 1;
        }
        if (sdl::sz::audiodsp::process_graph(graph->get(), tiny, 2, out, 32u)) {
            std::fprintf(stderr, "process_graph accepted undersized input\n");
            return 1;
        }
    }

    /* 5. FlightRecorder & Automation compile-gate checks */
    (void)sdl::sz::flight_recorder::mode();
    (void)sdl::sz::automation::is_compiled_in();
    (void)sdl::sz::automation::is_active();
    return 0;
}
