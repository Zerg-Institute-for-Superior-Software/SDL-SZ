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

#include "SDL_internal.h"
#include "regression.h"

/* Counting allocator to enforce zero heap allocations on hot paths */
static SDL_malloc_func g_orig_malloc = NULL;
static SDL_calloc_func g_orig_calloc = NULL;
static SDL_realloc_func g_orig_realloc = NULL;
static SDL_free_func g_orig_free = NULL;
static SDL_AtomicInt g_alloc_armed;
static SDL_AtomicInt g_alloc_count;

static void *SDLCALL count_malloc(size_t size)
{
    if (SDL_GetAtomicInt(&g_alloc_armed)) {
        SDL_AddAtomicInt(&g_alloc_count, 1);
    }
    return g_orig_malloc(size);
}

static void *SDLCALL count_calloc(size_t n, size_t size)
{
    if (SDL_GetAtomicInt(&g_alloc_armed)) {
        SDL_AddAtomicInt(&g_alloc_count, 1);
    }
    return g_orig_calloc(n, size);
}

static void *SDLCALL count_realloc(void *ptr, size_t size)
{
    if (SDL_GetAtomicInt(&g_alloc_armed)) {
        SDL_AddAtomicInt(&g_alloc_count, 1);
    }
    return g_orig_realloc(ptr, size);
}

static void SDLCALL count_free(void *ptr)
{
    g_orig_free(ptr);
}

static void install_counting_allocator(void)
{
    SDL_GetOriginalMemoryFunctions(&g_orig_malloc, &g_orig_calloc, &g_orig_realloc, &g_orig_free);
    SDL_SetAtomicInt(&g_alloc_armed, 0);
    SDL_SetAtomicInt(&g_alloc_count, 0);
    SDL_SetMemoryFunctions(count_malloc, count_calloc, count_realloc, count_free);
}

static void test_marker_lifecycle_and_percentiles(void)
{
    install_counting_allocator();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Invalid parameter checks */
    CHECK(!SDL_SetWindowLatencyConfig(NULL, NULL));
    CHECK(!SDL_GetWindowLatencyConfig(NULL, NULL));
    CHECK(!SDL_GetWindowLatencyReport(NULL, NULL));
    CHECK(!SDL_GetWindowLatencyStats(NULL, NULL));
    CHECK(!SDL_MarkLatencyEvent(NULL, (SDL_LatencyMarker)999, 1));

    SDL_LatencyConfig cfg;
    SDL_zero(cfg);
    cfg.mode = SDL_LATENCY_MODE_ON;
    cfg.target_interval_us = 0; /* uncapped */
    cfg.enable_vrr_headroom = true;
    cfg.prefer_vendor_sdk = false;
    REQUIRE(SDL_SetWindowLatencyConfig(NULL, &cfg));
    CHECK_INT(SDL_GetWindowLatencyBackend(NULL), SDL_LATENCY_BACKEND_GENERIC);

    SDL_LatencyConfig readback;
    SDL_zero(readback);
    CHECK(SDL_GetWindowLatencyConfig(NULL, &readback));
    CHECK_INT(readback.mode, SDL_LATENCY_MODE_ON);
    CHECK(readback.enable_vrr_headroom == true);

    /* Arm zero-alloc check around hot marker & stats path */
    SDL_SetAtomicInt(&g_alloc_count, 0);
    SDL_SetAtomicInt(&g_alloc_armed, 1);

    for (Uint64 frame = 1; frame <= 20; ++frame) {
        CHECK(SDL_WaitLatencySleep(NULL));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_INPUT_SAMPLE, frame));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_SIMULATION_START, frame));
        SDL_DelayNS(150000ULL);
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_SIMULATION_END, frame));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_RENDERSUBMIT_START, frame));
        SDL_DelayNS(100000ULL);
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_RENDERSUBMIT_END, frame));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_PRESENT_START, frame));
        SDL_DelayNS(50000ULL);
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_PRESENT_END, frame));
    }

    SDL_LatencyFrameReport rep;
    SDL_zero(rep);
    CHECK(SDL_GetWindowLatencyReport(NULL, &rep));

    SDL_LatencyStats stats;
    SDL_zero(stats);
    CHECK(SDL_GetWindowLatencyStats(NULL, &stats));

    SDL_SetAtomicInt(&g_alloc_armed, 0);
    CHECK_INT(SDL_GetAtomicInt(&g_alloc_count), 0);

    CHECK_INT(rep.frame_id, 20);
    CHECK(rep.sim_ms > 0.0f);
    CHECK(rep.render_submit_ms > 0.0f);
    CHECK(rep.present_ms >= 0.0f);
    CHECK(rep.total_cpu_to_present_ms >= rep.sim_ms);
    CHECK(rep.input_to_present_ms >= rep.total_cpu_to_present_ms);

    CHECK_INT(stats.total_frames, 20);
    CHECK_INT(stats.last_frame_id, 20);
    CHECK_INT(stats.active_backend, SDL_LATENCY_BACKEND_GENERIC);
    CHECK_INT(stats.active_mode, SDL_LATENCY_MODE_ON);
    CHECK(stats.avg_sim_ms > 0.0f);
    CHECK(stats.avg_total_ms > 0.0f);
    CHECK(stats.p95_total_ms >= stats.avg_total_ms * 0.5f);
    CHECK(stats.p99_total_ms >= stats.p95_total_ms);

    /* Regression: duplicate PRESENT_END / OOB PRESENT_END for the same frame_id must not double-count */
    CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_PRESENT_END, 20));
    CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_END, 20));
    CHECK(SDL_GetWindowLatencyStats(NULL, &stats));
    CHECK_INT(stats.total_frames, 20);

    SDL_Quit();
}

