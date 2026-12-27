/*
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

/* White-box and adversarial regression tests for SDL_FlightRecorder (#289). */

#include "SDL_internal.h"
#include "core/SDL_flightrecorder_c.h"
#include "io/SDL_sysasyncio.h"
#include "../regression.h"

static const Uint8 *GetDynMem(SDL_IOStream *io, size_t *out_len)
{
    SDL_PropertiesID props = SDL_GetIOProperties(io);
    Sint64 sz = SDL_GetIOSize(io);
    *out_len = (sz > 0) ? (size_t)sz : 0;
    return (const Uint8 *)SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
}

static void clock_rle_compression_and_replay(void)
{
    enum { kSamples = 10000 };
    Uint64 *recorded = (Uint64 *)SDL_malloc(sizeof(Uint64) * kSamples);
    SDL_IOStream *rec_io = SDL_IOFromDynamicMem();
    SDL_FlightRecorderStats stats;
    const Uint8 *bytes = NULL;
    size_t len = 0;

    REQUIRE(recorded != NULL);
    REQUIRE(rec_io != NULL);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    REQUIRE(SDL_StartFlightRecordingIO(rec_io, false, NULL));
    for (int i = 0; i < kSamples; ++i) {
        recorded[i] = SDL_GetTicksNS();
    }
    REQUIRE(SDL_StopFlightRecorder());

    bytes = GetDynMem(rec_io, &len);
    REQUIRE(bytes != NULL && len > 64);

    /* Uncompressed 10,000 Uint64 timestamps would be 80,000+ bytes.
     * Even on 1ns-resolution clocks under sanitizers where consecutive deltas
     * rarely repeat identically, delta + varint encoding stays well under 64 KiB. */
    CHECK(len < 65536u);

    REQUIRE(SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(bytes, len), true, &stats));
    CHECK_INT(stats.clock_samples, kSamples);

    SDL_Delay(2);
    REQUIRE(SDL_StartFlightReplayIO(SDL_IOFromConstMem(bytes, len), true, NULL));
    for (int i = 0; i < kSamples; ++i) {
        const Uint64 got = SDL_GetTicksNS();
        if (got != recorded[i]) {
            CHECK_INT(got, recorded[i]);
            break;
        }
    }
    REQUIRE(SDL_GetFlightRecorderStats(&stats));
    CHECK(stats.replay_finished);
    CHECK_INT(stats.clock_samples, kSamples);
    REQUIRE(SDL_StopFlightRecorder());

    /* Also verify constant-delta RLE run collapse directly (10,000 samples -> < 512 bytes) */
    {
        SDL_IOStream *rle_io = SDL_IOFromDynamicMem();
        REQUIRE(rle_io != NULL);
        REQUIRE(SDL_StartFlightRecordingIO(rle_io, false, NULL));
        for (int i = 0; i < kSamples; ++i) {
            const Uint64 synthetic_ns = SDL_UINT64_C(1000000000) + (Uint64)i * SDL_UINT64_C(16666667);
            CHECK_INT(SDL_FlightRecorder_OnGetTicksNS(synthetic_ns), synthetic_ns);
        }
        REQUIRE(SDL_StopFlightRecorder());
        size_t rle_len = 0;
        const Uint8 *rle_bytes = GetDynMem(rle_io, &rle_len);
        REQUIRE(rle_bytes != NULL && rle_len > 64u);
        CHECK(rle_len < 512u);
        REQUIRE(SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(rle_bytes, rle_len), true, &stats));
        CHECK_INT(stats.clock_samples, kSamples);
        SDL_CloseIO(rle_io);
    }

    SDL_CloseIO(rec_io);
    SDL_free(recorded);
    SDL_Quit();
}

/* Deterministically prove that when replay expects AsyncIO completion order
 * [seq=2, seq=1] while the OS completes seq=1 BEFORE seq=2 is even submitted,
 * SDL_FlightRecorder stashes seq=1 and delivers [seq=2, seq=1] in exact order. */
