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
#include <math.h>
#include "video/SDL_surface_c.h"
#include "regression.h"

/* Counting allocator to prove zero heap allocations on X-Ray hot paths */
static SDL_malloc_func g_orig_malloc = NULL;
static SDL_calloc_func g_orig_calloc = NULL;
static SDL_realloc_func g_orig_realloc = NULL;
static SDL_free_func g_orig_free = NULL;
static SDL_AtomicInt g_gate_armed;
static SDL_AtomicInt g_alloc_hits;

static void *SDLCALL xray_count_malloc(size_t s)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) {
        SDL_AddAtomicInt(&g_alloc_hits, 1);
    }
    return g_orig_malloc(s);
}

static void *SDLCALL xray_count_calloc(size_t n, size_t s)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) {
        SDL_AddAtomicInt(&g_alloc_hits, 1);
    }
    return g_orig_calloc(n, s);
}

static void *SDLCALL xray_count_realloc(void *p, size_t s)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) {
        SDL_AddAtomicInt(&g_alloc_hits, 1);
    }
    return g_orig_realloc(p, s);
}

static void SDLCALL xray_count_free(void *p)
{
    g_orig_free(p);
}

static void install_alloc_gate(void)
{
    SDL_GetOriginalMemoryFunctions(&g_orig_malloc, &g_orig_calloc, &g_orig_realloc, &g_orig_free);
    SDL_SetAtomicInt(&g_gate_armed, 0);
    SDL_SetAtomicInt(&g_alloc_hits, 0);
    SDL_SetMemoryFunctions(xray_count_malloc, xray_count_calloc, xray_count_realloc, xray_count_free);
}

/* Minimal protobuf wire reader to verify Perfetto TracePacket wire integrity */
static bool pb_read_varint(const Uint8 *buf, size_t len, size_t *pos, Uint64 *out)
{
    Uint64 val = 0;
    unsigned shift = 0;
    while (*pos < len && shift < 64) {
        const Uint8 b = buf[(*pos)++];
        val |= ((Uint64)(b & 0x7Fu)) << shift;
        if ((b & 0x80u) == 0u) {
            *out = val;
            return true;
        }
        shift += 7;
    }
    return false;
}

static bool validate_perfetto_wire_stream(const Uint8 *buf, size_t len, Uint32 *out_packets, Uint32 *out_descriptors, Uint32 *out_events)
{
    size_t pos = 0;
    Uint32 packets = 0, descriptors = 0, events = 0;

    while (pos < len) {
        Uint64 tag = 0, pkt_len = 0;
        if (!pb_read_varint(buf, len, &pos, &tag)) {
            return false;
        }
        if ((tag >> 3) != 1u || (tag & 7u) != 2u) {
            return false; /* Trace.packet = field 1, wire type 2 */
        }
        if (!pb_read_varint(buf, len, &pos, &pkt_len) || pos + pkt_len > len) {
            return false;
        }

        const size_t pkt_end = pos + (size_t)pkt_len;
        while (pos < pkt_end) {
            Uint64 ptag = 0;
            if (!pb_read_varint(buf, pkt_end, &pos, &ptag)) {
                return false;
            }
            const Uint32 fnum = (Uint32)(ptag >> 3);
            const Uint32 wtype = (Uint32)(ptag & 7u);
            if (wtype == 0u) {
                Uint64 v = 0;
                if (!pb_read_varint(buf, pkt_end, &pos, &v)) {
                    return false;
                }
            } else if (wtype == 1u) {
                if (pos + 8 > pkt_end) {
                    return false;
                }
                pos += 8;
            } else if (wtype == 2u) {
                Uint64 flen = 0;
                if (!pb_read_varint(buf, pkt_end, &pos, &flen) || pos + flen > pkt_end) {
                    return false;
                }
                if (fnum == 60u) {
                    descriptors++;
                } else if (fnum == 11u) {
                    events++;
                }
                pos += (size_t)flen;
            } else if (wtype == 5u) {
                if (pos + 4 > pkt_end) {
                    return false;
                }
                pos += 4;
            } else {
                return false;
            }
        }
        packets++;
    }

    *out_packets = packets;
    *out_descriptors = descriptors;
    *out_events = events;
    return packets > 0;
}