static void test_wait_latency_sleep_pacing_and_vrr(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* OFF mode must be a near-instant no-op */
    SDL_LatencyConfig off_cfg;
    SDL_zero(off_cfg);
    off_cfg.mode = SDL_LATENCY_MODE_OFF;
    REQUIRE(SDL_SetWindowLatencyConfig(NULL, &off_cfg));
    CHECK_INT(SDL_GetWindowLatencyBackend(NULL), SDL_LATENCY_BACKEND_NONE);
    const Uint64 off_t0 = SDL_GetTicksNS();
    CHECK(SDL_WaitLatencySleep(NULL));
    const Uint64 off_dt = SDL_GetTicksNS() - off_t0;
    CHECK(off_dt < 5000000ULL);

    /* Paced mode at 200 Hz (5000 us) with VRR headroom (~4850 us) across 4 frames */
    SDL_LatencyConfig paced;
    SDL_zero(paced);
    paced.mode = SDL_LATENCY_MODE_ON_BOOST;
    paced.target_interval_us = 5000u;
    paced.enable_vrr_headroom = true;
    paced.prefer_vendor_sdk = false;
    REQUIRE(SDL_SetWindowLatencyConfig(NULL, &paced));

    const Uint64 t0 = SDL_GetTicksNS();
    for (Uint64 f = 1; f <= 4; ++f) {
        CHECK(SDL_WaitLatencySleep(NULL));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_SIMULATION_START, f));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_SIMULATION_END, f));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_PRESENT_END, f));
    }
    const Uint64 elapsed_ns = SDL_GetTicksNS() - t0;
    CHECK(elapsed_ns >= 14000000ULL);
    CHECK(elapsed_ns < 500000000ULL);

    SDL_LatencyStats stats;
    CHECK(SDL_GetWindowLatencyStats(NULL, &stats));
    CHECK(stats.last_sleep_ns > 0);
    CHECK_INT(stats.active_mode, SDL_LATENCY_MODE_ON_BOOST);

    SDL_Quit();
}