static void out_of_order_asyncio_replay(void)
{
    char *temp_dir = SDL_CreateTempDirectory();
    char path_a[512];
    char path_b[512];
    SDL_IOStream *rec_io = SDL_IOFromDynamicMem();
    const Uint8 *bytes = NULL;
    size_t len = 0;

    REQUIRE(temp_dir != NULL);
    REQUIRE(rec_io != NULL);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    SDL_snprintf(path_a, sizeof(path_a), "%sfile_a.bin", temp_dir);
    SDL_snprintf(path_b, sizeof(path_b), "%sfile_b.bin", temp_dir);

    {
        SDL_IOStream *fa = SDL_IOFromFile(path_a, "wb");
        SDL_IOStream *fb = SDL_IOFromFile(path_b, "wb");
        REQUIRE(fa != NULL && fb != NULL);
        REQUIRE(SDL_WriteIO(fa, "FIRST___", 8) == 8);
        REQUIRE(SDL_WriteIO(fb, "SECOND__", 8) == 8);
        SDL_CloseIO(fa);
        SDL_CloseIO(fb);
    }

    /* Record a valid trace whose AsyncIO completion records are strictly [seq=2, seq=1]. */
    {
        SDL_FlightRecorderConfig cfg;
        SDL_zero(cfg);
        cfg.flags = SDL_FLIGHT_RECORDER_FLAG_ASYNCIO;
        REQUIRE(SDL_StartFlightRecordingIO(rec_io, false, &cfg));

        SDL_AsyncIOOutcome fake2;
        SDL_zero(fake2);
        fake2.type = SDL_ASYNCIO_TASK_READ;
        fake2.result = SDL_ASYNCIO_COMPLETE;
        fake2.bytes_requested = 8;
        fake2.bytes_transferred = 8;

        SDL_AsyncIOOutcome fake1 = fake2;

        SDL_FlightRecorder_OnAsyncIOCompleted(2, &fake2);
        SDL_FlightRecorder_OnAsyncIOCompleted(1, &fake1);
        REQUIRE(SDL_StopFlightRecorder());
    }

    bytes = GetDynMem(rec_io, &len);
    REQUIRE(bytes != NULL && len > 64);
    REQUIRE(SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(bytes, len), true, NULL));

    /* Submit the two reads in the opposite order from their recorded completions. */
    REQUIRE(SDL_StartFlightReplayIO(SDL_IOFromConstMem(bytes, len), true, NULL));
    {
        SDL_AsyncIOQueue *q = SDL_CreateAsyncIOQueue();
        SDL_AsyncIO *ioa = SDL_AsyncIOFromFile(path_a, "r");
        SDL_AsyncIO *iob = SDL_AsyncIOFromFile(path_b, "r");
        char bufa[16];
        char bufb[16];
        SDL_AsyncIOOutcome out;

        REQUIRE(q != NULL && ioa != NULL && iob != NULL);
        SDL_zeroa(bufa);
        SDL_zeroa(bufb);

        /* Task seq=1 submitted first */
        REQUIRE(SDL_ReadAsyncIO(ioa, bufa, 0, 8, q, (void *)(uintptr_t)101));
        const Uint64 deadline = SDL_GetTicks() + 5000;
        for (;;) {
            bool stashed;

            /* Poll until replay has held back seq=1. A fixed delay can expire before the OS finishes the read. */
            REQUIRE(!SDL_GetAsyncIOResult(q, &out));
            SDL_LockSpinlock(&q->flight_stash_lock);
            stashed = q->flight_stashed_head && q->flight_stashed_head->flight_seq_id == 1;
            SDL_UnlockSpinlock(&q->flight_stash_lock);
            if (stashed) {
                break;
            }
            REQUIRE(SDL_GetTicks() < deadline);
            SDL_Delay(1);
        }

        /* Now submit Task seq=2 */
        REQUIRE(SDL_ReadAsyncIO(iob, bufb, 0, 8, q, (void *)(uintptr_t)202));

        /* First delivered outcome MUST be seq=2 (userdata 202) */
        REQUIRE(SDL_WaitAsyncIOResult(q, &out, 5000));
        CHECK_INT((int)(uintptr_t)out.userdata, 202);
        CHECK(SDL_memcmp(bufb, "SECOND__", 8) == 0);

        /* Second delivered outcome MUST pop stashed seq=1 (userdata 101) immediately! */
        REQUIRE(SDL_GetAsyncIOResult(q, &out));
        CHECK_INT((int)(uintptr_t)out.userdata, 101);
        CHECK(SDL_memcmp(bufa, "FIRST___", 8) == 0);

        SDL_CloseAsyncIO(ioa, false, q, NULL);
        SDL_CloseAsyncIO(iob, false, q, NULL);
        SDL_DestroyAsyncIOQueue(q);
    }

    {
        SDL_FlightRecorderStats stats;
        REQUIRE(SDL_GetFlightRecorderStats(&stats));
        CHECK(stats.replay_finished);
        CHECK_INT(stats.asyncio_completions, 2);
    }

    REQUIRE(SDL_StopFlightRecorder());
    SDL_CloseIO(rec_io);
    SDL_RemovePath(path_a);
    SDL_RemovePath(path_b);
    SDL_RemovePath(temp_dir);
    SDL_free(temp_dir);
    SDL_Quit();
}

