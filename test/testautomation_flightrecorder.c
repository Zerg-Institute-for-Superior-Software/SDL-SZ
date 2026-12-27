/**
 * FlightRecorder test suite
 */
#include <stddef.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"

/* ================= Helpers ================== */

typedef struct DivergenceCapture
{
    int call_count;
    SDL_FlightRecorderDivergence last;
} DivergenceCapture;

static void SDLCALL testDivergenceCallback(void *userdata, const SDL_FlightRecorderDivergence *divergence)
{
    DivergenceCapture *cap = (DivergenceCapture *)userdata;
    if (cap && divergence) {
        cap->call_count++;
        cap->last = *divergence;
    }
}

static void SDLCALL flightRecorderSetUp(void **arg)
{
    bool ret = SDL_InitSubSystem(SDL_INIT_EVENTS);
    (void)arg;
    SDL_StopFlightRecorder();
    SDL_SetFlightRecorderDivergenceCallback(NULL, NULL);
    SDLTest_AssertCheck(ret == true, "SDL_InitSubSystem(SDL_INIT_EVENTS) succeeded (%s)", ret ? "" : SDL_GetError());
}

static void SDLCALL flightRecorderTearDown(void *arg)
{
    (void)arg;
    SDL_StopFlightRecorder();
    SDL_SetFlightRecorderDivergenceCallback(NULL, NULL);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
}

static const Uint8 *getDynamicMemBytes(SDL_IOStream *io, size_t *out_len)
{
    SDL_PropertiesID props = SDL_GetIOProperties(io);
    Sint64 sz = SDL_GetIOSize(io);
    *out_len = (sz > 0) ? (size_t)sz : 0;
    return (const Uint8 *)SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
}

/* ================= Test Cases ================== */

/**
 * Verify deterministic event record & replay including all pointer-bearing
 * event families (text input, text editing, IME candidates, drop, clipboard,
 * notification) plus POD input & user events.
 */