static void test_raw_input_ring_fifo_wrap_and_drop(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Disabled by default */
    CHECK(!SDL_IsRawInputHistoryEnabled());
    SDL_RawInputPacket dummy;
    SDL_zero(dummy);
    dummy.type = SDL_RAW_INPUT_MOUSE_MOTION;
    CHECK(!SDL_PushRawInputPacket(&dummy));
    CHECK_INT(SDL_ReadRawInputHistory(&dummy, 1), 0);

    /* Enable with minimum power-of-two capacity 64 */
    REQUIRE(SDL_SetRawInputHistoryEnabled(true, 64));
    CHECK(SDL_IsRawInputHistoryEnabled());

    /* Fill past capacity: first 64 succeed, extra 16 drop cleanly without blocking */
    Uint32 pushed = 0, dropped = 0;
    for (Uint32 i = 0; i < 80; ++i) {
        SDL_RawInputPacket p;
        SDL_zero(p);
        p.timestamp_ns = 1000000ULL + (Uint64)i * 125000ULL;
        p.type = SDL_RAW_INPUT_MOUSE_MOTION;
        p.device_id = 7u;
        p.flags = SDL_RAW_INPUT_FLAG_RELATIVE | SDL_RAW_INPUT_FLAG_SYNTHETIC;
        p.dx = (float)i;
        p.dy = (float)(-(Sint32)i);
        p.raw_x = (Sint32)i;
        p.raw_y = -(Sint32)i;
        if (SDL_PushRawInputPacket(&p)) {
            pushed++;
        } else {
            dropped++;
        }
    }
    CHECK_INT(pushed, 64);
    CHECK_INT(dropped, 16);

    SDL_RawInputStats st;
    CHECK(SDL_GetRawInputHistoryStats(&st));
    CHECK(st.enabled);
    CHECK_INT(st.capacity, 64);
    CHECK_INT(st.pending_count, 64);
    CHECK_INT(st.total_pushed, 64);
    CHECK_INT(st.total_dropped, 16);

    /* Drain half, verify exact FIFO order and sequence monotonicity, then wrap around */
    SDL_RawInputPacket batch[64];
    Uint32 n1 = SDL_ReadRawInputHistory(batch, 32);
    CHECK_INT(n1, 32);
    for (Uint32 i = 0; i < 32; ++i) {
        CHECK_INT(batch[i].raw_x, (Sint32)i);
        CHECK_INT(batch[i].raw_y, -(Sint32)i);
        CHECK_INT(batch[i].sequence, (Uint64)i + 1ULL);
    }

    /* Push 32 more to force wraparound past slot 63 -> 0..31 */
    for (Uint32 i = 100; i < 132; ++i) {
        SDL_RawInputPacket p;
        SDL_zero(p);
        p.type = SDL_RAW_INPUT_MOUSE_MOTION;
        p.raw_x = (Sint32)i;
        CHECK(SDL_PushRawInputPacket(&p));
    }

    /* Drain remaining 64: 32..63 followed by 100..131 */
    Uint32 n2 = SDL_ReadRawInputHistory(batch, 64);
    CHECK_INT(n2, 64);
    for (Uint32 i = 0; i < 32; ++i) {
        CHECK_INT(batch[i].raw_x, (Sint32)(32u + i));
    }
    for (Uint32 i = 0; i < 32; ++i) {
        CHECK_INT(batch[32u + i].raw_x, (Sint32)(100u + i));
    }

    /* Flush test */
    CHECK(SDL_PushRawInputPacket(&dummy));
    SDL_FlushRawInputHistory();
    CHECK_INT(SDL_ReadRawInputHistory(batch, 64), 0);

    CHECK(SDL_SetRawInputHistoryEnabled(false, 0));
    CHECK(!SDL_IsRawInputHistoryEnabled());

    SDL_Quit();
}

typedef struct RawProducerArgs
{
    Uint32 producer_id;
    Uint32 count;
    SDL_AtomicInt *ready_count;
    SDL_AtomicInt *start_gate;
    SDL_AtomicInt *pushed_total;
} RawProducerArgs;