static void hint_lifecycle_auto_record_replay(void)
{
    char *temp_dir = SDL_CreateTempDirectory();
    char trace_path[512];
    Uint64 rec_tick = 0;
    Uint32 rec_r1 = 0;
    Uint32 rec_r2 = 0;
    SDL_Event ev;

    REQUIRE(temp_dir != NULL);
    SDL_snprintf(trace_path, sizeof(trace_path), "%sauto_lifecycle.sdlrec", temp_dir);

    /* Phase 1: Zero-code auto-record via hints */
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_MODE, "record");
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH, trace_path);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    CHECK_INT(SDL_GetFlightRecorderMode(), SDL_FLIGHT_RECORDER_MODE_RECORD);

    rec_tick = SDL_GetTicksNS();
    rec_r1 = SDL_rand_bits();
    rec_r2 = SDL_rand_bits();

    SDL_zero(ev);
    ev.type = SDL_EVENT_KEY_DOWN;
    ev.key.timestamp = 999999ULL;
    ev.key.scancode = SDL_SCANCODE_SPACE;
    ev.key.key = SDLK_SPACE;
    ev.key.down = true;
    REQUIRE(SDL_PushEvent(&ev));
    while (SDL_PollEvent(&ev)) {
    }
    REQUIRE(SDL_AddFlightRecorderStateHash(rec_tick ^ ((Uint64)rec_r1 << 32) ^ rec_r2));
    REQUIRE(SDL_StepFlightRecorderFrame());

    SDL_Quit(); /* Must flush and finalize trace automatically */

    CHECK_INT(SDL_GetFlightRecorderMode(), SDL_FLIGHT_RECORDER_MODE_OFF);
    REQUIRE(SDL_ValidateFlightRecording(trace_path, NULL));

    /* Phase 2: Zero-code auto-replay via hints */
    SDL_Delay(5);
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_MODE, "replay");
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH, trace_path);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    CHECK_INT(SDL_GetFlightRecorderMode(), SDL_FLIGHT_RECORDER_MODE_REPLAY);

    const Uint64 rep_tick = SDL_GetTicksNS();
    const Uint32 rep_r1 = SDL_rand_bits();
    const Uint32 rep_r2 = SDL_rand_bits();
    CHECK_INT(rep_tick, rec_tick);
    CHECK_INT(rep_r1, rec_r1);
    CHECK_INT(rep_r2, rec_r2);

    bool saw_space = false;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_SPACE && ev.key.timestamp == 999999ULL) {
            saw_space = true;
        }
    }
    CHECK(saw_space);
    CHECK(SDL_AddFlightRecorderStateHash(rep_tick ^ ((Uint64)rep_r1 << 32) ^ rep_r2));
    REQUIRE(SDL_StepFlightRecorderFrame());

    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_MODE, "off");
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH, "");
    SDL_Quit();

    SDL_RemovePath(trace_path);
    SDL_RemovePath(temp_dir);
    SDL_free(temp_dir);
}