static int SDLCALL flightrecorder_testEventRecordReplay(void *arg)
{
    SDL_IOStream *rec_io = NULL;
    const Uint8 *trace_bytes = NULL;
    size_t trace_len = 0;
    SDL_FlightRecorderConfig cfg;
    SDL_FlightRecorderStats stats;
    SDL_Event ev;
    Uint32 user_type;
    int dummy_ptr_target = 42;
    (void)arg;

    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    user_type = SDL_RegisterEvents(1);
    SDLTest_AssertCheck(user_type >= SDL_EVENT_USER, "Registered user event type: 0x%" SDL_PRIx32, user_type);

    rec_io = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(rec_io != NULL, "Created dynamic memory IOStream for recording");
    if (!rec_io) {
        return TEST_ABORTED;
    }

    SDL_zero(cfg);
    cfg.flags = SDL_FLIGHT_RECORDER_FLAG_ALL;
    cfg.initial_seed = 0x123456789ABCDEF0ULL;
    cfg.app_name = "testautomation_flightrecorder";

    SDLTest_AssertCheck(SDL_StartFlightRecordingIO(rec_io, false, &cfg), "SDL_StartFlightRecordingIO succeeded (%s)", SDL_GetError());
    SDLTest_AssertCheck(SDL_GetFlightRecorderMode() == SDL_FLIGHT_RECORDER_MODE_RECORD, "Mode is RECORD");

    /* Frame 0: keyboard + mouse motion + text input + drop event */
    {
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.timestamp = 1000001ULL;
        e.key.windowID = 7;
        e.key.scancode = SDL_SCANCODE_W;
        e.key.key = SDLK_W;
        e.key.mod = SDL_KMOD_LSHIFT;
        e.key.down = true;
        e.key.repeat = false;
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed KEY_DOWN");

        SDL_zero(e);
        e.type = SDL_EVENT_MOUSE_MOTION;
        e.motion.timestamp = 1000250ULL;
        e.motion.windowID = 7;
        e.motion.x = 320.5f;
        e.motion.y = 240.25f;
        e.motion.xrel = -4.5f;
        e.motion.yrel = 12.75f;
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed MOUSE_MOTION");

        SDL_zero(e);
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.timestamp = 1000500ULL;
        e.text.windowID = 7;
        e.text.text = "Hello SDL-SZ UTF8!";
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed TEXT_INPUT");

        SDL_zero(e);
        e.type = SDL_EVENT_DROP_FILE;
        e.drop.timestamp = 1000750ULL;
        e.drop.windowID = 7;
        e.drop.x = 10.0f;
        e.drop.y = 20.0f;
        e.drop.source = "FinderApp";
        e.drop.data = "/tmp/demo_level.map";
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed DROP_FILE");

        int polled = 0;
        while (SDL_PollEvent(&ev)) {
            polled++;
        }
        SDLTest_AssertCheck(polled == 4, "Polled 4 events in record frame 0, got %d", polled);
        SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Stepped record frame 0");
    }

    /* Frame 1: text editing + candidates + clipboard + notification + user event */
    {
        static const char *const kCandidates[3] = { "alpha", "beta", "gamma" };
        static const char *kMimes[2] = { "text/plain", "image/png" };
        SDL_Event e;

        SDL_zero(e);
        e.type = SDL_EVENT_TEXT_EDITING;
        e.edit.timestamp = 2000100ULL;
        e.edit.windowID = 9;
        e.edit.text = "comp_text";
        e.edit.start = 2;
        e.edit.length = 4;
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed TEXT_EDITING");

        SDL_zero(e);
        e.type = SDL_EVENT_TEXT_EDITING_CANDIDATES;
        e.edit_candidates.timestamp = 2000200ULL;
        e.edit_candidates.windowID = 9;
        e.edit_candidates.candidates = kCandidates;
        e.edit_candidates.num_candidates = 3;
        e.edit_candidates.selected_candidate = 1;
        e.edit_candidates.horizontal = true;
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed TEXT_EDITING_CANDIDATES");

        SDL_zero(e);
        e.type = SDL_EVENT_CLIPBOARD_UPDATE;
        e.clipboard.timestamp = 2000300ULL;
        e.clipboard.owner = true;
        e.clipboard.num_mime_types = 2;
        e.clipboard.mime_types = kMimes;
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed CLIPBOARD_UPDATE");

        SDL_zero(e);
        e.type = SDL_EVENT_NOTIFICATION_ACTION_INVOKED;
        e.notification.timestamp = 2000400ULL;
        e.notification.which = 13;
        e.notification.action_id = "reply_now";
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed NOTIFICATION_ACTION_INVOKED");

        SDL_zero(e);
        e.type = user_type;
        e.user.timestamp = 2000500ULL;
        e.user.windowID = 9;
        e.user.code = 777;
        e.user.data1 = &dummy_ptr_target;
        e.user.data2 = &dummy_ptr_target;
        SDLTest_AssertCheck(SDL_PushEvent(&e), "Pushed USER event");

        int polled = 0;
        while (SDL_PollEvent(&ev)) {
            polled++;
        }
        SDLTest_AssertCheck(polled == 5, "Polled 5 events in record frame 1, got %d", polled);
        SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Stepped record frame 1");
    }

    SDLTest_AssertCheck(SDL_StopFlightRecorder(), "SDL_StopFlightRecorder succeeded");
    SDLTest_AssertCheck(SDL_GetFlightRecorderMode() == SDL_FLIGHT_RECORDER_MODE_OFF, "Mode is OFF after stop");

    trace_bytes = getDynamicMemBytes(rec_io, &trace_len);
    SDLTest_AssertCheck(trace_bytes != NULL && trace_len > 64, "Captured valid trace (%u bytes)", (unsigned)trace_len);

    /* Offline validation check */
    SDL_zero(stats);
    {
        SDL_IOStream *val_io = SDL_IOFromConstMem(trace_bytes, trace_len);
        SDLTest_AssertCheck(SDL_ValidateFlightRecordingIO(val_io, true, &stats), "Trace passes offline validation (%s)", SDL_GetError());
        SDLTest_AssertCheck(stats.event_count == 9, "Validated event_count == 9, got %llu", (unsigned long long)stats.event_count);
        SDLTest_AssertCheck(stats.frame_count == 2, "Validated frame_count == 2, got %llu", (unsigned long long)stats.frame_count);
    }

    /* Deterministic Replay */
    {
        SDL_IOStream *rep_io = SDL_IOFromConstMem(trace_bytes, trace_len);
        SDLTest_AssertCheck(SDL_StartFlightReplayIO(rep_io, true, NULL), "SDL_StartFlightReplayIO succeeded (%s)", SDL_GetError());
        SDLTest_AssertCheck(SDL_GetFlightRecorderMode() == SDL_FLIGHT_RECORDER_MODE_REPLAY, "Mode is REPLAY");

        /* Frame 0 replay */
        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_KEY_DOWN, "Replayed KEY_DOWN");
        SDLTest_AssertCheck(ev.key.timestamp == 1000001ULL && ev.key.scancode == SDL_SCANCODE_W && ev.key.mod == SDL_KMOD_LSHIFT && ev.key.down, "KEY_DOWN fields match");

        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_MOUSE_MOTION, "Replayed MOUSE_MOTION");
        SDLTest_AssertCheck(ev.motion.timestamp == 1000250ULL && ev.motion.x == 320.5f && ev.motion.y == 240.25f && ev.motion.xrel == -4.5f && ev.motion.yrel == 12.75f, "MOUSE_MOTION fields match");

        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_TEXT_INPUT, "Replayed TEXT_INPUT");
        SDLTest_AssertCheck(ev.text.timestamp == 1000500ULL && ev.text.text != NULL && SDL_strcmp(ev.text.text, "Hello SDL-SZ UTF8!") == 0, "TEXT_INPUT payload matches");

        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_DROP_FILE, "Replayed DROP_FILE");
        SDLTest_AssertCheck(ev.drop.timestamp == 1000750ULL && ev.drop.source != NULL && SDL_strcmp(ev.drop.source, "FinderApp") == 0 && ev.drop.data != NULL && SDL_strcmp(ev.drop.data, "/tmp/demo_level.map") == 0, "DROP_FILE strings match");

        SDLTest_AssertCheck(!SDL_PollEvent(&ev), "No extra events in replay frame 0");
        SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Stepped replay frame 0");

        /* Frame 1 replay */
        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_TEXT_EDITING, "Replayed TEXT_EDITING");
        SDLTest_AssertCheck(ev.edit.text != NULL && SDL_strcmp(ev.edit.text, "comp_text") == 0 && ev.edit.start == 2 && ev.edit.length == 4, "TEXT_EDITING matches");

        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_TEXT_EDITING_CANDIDATES, "Replayed TEXT_EDITING_CANDIDATES");
        SDLTest_AssertCheck(ev.edit_candidates.num_candidates == 3 && ev.edit_candidates.candidates != NULL &&
                            SDL_strcmp(ev.edit_candidates.candidates[0], "alpha") == 0 &&
                            SDL_strcmp(ev.edit_candidates.candidates[1], "beta") == 0 &&
                            SDL_strcmp(ev.edit_candidates.candidates[2], "gamma") == 0 &&
                            ev.edit_candidates.selected_candidate == 1 && ev.edit_candidates.horizontal,
                            "TEXT_EDITING_CANDIDATES strings match");

        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_CLIPBOARD_UPDATE, "Replayed CLIPBOARD_UPDATE");
        SDLTest_AssertCheck(ev.clipboard.owner == true && ev.clipboard.num_mime_types == 2 && ev.clipboard.mime_types != NULL &&
                            SDL_strcmp(ev.clipboard.mime_types[0], "text/plain") == 0 &&
                            SDL_strcmp(ev.clipboard.mime_types[1], "image/png") == 0,
                            "CLIPBOARD_UPDATE mimes match");

        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == SDL_EVENT_NOTIFICATION_ACTION_INVOKED, "Replayed NOTIFICATION_ACTION_INVOKED");
        SDLTest_AssertCheck(ev.notification.which == 13 && ev.notification.action_id != NULL && SDL_strcmp(ev.notification.action_id, "reply_now") == 0, "NOTIFICATION action_id matches");

        SDLTest_AssertCheck(SDL_PollEvent(&ev) && ev.type == user_type, "Replayed USER event");
        SDLTest_AssertCheck(ev.user.code == 777 && ev.user.windowID == 9 && ev.user.data1 == NULL && ev.user.data2 == NULL, "USER event preserves scalar fields and zeroes raw pointers");

        SDLTest_AssertCheck(!SDL_PollEvent(&ev), "No extra events in replay frame 1");
        SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Stepped replay frame 1");

        SDLTest_AssertCheck(SDL_GetFlightRecorderStats(&stats), "Got replay stats");
        SDLTest_AssertCheck(stats.replay_finished, "Replay finished cleanly");
        SDLTest_AssertCheck(stats.event_count == 9, "Replayed event_count == 9");
        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped replay");
    }

    SDL_CloseIO(rec_io);
    return TEST_COMPLETED;
}