static int SDLCALL raw_producer_thread(void *userdata)
{
    RawProducerArgs *args = (RawProducerArgs *)userdata;
    /* Signal thread startup & TLS init complete before zero-alloc gate arms */
    SDL_AddAtomicInt(args->ready_count, 1);
    while (SDL_GetAtomicInt(args->start_gate) == 0) {
        SDL_CPUPauseInstruction();
    }

    for (Uint32 i = 0; i < args->count; ++i) {
        SDL_RawInputPacket pkt;
        SDL_zero(pkt);
        pkt.type = SDL_RAW_INPUT_MOUSE_MOTION;
        pkt.device_id = args->producer_id;
        pkt.flags = SDL_RAW_INPUT_FLAG_RELATIVE | SDL_RAW_INPUT_FLAG_SYNTHETIC;
        pkt.dx = 1.0f;
        pkt.dy = -1.0f;
        pkt.raw_x = (Sint32)i;
        pkt.raw_y = (Sint32)args->producer_id;
        while (!SDL_PushRawInputPacket(&pkt)) {
            SDL_CPUPauseInstruction();
        }
        SDL_AddAtomicInt(args->pushed_total, 1);
    }
    return 0;
}

static void test_raw_input_ring_8khz_multithread_zero_alloc(void)
{
    install_counting_allocator();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Allocate 8192-slot lock-free ring BEFORE arming zero-alloc gate */
    REQUIRE(SDL_SetRawInputHistoryEnabled(true, 8192));

    enum { NUM_PRODUCERS = 4, PACKETS_PER_PRODUCER = 4000 };
    const Uint32 expected_total = NUM_PRODUCERS * PACKETS_PER_PRODUCER;
    SDL_AtomicInt ready_count;
    SDL_AtomicInt start_gate;
    SDL_AtomicInt pushed_total;
    SDL_SetAtomicInt(&ready_count, 0);
    SDL_SetAtomicInt(&start_gate, 0);
    SDL_SetAtomicInt(&pushed_total, 0);

    RawProducerArgs args[NUM_PRODUCERS];
    SDL_Thread *threads[NUM_PRODUCERS];
    for (int i = 0; i < NUM_PRODUCERS; ++i) {
        args[i].producer_id = (Uint32)(i + 1);
        args[i].count = PACKETS_PER_PRODUCER;
        args[i].ready_count = &ready_count;
        args[i].start_gate = &start_gate;
        args[i].pushed_total = &pushed_total;
        threads[i] = SDL_CreateThread(raw_producer_thread, "RawProd", &args[i]);
        REQUIRE(threads[i] != NULL);
    }

    while (SDL_GetAtomicInt(&ready_count) < NUM_PRODUCERS) {
        SDL_Delay(1);
    }

    /* Arm zero-alloc check strictly around the concurrent 16k lock-free push + drain hot loop */
    SDL_SetAtomicInt(&g_alloc_count, 0);
    SDL_SetAtomicInt(&g_alloc_armed, 1);
    SDL_SetAtomicInt(&start_gate, 1);

    const Uint64 t0 = SDL_GetTicksNS();
    SDL_RawInputPacket batch[256];
    Uint32 received = 0;
    Uint32 per_producer_counts[NUM_PRODUCERS];
    SDL_zero(per_producer_counts);

    while (received < expected_total) {
        const Uint32 n = SDL_ReadRawInputHistory(batch, 256);
        for (Uint32 i = 0; i < n; ++i) {
            CHECK_INT(batch[i].type, SDL_RAW_INPUT_MOUSE_MOTION);
            CHECK(batch[i].device_id >= 1 && batch[i].device_id <= NUM_PRODUCERS);
            CHECK(batch[i].timestamp_ns > 0);
            per_producer_counts[batch[i].device_id - 1]++;
        }
        received += n;
        if (n == 0) {
            SDL_CPUPauseInstruction();
        }
    }
    const Uint64 elapsed_ns = SDL_GetTicksNS() - t0;

    SDL_SetAtomicInt(&g_alloc_armed, 0);
    const int alloc_hits = SDL_GetAtomicInt(&g_alloc_count);

    for (int i = 0; i < NUM_PRODUCERS; ++i) {
        SDL_WaitThread(threads[i], NULL);
        CHECK_INT(per_producer_counts[i], PACKETS_PER_PRODUCER);
    }

    CHECK_INT(alloc_hits, 0);
    CHECK_INT(received, expected_total);
    CHECK(elapsed_ns < 1500000000ULL);

    SDL_RawInputStats st;
    CHECK(SDL_GetRawInputHistoryStats(&st));
    CHECK_INT(st.total_pushed, expected_total);
    CHECK_INT(st.total_read, expected_total);
    CHECK_INT(st.pending_count, 0);

    SDL_Quit();
}

