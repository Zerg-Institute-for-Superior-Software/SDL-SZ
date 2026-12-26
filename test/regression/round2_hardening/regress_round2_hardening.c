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

#include "SDL_internal.h"
#include "stdlib/SDL_simd_dispatch_c.h"
#include "regression.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void check_snprintf_eq(int line, const char *fmt, ...)
{
    char ref[512];
    char got[512];
    va_list ap1, ap2;

    va_start(ap1, fmt);
    va_copy(ap2, ap1);
    const int n_ref = vsnprintf(ref, sizeof(ref), fmt, ap1);
    const int n_got = SDL_vsnprintf(got, sizeof(got), fmt, ap2);
    va_end(ap2);
    va_end(ap1);

    if (n_ref != n_got || SDL_strcmp(ref, got) != 0) {
        ++regression_failures;
        printf("%s:%d: fmt \"%s\": got (%d) \"%s\", expected (%d) \"%s\"\n",
               __FILE__, line, fmt, n_got, got, n_ref, ref);
        fflush(stdout);
        return;
    }

    /* Verify truncation lengths 0..len+1 and guard sentinel byte */
    const size_t len = (size_t)n_ref;
    if (len + 2u < sizeof(got)) {
        for (size_t cap = 0; cap <= len + 1u; ++cap) {
            SDL_memset(got, '~', sizeof(got));
            va_start(ap1, fmt);
            const int n_trunc = SDL_vsnprintf(got, cap, fmt, ap1);
            va_end(ap1);
            if (n_trunc != n_ref) {
                ++regression_failures;
                printf("%s:%d: fmt \"%s\" cap=%llu: return %d != %d\n", __FILE__, line, fmt, (unsigned long long)cap, n_trunc, n_ref);
                fflush(stdout);
                return;
            }
            if (cap > 0) {
                const size_t fits = SDL_min(len, cap - 1u);
                if (SDL_memcmp(got, ref, fits) != 0 || got[fits] != '\0') {
                    ++regression_failures;
                    printf("%s:%d: fmt \"%s\" cap=%llu: truncated text mismatch\n", __FILE__, line, fmt, (unsigned long long)cap);
                    fflush(stdout);
                    return;
                }
            }
            if (got[cap] != '~') {
                ++regression_failures;
                printf("%s:%d: fmt \"%s\" cap=%llu: wrote past end of buffer\n", __FILE__, line, fmt, (unsigned long long)cap);
                fflush(stdout);
                return;
            }
        }
    }
}

#define CHECK_SNPRINTF(...) check_snprintf_eq(__LINE__, __VA_ARGS__)

static void snprintf_fast_differential(void)
{
    /* Integers, signs, widths, precisions, hex/octal */
    CHECK_SNPRINTF("plain literal %% test");
    CHECK_SNPRINTF("%d %i %u", 0, -42, 42u);
    CHECK_SNPRINTF("%d %d %u", SDL_MIN_SINT32, SDL_MAX_SINT32, SDL_MAX_UINT32);
    CHECK_SNPRINTF("%lld %llu", (long long)SDL_MIN_SINT64, (unsigned long long)SDL_MAX_UINT64);
    CHECK_SNPRINTF("%+d % d %05d %-5d %5.3d %.0d", 7, 7, 7, 7, 7, 0);
    CHECK_SNPRINTF("%05d %+05d % 05d", -7, 7, 7);
    CHECK_SNPRINTF("%x %X %#x %#X %#x %08x %#010x", 0xdeadbeefu, 0xdeadbeefu, 0x1au, 0x1au, 0u, 0x45eu, 0x45eu);
    CHECK_SNPRINTF("%o %#o %#o %06o", 0755u, 0755u, 0u, 0755u);
    CHECK_SNPRINTF("[%s] [%10s] [%-10s] [%.3s] [%6.3s] [%.*s] [%c] [%4c] [%-4c]",
                   "hello", "hello", "hello", "hello", "hello", 2, "hello", 'Z', 'Z', 'Z');
    CHECK_SNPRINTF("key.%04d=%d (%.2f, %.3f) [%s]", 17, -999, 3.14159, -0.005, "ok");

    /* Exact dyadic half-to-even ties & rounding carries for %f / %F */
    static const double fvals[] = {
        0.0, -0.0, 0.5, 1.5, 2.5, 3.5, 4.5, -0.5, -1.5, -2.5,
        0.25, 0.75, 0.125, 0.375, 0.625, 0.875,
        0.05, 0.15, 0.25, 0.35, 0.005, 0.015, 0.1255,
        9.9999999, 99.9999999, -9.9999999, 123456.789012,
        1e-7, 1e-6, 1e12, 1e15, 1e16, -1e16,
        3.141592653589793, 0.9999999999999999
    };
    for (size_t i = 0; i < SDL_arraysize(fvals); ++i) {
        const double v = fvals[i];
        CHECK_SNPRINTF("%.0f", v);
        CHECK_SNPRINTF("%.1f", v);
        CHECK_SNPRINTF("%.2f", v);
        CHECK_SNPRINTF("%.3f", v);
        CHECK_SNPRINTF("%.6f", v);
        CHECK_SNPRINTF("%#0.0f", v);
        CHECK_SNPRINTF("%+10.2f", v);
        CHECK_SNPRINTF("%-10.2f", v);
        CHECK_SNPRINTF("%010.2f", v);
        CHECK_SNPRINTF("% .3F", v);
    }
}