static bool xray_is_compiled_out(void)
{
    if (SDL_XRayEnable(SDL_XRAY_FLAG_OVERLAY)) {
        SDL_XRayDisable();
        return false;
    }
    const char *err = SDL_GetError();
    return (err && SDL_strstr(err, "disabled at compile time") != NULL);
}

static void test_live_metrics_latency_gpu_audio_allocs(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Disabled by default */
    CHECK_INT(SDL_XRayGetFlags(), 0);
    CHECK(!SDL_XRayIsOverlayVisible());

    if (!SDL_XRayEnable(SDL_XRAY_FLAG_ALL)) {
        const char *err = SDL_GetError();
        if (err && SDL_strstr(err, "disabled at compile time") != NULL) {
            /* Compile-out mode (-DSDL_SZ_XRAY=OFF): verify stubs are clean no-ops */
            CHECK_INT(SDL_XRayGetFlags(), 0);
            CHECK(!SDL_XRayIsOverlayVisible());
            CHECK_INT((Sint64)SDL_TraceZoneBegin("cat", "zone"), 0);
            SDL_TraceCounter("c", 1.0);
            SDL_XRayMarkFrame();
            SDL_XRayFrameStats st;
            CHECK(!SDL_XRayGetStats(&st));
            SDL_Quit();
            return;
        }
        REQUIRE(false);
    }
    CHECK_INT(SDL_XRayGetFlags(), SDL_XRAY_FLAG_ALL);
    CHECK(SDL_XRayIsOverlayVisible());

    /* Feed latency markers (#290 integration) */
    SDL_LatencyConfig lcfg;
    SDL_zero(lcfg);
    lcfg.mode = SDL_LATENCY_MODE_ON;
    REQUIRE(SDL_SetWindowLatencyConfig(NULL, &lcfg));

    SDL_XRaySetBannerMessage("Shader error: test.hlsl(12): undeclared identifier");

    for (Uint64 f = 1; f <= 12; ++f) {
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_SIMULATION_START, f));
        SDL_DelayNS(150000ULL);
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_SIMULATION_END, f));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_RENDERSUBMIT_START, f));
        SDL_DelayNS(100000ULL);
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_RENDERSUBMIT_END, f));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_PRESENT_START, f));
        CHECK(SDL_MarkLatencyEvent(NULL, SDL_LATENCY_MARKER_PRESENT_END, f));

        SDL_XRayRecordGPUPassTiming("ShadowMap", 1.25f, false);
        SDL_XRayRecordGPUPassTiming("GBuffer", 2.50f, (f == 12));
        SDL_XRayRecordAudioStats(4096u, (f % 4 == 0));

        /* Intentional heap allocs inside frame to verify live alloc counter */
        void *tmp = SDL_malloc(256);
        REQUIRE(tmp != NULL);
        SDL_free(tmp);

        SDL_XRayMarkFrame();
    }

    SDL_XRayFrameStats st;
    CHECK(SDL_XRayGetStats(&st));
    CHECK_INT(st.frame_number, 12);
    CHECK(st.avg_frame_ms > 0.0f);
    CHECK(st.fps > 0.0f);
    CHECK(st.low_1pct_ms >= st.avg_frame_ms * 0.5f);
    CHECK(st.low_0_1pct_ms >= st.low_1pct_ms);
    CHECK_INT(st.sparkline_count, 11);
    CHECK_INT(st.gpu_pass_count, 2);
    CHECK(SDL_strcmp(st.gpu_passes[0].name, "ShadowMap") == 0);
    CHECK(SDL_strcmp(st.gpu_passes[1].name, "GBuffer") == 0);
    CHECK(st.gpu_passes[1].stalled == true);
    CHECK_INT(st.gpu_stall_warnings, 1);
    CHECK(st.latency_total_ms > 0.0f);
    CHECK_INT(st.audio_queued_bytes, 4096);
    CHECK_INT(st.audio_xrun_count, 3);
    CHECK(st.frame_alloc_count >= 1);
    CHECK(st.frame_free_count >= 1);
    CHECK(st.frame_alloc_bytes >= 256);
    CHECK(SDL_strstr(st.banner_message, "Shader error") != NULL);

    SDL_XRayDisable();
    CHECK_INT(SDL_XRayGetFlags(), 0);
    SDL_Quit();
}