static void test_hint_auto_enable_and_window_cleanup(void)
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_SZ_LATENCY_MODE, "boost");
    SDL_SetHint(SDL_HINT_SZ_RAW_INPUT_RING_CAPACITY, "256");

    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));

    CHECK_INT(SDL_GetWindowLatencyBackend(NULL), SDL_LATENCY_BACKEND_GENERIC);
    CHECK(SDL_IsRawInputHistoryEnabled());

    SDL_RawInputStats st;
    CHECK(SDL_GetRawInputHistoryStats(&st));
    CHECK_INT(st.capacity, 256);

    /* Per-window latency context + clean destroy */
    SDL_Window *win = SDL_CreateWindow("LatencyTest", 320, 240, 0);
    REQUIRE(win != NULL);

    SDL_LatencyConfig wcfg;
    SDL_zero(wcfg);
    wcfg.mode = SDL_LATENCY_MODE_ON;
    wcfg.target_interval_us = 0;
    CHECK(SDL_SetWindowLatencyConfig(win, &wcfg));
    CHECK_INT(SDL_GetWindowLatencyBackend(win), SDL_LATENCY_BACKEND_GENERIC);
    CHECK(SDL_MarkLatencyEvent(win, SDL_LATENCY_MARKER_SIMULATION_START, 1));
    CHECK(SDL_MarkLatencyEvent(win, SDL_LATENCY_MARKER_PRESENT_END, 1));

    SDL_LatencyFrameReport wrep;
    CHECK(SDL_GetWindowLatencyReport(win, &wrep));
    CHECK_INT(wrep.frame_id, 1);

    SDL_DestroyWindow(win);

    SDL_ResetHint(SDL_HINT_SZ_LATENCY_MODE);
    SDL_ResetHint(SDL_HINT_SZ_RAW_INPUT_RING_CAPACITY);
    SDL_Quit();
    CHECK(!SDL_IsRawInputHistoryEnabled());
}

static void test_raw_input_ring_64bit_timestamp_no_wrap(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    REQUIRE(SDL_SetRawInputHistoryEnabled(true, 128));

    const Uint64 base_ns = SDL_GetTicksNS();
    /* Advance > 72 minutes (beyond 2^32 microseconds = 4294.967s) to verify 64-bit timestamp tracking */
    const Uint64 ts1 = base_ns + 4500000000000ULL;
    const Uint64 ts2 = ts1 + 125000ULL; /* 125 us -> 8000 Hz */

    SDL_RawInputPacket p1;
    SDL_zero(p1);
    p1.type = SDL_RAW_INPUT_MOUSE_MOTION;
    p1.device_id = 1;
    p1.timestamp_ns = ts1;
    p1.dx = 1.0f;
    CHECK(SDL_PushRawInputPacket(&p1));

    SDL_RawInputPacket p2 = p1;
    p2.timestamp_ns = ts2;
    p2.dx = 2.0f;
    CHECK(SDL_PushRawInputPacket(&p2));

    SDL_RawInputStats st;
    CHECK(SDL_GetRawInputHistoryStats(&st));
    CHECK(st.enabled);
    CHECK_INT((Sint64)st.last_packet_ns, (Sint64)ts2);
    CHECK(st.estimated_poll_hz > 7500.0f && st.estimated_poll_hz < 8500.0f);
    CHECK_INT(st.pending_count, 2);

    SDL_FlushRawInputHistory();
    CHECK(SDL_GetRawInputHistoryStats(&st));
    CHECK_INT(st.pending_count, 0);

    SDL_Quit();
}

