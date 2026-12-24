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

/* Zero-Alloc Steady-State Hot-Path CI Gate (#293)
 *
 * Installs a counting allocator via SDL_SetMemoryFunctions() before SDL_Init()
 * and asserts that steady-state hot paths (events, surface blits/fills,
 * audio mixing/streaming, flight recorder ring capture, memory budgets,
 * and software renderer draw batches) execute with ZERO heap allocations.
 */

#include "SDL_internal.h"
#include "regression.h"

static SDL_malloc_func g_orig_malloc = NULL;
static SDL_calloc_func g_orig_calloc = NULL;
static SDL_realloc_func g_orig_realloc = NULL;
static SDL_free_func g_orig_free = NULL;

static SDL_AtomicInt g_gate_armed;
static SDL_AtomicInt g_malloc_hits;
static SDL_AtomicInt g_calloc_hits;
static SDL_AtomicInt g_realloc_hits;
static SDL_AtomicInt g_free_hits;

static void *SDLCALL gate_malloc(size_t size)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) {
        (void)SDL_AddAtomicInt(&g_malloc_hits, 1);
    }
    return g_orig_malloc(size);
}

static void *SDLCALL gate_calloc(size_t nmemb, size_t size)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) {
        (void)SDL_AddAtomicInt(&g_calloc_hits, 1);
    }
    return g_orig_calloc(nmemb, size);
}

static void *SDLCALL gate_realloc(void *mem, size_t size)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) {
        (void)SDL_AddAtomicInt(&g_realloc_hits, 1);
    }
    return g_orig_realloc(mem, size);
}

static void SDLCALL gate_free(void *mem)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) {
        (void)SDL_AddAtomicInt(&g_free_hits, 1);
    }
    g_orig_free(mem);
}

static void zero_alloc_arm(void)
{
    SDL_SetAtomicInt(&g_malloc_hits, 0);
    SDL_SetAtomicInt(&g_calloc_hits, 0);
    SDL_SetAtomicInt(&g_realloc_hits, 0);
    SDL_SetAtomicInt(&g_free_hits, 0);
    SDL_SetAtomicInt(&g_gate_armed, 1);
}

static void zero_alloc_assert_clean(const char *label)
{
    SDL_SetAtomicInt(&g_gate_armed, 0);
    const int m = SDL_GetAtomicInt(&g_malloc_hits);
    const int c = SDL_GetAtomicInt(&g_calloc_hits);
    const int r = SDL_GetAtomicInt(&g_realloc_hits);
    const int f = SDL_GetAtomicInt(&g_free_hits);
    if (m != 0 || c != 0 || r != 0) {
        printf("ZERO-ALLOC VIOLATION in %s: malloc=%d calloc=%d realloc=%d free=%d\n",
               label, m, c, r, f);
        fflush(stdout);
    }
    CHECK_INT(m, 0);
    CHECK_INT(c, 0);
    CHECK_INT(r, 0);
}

/* ------------------------------------------------------------------------- */
/* Case 1: Event Queue Push / Poll / Peep Steady-State                       */
/* ------------------------------------------------------------------------- */

static void events_push_poll_zero_alloc(void)
{
    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));

    /* Warm up internal event free list with 64 events */
    for (int i = 0; i < 64; ++i) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_USER;
        ev.user.code = i;
        REQUIRE(SDL_PushEvent(&ev));
    }
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
    }

    zero_alloc_arm();
    for (int iter = 0; iter < 500; ++iter) {
        for (int i = 0; i < 16; ++i) {
            SDL_Event push_ev;
            SDL_zero(push_ev);
            push_ev.type = SDL_EVENT_USER;
            push_ev.user.code = iter * 16 + i;
            REQUIRE(SDL_PushEvent(&push_ev));
        }
        SDL_Event batch[16];
        const int got = SDL_PeepEvents(batch, 16, SDL_GETEVENT, SDL_EVENT_USER, SDL_EVENT_USER);
        CHECK_INT(got, 16);
    }
    zero_alloc_assert_clean("events_push_poll");

    SDL_QuitSubSystem(SDL_INIT_EVENTS);
}

/* ------------------------------------------------------------------------- */
/* Case 2: Surface Blit & FillRect Steady-State                              */
/* ------------------------------------------------------------------------- */