/**
 * Verify bit-exact replay of SDL_GetTicksNS, SDL_GetTicks,
 * SDL_GetPerformanceCounter, SDL_GetPerformanceFrequency, and SDL_srand/SDL_rand*.
 */
static int SDLCALL flightrecorder_testClockAndRandomDeterminism(void *arg)
{
    SDL_IOStream *rec_io = SDL_IOFromDynamicMem();
    const Uint8 *trace_bytes = NULL;
    size_t trace_len = 0;
    Uint64 rec_ticks_ns[32];
    Uint64 rec_ticks_ms[8];
    Uint64 rec_perf[16];
    Uint64 rec_freq = 0;
    Uint32 rec_rand_bits[24];
    float rec_randf[8];
    int i;
    (void)arg;

    SDLTest_AssertCheck(rec_io != NULL, "Created dynamic IOStream");
    if (!rec_io) {
        return TEST_ABORTED;
    }

    SDLTest_AssertCheck(SDL_StartFlightRecordingIO(rec_io, false, NULL), "Started recording");

    /* Record rapid ticks (exercises RLE coalescing), ms ticks, perf counter, and PRNG */
    rec_freq = SDL_GetPerformanceFrequency();
    for (i = 0; i < 32; ++i) {
        rec_ticks_ns[i] = SDL_GetTicksNS();
        if (i == 15) {
            SDL_Delay(2);
        }
    }
    for (i = 0; i < 8; ++i) {
        rec_ticks_ms[i] = SDL_GetTicks();
    }
    for (i = 0; i < 16; ++i) {
        rec_perf[i] = SDL_GetPerformanceCounter();
    }

    /* Mix initial captured PRNG state, explicit reseed, and auto-reseed SDL_srand(0) */
    for (i = 0; i < 8; ++i) {
        rec_rand_bits[i] = SDL_rand_bits();
    }
    SDL_srand(0xCAFEBABE12345678ULL);
    for (i = 8; i < 16; ++i) {
        rec_rand_bits[i] = SDL_rand_bits();
    }
    SDL_srand(0);
    for (i = 16; i < 24; ++i) {
        rec_rand_bits[i] = SDL_rand_bits();
    }
    for (i = 0; i < 8; ++i) {
        rec_randf[i] = SDL_randf();
    }

    SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped recording");
    trace_bytes = getDynamicMemBytes(rec_io, &trace_len);

    /* Advance real wall-clock and scramble PRNG before replay */
    SDL_Delay(5);
    SDL_srand(0xDEADBEEFCAFE0001ULL);
    (void)SDL_rand_bits();

    {
        SDL_IOStream *rep_io = SDL_IOFromConstMem(trace_bytes, trace_len);
        SDLTest_AssertCheck(SDL_StartFlightReplayIO(rep_io, true, NULL), "Started replay");

        SDLTest_AssertCheck(SDL_GetPerformanceFrequency() == rec_freq, "Performance frequency matches exactly");
        for (i = 0; i < 32; ++i) {
            const Uint64 got = SDL_GetTicksNS();
            SDLTest_AssertCheck(got == rec_ticks_ns[i], "ticks_ns[%d] bit-identical (expected %llu, got %llu)", i, (unsigned long long)rec_ticks_ns[i], (unsigned long long)got);
        }
        for (i = 0; i < 8; ++i) {
            const Uint64 got = SDL_GetTicks();
            SDLTest_AssertCheck(got == rec_ticks_ms[i], "ticks_ms[%d] bit-identical (expected %llu, got %llu)", i, (unsigned long long)rec_ticks_ms[i], (unsigned long long)got);
        }
        for (i = 0; i < 16; ++i) {
            const Uint64 got = SDL_GetPerformanceCounter();
            SDLTest_AssertCheck(got == rec_perf[i], "perf[%d] bit-identical (expected %llu, got %llu)", i, (unsigned long long)rec_perf[i], (unsigned long long)got);
        }

        for (i = 0; i < 8; ++i) {
            const Uint32 got = SDL_rand_bits();
            SDLTest_AssertCheck(got == rec_rand_bits[i], "initial rand_bits[%d] bit-identical", i);
        }
        SDL_srand(0xCAFEBABE12345678ULL);
        for (i = 8; i < 16; ++i) {
            const Uint32 got = SDL_rand_bits();
            SDLTest_AssertCheck(got == rec_rand_bits[i], "explicit reseed rand_bits[%d] bit-identical", i);
        }
        SDL_srand(0);
        for (i = 16; i < 24; ++i) {
            const Uint32 got = SDL_rand_bits();
            SDLTest_AssertCheck(got == rec_rand_bits[i], "auto-reseed SDL_srand(0) rand_bits[%d] bit-identical", i);
        }
        for (i = 0; i < 8; ++i) {
            const float got = SDL_randf();
            SDLTest_AssertCheck(got == rec_randf[i], "randf[%d] bit-identical", i);
        }

        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped replay");
    }

    SDL_CloseIO(rec_io);
    return TEST_COMPLETED;
}