#include "video/SDL_sysvideo.h"

static void test_frame_pacer_fixed_step_and_refresh_snap(void)
{
    SDL_FramePacer pacer;
    SDL_FramePacerConfig cfg;
    SDL_FramePacerStep step;

    CHECK(!SDL_InitFramePacer(NULL, NULL));
    CHECK(!SDL_AdvanceFramePacer(NULL, NULL, 1000, &step));
    CHECK(!SDL_AdvanceFramePacer(&pacer, NULL, 1000, NULL));

    SDL_zero(cfg);
    cfg.fixed_step_ns = 16666667ULL;       /* 60 Hz */
    cfg.max_frame_delta_ns = 100000000ULL; /* 100 ms clamp */
    cfg.snap_tolerance_ns = 1500000ULL;    /* 1.5 ms tolerance */
    cfg.max_substeps = 4;
    cfg.snap_to_display_refresh = true;
    REQUIRE(SDL_InitFramePacer(&pacer, &cfg));

    install_counting_allocator();
    SDL_SetAtomicInt(&g_alloc_count, 0);
    SDL_SetAtomicInt(&g_alloc_armed, 1);

    /* First frame seeds baseline timestamp with 0 steps */
    const Uint64 t0 = 1000000000ULL;
    REQUIRE(SDL_AdvanceFramePacer(&pacer, NULL, t0, &step));
    CHECK_INT((int)step.num_steps, 0);
    CHECK(!step.snapped_to_refresh);
    CHECK(!step.clamped_delta);
    CHECK(step.interpolation_alpha == 0.0);

    /* Slightly jittered 60 Hz frame (+0.8ms) snaps cleanly to exact 1x interval -> 1 step, 0 alpha */
    const Uint64 t1 = t0 + 17466667ULL;
    REQUIRE(SDL_AdvanceFramePacer(&pacer, NULL, t1, &step));
    CHECK(step.snapped_to_refresh);
    CHECK(!step.clamped_delta);
    CHECK_INT((int)step.num_steps, 1);
    CHECK_INT((Sint64)step.paced_delta_ns, (Sint64)cfg.fixed_step_ns);
    CHECK(step.interpolation_alpha == 0.0);

    /* Non-snapped half-step delta (8.333ms) leaves 0 steps and ~0.5 interpolation alpha */
    const Uint64 t2 = t1 + 8333333ULL;
    REQUIRE(SDL_AdvanceFramePacer(&pacer, NULL, t2, &step));
    CHECK(!step.snapped_to_refresh);
    CHECK_INT((int)step.num_steps, 0);
    CHECK(step.interpolation_alpha > 0.49 && step.interpolation_alpha < 0.51);

    /* Massive stall (500ms) clamps to 100ms and caps substeps at max_substeps=4 */
    const Uint64 t3 = t2 + 500000000ULL;
    REQUIRE(SDL_AdvanceFramePacer(&pacer, NULL, t3, &step));
    CHECK(step.clamped_delta);
    CHECK_INT((Sint64)step.paced_delta_ns, (Sint64)cfg.max_frame_delta_ns);
    CHECK_INT((int)step.num_steps, 4);
    CHECK(step.interpolation_alpha >= 0.0 && step.interpolation_alpha < 1.0);

    /* Zero heap allocations during frame pacing */
    CHECK_INT(SDL_GetAtomicInt(&g_alloc_count), 0);
    SDL_SetAtomicInt(&g_alloc_armed, 0);

    SDL_ResetFramePacer(&pacer);
    CHECK(!pacer.initialized);
    CHECK_INT((Sint64)pacer.total_frames, 0);
    CHECK_INT((Sint64)pacer.total_steps, 0);
}