static SDL_AssertState SDLCALL IgnoreAssertionHandler(const SDL_AssertData *data, void *userdata)
{
    int *count = (int *)userdata;
    (void)data;
    if (count) {
        (*count)++;
    }
    return SDL_ASSERTION_IGNORE;
}

static void assert_ringbuffer_autodump(void)
{
    char *temp_dir = SDL_CreateTempDirectory();
    char dump_path[512];
    SDL_FlightRecorderStats stats;
    int assert_hits = 0;

    REQUIRE(temp_dir != NULL);
    SDL_snprintf(dump_path, sizeof(dump_path), "%sassert_dump.sdlrec", temp_dir);

    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_MODE, "ringbuffer");
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH, dump_path);
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_RING_CAPACITY, "8192");

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    CHECK_INT(SDL_GetFlightRecorderMode(), SDL_FLIGHT_RECORDER_MODE_RINGBUFFER);

    for (int i = 0; i < 10; ++i) {
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.timestamp = 10000ULL + (Uint64)i;
        e.key.scancode = SDL_SCANCODE_Z;
        e.key.down = true;
        SDL_PushEvent(&e);
        (void)SDL_GetTicksNS();
        SDL_StepFlightRecorderFrame();
    }

    /* Install non-aborting handler and trigger assertion -> must auto-dump! */
    SDL_SetAssertionHandler(IgnoreAssertionHandler, &assert_hits);
    {
        static SDL_AssertData assert_data = { false, 0, "flightrecorder_autodump_test", NULL, 0, NULL, NULL };
        (void)SDL_ReportAssertion(&assert_data, SDL_FUNCTION, __FILE__, __LINE__);
    }
    SDL_SetAssertionHandler(NULL, NULL);

    CHECK_INT(assert_hits, 1);

    /* Validate the auto-dumped .sdlrec file right away before quitting! */
    SDL_zero(stats);
    CHECK(SDL_ValidateFlightRecording(dump_path, &stats));
    CHECK_INT(stats.mode, SDL_FLIGHT_RECORDER_MODE_RINGBUFFER);
    CHECK_INT(stats.event_count, 10);
    CHECK_INT(stats.frame_count, 10);

    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_MODE, "off");
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH, "");
    SDL_SetHint(SDL_HINT_SZ_FLIGHT_RECORDER_RING_CAPACITY, "");
    SDL_Quit();

    SDL_RemovePath(dump_path);
    SDL_RemovePath(temp_dir);
    SDL_free(temp_dir);
}