static void surface_blit_and_fill_zero_alloc(void)
{
    SDL_Surface *src_rgba = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *dst_rgba = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *dst_bgra = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_BGRA8888);
    SDL_Surface *src_ck = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_RGB565);
    SDL_Surface *dst_ck = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_RGB565);
    REQUIRE(src_rgba && dst_rgba && dst_bgra && src_ck && dst_ck);

    REQUIRE(SDL_SetSurfaceBlendMode(src_rgba, SDL_BLENDMODE_NONE));
    REQUIRE(SDL_SetSurfaceBlendMode(src_ck, SDL_BLENDMODE_NONE));
    REQUIRE(SDL_SetSurfaceColorKey(src_ck, true, 0x1234u));

    /* Warm up blit maps before arming zero-alloc gate */
    REQUIRE(SDL_FillSurfaceRect(src_rgba, NULL, 0x804080C0u));
    REQUIRE(SDL_BlitSurface(src_rgba, NULL, dst_rgba, NULL));
    REQUIRE(SDL_BlitSurface(src_rgba, NULL, dst_bgra, NULL));
    REQUIRE(SDL_BlitSurface(src_ck, NULL, dst_ck, NULL));

    zero_alloc_arm();
    for (int i = 0; i < 200; ++i) {
        REQUIRE(SDL_FillSurfaceRect(dst_rgba, NULL, (Uint32)i));
        REQUIRE(SDL_BlitSurface(src_rgba, NULL, dst_rgba, NULL));
        REQUIRE(SDL_BlitSurface(src_rgba, NULL, dst_bgra, NULL));
        REQUIRE(SDL_BlitSurface(src_ck, NULL, dst_ck, NULL));
    }
    zero_alloc_assert_clean("surface_blit_and_fill");

    SDL_DestroySurface(src_rgba);
    SDL_DestroySurface(dst_rgba);
    SDL_DestroySurface(dst_bgra);
    SDL_DestroySurface(src_ck);
    SDL_DestroySurface(dst_ck);
}

/* ------------------------------------------------------------------------- */
/* Case 3: Audio Mixing & Steady-State Stream Put/Get                        */
/* ------------------------------------------------------------------------- */

static void audio_mix_and_stream_zero_alloc(void)
{
    float src[512];
    float dst[1024];
    for (int i = 0; i < 512; ++i) {
        src[i] = 0.25f;
        dst[i] = 0.125f;
    }

    SDL_AudioSpec src_spec = { SDL_AUDIO_F32, 2, 44100 };
    SDL_AudioSpec dst_spec = { SDL_AUDIO_F32, 2, 48000 };
    SDL_AudioStream *stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
    REQUIRE(stream != NULL);

    /* Prime SDL_AudioQueue track/chunk/history/work pools */
    for (int i = 0; i < 8; ++i) {
        REQUIRE(SDL_PutAudioStreamData(stream, src, (int)sizeof(src)));
        (void)SDL_GetAudioStreamData(stream, dst, (int)sizeof(dst));
    }

    zero_alloc_arm();
    for (int i = 0; i < 200; ++i) {
        REQUIRE(SDL_MixAudio((Uint8 *)dst, (const Uint8 *)src, SDL_AUDIO_F32, (Uint32)sizeof(src), 0.5f));
        REQUIRE(SDL_PutAudioStreamData(stream, src, (int)sizeof(src)));
        const int got = SDL_GetAudioStreamData(stream, dst, (int)sizeof(dst));
        CHECK(got >= 0);
    }
    zero_alloc_assert_clean("audio_mix_and_stream");

    SDL_DestroyAudioStream(stream);
}

/* ------------------------------------------------------------------------- */
/* Case 4: FlightRecorder Ring Buffer Steady-State Capture                   */
/* ------------------------------------------------------------------------- */

static void flightrecorder_ringbuffer_zero_alloc(void)
{
    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));

    SDL_FlightRecorderConfig cfg;
    SDL_zero(cfg);
    cfg.flags = SDL_FLIGHT_RECORDER_FLAG_ALL;
    cfg.ring_capacity = 65536u;
    cfg.initial_seed = 42u;
    REQUIRE(SDL_StartFlightRingBuffer(&cfg));

    /* Prime event pool + recorder */
    for (int i = 0; i < 32; ++i) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_USER;
        ev.user.code = i;
        REQUIRE(SDL_PushEvent(&ev));
    }
    SDL_Event drain;
    while (SDL_PollEvent(&drain)) {
    }
    REQUIRE(SDL_StepFlightRecorderFrame());
    REQUIRE(SDL_AddFlightRecorderMarker("warmup"));
    REQUIRE(SDL_AddFlightRecorderStateHash(1u));

    zero_alloc_arm();
    for (int frame = 0; frame < 500; ++frame) {
        REQUIRE(SDL_StepFlightRecorderFrame());
        (void)SDL_GetTicksNS();
        (void)SDL_rand(1024);
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_USER;
        ev.user.code = frame;
        REQUIRE(SDL_PushEvent(&ev));
        SDL_Event out;
        int drained = 0;
        while (SDL_PollEvent(&out)) {
            drained++;
        }
        CHECK(drained >= 1);
        REQUIRE(SDL_AddFlightRecorderMarker("tick"));
        REQUIRE(SDL_AddFlightRecorderStateHash((Uint64)frame * SDL_UINT64_C(0x9E3779B97F4A7C15)));
    }
    zero_alloc_assert_clean("flightrecorder_ringbuffer");

    REQUIRE(SDL_StopFlightRecorder());
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
}