static void test_overlay_render_surface_and_renderer_zero_alloc(void)
{
    if (xray_is_compiled_out()) {
        SKIP("X-Ray compiled out (-DSDL_SZ_XRAY=OFF)");
    }
    install_alloc_gate();
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
    REQUIRE(SDL_XRayEnable(SDL_XRAY_FLAG_ALL));

    SDL_XRaySetBannerMessage("LIVE HOT-RELOAD OK");
    for (int i = 0; i < 6; ++i) {
        SDL_DelayNS(100000ULL);
        SDL_XRayRecordGPUPassTiming("MainPass", 3.1f, false);
        SDL_XRayMarkFrame();
    }

    /* 1. Direct software SDL_Surface rasterizer: MUST perform ZERO heap allocations */
    SDL_Surface *surf = SDL_CreateSurface(400, 200, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(surf != NULL);
    SDL_FillSurfaceRect(surf, NULL, SDL_MapSurfaceRGBA(surf, 0, 0, 0, 255));

    SDL_SetAtomicInt(&g_alloc_hits, 0);
    SDL_SetAtomicInt(&g_gate_armed, 1);

    CHECK(SDL_XRayRenderOverlayToSurface(surf));
    Uint64 ztok = SDL_TraceZoneBegin("render", "OverlaySurfaceHotPath");
    SDL_TraceCounter("FrameMs", 4.2);
    SDL_TraceInstantEvent("render", "SurfaceDrawn");
    SDL_TraceZoneEnd(ztok, "render", "OverlaySurfaceHotPath");
    SDL_XRayMarkFrame();

    SDL_SetAtomicInt(&g_gate_armed, 0);
    CHECK_INT(SDL_GetAtomicInt(&g_alloc_hits), 0);

    /* Confirm pixels were visibly drawn inside the HUD region (8..344, 8..120) */
    Uint32 non_black = 0;
    const Uint32 black = SDL_MapSurfaceRGBA(surf, 0, 0, 0, 255);
    for (int y = 8; y < 120; ++y) {
        const Uint32 *row = (const Uint32 *)((const Uint8 *)surf->pixels + (size_t)y * (size_t)surf->pitch);
        for (int x = 8; x < 344; ++x) {
            if (row[x] != black) {
                non_black++;
            }
        }
    }
    CHECK(non_black > 5000);

    /* 2. SDL_Renderer software backend: warm 1-time debug font atlas & command queue, then verify ZERO steady-state allocs */
    SDL_Renderer *ren = SDL_CreateSoftwareRenderer(surf);
    REQUIRE(ren != NULL);
    /* Verify render scale & clip rect are preserved across HUD overlay render */
    const SDL_Rect custom_clip = { 4, 4, 120, 80 };
    CHECK(SDL_SetRenderScale(ren, 2.5f, 1.5f));
    CHECK(SDL_SetRenderClipRect(ren, &custom_clip));
    SDL_XRaySetOverlayVisible(true);
    for (int i = 0; i < 3; ++i) {
        CHECK(SDL_RenderPresent(ren));
    }
    float sx = 0.0f, sy = 0.0f;
    SDL_Rect out_clip;
    SDL_zero(out_clip);
    CHECK(SDL_GetRenderScale(ren, &sx, &sy));
    CHECK(sx == 2.5f && sy == 1.5f);
    CHECK(SDL_RenderClipEnabled(ren));
    CHECK(SDL_GetRenderClipRect(ren, &out_clip));
    CHECK_INT(out_clip.x, 4);
    CHECK_INT(out_clip.w, 120);
    CHECK(SDL_SetRenderScale(ren, 1.0f, 1.0f));
    CHECK(SDL_SetRenderClipRect(ren, NULL));

    SDL_SetAtomicInt(&g_alloc_hits, 0);
    SDL_SetAtomicInt(&g_gate_armed, 1);
    for (int i = 0; i < 4; ++i) {
        CHECK(SDL_RenderPresent(ren));
    }
    SDL_SetAtomicInt(&g_gate_armed, 0);
    CHECK_INT(SDL_GetAtomicInt(&g_alloc_hits), 0);

    SDL_DestroyRenderer(ren);
    SDL_DestroySurface(surf);
    SDL_XRayDisable();
    SDL_Quit();
}

static void test_trace_export_json_perfetto_tracy_schema(void)
{
    if (xray_is_compiled_out()) {
        SKIP("X-Ray compiled out (-DSDL_SZ_XRAY=OFF)");
    }
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    REQUIRE(SDL_XRayEnable(SDL_XRAY_FLAG_TRACE));

    Uint64 t1 = SDL_TraceZoneBegin("physics", "StepWorld \"Quoted\" \\ Slash");
    SDL_DelayNS(150000ULL);
    SDL_TraceZoneEnd(t1, "physics", "StepWorld \"Quoted\" \\ Slash");
    SDL_TraceInstantEvent("gameplay", "SpawnBoss");
    SDL_TraceCounter("ActiveEntities", 1234.5);
    /* Stress extreme/non-finite counter values (regression for stack buffer overflow & JSON validity) */
    const double huge_val = 1e250;
    const double nan_val = SDL_sqrt(-1.0);
    const double inf_val = INFINITY;
    SDL_TraceCounter("HugeCounter", huge_val);
    SDL_TraceCounter("NaNCounter", nan_val);
    SDL_TraceCounter("InfCounter", inf_val);

    /* 1. Chrome trace_event JSON export */
    SDL_IOStream *json_io = SDL_IOFromDynamicMem();
    REQUIRE(json_io != NULL);
    CHECK(SDL_TraceExportToIO(json_io, SDL_XRAY_TRACE_FORMAT_CHROME_JSON, false));
    const Sint64 json_len = SDL_GetIOSize(json_io);
    CHECK(json_len > 80);
    char *json_buf = (char *)SDL_calloc(1, (size_t)json_len + 1);
    REQUIRE(json_buf != NULL);
    SDL_SeekIO(json_io, 0, SDL_IO_SEEK_SET);
    CHECK_INT((Sint64)SDL_ReadIO(json_io, json_buf, (size_t)json_len), json_len);
    CHECK(SDL_strstr(json_buf, "{\"traceEvents\":[") != NULL);
    CHECK(SDL_strstr(json_buf, "\\\"Quoted\\\" \\\\ Slash") != NULL);
    CHECK(SDL_strstr(json_buf, "\"ph\":\"X\"") != NULL);
    CHECK(SDL_strstr(json_buf, "\"ph\":\"i\"") != NULL);
    CHECK(SDL_strstr(json_buf, "\"ph\":\"C\"") != NULL);
    CHECK(SDL_strstr(json_buf, "1234.5") != NULL);
    CHECK(SDL_strstr(json_buf, "1e+250") != NULL);
    CHECK(SDL_strstr(json_buf, "\"value\":nan") == NULL);
    CHECK(SDL_strstr(json_buf, "\"value\":inf") == NULL);
    CHECK(SDL_strstr(json_buf, "\"displayTimeUnit\":\"ms\"}") != NULL);
    SDL_free(json_buf);
    SDL_CloseIO(json_io);

    /* 2. Native Perfetto Protobuf export */
    SDL_IOStream *pb_io = SDL_IOFromDynamicMem();
    REQUIRE(pb_io != NULL);
    CHECK(SDL_TraceExportToIO(pb_io, SDL_XRAY_TRACE_FORMAT_PERFETTO_PROTOBUF, false));
    const Sint64 pb_len = SDL_GetIOSize(pb_io);
    CHECK(pb_len > 40);
    Uint8 *pb_buf = (Uint8 *)SDL_malloc((size_t)pb_len);
    REQUIRE(pb_buf != NULL);
    SDL_SeekIO(pb_io, 0, SDL_IO_SEEK_SET);
    CHECK_INT((Sint64)SDL_ReadIO(pb_io, pb_buf, (size_t)pb_len), pb_len);

    Uint32 packets = 0, descriptors = 0, events = 0;
    CHECK(validate_perfetto_wire_stream(pb_buf, (size_t)pb_len, &packets, &descriptors, &events));
    CHECK(descriptors >= 2); /* thread track + counter track */
    CHECK(events >= 4);      /* zone begin + zone end + instant + counter */
    SDL_free(pb_buf);
    SDL_CloseIO(pb_io);

    /* 3. Tracy framed binary stream export (with reset_buffer=true) */
    SDL_IOStream *tr_io = SDL_IOFromDynamicMem();
    REQUIRE(tr_io != NULL);
    CHECK(SDL_TraceExportToIO(tr_io, SDL_XRAY_TRACE_FORMAT_TRACY_STREAM, true));
    const Sint64 tr_len = SDL_GetIOSize(tr_io);
    CHECK(tr_len >= 24 + 3 * 108 + 4);
    Uint8 *tr_buf = (Uint8 *)SDL_malloc((size_t)tr_len);
    REQUIRE(tr_buf != NULL);
    SDL_SeekIO(tr_io, 0, SDL_IO_SEEK_SET);
    CHECK_INT((Sint64)SDL_ReadIO(tr_io, tr_buf, (size_t)tr_len), tr_len);
    CHECK(SDL_memcmp(tr_buf, "SZTR", 4) == 0);
    Uint32 stored_crc = 0;
    SDL_memcpy(&stored_crc, tr_buf + tr_len - 4, 4);
    stored_crc = SDL_Swap32LE(stored_crc);
    const Uint32 calc_crc = SDL_crc32(0u, tr_buf, (size_t)(tr_len - 4));
    CHECK_INT(stored_crc, calc_crc);
    SDL_free(tr_buf);
    SDL_CloseIO(tr_io);

    SDL_XRayDisable();
    SDL_Quit();
}

static int SDLCALL trace_worker_thread(void *userdata)
{
    const int id = *(const int *)userdata;
    char zname[32];
    SDL_snprintf(zname, sizeof(zname), "WorkerZone_%d", id);
    for (int i = 0; i < 6500; ++i) {
        const Uint64 tok = SDL_TraceZoneBegin("worker", zname);
        SDL_TraceZoneEnd(tok, "worker", zname);
    }
    return 0;
}

static int SDLCALL trace_reader_vs_disable_thread(void *userdata)
{
    SDL_AtomicInt *stop = (SDL_AtomicInt *)userdata;
    SDL_XRayFrameStats st;
    while (!SDL_GetAtomicInt(stop)) {
        (void)SDL_XRayGetStats(&st);
        SDL_IOStream *io = SDL_IOFromDynamicMem();
        if (io) {
            (void)SDL_TraceExportToIO(io, SDL_XRAY_TRACE_FORMAT_CHROME_JSON, false);
            SDL_CloseIO(io);
        }
    }
    return 0;
}

static void test_trace_ring_multithread_wraparound(void)
{
    if (xray_is_compiled_out()) {
        SKIP("X-Ray compiled out (-DSDL_SZ_XRAY=OFF)");
    }
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    REQUIRE(SDL_XRayEnable(SDL_XRAY_FLAG_TRACE));

    /* 4 threads x 6,500 events = 26,000 events > 16,384 ring capacity -> forces wraparound under concurrency */
    int ids[4] = { 0, 1, 2, 3 };
    SDL_Thread *threads[4];
    for (int i = 0; i < 4; ++i) {
        threads[i] = SDL_CreateThread(trace_worker_thread, "TraceWrap", &ids[i]);
        REQUIRE(threads[i] != NULL);
    }

    /* Concurrently export while threads wrap the ring */
    SDL_IOStream *mid_io = SDL_IOFromDynamicMem();
    REQUIRE(mid_io != NULL);
    CHECK(SDL_TraceExportToIO(mid_io, SDL_XRAY_TRACE_FORMAT_PERFETTO_PROTOBUF, false));
    SDL_CloseIO(mid_io);

    for (int i = 0; i < 4; ++i) {
        SDL_WaitThread(threads[i], NULL);
    }

    SDL_XRayFrameStats st;
    CHECK(SDL_XRayGetStats(&st));
    CHECK(st.trace_events_recorded + st.trace_events_dropped >= 26000);
    CHECK(st.trace_events_recorded > 16000);

    /* Final Perfetto protobuf export must remain 100% wire-valid after heavy wraparound */
    SDL_IOStream *final_io = SDL_IOFromDynamicMem();
    REQUIRE(final_io != NULL);
    CHECK(SDL_TraceExportToIO(final_io, SDL_XRAY_TRACE_FORMAT_PERFETTO_PROTOBUF, true));
    const Sint64 sz = SDL_GetIOSize(final_io);
    CHECK(sz > 1000);
    Uint8 *buf = (Uint8 *)SDL_malloc((size_t)sz);
    REQUIRE(buf != NULL);
    SDL_SeekIO(final_io, 0, SDL_IO_SEEK_SET);
    CHECK_INT((Sint64)SDL_ReadIO(final_io, buf, (size_t)sz), sz);

    Uint32 packets = 0, descriptors = 0, events = 0;
    CHECK(validate_perfetto_wire_stream(buf, (size_t)sz, &packets, &descriptors, &events));
    CHECK(events > 1000);
    SDL_free(buf);
    SDL_CloseIO(final_io);

    /* Stress concurrent SDL_XRayDisable vs SDL_XRayGetStats / SDL_TraceExportToIO (regression for UAF race) */
    SDL_AtomicInt stop_reader;
    SDL_SetAtomicInt(&stop_reader, 0);
    SDL_Thread *reader = SDL_CreateThread(trace_reader_vs_disable_thread, "TraceDisReader", &stop_reader);
    REQUIRE(reader != NULL);
    for (int iter = 0; iter < 15; ++iter) {
        SDL_TraceInstantEvent("stress", "tick");
        SDL_XRayDisable();
        CHECK(SDL_XRayEnable(SDL_XRAY_FLAG_TRACE));
    }
    SDL_SetAtomicInt(&stop_reader, 1);
    SDL_WaitThread(reader, NULL);

    SDL_XRayDisable();
    SDL_Quit();
}

static void test_hints_hotkey_and_auto_export_on_quit(void)
{
    if (xray_is_compiled_out()) {
        SKIP("X-Ray compiled out (-DSDL_SZ_XRAY=OFF)");
    }
    char *tmp_dir = SDL_CreateTempDirectory();
    REQUIRE(tmp_dir != NULL);

    char out_path[512];
    SDL_snprintf(out_path, sizeof(out_path), "%s/auto_trace.perfetto", tmp_dir);

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_SZ_XRAY_OVERLAY, "1");
    SDL_SetHint(SDL_HINT_SZ_XRAY_HOTKEY, "Ctrl+Shift+F11");
    SDL_SetHint(SDL_HINT_SZ_TRACE_EXPORT, out_path);

    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
    CHECK(SDL_XRayIsOverlayVisible());
    CHECK((SDL_XRayGetFlags() & (SDL_XRAY_FLAG_OVERLAY | SDL_XRAY_FLAG_TRACE)) == (SDL_XRAY_FLAG_OVERLAY | SDL_XRAY_FLAG_TRACE));

    /* Pressing F11 alone or Ctrl+F11 without Shift must NOT toggle overlay */
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_KEY_DOWN;
    ev.key.scancode = SDL_SCANCODE_F11;
    ev.key.mod = SDL_KMOD_LCTRL;
    ev.key.down = true;
    CHECK(SDL_PushEvent(&ev));
    CHECK(SDL_XRayIsOverlayVisible());

    /* Pressing Ctrl+Shift+F11 toggles overlay visibility off, then back on */
    ev.key.mod = SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT;
    CHECK(SDL_PushEvent(&ev));
    CHECK(!SDL_XRayIsOverlayVisible());
    CHECK(SDL_PushEvent(&ev));
    CHECK(SDL_XRayIsOverlayVisible());

    SDL_TraceInstantEvent("lifecycle", "BeforeQuit");
    SDL_XRayMarkFrame();

    SDL_Quit();

    /* Verify auto-exported Perfetto protobuf file exists and is wire-valid */
    size_t file_len = 0;
    Uint8 *file_data = (Uint8 *)SDL_LoadFile(out_path, &file_len);
    REQUIRE(file_data != NULL);
    CHECK(file_len > 20);
    Uint32 packets = 0, descriptors = 0, events = 0;
    CHECK(validate_perfetto_wire_stream(file_data, file_len, &packets, &descriptors, &events));
    CHECK(events >= 1);
    SDL_free(file_data);

    SDL_RemovePath(out_path);
    SDL_RemovePath(tmp_dir);
    SDL_free(tmp_dir);
    SDL_ResetHint(SDL_HINT_SZ_XRAY_OVERLAY);
    SDL_ResetHint(SDL_HINT_SZ_XRAY_HOTKEY);
    SDL_ResetHint(SDL_HINT_SZ_TRACE_EXPORT);
}