static void adversarial_truncation_and_fuzz_corpus(void)
{
    SDL_IOStream *rec_io = SDL_IOFromDynamicMem();
    const Uint8 *valid = NULL;
    size_t valid_len = 0;
    Uint8 *buf = NULL;
    Uint64 rng = 0x9E3779B97F4A7C15ULL;

    REQUIRE(rec_io != NULL);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Produce a rich valid trace exercising all record tags */
    {
        SDL_FlightRecorderConfig cfg;
        SDL_zero(cfg);
        cfg.flags = SDL_FLIGHT_RECORDER_FLAG_ALL;
        cfg.app_name = "fuzz_target";
        cfg.initial_seed = 0x1122334455667788ULL;
        REQUIRE(SDL_StartFlightRecordingIO(rec_io, false, &cfg));

        static const char *kMimes[2] = { "text/plain", "application/octet-stream" };
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.text = "hello";
        SDL_PushEvent(&e);

        SDL_zero(e);
        e.type = SDL_EVENT_DROP_TEXT;
        e.drop.source = "src";
        e.drop.data = "dropped";
        SDL_PushEvent(&e);

        SDL_zero(e);
        e.type = SDL_EVENT_CLIPBOARD_UPDATE;
        e.clipboard.num_mime_types = 2;
        e.clipboard.mime_types = kMimes;
        SDL_PushEvent(&e);

        (void)SDL_GetTicksNS();
        (void)SDL_GetPerformanceCounter();
        SDL_srand(0xABCDEF01ULL);
        SDL_AddFlightRecorderMarker("mk");
        SDL_AddFlightRecorderStateHash(0xCAFEULL);
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        SDL_StepFlightRecorderFrame();
        REQUIRE(SDL_StopFlightRecorder());
    }

    valid = GetDynMem(rec_io, &valid_len);
    REQUIRE(valid != NULL && valid_len > 96);
    REQUIRE(SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(valid, valid_len), true, NULL));

    /* 1. Every single truncation prefix [0 .. valid_len - 1] MUST fail cleanly */
    for (size_t cut = 0; cut < valid_len; ++cut) {
        SDL_IOStream *io = SDL_IOFromConstMem(valid, cut);
        if (SDL_ValidateFlightRecordingIO(io, true, NULL)) {
            CHECK(!"Truncated trace unexpectedly validated");
            break;
        }
    }

    /* 2. Every single byte XOR mutation MUST fail cleanly (header/stream CRC32 + parser) */
    buf = (Uint8 *)SDL_malloc(valid_len);
    REQUIRE(buf != NULL);
    for (size_t i = 0; i < valid_len; ++i) {
        SDL_memcpy(buf, valid, valid_len);
        buf[i] ^= 0x55u;
        if (SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(buf, valid_len), true, NULL)) {
            CHECK(!"Byte-corrupted trace unexpectedly validated");
            break;
        }
    }

    /* 3. Deep fuzzing: clear HAS_FOOTER + recompute header CRC32 so arbitrary mutations
     *    hammer every varint, string length, event type, and record decoder directly! */
    for (int iter = 0; iter < 512; ++iter) {
        SDL_memcpy(buf, valid, valid_len);
        size_t flen = valid_len - 34u; /* drop footer */
        buf[20] = 0; /* clear HAS_FOOTER */
        const int num_flips = 1 + (int)(SDL_rand_bits_r(&rng) % 6u);
        for (int k = 0; k < num_flips; ++k) {
            const size_t idx = 64u + (size_t)(SDL_rand_bits_r(&rng) % (flen - 64u));
            buf[idx] = (Uint8)(SDL_rand_bits_r(&rng) & 0xFFu);
        }
        /* Recompute valid header CRC so parser exercises full body decoding */
        const Uint32 hcrc = SDL_crc32(0, buf, 60);
        buf[60] = (Uint8)(hcrc & 0xFFu);
        buf[61] = (Uint8)((hcrc >> 8) & 0xFFu);
        buf[62] = (Uint8)((hcrc >> 16) & 0xFFu);
        buf[63] = (Uint8)((hcrc >> 24) & 0xFFu);

        /* Must never crash, hang, or trigger ASan/UBSan regardless of return value */
        SDL_FlightRecorderStats dummy_stats;
        bool valid_fuzz = SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(buf, flen), true, &dummy_stats);
        (void)valid_fuzz;
    }

    SDL_free(buf);
    SDL_CloseIO(rec_io);
    SDL_Quit();
}

typedef struct ReentrantWriteSink
{
    SDL_IOStream *backing;
    int callbacks;
} ReentrantWriteSink;

static size_t SDLCALL ReentrantSinkWrite(void *userdata, const void *ptr, size_t size, SDL_IOStatus *status)
{
    ReentrantWriteSink *sink = (ReentrantWriteSink *)userdata;
    sink->callbacks++;
    /* Re-enter SDL clock & event APIs from inside SDL_DumpFlightRecorderRingBufferIO's write callback */
    (void)SDL_GetTicksNS();
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_USER;
    ev.user.code = sink->callbacks;
    (void)SDL_PushEvent(&ev);

    const size_t wrote = SDL_WriteIO(sink->backing, ptr, size);
    if (wrote != size) {
        *status = SDL_IO_STATUS_ERROR;
    }
    return wrote;
}

static bool SDLCALL ReentrantSinkClose(void *userdata)
{
    (void)userdata;
    return true;
}