/**
 * Verify state-hash checkpoint recording, exact replay verification, and
 * divergence callback reporting on mismatch.
 */
static int SDLCALL flightrecorder_testStateHashAndDivergence(void *arg)
{
    SDL_IOStream *rec_io = SDL_IOFromDynamicMem();
    const Uint8 *trace_bytes = NULL;
    size_t trace_len = 0;
    SDL_FlightRecorderStats stats;
    DivergenceCapture div_cap;
    (void)arg;

    SDLTest_AssertCheck(rec_io != NULL, "Created dynamic IOStream");
    if (!rec_io) {
        return TEST_ABORTED;
    }

    SDLTest_AssertCheck(SDL_StartFlightRecordingIO(rec_io, false, NULL), "Started recording");
    for (Uint64 f = 0; f < 5; ++f) {
        char label[32];
        SDL_snprintf(label, sizeof(label), "frame_%llu", (unsigned long long)f);
        SDLTest_AssertCheck(SDL_AddFlightRecorderMarker(label), "Added marker %s", label);
        SDLTest_AssertCheck(SDL_AddFlightRecorderStateHash(0x1000ULL + f * 0x111ULL), "Recorded state hash %llu", (unsigned long long)f);
        SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Stepped frame %llu", (unsigned long long)f);
    }
    SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped recording");

    trace_bytes = getDynamicMemBytes(rec_io, &trace_len);

    /* Replay 1: all state hashes match */
    {
        SDL_IOStream *rep_io = SDL_IOFromConstMem(trace_bytes, trace_len);
        SDL_zero(div_cap);
        SDL_SetFlightRecorderDivergenceCallback(testDivergenceCallback, &div_cap);
        SDLTest_AssertCheck(SDL_StartFlightReplayIO(rep_io, true, NULL), "Started matching replay");
        for (Uint64 f = 0; f < 5; ++f) {
            SDLTest_AssertCheck(SDL_AddFlightRecorderMarker("replay"), "Matched marker %llu", (unsigned long long)f);
            SDLTest_AssertCheck(SDL_AddFlightRecorderStateHash(0x1000ULL + f * 0x111ULL), "Matched state hash %llu", (unsigned long long)f);
            SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Stepped replay frame %llu", (unsigned long long)f);
        }
        SDLTest_AssertCheck(SDL_GetFlightRecorderStats(&stats), "Got stats");
        SDLTest_AssertCheck(stats.divergence_count == 0 && div_cap.call_count == 0, "Zero divergences on matching replay");
        SDLTest_AssertCheck(stats.replay_finished, "Replay finished flag set");
        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped matching replay");
    }

    /* Replay 2: inject divergence at checkpoint 2 */
    {
        SDL_IOStream *rep_io = SDL_IOFromConstMem(trace_bytes, trace_len);
        SDL_zero(div_cap);
        SDL_SetFlightRecorderDivergenceCallback(testDivergenceCallback, &div_cap);
        SDLTest_AssertCheck(SDL_StartFlightReplayIO(rep_io, true, NULL), "Started diverging replay");

        SDLTest_AssertCheck(SDL_AddFlightRecorderStateHash(0x1000ULL), "Checkpoint 0 matches");
        SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Frame 0");
        SDLTest_AssertCheck(SDL_AddFlightRecorderStateHash(0x1111ULL), "Checkpoint 1 matches");
        SDLTest_AssertCheck(SDL_StepFlightRecorderFrame(), "Frame 1");
        SDLTest_AssertCheck(!SDL_AddFlightRecorderStateHash(0xBADBADBADULL), "Checkpoint 2 returns false on mismatch");
        SDLTest_AssertCheck(div_cap.call_count == 1, "Divergence callback invoked once");
        SDLTest_AssertCheck(div_cap.last.checkpoint_index == 2 && div_cap.last.frame_index == 2 &&
                            div_cap.last.expected_hash == 0x1222ULL && div_cap.last.actual_hash == 0xBADBADBADULL,
                            "Divergence details exact");

        SDLTest_AssertCheck(SDL_GetFlightRecorderStats(&stats), "Got stats after divergence");
        SDLTest_AssertCheck(stats.divergence_count == 1 && stats.last_divergence.checkpoint_index == 2, "Stats record divergence");
        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped diverging replay");
    }

    SDL_CloseIO(rec_io);
    return TEST_COMPLETED;
}

