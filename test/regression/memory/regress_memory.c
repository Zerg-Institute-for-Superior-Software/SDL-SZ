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

/* Targeted regression tests for memory primitives, allocators, overflow guards,
 * CPUInfo alignment/thread-safety, sandbox memory budgets, and SDLTest memory tracking. */

#include "SDL_internal.h"
#include "../regression.h"
#include "cpuinfo/SDL_cpuinfo_c.h"
#include "core/SDL_sandbox_c.h"
#include <SDL3/SDL_test_memory.h>

/* ------------------------------------------------------------------------- */
/* Case 1: SDL_size_mul_check_overflow half-width fast path & boundaries     */
/* ------------------------------------------------------------------------- */

static void size_mul_overflow_boundary(void)
{
    const size_t half_max = ((size_t)1 << (sizeof(size_t) * 4));
    const struct {
        size_t a;
        size_t b;
        bool expect_ok;
        size_t expect_val;
    } vectors[] = {
        { 0, 0, true, 0 },
        { 0, SDL_SIZE_MAX, true, 0 },
        { SDL_SIZE_MAX, 0, true, 0 },
        { 1, SDL_SIZE_MAX, true, SDL_SIZE_MAX },
        { SDL_SIZE_MAX, 1, true, SDL_SIZE_MAX },
        { half_max - 1u, half_max - 1u, true, (half_max - 1u) * (half_max - 1u) },
        { half_max, half_max - 1u, true, half_max * (half_max - 1u) },
        { half_max - 1u, half_max, true, (half_max - 1u) * half_max },
        { half_max, half_max, false, 0 },
        { half_max + 1u, half_max, false, 0 },
        { half_max, half_max + 1u, false, 0 },
        { SDL_SIZE_MAX / 2u, 2u, true, (SDL_SIZE_MAX / 2u) * 2u },
        { (SDL_SIZE_MAX / 2u) + 1u, 2u, false, 0 },
        { SDL_SIZE_MAX / 3u, 3u, true, (SDL_SIZE_MAX / 3u) * 3u },
        { (SDL_SIZE_MAX / 3u) + 1u, 3u, false, 0 },
        { SDL_SIZE_MAX, 2u, false, 0 },
        { SDL_SIZE_MAX, SDL_SIZE_MAX, false, 0 }
    };

    for (size_t i = 0; i < SDL_arraysize(vectors); ++i) {
        size_t res_macro = 0x5Au;
        size_t res_fn = 0x5Au;
        const bool ok_macro = SDL_size_mul_check_overflow(vectors[i].a, vectors[i].b, &res_macro);
        const bool ok_fn = (SDL_size_mul_check_overflow)(vectors[i].a, vectors[i].b, &res_fn);
        CHECK(ok_macro == vectors[i].expect_ok);
        CHECK(ok_fn == vectors[i].expect_ok);
        if (vectors[i].expect_ok) {
            CHECK(res_macro == vectors[i].expect_val);
            CHECK(res_fn == vectors[i].expect_val);
        } else {
            /* Output must remain untouched on overflow in the portable implementation */
            CHECK(res_fn == 0x5Au);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Case 2: SDL_calloc multiplication overflow guard & OOM error reporting    */
/* ------------------------------------------------------------------------- */

static SDL_malloc_func g_orig_malloc;
static SDL_calloc_func g_orig_calloc;
static SDL_realloc_func g_orig_realloc;
static SDL_free_func g_orig_free;
static SDL_AtomicInt g_custom_calloc_calls;

static void *SDLCALL spy_calloc(size_t nmemb, size_t size)
{
    SDL_AddAtomicInt(&g_custom_calloc_calls, 1);
    return g_orig_calloc(nmemb, size);
}

static void calloc_overflow_and_oom(void)
{
    volatile size_t half_max = ((size_t)1 << (sizeof(size_t) * 4));
    volatile size_t half_plus_one = (SDL_SIZE_MAX / 2u) + 1u;
    volatile size_t two = 2u;
    volatile size_t zero = 0u;
    volatile size_t max_sz = SDL_SIZE_MAX;

    SDL_GetMemoryFunctions(&g_orig_malloc, &g_orig_calloc, &g_orig_realloc, &g_orig_free);
    SDL_SetAtomicInt(&g_custom_calloc_calls, 0);
    REQUIRE(SDL_SetMemoryFunctions(g_orig_malloc, spy_calloc, g_orig_realloc, g_orig_free));

    SDL_ClearError();
    void *p = SDL_calloc(half_max, half_max);
    CHECK(p == NULL);
    CHECK_INT(SDL_GetAtomicInt(&g_custom_calloc_calls), 0);
    CHECK(SDL_strlen(SDL_GetError()) > 0);

    SDL_ClearError();
    p = SDL_calloc(half_plus_one, two);
    CHECK(p == NULL);
    CHECK_INT(SDL_GetAtomicInt(&g_custom_calloc_calls), 0);
    CHECK(SDL_strlen(SDL_GetError()) > 0);

    /* Zero arguments must normalize to (1, 1) and succeed cleanly */
    p = SDL_calloc(zero, max_sz);
    REQUIRE(p != NULL);
    CHECK_INT(SDL_GetAtomicInt(&g_custom_calloc_calls), 1);
    SDL_free(p);

    p = SDL_calloc(max_sz, zero);
    REQUIRE(p != NULL);
    CHECK_INT(SDL_GetAtomicInt(&g_custom_calloc_calls), 2);
    SDL_free(p);

    REQUIRE(SDL_SetMemoryFunctions(g_orig_malloc, g_orig_calloc, g_orig_realloc, g_orig_free));
}

/* ------------------------------------------------------------------------- */
/* Case 3: SDL_aligned_alloc / SDL_aligned_alloc_zero PoT, non-PoT, & OOM    */
/* ------------------------------------------------------------------------- */

static void aligned_alloc_pow2_and_nonpow2(void)
{
    static const size_t alignments[] = {
        0, 1, 2, 3, 5, 7, 8, 9, 12, 15, 16, 24, 31, 32, 48, 64, 96, 128, 256, 512, 4096
    };
    static const size_t sizes[] = {
        0, 1, 2, 3, 7, 8, 15, 16, 31, 32, 63, 64, 65, 100, 1024
    };

    for (size_t ai = 0; ai < SDL_arraysize(alignments); ++ai) {
        const size_t req_align = alignments[ai];
        const size_t eff_align = (req_align < sizeof(void *)) ? sizeof(void *) : req_align;

        for (size_t si = 0; si < SDL_arraysize(sizes); ++si) {
            const size_t sz = sizes[si];
            const size_t pad = (sz % eff_align) ? (eff_align - (sz % eff_align)) : 0u;

            Uint8 *p1 = (Uint8 *)SDL_aligned_alloc(req_align, sz);
            REQUIRE(p1 != NULL);
            CHECK(((uintptr_t)p1 % eff_align) == 0);
            for (size_t k = 0; k < pad; ++k) {
                CHECK_INT(p1[sz + k], 0);
            }
            if (sz > 0) {
                SDL_memset(p1, 0x5Au, sz);
                CHECK_INT(p1[0], 0x5A);
                CHECK_INT(p1[sz - 1u], 0x5A);
            }
            SDL_aligned_free(p1);

            Uint8 *p2 = (Uint8 *)SDL_aligned_alloc_zero(req_align, sz);
            REQUIRE(p2 != NULL);
            CHECK(((uintptr_t)p2 % eff_align) == 0);
            for (size_t k = 0; k < sz + pad; ++k) {
                CHECK_INT(p2[k], 0);
            }
            SDL_aligned_free(p2);
        }
    }

    /* Overflow checks must return NULL and report OOM */
    SDL_ClearError();
    CHECK(SDL_aligned_alloc(64u, SDL_SIZE_MAX - 16u) == NULL);
    CHECK(SDL_strlen(SDL_GetError()) > 0);

    SDL_ClearError();
    CHECK(SDL_aligned_alloc_zero(64u, SDL_SIZE_MAX) == NULL);
    CHECK(SDL_strlen(SDL_GetError()) > 0);

    SDL_ClearError();
    CHECK(SDL_aligned_alloc(SDL_SIZE_MAX - 4u, 32u) == NULL);
    CHECK(SDL_strlen(SDL_GetError()) > 0);

    /* Freeing NULL must be a safe no-op */
    SDL_aligned_free(NULL);
}

/* ------------------------------------------------------------------------- */
/* Case 4: SDL_memcmp / SDL_memmove / SDL_memcpy / unaligned memset2/memset4 */
/* ------------------------------------------------------------------------- */

#if SDL_DYNAMIC_API
#define CALL_SDL_MEMCMP  SDL_memcmp_REAL
#define CALL_SDL_MEMMOVE SDL_memmove_REAL
#define CALL_SDL_MEMCPY  SDL_memcpy_REAL
#else
#ifdef SDL_memcmp
#undef SDL_memcmp
#endif
#ifdef SDL_memmove
#undef SDL_memmove
#endif
#ifdef SDL_memcpy
#undef SDL_memcpy
#endif
#define CALL_SDL_MEMCMP  SDL_memcmp
#define CALL_SDL_MEMMOVE SDL_memmove
#define CALL_SDL_MEMCPY  SDL_memcpy
#endif

static void mem_primitives_edge_cases(void)
{
    /* Zero-length operations with NULL pointers must never fault or trigger UB.
     * Call SDL's actual exported functions (not libc memcpy/memmove/memcmp macros,
     * which carry glibc nonnull/returns_nonnull attributes that let GCC -O2 fold
     * NULL return checks and trip UBSan on zero-length NULL inputs). */
    void *volatile null_ptr = NULL;
    CHECK_INT(CALL_SDL_MEMCMP(null_ptr, null_ptr, 0), 0);
    CHECK(CALL_SDL_MEMMOVE(null_ptr, null_ptr, 0) == NULL);
    CHECK(CALL_SDL_MEMCPY(null_ptr, null_ptr, 0) == NULL);

    /* Self-copy & zero-length with valid pointers */
    Uint8 buf[512];
    for (size_t i = 0; i < sizeof(buf); ++i) {
        buf[i] = (Uint8)((i * 37u + 11u) & 0xFFu);
    }
    void *volatile self_ptr = buf;
    CHECK(CALL_SDL_MEMMOVE(buf, self_ptr, sizeof(buf)) == buf);
    CHECK(CALL_SDL_MEMCPY(buf, self_ptr, sizeof(buf)) == buf);
    CHECK_INT(CALL_SDL_MEMCMP(buf, self_ptr, sizeof(buf)), 0);

    /* Overlapping forward and backward memmove across alignment offsets */
    Uint8 work[512];
    Uint8 ref[512];
    static const size_t move_lens[] = { 0, 1, 2, 3, 7, 8, 15, 16, 17, 31, 64, 129, 255 };
    for (size_t shift = 1; shift <= 19; ++shift) {
        for (size_t li = 0; li < SDL_arraysize(move_lens); ++li) {
            const size_t len = move_lens[li];
            /* Overlap dst > src (backward copy required) */
            SDL_memcpy(work, buf, sizeof(buf));
            SDL_memcpy(ref, buf, sizeof(buf));
            for (size_t k = len; k > 0; --k) {
                ref[32u + shift + k - 1u] = ref[32u + k - 1u];
            }
            SDL_memmove(work + 32u + shift, work + 32u, len);
            CHECK(SDL_memcmp(work, ref, sizeof(buf)) == 0);

            /* Overlap dst < src (forward copy required) */
            SDL_memcpy(work, buf, sizeof(buf));
            SDL_memcpy(ref, buf, sizeof(buf));
            for (size_t k = 0; k < len; ++k) {
                ref[32u + k] = ref[32u + shift + k];
            }
            SDL_memmove(work + 32u, work + 32u + shift, len);
            CHECK(SDL_memcmp(work, ref, sizeof(buf)) == 0);
        }
    }

    /* Unaligned SDL_memset2 and SDL_memset4 with canary sentinel bytes */
    Uint8 arena[1024];
    Uint8 expect[1024];
    const Uint16 pat2 = 0xBEEFu;
    const Uint32 pat4 = 0x12345678u;
    Uint8 pat2_bytes[2];
    Uint8 pat4_bytes[4];
    SDL_memcpy(pat2_bytes, &pat2, 2u);
    SDL_memcpy(pat4_bytes, &pat4, 4u);

    static const size_t fill_counts[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 65, 129 };
    for (size_t off = 0; off < 16u; ++off) {
        for (size_t ci = 0; ci < SDL_arraysize(fill_counts); ++ci) {
            const size_t cnt = fill_counts[ci];

            SDL_memset(arena, 0xCC, sizeof(arena));
            SDL_memset(expect, 0xCC, sizeof(expect));
            for (size_t i = 0; i < cnt; ++i) {
                expect[16u + off + i * 2u + 0u] = pat2_bytes[0];
                expect[16u + off + i * 2u + 1u] = pat2_bytes[1];
            }
            SDL_memset2(arena + 16u + off, pat2, cnt);
            CHECK(SDL_memcmp(arena, expect, sizeof(arena)) == 0);

            SDL_memset(arena, 0xCC, sizeof(arena));
            SDL_memset(expect, 0xCC, sizeof(expect));
            for (size_t i = 0; i < cnt; ++i) {
                expect[16u + off + i * 4u + 0u] = pat4_bytes[0];
                expect[16u + off + i * 4u + 1u] = pat4_bytes[1];
                expect[16u + off + i * 4u + 2u] = pat4_bytes[2];
                expect[16u + off + i * 4u + 3u] = pat4_bytes[3];
            }
            SDL_memset4(arena + 16u + off, pat4, cnt);
            CHECK(SDL_memcmp(arena, expect, sizeof(arena)) == 0);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Case 5: SDL_GetSIMDAlignment mask/quit coherence + thread-safe CPUInfo    */
/* ------------------------------------------------------------------------- */

typedef struct CpuThreadResult
{
    int cores;
    int ram;
    int page_size;
    int cacheline;
    size_t alignment;
} CpuThreadResult;

static SDL_AtomicInt g_cpu_barrier;

static int SDLCALL cpuinfo_worker(void *userdata)
{
    CpuThreadResult *out = (CpuThreadResult *)userdata;
    SDL_AddAtomicInt(&g_cpu_barrier, -1);
    while (SDL_GetAtomicInt(&g_cpu_barrier) > 0) {
        SDL_CPUPauseInstruction();
    }
    for (int iter = 0; iter < 64; ++iter) {
        out->cores = SDL_GetNumLogicalCPUCores();
        out->ram = SDL_GetSystemRAM();
        out->page_size = SDL_GetSystemPageSize();
        out->cacheline = SDL_GetCPUCacheLineSize();
        out->alignment = SDL_GetSIMDAlignment();
    }
    return 0;
}

static void cpuinfo_alignment_and_threads(void)
{
    /* Verify full host defaults first */
    SDL_SetHint(SDL_HINT_CPU_FEATURE_MASK, "");
    SDL_QuitCPUInfo();
    const bool host_sse2 = SDL_HasSSE2();
    const bool host_avx2 = SDL_HasAVX2();
    const size_t host_align = SDL_GetSIMDAlignment();
    CHECK(host_align >= sizeof(void *));
    CHECK((host_align & (host_align - 1u)) == 0);

    /* Masking all SIMD off must reduce SDL_GetSIMDAlignment() to sizeof(void *) */
    SDL_SetHint(SDL_HINT_CPU_FEATURE_MASK, "-all");
    SDL_QuitCPUInfo();
    CHECK(SDL_GetSIMDAlignment() == sizeof(void *));

    if (host_sse2) {
        SDL_SetHint(SDL_HINT_CPU_FEATURE_MASK, "-all,+sse2");
        SDL_QuitCPUInfo();
        CHECK(SDL_GetSIMDAlignment() == 16u);
    }
    if (host_avx2) {
        SDL_SetHint(SDL_HINT_CPU_FEATURE_MASK, "-all,+sse2,+avx2");
        SDL_QuitCPUInfo();
        CHECK(SDL_GetSIMDAlignment() == 32u);
    }

    /* Restoring empty hint + SDL_QuitCPUInfo() must restore full host alignment */
    SDL_SetHint(SDL_HINT_CPU_FEATURE_MASK, "");
    SDL_QuitCPUInfo();
    CHECK(SDL_GetSIMDAlignment() == host_align);

    /* Concurrent multi-threaded query consistency */
    CpuThreadResult results[8];
    SDL_Thread *threads[8];
    SDL_zeroa(results);
    SDL_SetAtomicInt(&g_cpu_barrier, 8);
    SDL_QuitCPUInfo();

    for (int i = 0; i < 8; ++i) {
        threads[i] = SDL_CreateThread(cpuinfo_worker, "cpuinfo_worker", &results[i]);
        REQUIRE(threads[i] != NULL);
    }
    for (int i = 0; i < 8; ++i) {
        SDL_WaitThread(threads[i], NULL);
    }

    CHECK(results[0].cores >= 1);
    CHECK(results[0].cacheline > 0);
    CHECK(results[0].page_size >= 0);
    CHECK(results[0].ram >= 0);
    CHECK(results[0].alignment == host_align);
    for (int i = 1; i < 8; ++i) {
        CHECK_INT(results[i].cores, results[0].cores);
        CHECK_INT(results[i].ram, results[0].ram);
        CHECK_INT(results[i].page_size, results[0].page_size);
        CHECK_INT(results[i].cacheline, results[0].cacheline);
        CHECK(results[i].alignment == results[0].alignment);
    }
}

/* ------------------------------------------------------------------------- */
/* Case 6: Sandbox memory budget rejection counter saturation                */
/* ------------------------------------------------------------------------- */

static void sandbox_budget_saturation(void)
{
    const SDL_MemorySubsystem sub = SDL_MEM_SUBSYSTEM_AUDIO;
    const Uint64 prev_budget = SDL_GetSubsystemMemoryBudget(sub);

    REQUIRE(SDL_SetSubsystemMemoryBudget(sub, 4096u));
    CHECK(!SDL_TryReserveSubsystemMemory(sub, SDL_MAX_UINT64 - 10u));
    CHECK(!SDL_TryReserveSubsystemMemory(sub, SDL_MAX_UINT64 - 10u));
    CHECK(!SDL_CheckSubsystemMemoryBudget(sub, SDL_MAX_UINT64));

    SDL_SubsystemMemoryStats stats;
    SDL_zero(stats);
    REQUIRE(SDL_GetSubsystemMemoryStats(sub, &stats));
    CHECK(stats.rejected_bytes == SDL_MAX_UINT64);
    CHECK(stats.rejected_count >= 3u);

    /* Normal reserve & release still works cleanly */
    REQUIRE(SDL_TryReserveSubsystemMemory(sub, 1024u));
    CHECK(SDL_GetSubsystemMemoryUsage(sub) >= 1024u);
    SDL_ReleaseSubsystemMemory(sub, 1024u);
    REQUIRE(SDL_SetSubsystemMemoryBudget(sub, prev_budget));
}

/* ------------------------------------------------------------------------- */
/* Case 7: SDLTest tracked allocator concurrency, realloc, & log snapshot    */
/* ------------------------------------------------------------------------- */

static SDL_AtomicInt g_track_barrier;

static int SDLCALL tracked_alloc_worker(void *userdata)
{
    const int tid = *(const int *)userdata;
    SDL_AddAtomicInt(&g_track_barrier, -1);
    while (SDL_GetAtomicInt(&g_track_barrier) > 0) {
        SDL_CPUPauseInstruction();
    }
    for (int iter = 0; iter < 64; ++iter) {
        const size_t sz = (size_t)((iter * 29 + tid * 13) % 256 + 1);
        Uint8 *p = (Uint8 *)SDL_malloc(sz);
        if (!p) {
            return 1;
        }
        SDL_memset(p, (int)(tid + 1), sz);
        Uint8 *p2 = (Uint8 *)SDL_realloc(p, sz + 64u);
        if (!p2) {
            SDL_free(p);
            return 1;
        }
        SDL_free(p2);

        Uint8 *c = (Uint8 *)SDL_calloc(4u, 16u);
        if (!c) {
            return 1;
        }
        SDL_free(c);
    }
    return 0;
}

static void test_memory_tracker_concurrency(void)
{
    SDLTest_TrackAllocations();

    /* Overflow under tracked calloc must return NULL cleanly */
    volatile size_t half_max = ((size_t)1 << (sizeof(size_t) * 4));
    CHECK(SDL_calloc(half_max, half_max) == NULL);

    /* Concurrent tracked alloc/realloc/calloc/free + live snapshot logging */
    SDL_Thread *threads[4];
    int tids[4] = { 0, 1, 2, 3 };
    SDL_SetAtomicInt(&g_track_barrier, 4);
    for (int i = 0; i < 4; ++i) {
        threads[i] = SDL_CreateThread(tracked_alloc_worker, "track_worker", &tids[i]);
        REQUIRE(threads[i] != NULL);
    }
    /* Exercise SDLTest_LogAllocations concurrently while worker threads allocate/free */
    SDLTest_LogAllocations();
    for (int i = 0; i < 4; ++i) {
        int rc = -1;
        SDL_WaitThread(threads[i], &rc);
        CHECK_INT(rc, 0);
    }
    SDLTest_LogAllocations();
}

/* ------------------------------------------------------------------------- */
/* Entry Point                                                               */
/* ------------------------------------------------------------------------- */

static const RegressionCase cases[] = {
    { "size_mul_overflow_boundary", size_mul_overflow_boundary },
    { "calloc_overflow_and_oom", calloc_overflow_and_oom },
    { "aligned_alloc_pow2_and_nonpow2", aligned_alloc_pow2_and_nonpow2 },
    { "mem_primitives_edge_cases", mem_primitives_edge_cases },
    { "cpuinfo_alignment_and_threads", cpuinfo_alignment_and_threads },
    { "sandbox_budget_saturation", sandbox_budget_saturation },
    { "test_memory_tracker_concurrency", test_memory_tracker_concurrency },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    const int rc = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return rc;
}