/* ------------------------------------------------------------------------- */
/* Case 5: Subsystem Memory Budget Accounting Steady-State                   */
/* ------------------------------------------------------------------------- */

static void sandbox_memory_budget_zero_alloc(void)
{
    REQUIRE(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_GPU_IO, 1024u * 1024u));

    zero_alloc_arm();
    for (int i = 0; i < 10000; ++i) {
        REQUIRE(SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, 4096u));
        SDL_SubsystemMemoryStats stats;
        REQUIRE(SDL_GetSubsystemMemoryStats(SDL_MEM_SUBSYSTEM_GPU_IO, &stats));
        CHECK(stats.current_bytes >= 4096u);
        SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, 4096u);
    }
    zero_alloc_assert_clean("sandbox_memory_budget");

    REQUIRE(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_GPU_IO, 0));
}

/* ------------------------------------------------------------------------- */
/* Case 6: Software Renderer Steady-State Draw Batch                         */
/* ------------------------------------------------------------------------- */

static void renderer_software_steady_state_zero_alloc(void)
{
    SDL_Surface *target = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(target != NULL);
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
    REQUIRE(renderer != NULL);

    SDL_FRect rects[32];
    SDL_FPoint lines[32];
    for (int i = 0; i < 32; ++i) {
        rects[i].x = (float)((i * 7) % 100);
        rects[i].y = (float)((i * 11) % 100);
        rects[i].w = 16.0f;
        rects[i].h = 16.0f;
        lines[i].x = (float)(i * 3);
        lines[i].y = (float)((i * 5) % 120);
    }

    /* Warm up renderer command queue & internal vertex/draw buffers */
    for (int f = 0; f < 3; ++f) {
        REQUIRE(SDL_SetRenderDrawColor(renderer, 10, 20, 30, 255));
        REQUIRE(SDL_RenderClear(renderer));
        REQUIRE(SDL_SetRenderDrawColor(renderer, 200, 100, 50, 255));
        REQUIRE(SDL_RenderFillRects(renderer, rects, 32));
        REQUIRE(SDL_RenderLines(renderer, lines, 32));
        REQUIRE(SDL_RenderPresent(renderer));
    }

    zero_alloc_arm();
    for (int f = 0; f < 50; ++f) {
        REQUIRE(SDL_SetRenderDrawColor(renderer, 10, 20, 30, 255));
        REQUIRE(SDL_RenderClear(renderer));
        REQUIRE(SDL_SetRenderDrawColor(renderer, 200, 100, 50, 255));
        REQUIRE(SDL_RenderFillRects(renderer, rects, 32));
        REQUIRE(SDL_RenderLines(renderer, lines, 32));
        REQUIRE(SDL_RenderPresent(renderer));
    }
    zero_alloc_assert_clean("renderer_software_steady_state");

    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(target);
}

/* ------------------------------------------------------------------------- */
/* Entry Point                                                               */
/* ------------------------------------------------------------------------- */

static const RegressionCase cases[] = {
    { "events_push_poll_zero_alloc", events_push_poll_zero_alloc },
    { "surface_blit_and_fill_zero_alloc", surface_blit_and_fill_zero_alloc },
    { "audio_mix_and_stream_zero_alloc", audio_mix_and_stream_zero_alloc },
    { "flightrecorder_ringbuffer_zero_alloc", flightrecorder_ringbuffer_zero_alloc },
    { "sandbox_memory_budget_zero_alloc", sandbox_memory_budget_zero_alloc },
    { "renderer_software_steady_state_zero_alloc", renderer_software_steady_state_zero_alloc },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_GetMemoryFunctions(&g_orig_malloc, &g_orig_calloc, &g_orig_realloc, &g_orig_free);
    SDL_SetMemoryFunctions(gate_malloc, gate_calloc, gate_realloc, gate_free);

    const int rc = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return rc;
}