static void ring_dump_reentrancy_and_nonzero_offset_replay(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    SDL_FlightRecorderConfig cfg;
    SDL_zero(cfg);
    cfg.flags = SDL_FLIGHT_RECORDER_FLAG_ALL;
    cfg.ring_capacity = 4096u; /* Small ring to force eviction of clock RLE & event records */
    REQUIRE(SDL_StartFlightRingBuffer(&cfg));

    /* Drive ring overflow & evictions across both clock and event records */
    for (int i = 0; i < 120; ++i) {
        (void)SDL_FlightRecorder_OnGetTicksNS(SDL_UINT64_C(5000000) + (Uint64)i * SDL_UINT64_C(100000) + (Uint64)(i % 3));
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_USER;
        ev.user.code = i;
        REQUIRE(SDL_PushEvent(&ev));
        REQUIRE(SDL_StepFlightRecorderFrame());
    }

    SDL_IOStream *backing = SDL_IOFromDynamicMem();
    REQUIRE(backing != NULL);

    ReentrantWriteSink sink;
    sink.backing = backing;
    sink.callbacks = 0;

    SDL_IOStreamInterface iface;
    SDL_INIT_INTERFACE(&iface);
    iface.write = ReentrantSinkWrite;
    iface.close = ReentrantSinkClose;

    SDL_IOStream *reentrant_io = SDL_OpenIO(&iface, &sink);
    REQUIRE(reentrant_io != NULL);
    REQUIRE(SDL_DumpFlightRecorderRingBufferIO(reentrant_io, true));
    CHECK(sink.callbacks > 0);
    REQUIRE(SDL_StopFlightRecorder());

    size_t dump_len = 0;
    const Uint8 *dump_bytes = GetDynMem(backing, &dump_len);
    REQUIRE(dump_bytes != NULL && dump_len > 64u);

    /* Validate directly and also at a non-zero seek offset inside a prefixed stream */
    SDL_FlightRecorderStats st_direct, st_offset;
    REQUIRE(SDL_ValidateFlightRecordingIO(SDL_IOFromConstMem(dump_bytes, dump_len), true, &st_direct));

    const size_t prefix_len = 37u;
    Uint8 *prefixed = (Uint8 *)SDL_malloc(prefix_len + dump_len);
    REQUIRE(prefixed != NULL);
    SDL_memset(prefixed, 0xA5, prefix_len);
    SDL_memcpy(prefixed + prefix_len, dump_bytes, dump_len);

    SDL_IOStream *off_io = SDL_IOFromConstMem(prefixed, prefix_len + dump_len);
    REQUIRE(off_io != NULL);
    REQUIRE(SDL_SeekIO(off_io, (Sint64)prefix_len, SDL_IO_SEEK_SET) == (Sint64)prefix_len);
    REQUIRE(SDL_ValidateFlightRecordingIO(off_io, true, &st_offset));
    CHECK_INT(st_offset.frame_count, st_direct.frame_count);
    CHECK_INT(st_offset.event_count, st_direct.event_count);

    SDL_IOStream *replay_io = SDL_IOFromConstMem(prefixed, prefix_len + dump_len);
    REQUIRE(replay_io != NULL);
    REQUIRE(SDL_SeekIO(replay_io, (Sint64)prefix_len, SDL_IO_SEEK_SET) == (Sint64)prefix_len);
    REQUIRE(SDL_StartFlightReplayIO(replay_io, true, NULL));
    REQUIRE(SDL_StopFlightRecorder());

    SDL_free(prefixed);
    SDL_CloseIO(backing);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "clock_rle_compression_and_replay", clock_rle_compression_and_replay },
    { "out_of_order_asyncio_replay", out_of_order_asyncio_replay },
    { "hint_lifecycle_auto_record_replay", hint_lifecycle_auto_record_replay },
    { "assert_ringbuffer_autodump", assert_ringbuffer_autodump },
    { "adversarial_truncation_and_fuzz_corpus", adversarial_truncation_and_fuzz_corpus },
    { "ring_dump_reentrancy_and_nonzero_offset_replay", ring_dump_reentrancy_and_nonzero_offset_replay },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