typedef struct TestFixedHashKey
{
    Uint32 a;
    Uint32 b;
    Uint64 c;
} TestFixedHashKey;

static void test_hashtable_fixed_key_and_shared_hashers(void)
{
    CHECK(SDL_CreateFixedKeyHashTable(0, false, 0, NULL, NULL) == NULL);

    SDL_HashTable *ht = SDL_CreateFixedKeyHashTable(8, true, sizeof(TestFixedHashKey), NULL, NULL);
    REQUIRE(ht != NULL);

    TestFixedHashKey k1 = { 10u, 20u, 300ULL };
    TestFixedHashKey k1_copy = { 10u, 20u, 300ULL };
    TestFixedHashKey k2 = { 10u, 21u, 300ULL };
    const void *val = NULL;

    CHECK(SDL_InsertIntoHashTable(ht, &k1, (const void *)(uintptr_t)0x1111, false));
    CHECK(SDL_InsertIntoHashTable(ht, &k2, (const void *)(uintptr_t)0x2222, false));
    CHECK(SDL_FindInHashTable(ht, &k1_copy, &val));
    CHECK(val == (const void *)(uintptr_t)0x1111);
    CHECK(SDL_FindInHashTable(ht, &k2, &val));
    CHECK(val == (const void *)(uintptr_t)0x2222);
    CHECK(SDL_RemoveFromHashTable(ht, &k1_copy));
    CHECK(!SDL_FindInHashTable(ht, &k1, &val));
    CHECK(SDL_FindInHashTable(ht, &k2, &val));
    SDL_DestroyHashTable(ht);

    /* Verify shared pointer hasher round-trip */
    SDL_HashTable *pht = SDL_CreateHashTable(4, false, SDL_HashPointer, SDL_KeyMatchPointer, NULL, NULL);
    REQUIRE(pht != NULL);
    int obj1 = 1, obj2 = 2;
    CHECK(SDL_InsertIntoHashTable(pht, &obj1, (const void *)(uintptr_t)101, false));
    CHECK(SDL_InsertIntoHashTable(pht, &obj2, (const void *)(uintptr_t)202, false));
    CHECK(SDL_FindInHashTable(pht, &obj1, &val) && val == (const void *)(uintptr_t)101);
    CHECK(SDL_FindInHashTable(pht, &obj2, &val) && val == (const void *)(uintptr_t)202);
    SDL_DestroyHashTable(pht);
}

typedef struct MsgBoxWorkerState
{
    SDL_AtomicInt started;
    SDL_AtomicInt done;
    bool ok;
    int button_id;
    char error[128];
} MsgBoxWorkerState;

static SDL_AtomicInt g_msgbox_ran_on_main;
static bool g_msgbox_should_fail = false;

static bool FakeShowMessageBox(SDL_VideoDevice *_this, const SDL_MessageBoxData *messageboxdata, int *buttonID)
{
    (void)_this;
    (void)messageboxdata;
    SDL_SetAtomicInt(&g_msgbox_ran_on_main, SDL_IsMainThread() ? 1 : 0);
    if (g_msgbox_should_fail) {
        return SDL_SetError("synthetic main-thread messagebox error");
    }
    if (buttonID) {
        *buttonID = 42;
    }
    return true;
}