/**
 * Verify bounded in-memory ring-buffer wraparound, live non-destructive
 * snapshot dumping, offline validation, and replayability of the surviving tail.
 */
static int SDLCALL flightrecorder_testRingBufferAndDump(void *arg)
{
    SDL_FlightRecorderConfig cfg;
    SDL_FlightRecorderStats stats;
    SDL_IOStream *dump_io = NULL;
    const Uint8 *dump_bytes = NULL;
    size_t dump_len = 0;
    int i;
    (void)arg;

    SDL_zero(cfg);
    cfg.flags = SDL_FLIGHT_RECORDER_FLAG_ALL;
    cfg.ring_capacity = 4096u; /* Small ring to force many wraparound evictions */
    cfg.initial_seed = 0x5555AAAA11112222ULL;

    SDLTest_AssertCheck(SDL_StartFlightRingBuffer(&cfg), "Started 4 KiB ring buffer");
    SDLTest_AssertCheck(SDL_GetFlightRecorderMode() == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER, "Mode is RINGBUFFER");

    for (i = 0; i < 200; ++i) {
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.timestamp = 500000ULL + (Uint64)i * 1000ULL;
        e.key.scancode = SDL_SCANCODE_A;
        e.key.key = SDLK_A;
        e.key.down = true;
        SDL_PushEvent(&e);
        (void)SDL_GetTicksNS();
        if ((i % 25) == 0) {
            SDL_srand(1000ULL + (Uint64)i);
        }
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        SDL_StepFlightRecorderFrame();
    }

    SDLTest_AssertCheck(SDL_GetFlightRecorderStats(&stats), "Got ringbuffer stats");
    SDLTest_AssertCheck(stats.ring_overwrites > 0, "Ring buffer evicted oldest records (overwrites=%llu)", (unsigned long long)stats.ring_overwrites);

    dump_io = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(dump_io != NULL, "Created dump IOStream");
    SDLTest_AssertCheck(SDL_DumpFlightRecorderRingBufferIO(dump_io, false), "Dumped ringbuffer snapshot (%s)", SDL_GetError());
    SDLTest_AssertCheck(SDL_GetFlightRecorderMode() == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER, "Ring buffer stays active after dump");

    SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped ring buffer");

    dump_bytes = getDynamicMemBytes(dump_io, &dump_len);
    SDLTest_AssertCheck(dump_bytes != NULL && dump_len > 64, "Snapshot non-empty (%u bytes)", (unsigned)dump_len);

    {
        SDL_FlightRecorderStats val_stats;
        SDL_IOStream *val_io = SDL_IOFromConstMem(dump_bytes, dump_len);
        SDLTest_AssertCheck(SDL_ValidateFlightRecordingIO(val_io, true, &val_stats), "Ringbuffer snapshot passes strict validation (%s)", SDL_GetError());
        SDLTest_AssertCheck(val_stats.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER, "Snapshot tagged FROM_RINGBUFFER");
        SDLTest_AssertCheck(val_stats.event_count > 0, "Snapshot retained recent events (%llu)", (unsigned long long)val_stats.event_count);

        /* Confirm snapshot replays cleanly and delivers valid recorded events */
        SDL_IOStream *rep_io = SDL_IOFromConstMem(dump_bytes, dump_len);
        SDLTest_AssertCheck(SDL_StartFlightReplayIO(rep_io, true, NULL), "Ringbuffer snapshot starts replay cleanly");
        int replayed_events = 0;
        for (int p = 0; p < 500; ++p) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_A) {
                    replayed_events++;
                }
            }
            SDL_GetFlightRecorderStats(&stats);
            if (stats.event_count >= val_stats.event_count) {
                break;
            }
        }
        SDLTest_AssertCheck(replayed_events == (int)val_stats.event_count, "Replayed all %llu surviving ringbuffer events (got %d)", (unsigned long long)val_stats.event_count, replayed_events);
        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped ringbuffer snapshot replay");
    }

    SDL_CloseIO(dump_io);
    return TEST_COMPLETED;
}

/**
 * Verify deterministic SDL_AsyncIO completion ordering across record & replay.
 */