static Uint32 scalar_crc32_ref(Uint32 crc, const Uint8 *data, size_t len)
{
    crc ^= 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (Uint32)data[i];
        for (int b = 0; b < 8; ++b) {
            const Uint32 mask = (Uint32)-(Sint32)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void pclmul_crc32_and_stream_copy(void)
{
    /* Part A: Verify PCLMULQDQ / SIMD SDL_crc32 across all lengths 0..512 + large sizes + alignments + chained seeds */
    const size_t max_len = 65536u + 128u;
    Uint8 *buf = (Uint8 *)SDL_aligned_alloc(64u, max_len);
    REQUIRE(buf != NULL);

    Uint32 rng = 0xCAFEBABEu;
    for (size_t i = 0; i < max_len; ++i) {
        rng = rng * 1664525u + 1013904223u;
        buf[i] = (Uint8)(rng >> 24);
    }

    for (size_t len = 0; len <= 512u; ++len) {
        const size_t off = len & 63u;
        const Uint32 seed = (len & 1u) ? 0x12345678u : 0u;
        const Uint32 expected = scalar_crc32_ref(seed, buf + off, len);
        const Uint32 got = SDL_crc32(seed, buf + off, len);
        CHECK_INT(got, expected);
    }

    static const size_t big_lens[] = { 1023u, 1024u, 1025u, 4095u, 4096u, 4097u, 16384u, 65535u, 65536u };
    for (size_t i = 0; i < SDL_arraysize(big_lens); ++i) {
        for (size_t off = 0; off < 32u; off += 7u) {
            const Uint32 seed = (Uint32)(i * 0x9E3779B9u);
            const Uint32 expected = scalar_crc32_ref(seed, buf + off, big_lens[i]);
            const Uint32 got = SDL_crc32(seed, buf + off, big_lens[i]);
            CHECK_INT(got, expected);
        }
    }

    /* Chained streaming CRC32 must match single-shot CRC32 */
    const Uint32 whole = SDL_crc32(0u, buf + 3, 12345u);
    Uint32 chained = SDL_crc32(0u, buf + 3, 17u);
    chained = SDL_crc32(chained, buf + 3 + 17, 4096u);
    chained = SDL_crc32(chained, buf + 3 + 17 + 4096, 12345u - 17u - 4096u);
    CHECK_INT(chained, whole);
    SDL_aligned_free(buf);

    /* Part B: Verify AVX2 non-temporal >= 4 MiB stream copy across aligned & unaligned offsets */
    const size_t nt_cap = 4u * 1024u * 1024u + 256u;
    Uint8 *src = (Uint8 *)SDL_aligned_alloc(64u, nt_cap);
    Uint8 *dst = (Uint8 *)SDL_aligned_alloc(64u, nt_cap);
    REQUIRE(src != NULL && dst != NULL);
    for (size_t i = 0; i < nt_cap; ++i) {
        src[i] = (Uint8)((i * 131u + 17u) & 0xFFu);
    }

    static const size_t nt_sizes[] = {
        4u * 1024u * 1024u,
        4u * 1024u * 1024u + 1u,
        4u * 1024u * 1024u + 31u,
        4u * 1024u * 1024u + 65u
    };
    static const size_t offsets[] = { 0u, 1u, 15u, 32u, 33u };

    for (size_t si = 0; si < SDL_arraysize(nt_sizes); ++si) {
        for (size_t oi = 0; oi < SDL_arraysize(offsets); ++oi) {
            const size_t sz = nt_sizes[si];
            const size_t soff = offsets[oi];
            const size_t doff = offsets[(oi + 2u) % SDL_arraysize(offsets)];
            SDL_memset(dst, 0xCC, nt_cap);
            SDL_SIMDDispatch_StreamCopy(dst + doff, src + soff, sz);
            CHECK(SDL_memcmp(dst + doff, src + soff, sz) == 0);
            if (doff > 0) {
                CHECK_INT(dst[doff - 1u], 0xCC);
            }
            CHECK_INT(dst[doff + sz], 0xCC);
        }
    }

    SDL_aligned_free(src);
    SDL_aligned_free(dst);
}

typedef struct DialogGuardState
{
    int calls;
    const char *const *filelist;
    int filter;
} DialogGuardState;

static void SDLCALL dialog_guard_cb(void *userdata, const char *const *filelist, int filter)
{
    DialogGuardState *st = (DialogGuardState *)userdata;
    st->calls++;
    st->filelist = filelist;
    st->filter = filter;
}

static void api_security_guards(void)
{
    /* 1. SDL_EncodeURL(NULL, ...) must reject NULL cleanly */
    SDL_ClearError();
    CHECK(SDL_EncodeURL(NULL, NULL) == NULL);
    CHECK(SDL_GetError()[0] != '\0');

    /* 2. SDL_GL_ExtensionSupported(NULL / "") must return false safely */
    CHECK(!SDL_GL_ExtensionSupported(NULL));
    CHECK(!SDL_GL_ExtensionSupported(""));

    /* 3. Dialog invalid filter guards (negative nfilters, NULL name, NULL pattern) */
    {
        DialogGuardState st;
        SDL_DialogFileFilter bad_name = { NULL, "txt" };
        SDL_DialogFileFilter bad_pat = { "Text", NULL };

        SDL_zero(st);
        SDL_PropertiesID props = SDL_CreateProperties();
        REQUIRE(props != 0);
        REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, &bad_name));
        REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, -5));
        SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, dialog_guard_cb, &st, props);
        CHECK_INT(st.calls, 1);
        CHECK(st.filelist == NULL);
        CHECK_INT(st.filter, -1);

        SDL_zero(st);
        REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 1));
        SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, dialog_guard_cb, &st, props);
        CHECK_INT(st.calls, 1);
        CHECK(st.filelist == NULL);
        CHECK_INT(st.filter, -1);

        SDL_zero(st);
        REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, &bad_pat));
        SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, dialog_guard_cb, &st, props);
        CHECK_INT(st.calls, 1);
        CHECK(st.filelist == NULL);
        CHECK_INT(st.filter, -1);
        SDL_DestroyProperties(props);
    }

    /* 4. Joystick negative/NULL guards on SDL_SendJoystickEffect, SDL_GetJoystickSensorData, VirtualSensorData */
    REQUIRE(SDL_InitSubSystem(SDL_INIT_JOYSTICK));
    {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = 2;
        desc.nbuttons = 2;
        desc.name = "Round2 Guard Pad";
        SDL_JoystickID jid = SDL_AttachVirtualJoystick(&desc);
        REQUIRE(jid != 0);
        SDL_Joystick *joy = SDL_OpenJoystick(jid);
        REQUIRE(joy != NULL);

        Uint8 payload[4] = { 1, 2, 3, 4 };
        float sdata[3] = { 1.0f, 2.0f, 3.0f };
        CHECK(!SDL_SendJoystickEffect(joy, NULL, 4));
        CHECK(!SDL_SendJoystickEffect(joy, payload, 0));
        CHECK(!SDL_SendJoystickEffect(joy, payload, -1));
        CHECK(!SDL_SendJoystickEffect(joy, payload, SDL_MIN_SINT32));

        CHECK(!SDL_GetJoystickSensorData(joy, SDL_SENSOR_ACCEL, NULL, 3));
        CHECK(!SDL_GetJoystickSensorData(joy, SDL_SENSOR_ACCEL, sdata, 0));
        CHECK(!SDL_GetJoystickSensorData(joy, SDL_SENSOR_ACCEL, sdata, -1));
        CHECK(!SDL_GetJoystickSensorData(joy, SDL_SENSOR_ACCEL, sdata, SDL_MIN_SINT32));

        CHECK(!SDL_SendJoystickVirtualSensorData(joy, SDL_SENSOR_ACCEL, 0, NULL, 3));
        CHECK(!SDL_SendJoystickVirtualSensorData(joy, SDL_SENSOR_ACCEL, 0, sdata, 0));
        CHECK(!SDL_SendJoystickVirtualSensorData(joy, SDL_SENSOR_ACCEL, 0, sdata, -1));

        SDL_CloseJoystick(joy);
        REQUIRE(SDL_DetachVirtualJoystick(jid));
    }
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);

    /* 5. SDL_GetSensorData NULL/negative guards */
    {
        float out[3] = { 0 };
        CHECK(!SDL_GetSensorData(NULL, NULL, 3));
        CHECK(!SDL_GetSensorData(NULL, out, 0));
        CHECK(!SDL_GetSensorData(NULL, out, -1));
    }

    /* 6. SDL_SetWindowParent cycle rejection */
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    {
        SDL_Window *w1 = SDL_CreateWindow("W1", 64, 64, SDL_WINDOW_HIDDEN);
        SDL_Window *w2 = SDL_CreateWindow("W2", 64, 64, SDL_WINDOW_HIDDEN);
        REQUIRE(w1 != NULL && w2 != NULL);
        if (SDL_SetWindowParent(w2, w1)) {
            CHECK(!SDL_SetWindowParent(w1, w2));
            CHECK(SDL_GetWindowParent(w1) == NULL);
            CHECK(SDL_GetWindowParent(w2) == w1);
        }
        SDL_DestroyWindow(w2);
        SDL_DestroyWindow(w1);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static const RegressionCase cases[] = {
    { "snprintf_fast_differential", snprintf_fast_differential },
    { "pclmul_crc32_and_stream_copy", pclmul_crc32_and_stream_copy },
    { "api_security_guards", api_security_guards },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    const int rc = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return rc;
}