static int SDLCALL MsgBoxWorkerThread(void *userdata)
{
    MsgBoxWorkerState *st = (MsgBoxWorkerState *)userdata;
    SDL_MessageBoxButtonData btn;
    SDL_MessageBoxData data;
    SDL_zero(btn);
    SDL_zero(data);
    btn.buttonID = 42;
    btn.text = "OK";
    data.title = "Worker Title";
    data.message = "Worker Message";
    data.numbuttons = 1;
    data.buttons = &btn;

    SDL_SetAtomicInt(&st->started, 1);
    st->button_id = -1;
    st->ok = SDL_ShowMessageBox(&data, &st->button_id);
    SDL_strlcpy(st->error, SDL_GetError(), sizeof(st->error));
    SDL_SetAtomicInt(&st->done, 1);
    return 0;
}

static void test_messagebox_dispatched_to_main_thread(void)
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_VideoDevice *vd = SDL_GetVideoDevice();
    REQUIRE(vd != NULL);

    bool (*orig_show)(SDL_VideoDevice *, const SDL_MessageBoxData *, int *) = vd->ShowMessageBox;
    vd->ShowMessageBox = FakeShowMessageBox;

    /* 1. Worker thread ShowMessageBox marshals to main thread and returns button ID. */
    MsgBoxWorkerState st;
    SDL_zero(st);
    g_msgbox_should_fail = false;
    SDL_SetAtomicInt(&g_msgbox_ran_on_main, -1);
    SDL_Thread *worker = SDL_CreateThread(MsgBoxWorkerThread, "mb_worker_ok", &st);
    REQUIRE(worker != NULL);
    const Uint64 deadline1 = SDL_GetTicks() + 5000;
    while (!SDL_GetAtomicInt(&st.done) && SDL_GetTicks() < deadline1) {
        SDL_PumpEvents();
        SDL_Delay(2);
    }
    SDL_WaitThread(worker, NULL);
    CHECK_INT(SDL_GetAtomicInt(&st.done), 1);
    CHECK(st.ok);
    CHECK_INT(st.button_id, 42);
    CHECK_INT(SDL_GetAtomicInt(&g_msgbox_ran_on_main), 1);

    /* 2. Error strings from main-thread ShowMessageBox propagate cleanly back to worker thread. */
    SDL_zero(st);
    g_msgbox_should_fail = true;
    SDL_SetAtomicInt(&g_msgbox_ran_on_main, -1);
    worker = SDL_CreateThread(MsgBoxWorkerThread, "mb_worker_err", &st);
    REQUIRE(worker != NULL);
    const Uint64 deadline2 = SDL_GetTicks() + 5000;
    while (!SDL_GetAtomicInt(&st.done) && SDL_GetTicks() < deadline2) {
        SDL_PumpEvents();
        SDL_Delay(2);
    }
    SDL_WaitThread(worker, NULL);
    CHECK_INT(SDL_GetAtomicInt(&st.done), 1);
    CHECK(!st.ok);
    CHECK_INT(SDL_GetAtomicInt(&g_msgbox_ran_on_main), 1);
    CHECK(SDL_strstr(st.error, "synthetic main-thread messagebox error") != NULL);

    vd->ShowMessageBox = orig_show;
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "marker_lifecycle_and_percentiles", test_marker_lifecycle_and_percentiles },
    { "wait_latency_sleep_pacing_and_vrr", test_wait_latency_sleep_pacing_and_vrr },
    { "raw_input_ring_fifo_wrap_and_drop", test_raw_input_ring_fifo_wrap_and_drop },
    { "raw_input_ring_8khz_multithread_zero_alloc", test_raw_input_ring_8khz_multithread_zero_alloc },
    { "hint_auto_enable_and_window_cleanup", test_hint_auto_enable_and_window_cleanup },
    { "raw_input_ring_64bit_timestamp_no_wrap", test_raw_input_ring_64bit_timestamp_no_wrap },
    { "frame_pacer_fixed_step_and_refresh_snap", test_frame_pacer_fixed_step_and_refresh_snap },
    { "hashtable_fixed_key_and_shared_hashers", test_hashtable_fixed_key_and_shared_hashers },
    { "messagebox_dispatched_to_main_thread", test_messagebox_dispatched_to_main_thread },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