static int SDLCALL flightrecorder_testAsyncIODeterministicOrder(void *arg)
{
    char *temp_dir = SDL_CreateTempDirectory();
    char path_a[512];
    char path_b[512];
    SDL_IOStream *rec_io = NULL;
    const Uint8 *trace_bytes = NULL;
    size_t trace_len = 0;
    int rec_order[2] = { 0, 0 };
    int rep_order[2] = { 0, 0 };
    (void)arg;

    SDLTest_AssertCheck(temp_dir != NULL, "Created temp directory for AsyncIO test");
    if (!temp_dir) {
        return TEST_ABORTED;
    }

    SDL_snprintf(path_a, sizeof(path_a), "%sa.bin", temp_dir);
    SDL_snprintf(path_b, sizeof(path_b), "%sb.bin", temp_dir);

    {
        SDL_IOStream *fa = SDL_IOFromFile(path_a, "wb");
        SDL_IOStream *fb = SDL_IOFromFile(path_b, "wb");
        SDLTest_AssertCheck(fa != NULL && fb != NULL, "Created temp files");
        if (fa) {
            SDL_WriteIO(fa, "AAAA1111", 8);
            SDL_CloseIO(fa);
        }
        if (fb) {
            SDL_WriteIO(fb, "BBBB2222", 8);
            SDL_CloseIO(fb);
        }
    }

    rec_io = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(rec_io != NULL, "Created recording IO");
    SDLTest_AssertCheck(SDL_StartFlightRecordingIO(rec_io, false, NULL), "Started recording");

    {
        SDL_AsyncIOQueue *q = SDL_CreateAsyncIOQueue();
        SDL_AsyncIO *ioa = SDL_AsyncIOFromFile(path_a, "r");
        SDL_AsyncIO *iob = SDL_AsyncIOFromFile(path_b, "r");
        char bufa[16];
        char bufb[16];
        SDL_AsyncIOOutcome out;
        int got = 0;

        SDLTest_AssertCheck(q && ioa && iob, "Opened AsyncIO handles & queue");
        if (q && ioa && iob) {
            SDLTest_AssertCheck(SDL_ReadAsyncIO(ioa, bufa, 0, 8, q, (void *)(uintptr_t)1), "Queued read A");
            SDLTest_AssertCheck(SDL_ReadAsyncIO(iob, bufb, 0, 8, q, (void *)(uintptr_t)2), "Queued read B");
            while (got < 2 && SDL_WaitAsyncIOResult(q, &out, 5000)) {
                rec_order[got++] = (int)(uintptr_t)out.userdata;
            }
            SDLTest_AssertCheck(got == 2, "Received both recorded AsyncIO outcomes");
            SDLTest_AssertCheck(SDL_CloseAsyncIO(ioa, false, q, NULL), "Closed A");
            SDLTest_AssertCheck(SDL_CloseAsyncIO(iob, false, q, NULL), "Closed B");
            SDL_WaitAsyncIOResult(q, &out, 5000);
            SDL_WaitAsyncIOResult(q, &out, 5000);
        }
        SDL_DestroyAsyncIOQueue(q);
    }

    SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped recording");
    trace_bytes = getDynamicMemBytes(rec_io, &trace_len);

    {
        SDL_IOStream *rep_io = SDL_IOFromConstMem(trace_bytes, trace_len);
        SDLTest_AssertCheck(SDL_StartFlightReplayIO(rep_io, true, NULL), "Started AsyncIO replay");

        SDL_AsyncIOQueue *q = SDL_CreateAsyncIOQueue();
        SDL_AsyncIO *ioa = SDL_AsyncIOFromFile(path_a, "r");
        SDL_AsyncIO *iob = SDL_AsyncIOFromFile(path_b, "r");
        char bufa[16];
        char bufb[16];
        SDL_AsyncIOOutcome out;
        int got = 0;

        if (q && ioa && iob) {
            SDLTest_AssertCheck(SDL_ReadAsyncIO(ioa, bufa, 0, 8, q, (void *)(uintptr_t)1), "Replay queued read A");
            SDLTest_AssertCheck(SDL_ReadAsyncIO(iob, bufb, 0, 8, q, (void *)(uintptr_t)2), "Replay queued read B");
            while (got < 2 && SDL_WaitAsyncIOResult(q, &out, 5000)) {
                rep_order[got++] = (int)(uintptr_t)out.userdata;
            }
            SDLTest_AssertCheck(got == 2 && rep_order[0] == rec_order[0] && rep_order[1] == rec_order[1],
                                "AsyncIO replay order matches recorded order ([%d,%d] vs [%d,%d])",
                                rep_order[0], rep_order[1], rec_order[0], rec_order[1]);
            SDL_CloseAsyncIO(ioa, false, q, NULL);
            SDL_CloseAsyncIO(iob, false, q, NULL);
            SDL_WaitAsyncIOResult(q, &out, 5000);
            SDL_WaitAsyncIOResult(q, &out, 5000);
        }
        SDL_DestroyAsyncIOQueue(q);
        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped AsyncIO replay");
    }

    SDL_CloseIO(rec_io);
    SDL_RemovePath(path_a);
    SDL_RemovePath(path_b);
    SDL_RemovePath(temp_dir);
    SDL_free(temp_dir);
    return TEST_COMPLETED;
}

/**
 * Verify strict untrusted-input validation rejects every malformed, corrupted,
 * truncated, and boundary-violating .sdlrec trace safely.
 */