static int SDLCALL xray_lifecycle_toggle_worker(void *userdata)
{
    SDL_AtomicInt *stop = (SDL_AtomicInt *)userdata;
    while (!SDL_GetAtomicInt(stop)) {
        (void)SDL_XRayEnable(SDL_XRAY_FLAG_TRACE | SDL_XRAY_FLAG_GPU_TIMINGS);
        SDL_TraceInstantEvent("stress", "TogglePing");
        SDL_XRayDisable();
    }
    return 0;
}

static float make_f32_bits(Uint32 bits)
{
    float v = 0.0f;
    SDL_memcpy(&v, &bits, sizeof(v));
    return v;
}

static int SDLCALL xray_trace_spam_worker(void *userdata)
{
    SDL_AtomicInt *stop = (SDL_AtomicInt *)userdata;
    const float nan_f = make_f32_bits(0x7FC00000u);
    const float inf_f = make_f32_bits(0x7F800000u);
    while (!SDL_GetAtomicInt(stop)) {
        SDL_TraceInstantEvent("stress", "SpamEvent");
        SDL_XRayRecordGPUPassTiming("NaNPass", nan_f, false);
        SDL_XRayRecordGPUPassTiming("InfPass", inf_f, false);
        SDL_XRayRecordGPUPassTiming("NegPass", -42.0f, false);
        SDL_XRayMarkFrame();
    }
    return 0;
}