static int SDLCALL flightrecorder_testValidationAndSecurity(void *arg)
{
    SDL_IOStream *rec_io = SDL_IOFromDynamicMem();
    const Uint8 *valid_bytes = NULL;
    size_t valid_len = 0;
    Uint8 *mut = NULL;
    (void)arg;

    /* Build a valid baseline trace */
    SDLTest_AssertCheck(SDL_StartFlightRecordingIO(rec_io, false, NULL), "Recorded baseline trace");
    {
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.timestamp = 42;
        e.text.text = "secure";
        SDL_PushEvent(&e);
        (void)SDL_GetTicksNS();
        SDL_AddFlightRecorderStateHash(0xABCDULL);
        SDL_StepFlightRecorderFrame();
    }
    SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped baseline trace");
    valid_bytes = getDynamicMemBytes(rec_io, &valid_len);
    SDLTest_AssertCheck(valid_bytes && valid_len > 64, "Baseline valid trace len=%u", (unsigned)valid_len);

    mut = (Uint8 *)SDL_malloc(valid_len + 16);
    SDLTest_AssertCheck(mut != NULL, "Allocated mutation scratch buffer");
    if (!mut) {
        SDL_CloseIO(rec_io);
        return TEST_ABORTED;
    }

    /* 1. Empty / short header */
    {
        SDL_IOStream *io = SDL_IOFromConstMem("SDLREC01", 8);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(io, true, NULL), "Rejected truncated 8-byte file");
    }

    /* 2. Bad magic */
    SDL_memcpy(mut, valid_bytes, valid_len);
    mut[0] = 'X';
    {
        SDL_IOStream *io = SDL_IOFromConstMem(mut, valid_len);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(io, true, NULL), "Rejected corrupted magic");
    }

    /* 3. Bad version (even with recomputed header CRC32) */
    SDL_memcpy(mut, valid_bytes, valid_len);
    mut[8] = 99;
    {
        Uint32 crc = SDL_crc32(0, mut, 60);
        mut[60] = (Uint8)(crc & 0xFFu);
        mut[61] = (Uint8)((crc >> 8) & 0xFFu);
        mut[62] = (Uint8)((crc >> 16) & 0xFFu);
        mut[63] = (Uint8)((crc >> 24) & 0xFFu);
        SDL_IOStream *io = SDL_IOFromConstMem(mut, valid_len);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(io, true, NULL), "Rejected unsupported version");
    }

    /* 4. Header CRC32 tamper */
    SDL_memcpy(mut, valid_bytes, valid_len);
    mut[63] ^= 0x01u;
    {
        SDL_IOStream *io = SDL_IOFromConstMem(mut, valid_len);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(io, true, NULL), "Rejected header CRC32 tamper");
    }

    /* 5. Payload byte tamper (stream CRC32 mismatch in footer) */
    SDL_memcpy(mut, valid_bytes, valid_len);
    mut[64] ^= 0x80u;
    {
        SDL_IOStream *io = SDL_IOFromConstMem(mut, valid_len);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(io, true, NULL), "Rejected payload tamper via stream CRC32");
    }

    /* 6. Trailing garbage bytes after footer */
    SDL_memcpy(mut, valid_bytes, valid_len);
    mut[valid_len] = 0x01u;
    {
        SDL_IOStream *io = SDL_IOFromConstMem(mut, valid_len + 1);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(io, true, NULL), "Rejected trailing bytes after footer");
    }

    /* 7. Missing footer (truncated right before footer) */
    {
        SDL_IOStream *io = SDL_IOFromConstMem(valid_bytes, valid_len - 10);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(io, true, NULL), "Rejected truncated footer");
    }

    /* 8. Runaway 11-byte varint + unknown tag crafted with valid header CRC */
    {
        Uint8 crafted[96];
        SDL_memcpy(crafted, valid_bytes, 64);
        /* Clear HAS_FOOTER so parser reaches record parsing directly */
        crafted[20] = 0;
        crafted[56] = 0; /* app_name_len = 0 */
        Uint32 hcrc = SDL_crc32(0, crafted, 60);
        crafted[60] = (Uint8)(hcrc & 0xFFu);
        crafted[61] = (Uint8)((hcrc >> 8) & 0xFFu);
        crafted[62] = (Uint8)((hcrc >> 16) & 0xFFu);
        crafted[63] = (Uint8)((hcrc >> 24) & 0xFFu);

        /* Unknown tag 0x77 */
        crafted[64] = 0x77u;
        crafted[65] = 0x00u;
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(crafted, 66), true, NULL), "Rejected unknown record tag");

        /* Runaway 11-byte varint payload length */
        crafted[64] = 0x01u;
        SDL_memset(crafted + 65, 0xFFu, 11);
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(crafted, 76), true, NULL), "Rejected runaway 11-byte varint");

        /* Invalid event type SDL_EVENT_POLL_SENTINEL */
        crafted[64] = 0x02u; /* EVENT */
        crafted[65] = 0x08u; /* payload len */
        crafted[66] = (Uint8)(SDL_EVENT_POLL_SENTINEL & 0xFFu);
        crafted[67] = (Uint8)((SDL_EVENT_POLL_SENTINEL >> 8) & 0xFFu);
        crafted[68] = 0;
        crafted[69] = 0;
        crafted[70] = 0;
        crafted[71] = 0;
        crafted[72] = 0;
        crafted[73] = 0;
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(crafted, 74), true, NULL), "Rejected SDL_EVENT_POLL_SENTINEL event");

        /* Oversized string array count (> 256) in CLIPBOARD_UPDATE */
        crafted[64] = 0x02u; /* EVENT */
        crafted[65] = 10u;   /* payload len */
        crafted[66] = (Uint8)(SDL_EVENT_CLIPBOARD_UPDATE & 0xFFu);
        crafted[67] = (Uint8)((SDL_EVENT_CLIPBOARD_UPDATE >> 8) & 0xFFu);
        crafted[68] = 0;
        crafted[69] = 0;
        crafted[70] = 0;     /* ts */
        crafted[71] = 0;     /* raw_len */
        crafted[72] = 5u;    /* SDLREC_EVSTR_CLIPBOARD */
        crafted[73] = 0x81u; /* varint 257 */
        crafted[74] = 0x02u;
        crafted[75] = 0x00u;
        SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(crafted, 76), true, NULL), "Rejected oversized clipboard MIME array (>256)");
    }

    SDL_free(mut);
    SDL_CloseIO(rec_io);
    return TEST_COMPLETED;
}

/**
 * Verify parameter validation, double-start guards, marker length limits, and
 * path-based hint fallback.
 */
static int SDLCALL flightrecorder_testParameterValidation(void *arg)
{
    char *temp_dir = SDL_CreateTempDirectory();
    char trace_path[512];
    char big_marker[1030];
    SDL_FlightRecorderStats stats;
    (void)arg;

    SDLTest_AssertCheck(!SDL_StartFlightRecordingIO(NULL, false, NULL), "Reject NULL dst IO");
    SDLTest_AssertCheck(!SDL_StartFlightReplayIO(NULL, false, NULL), "Reject NULL src IO");
    SDLTest_AssertCheck(!SDL_DumpFlightRecorderRingBufferIO(NULL, false), "Reject NULL dump dst IO");
    SDLTest_AssertCheck(!SDL_ValidateFlightRecording(NULL, NULL), "Reject NULL validate path");
    SDLTest_AssertCheck(!SDL_ValidateFlightRecordingIO(NULL, false, NULL), "Reject NULL validate IO");
    SDLTest_AssertCheck(!SDL_GetFlightRecorderStats(NULL), "Reject NULL stats pointer");
    SDLTest_AssertCheck(!SDL_AddFlightRecorderMarker(NULL), "Reject NULL marker label");
    SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopping when OFF returns true");

    SDL_memset(big_marker, 'M', sizeof(big_marker) - 1);
    big_marker[sizeof(big_marker) - 1] = '\0';

    if (temp_dir) {
        char unused_path[512];
        SDL_snprintf(unused_path, sizeof(unused_path), "%sunused_dump.sdlrec", temp_dir);
        SDLTest_AssertCheck(!SDL_DumpFlightRecorderRingBuffer(unused_path), "Reject dump when not in ringbuffer mode");
        SDLTest_AssertCheck(!SDL_GetPathInfo(unused_path, NULL), "Rejected dump does not create file on disk");

        SDL_snprintf(trace_path, sizeof(trace_path), "%shint_test.sdlrec", temp_dir);
        SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH, trace_path);

        SDLTest_AssertCheck(SDL_StartFlightRecording(NULL, NULL), "SDL_StartFlightRecording(NULL) uses hint path");
        SDLTest_AssertCheck(!SDL_StartFlightRecording(unused_path, NULL), "Double-start recording rejected");
        SDLTest_AssertCheck(!SDL_GetPathInfo(unused_path, NULL), "Rejected double-start does not create file on disk");
        SDLTest_AssertCheck(!SDL_StartFlightRingBuffer(NULL), "Start ringbuffer while recording rejected");
        SDLTest_AssertCheck(!SDL_AddFlightRecorderMarker(big_marker), "Marker > 1024 bytes rejected");
        SDLTest_AssertCheck(SDL_AddFlightRecorderMarker("ok_marker"), "Valid marker accepted");
        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped file recording");

        SDLTest_AssertCheck(SDL_ValidateFlightRecording(trace_path, &stats), "File trace validated on disk");
        SDLTest_AssertCheck(stats.marker_count == 1, "Validated marker_count == 1");
        SDLTest_AssertCheck(SDL_StartFlightReplay(NULL, NULL), "SDL_StartFlightReplay(NULL) uses hint path");
        SDLTest_AssertCheck(SDL_StopFlightRecorder(), "Stopped file replay");

        SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH, "");
        SDL_RemovePath(trace_path);
        SDL_RemovePath(temp_dir);
        SDL_free(temp_dir);
    }

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

static const SDLTest_TestCaseReference flightrecorderTest1 = {
    flightrecorder_testEventRecordReplay, "flightrecorder_testEventRecordReplay",
    "Test deterministic event record/replay including all pointer-bearing event families", TEST_ENABLED
};

static const SDLTest_TestCaseReference flightrecorderTest2 = {
    flightrecorder_testClockAndRandomDeterminism, "flightrecorder_testClockAndRandomDeterminism",
    "Test bit-identical clock and PRNG record/replay", TEST_ENABLED
};

static const SDLTest_TestCaseReference flightrecorderTest3 = {
    flightrecorder_testStateHashAndDivergence, "flightrecorder_testStateHashAndDivergence",
    "Test state-hash checkpoints and divergence callback detection", TEST_ENABLED
};

static const SDLTest_TestCaseReference flightrecorderTest4 = {
    flightrecorder_testRingBufferAndDump, "flightrecorder_testRingBufferAndDump",
    "Test bounded ringbuffer wraparound, snapshot dump, validation, and replay", TEST_ENABLED
};

static const SDLTest_TestCaseReference flightrecorderTest5 = {
    flightrecorder_testAsyncIODeterministicOrder, "flightrecorder_testAsyncIODeterministicOrder",
    "Test deterministic SDL_AsyncIO completion ordering on replay", TEST_ENABLED
};

static const SDLTest_TestCaseReference flightrecorderTest6 = {
    flightrecorder_testValidationAndSecurity, "flightrecorder_testValidationAndSecurity",
    "Test untrusted .sdlrec validation against corruption, truncation, and bounds attacks", TEST_ENABLED
};

static const SDLTest_TestCaseReference flightrecorderTest7 = {
    flightrecorder_testParameterValidation, "flightrecorder_testParameterValidation",
    "Test parameter validation, double-start guards, and hint path fallback", TEST_ENABLED
};

static const SDLTest_TestCaseReference *flightrecorderTests[] = {
    &flightrecorderTest1,
    &flightrecorderTest2,
    &flightrecorderTest3,
    &flightrecorderTest4,
    &flightrecorderTest5,
    &flightrecorderTest6,
    &flightrecorderTest7,
    NULL
};

SDLTest_TestSuiteReference flightrecorderTestSuite = {
    "FlightRecorder",
    flightRecorderSetUp,
    flightrecorderTests,
    flightRecorderTearDown
};