static void test_concurrent_lifecycle_and_nan_gpu_timing(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    SDL_AtomicInt stop;
    SDL_SetAtomicInt(&stop, 0);

    SDL_Thread *t1 = SDL_CreateThread(xray_lifecycle_toggle_worker, "xr_tog1", &stop);
    SDL_Thread *t2 = SDL_CreateThread(xray_lifecycle_toggle_worker, "xr_tog2", &stop);
    SDL_Thread *t3 = SDL_CreateThread(xray_trace_spam_worker, "xr_spam", &stop);
    REQUIRE(t1 != NULL && t2 != NULL && t3 != NULL);

    SDL_Delay(60);
    SDL_SetAtomicInt(&stop, 1);

    SDL_WaitThread(t1, NULL);
    SDL_WaitThread(t2, NULL);
    SDL_WaitThread(t3, NULL);

    /* Verify NaN / Inf / negative GPU timings are sanitized and export valid JSON */
    REQUIRE(SDL_XRayEnable(SDL_XRAY_FLAG_TRACE | SDL_XRAY_FLAG_GPU_TIMINGS));
    const float nan_f = make_f32_bits(0x7FC00000u);
    const float inf_f = make_f32_bits(0x7F800000u);
    SDL_XRayRecordGPUPassTiming("BadNaN", nan_f, false);
    SDL_XRayRecordGPUPassTiming("BadInf", inf_f, true);
    SDL_XRayRecordGPUPassTiming("BadNeg", -5.0f, false);
    SDL_XRayRecordGPUPassTiming("GoodPass", 2.5f, false);

    SDL_XRayFrameStats st;
    REQUIRE(SDL_XRayGetStats(&st));
    REQUIRE(st.gpu_pass_count == 4u);
    for (Uint32 i = 0; i < st.gpu_pass_count; ++i) {
        CHECK(!SDL_isnan(st.gpu_passes[i].duration_ms));
        CHECK(!SDL_isinf(st.gpu_passes[i].duration_ms));
        CHECK(st.gpu_passes[i].duration_ms >= 0.0f);
    }
    CHECK(st.gpu_passes[3].duration_ms > 2.4f && st.gpu_passes[3].duration_ms < 2.6f);

    SDL_IOStream *json_io = SDL_IOFromDynamicMem();
    REQUIRE(json_io != NULL);
    REQUIRE(SDL_TraceExportToIO(json_io, SDL_XRAY_TRACE_FORMAT_CHROME_JSON, true));
    CHECK(SDL_GetIOSize(json_io) > 32);
    SDL_CloseIO(json_io);

    SDL_XRayDisable();
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "live_metrics_latency_gpu_audio_allocs", test_live_metrics_latency_gpu_audio_allocs },
    { "overlay_render_surface_and_renderer_zero_alloc", test_overlay_render_surface_and_renderer_zero_alloc },
    { "trace_export_json_perfetto_tracy_schema", test_trace_export_json_perfetto_tracy_schema },
    { "trace_ring_multithread_wraparound", test_trace_ring_multithread_wraparound },
    { "hints_hotkey_and_auto_export_on_quit", test_hints_hotkey_and_auto_export_on_quit },
    { "concurrent_lifecycle_and_nan_gpu_timing", test_concurrent_lifecycle_and_nan_gpu_timing },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
