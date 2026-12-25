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
     be misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

/* Regression tests for explicit memory-ordering SDL atomic APIs (PR #170 / Issue #8) */

#include "SDL_internal.h"
#include <SDL3/SDL.h>

#ifdef SDL_PLATFORM_WINDOWS
#include "core/windows/SDL_windows.h"
#elif defined(HAVE_MMAP)
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "regression.h"

static void all_orders_int_u32_ptr(void)
{
    static const SDL_MemoryOrder all_orders[] = {
        SDL_MEMORY_ORDER_RELAXED,
        SDL_MEMORY_ORDER_ACQUIRE,
        SDL_MEMORY_ORDER_RELEASE,
        SDL_MEMORY_ORDER_ACQ_REL,
        SDL_MEMORY_ORDER_SEQ_CST
    };
    static const SDL_MemoryOrder load_orders[] = {
        SDL_MEMORY_ORDER_RELAXED,
        SDL_MEMORY_ORDER_ACQUIRE,
        SDL_MEMORY_ORDER_SEQ_CST
    };

    SDL_AtomicInt ai;
    SDL_AtomicU32 au;
    void *ap = NULL;
    int dummy_a = 1, dummy_b = 2, dummy_c = 3;

    SDL_SetAtomicIntWithOrder(&ai, 0, SDL_MEMORY_ORDER_SEQ_CST);
    SDL_SetAtomicU32WithOrder(&au, 0u, SDL_MEMORY_ORDER_SEQ_CST);
    SDL_SetAtomicPointerWithOrder(&ap, &dummy_a, SDL_MEMORY_ORDER_SEQ_CST);

    for (size_t i = 0; i < SDL_arraysize(all_orders); ++i) {
        SDL_MemoryOrder ord = all_orders[i];
        int prev_i = SDL_SetAtomicIntWithOrder(&ai, (int)(i + 10), ord);
        CHECK_INT(prev_i, (i == 0) ? 0 : (int)(i + 9));
        for (size_t j = 0; j < SDL_arraysize(load_orders); ++j) {
            CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, load_orders[j]), (int)(i + 10));
        }

        Uint32 prev_u = SDL_SetAtomicU32WithOrder(&au, (Uint32)(0x80000000u + i), ord);
        CHECK_INT(prev_u, (i == 0) ? 0u : (Uint32)(0x80000000u + i - 1));
        for (size_t j = 0; j < SDL_arraysize(load_orders); ++j) {
            CHECK_INT(SDL_GetAtomicU32WithOrder(&au, load_orders[j]), (Uint32)(0x80000000u + i));
        }

        void *target_ptr = ((i & 1) == 0) ? (void *)&dummy_b : (void *)&dummy_c;
        void *expected_prev = (i == 0) ? (void *)&dummy_a : (((i & 1) == 0) ? (void *)&dummy_c : (void *)&dummy_b);
        void *prev_p = SDL_SetAtomicPointerWithOrder(&ap, target_ptr, ord);
        CHECK(prev_p == expected_prev);
        for (size_t j = 0; j < SDL_arraysize(load_orders); ++j) {
            CHECK(SDL_GetAtomicPointerWithOrder(&ap, load_orders[j]) == target_ptr);
        }
    }

    /* Add + IncRef/DecRef across all orders */
    SDL_SetAtomicIntWithOrder(&ai, 1, SDL_MEMORY_ORDER_SEQ_CST);
    for (size_t i = 0; i < SDL_arraysize(all_orders); ++i) {
        int prev = SDL_AddAtomicIntWithOrder(&ai, 5, all_orders[i]);
        CHECK_INT(prev, 1 + (int)(i * 5));
    }
    CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, SDL_MEMORY_ORDER_ACQUIRE), 26);

    SDL_SetAtomicIntWithOrder(&ai, 0, SDL_MEMORY_ORDER_RELAXED);
    CHECK_INT(SDL_AtomicIncRefWithOrder(&ai, SDL_MEMORY_ORDER_RELAXED), 0);
    CHECK_INT(SDL_AtomicIncRefWithOrder(&ai, SDL_MEMORY_ORDER_RELAXED), 1);
    CHECK(!SDL_AtomicDecRefWithOrder(&ai, SDL_MEMORY_ORDER_ACQ_REL));
    CHECK(SDL_AtomicDecRefWithOrder(&ai, SDL_MEMORY_ORDER_ACQ_REL));
    CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, SDL_MEMORY_ORDER_ACQUIRE), 0);

    /* U32 wraparound arithmetic */
    SDL_SetAtomicU32WithOrder(&au, 0xFFFFFFFFu, SDL_MEMORY_ORDER_SEQ_CST);
    CHECK_INT(SDL_AddAtomicU32WithOrder(&au, 1, SDL_MEMORY_ORDER_RELAXED), 0xFFFFFFFFu);
    CHECK_INT(SDL_GetAtomicU32WithOrder(&au, SDL_MEMORY_ORDER_RELAXED), 0u);
    CHECK_INT(SDL_AddAtomicU32WithOrder(&au, -1, SDL_MEMORY_ORDER_ACQ_REL), 0u);
    CHECK_INT(SDL_GetAtomicU32WithOrder(&au, SDL_MEMORY_ORDER_ACQUIRE), 0xFFFFFFFFu);

    /* Strong and Weak CAS across all (success, fail) combinations including invalid fail orders (must safely upgrade) */
    for (size_t si = 0; si < SDL_arraysize(all_orders); ++si) {
        for (size_t fi = 0; fi < SDL_arraysize(all_orders); ++fi) {
            SDL_MemoryOrder sord = all_orders[si];
            SDL_MemoryOrder ford = all_orders[fi];

            SDL_SetAtomicIntWithOrder(&ai, 100, SDL_MEMORY_ORDER_SEQ_CST);
            CHECK(!SDL_CompareAndSwapAtomicIntStrongWithOrder(&ai, 99, 200, sord, ford));
            CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, SDL_MEMORY_ORDER_SEQ_CST), 100);
            CHECK(SDL_CompareAndSwapAtomicIntStrongWithOrder(&ai, 100, 200, sord, ford));
            CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, SDL_MEMORY_ORDER_SEQ_CST), 200);

            int tries = 0;
            while (!SDL_CompareAndSwapAtomicIntWeakWithOrder(&ai, 200, 300, sord, ford)) {
                CHECK(++tries < 1000);
            }
            CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, SDL_MEMORY_ORDER_SEQ_CST), 300);

            SDL_SetAtomicU32WithOrder(&au, 10u, SDL_MEMORY_ORDER_SEQ_CST);
            CHECK(!SDL_CompareAndSwapAtomicU32StrongWithOrder(&au, 11u, 20u, sord, ford));
            CHECK(SDL_CompareAndSwapAtomicU32StrongWithOrder(&au, 10u, 20u, sord, ford));
            tries = 0;
            while (!SDL_CompareAndSwapAtomicU32WeakWithOrder(&au, 20u, 30u, sord, ford)) {
                CHECK(++tries < 1000);
            }
            CHECK_INT(SDL_GetAtomicU32WithOrder(&au, SDL_MEMORY_ORDER_SEQ_CST), 30u);

            SDL_SetAtomicPointerWithOrder(&ap, &dummy_a, SDL_MEMORY_ORDER_SEQ_CST);
            CHECK(!SDL_CompareAndSwapAtomicPointerStrongWithOrder(&ap, &dummy_b, &dummy_c, sord, ford));
            CHECK(SDL_CompareAndSwapAtomicPointerStrongWithOrder(&ap, &dummy_a, &dummy_b, sord, ford));
            tries = 0;
            while (!SDL_CompareAndSwapAtomicPointerWeakWithOrder(&ap, &dummy_b, &dummy_c, sord, ford)) {
                CHECK(++tries < 1000);
            }
            CHECK(SDL_GetAtomicPointerWithOrder(&ap, SDL_MEMORY_ORDER_SEQ_CST) == &dummy_c);
        }
    }

    /* Invalid load orders (RELEASE/ACQ_REL) must safely upgrade to SEQ_CST */
    SDL_SetAtomicIntWithOrder(&ai, 42, SDL_MEMORY_ORDER_SEQ_CST);
    CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, SDL_MEMORY_ORDER_RELEASE), 42);
    CHECK_INT(SDL_GetAtomicIntWithOrder(&ai, SDL_MEMORY_ORDER_ACQ_REL), 42);
}

typedef struct ReadOnlyAtomicPage
{
    SDL_AtomicInt ai;
    SDL_AtomicU32 au;
    void *ap;
} ReadOnlyAtomicPage;

static void readonly_page_loads(void)
{
    static int sentinel_obj = 12345;
    ReadOnlyAtomicPage *page = NULL;

#ifdef SDL_PLATFORM_WINDOWS
    DWORD old_protect = 0;
    page = (ReadOnlyAtomicPage *)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    CHECK(page != NULL);
    page->ai.value = -7777;
    page->au.value = 0xCAFEBABEu;
    page->ap = &sentinel_obj;
    CHECK(VirtualProtect(page, 4096, PAGE_READONLY, &old_protect) != 0);
#elif defined(HAVE_MMAP)
    long ps = sysconf(_SC_PAGESIZE);
    size_t page_size = (ps > 0) ? (size_t)ps : 4096u;
    void *mem = mmap(NULL, page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(mem != MAP_FAILED);
    page = (ReadOnlyAtomicPage *)mem;
    page->ai.value = -7777;
    page->au.value = 0xCAFEBABEu;
    page->ap = &sentinel_obj;
    CHECK_INT(mprotect(page, page_size, PROT_READ), 0);
#else
    SKIP("No OS page-protection API available");
    return;
#endif

    /* Hardware MMU read-only verification: any RMW atomic load implementation will fault here */
    CHECK_INT(SDL_GetAtomicIntWithOrder(&page->ai, SDL_MEMORY_ORDER_RELAXED), -7777);
    CHECK_INT(SDL_GetAtomicIntWithOrder(&page->ai, SDL_MEMORY_ORDER_ACQUIRE), -7777);
    CHECK_INT(SDL_GetAtomicIntWithOrder(&page->ai, SDL_MEMORY_ORDER_SEQ_CST), -7777);

    CHECK_INT(SDL_GetAtomicU32WithOrder(&page->au, SDL_MEMORY_ORDER_RELAXED), 0xCAFEBABEu);
    CHECK_INT(SDL_GetAtomicU32WithOrder(&page->au, SDL_MEMORY_ORDER_ACQUIRE), 0xCAFEBABEu);
    CHECK_INT(SDL_GetAtomicU32WithOrder(&page->au, SDL_MEMORY_ORDER_SEQ_CST), 0xCAFEBABEu);

    CHECK(SDL_GetAtomicPointerWithOrder(&page->ap, SDL_MEMORY_ORDER_RELAXED) == &sentinel_obj);
    CHECK(SDL_GetAtomicPointerWithOrder(&page->ap, SDL_MEMORY_ORDER_ACQUIRE) == &sentinel_obj);
    CHECK(SDL_GetAtomicPointerWithOrder(&page->ap, SDL_MEMORY_ORDER_SEQ_CST) == &sentinel_obj);

#ifdef SDL_PLATFORM_WINDOWS
    CHECK(VirtualFree(page, 0, MEM_RELEASE) != 0);
#elif defined(HAVE_MMAP)
    CHECK_INT(munmap(page, page_size), 0);
#endif
}

typedef struct SpscPayload
{
    int seq;
    Uint32 magic;
    Uint64 checksum;
} SpscPayload;

typedef struct SpscContext
{
    SpscPayload slot_int;
    SpscPayload slot_u32;
    SpscPayload slot_ptr;
    SDL_AtomicInt ready_int;
    SDL_AtomicU32 ready_u32;
    void *published_ptr;
    int iterations;
    int errors;
} SpscContext;

static int SDLCALL SpscProducerThread(void *userdata)
{
    SpscContext *ctx = (SpscContext *)userdata;
    for (int i = 1; i <= ctx->iterations; ++i) {
        /* Phase 1: publish via SDL_AtomicInt RELEASE */
        while (SDL_GetAtomicIntWithOrder(&ctx->ready_int, SDL_MEMORY_ORDER_ACQUIRE) != 0) {
            SDL_CPUPauseInstruction();
        }
        ctx->slot_int.seq = i;
        ctx->slot_int.magic = 0xA5A50000u ^ (Uint32)i;
        ctx->slot_int.checksum = ((Uint64)(Uint32)i << 32) | (Uint64)ctx->slot_int.magic;
        SDL_SetAtomicIntWithOrder(&ctx->ready_int, i, SDL_MEMORY_ORDER_RELEASE);

        /* Phase 2: publish via SDL_AtomicU32 RELEASE */
        while (SDL_GetAtomicU32WithOrder(&ctx->ready_u32, SDL_MEMORY_ORDER_ACQUIRE) != 0u) {
            SDL_CPUPauseInstruction();
        }
        ctx->slot_u32.seq = i + 100000;
        ctx->slot_u32.magic = 0x5A5A0000u ^ (Uint32)i;
        ctx->slot_u32.checksum = ((Uint64)(Uint32)ctx->slot_u32.seq << 32) | (Uint64)ctx->slot_u32.magic;
        SDL_SetAtomicU32WithOrder(&ctx->ready_u32, (Uint32)i, SDL_MEMORY_ORDER_RELEASE);

        /* Phase 3: publish via pointer RELEASE */
        while (SDL_GetAtomicPointerWithOrder(&ctx->published_ptr, SDL_MEMORY_ORDER_ACQUIRE) != NULL) {
            SDL_CPUPauseInstruction();
        }
        ctx->slot_ptr.seq = i + 200000;
        ctx->slot_ptr.magic = 0x3C3C0000u ^ (Uint32)i;
        ctx->slot_ptr.checksum = ((Uint64)(Uint32)ctx->slot_ptr.seq << 32) | (Uint64)ctx->slot_ptr.magic;
        SDL_SetAtomicPointerWithOrder(&ctx->published_ptr, &ctx->slot_ptr, SDL_MEMORY_ORDER_RELEASE);
    }
    return 0;
}

static void mt_acquire_release_spsc(void)
{
    SpscContext ctx;
    SDL_zero(ctx);
    ctx.iterations = 5000;

    SDL_Thread *producer = SDL_CreateThread(SpscProducerThread, "atomic_spsc_prod", &ctx);
    CHECK(producer != NULL);

    for (int i = 1; i <= ctx.iterations; ++i) {
        int v_int;
        while ((v_int = SDL_GetAtomicIntWithOrder(&ctx.ready_int, SDL_MEMORY_ORDER_ACQUIRE)) == 0) {
            SDL_CPUPauseInstruction();
        }
        if (v_int != i || ctx.slot_int.seq != i ||
            ctx.slot_int.magic != (0xA5A50000u ^ (Uint32)i) ||
            ctx.slot_int.checksum != (((Uint64)(Uint32)i << 32) | (Uint64)ctx.slot_int.magic)) {
            ++ctx.errors;
        }
        SDL_SetAtomicIntWithOrder(&ctx.ready_int, 0, SDL_MEMORY_ORDER_RELEASE);

        Uint32 v_u32;
        while ((v_u32 = SDL_GetAtomicU32WithOrder(&ctx.ready_u32, SDL_MEMORY_ORDER_ACQUIRE)) == 0u) {
            SDL_CPUPauseInstruction();
        }
        if (v_u32 != (Uint32)i || ctx.slot_u32.seq != (i + 100000) ||
            ctx.slot_u32.magic != (0x5A5A0000u ^ (Uint32)i) ||
            ctx.slot_u32.checksum != (((Uint64)(Uint32)ctx.slot_u32.seq << 32) | (Uint64)ctx.slot_u32.magic)) {
            ++ctx.errors;
        }
        SDL_SetAtomicU32WithOrder(&ctx.ready_u32, 0u, SDL_MEMORY_ORDER_RELEASE);

        SpscPayload *p;
        while ((p = (SpscPayload *)SDL_GetAtomicPointerWithOrder(&ctx.published_ptr, SDL_MEMORY_ORDER_ACQUIRE)) == NULL) {
            SDL_CPUPauseInstruction();
        }
        if (p != &ctx.slot_ptr || p->seq != (i + 200000) ||
            p->magic != (0x3C3C0000u ^ (Uint32)i) ||
            p->checksum != (((Uint64)(Uint32)p->seq << 32) | (Uint64)p->magic)) {
            ++ctx.errors;
        }
        SDL_SetAtomicPointerWithOrder(&ctx.published_ptr, NULL, SDL_MEMORY_ORDER_RELEASE);
    }

    int status = -1;
    SDL_WaitThread(producer, &status);
    CHECK_INT(status, 0);
    CHECK_INT(ctx.errors, 0);
}

typedef struct CounterContext
{
    SDL_AtomicInt relaxed_int;
    SDL_AtomicU32 relaxed_u32;
    SDL_AtomicInt cas_int;
    SDL_AtomicU32 cas_u32;
    SDL_AtomicInt refcount;
    int per_thread;
} CounterContext;

static int SDLCALL CounterWorkerThread(void *userdata)
{
    CounterContext *ctx = (CounterContext *)userdata;
    for (int i = 0; i < ctx->per_thread; ++i) {
        SDL_AddAtomicIntWithOrder(&ctx->relaxed_int, 1, SDL_MEMORY_ORDER_RELAXED);
        SDL_AddAtomicU32WithOrder(&ctx->relaxed_u32, 1, SDL_MEMORY_ORDER_RELAXED);
        SDL_AtomicIncRefWithOrder(&ctx->refcount, SDL_MEMORY_ORDER_RELAXED);

        int expected_i = SDL_GetAtomicIntWithOrder(&ctx->cas_int, SDL_MEMORY_ORDER_RELAXED);
        while (!SDL_CompareAndSwapAtomicIntWeakWithOrder(&ctx->cas_int, expected_i, expected_i + 1,
                                                         SDL_MEMORY_ORDER_ACQ_REL, SDL_MEMORY_ORDER_RELAXED)) {
            expected_i = SDL_GetAtomicIntWithOrder(&ctx->cas_int, SDL_MEMORY_ORDER_RELAXED);
        }

        Uint32 expected_u = SDL_GetAtomicU32WithOrder(&ctx->cas_u32, SDL_MEMORY_ORDER_RELAXED);
        while (!SDL_CompareAndSwapAtomicU32WeakWithOrder(&ctx->cas_u32, expected_u, expected_u + 1u,
                                                         SDL_MEMORY_ORDER_ACQ_REL, SDL_MEMORY_ORDER_RELAXED)) {
            expected_u = SDL_GetAtomicU32WithOrder(&ctx->cas_u32, SDL_MEMORY_ORDER_RELAXED);
        }
    }
    return 0;
}

static void mt_relaxed_and_weak_cas_counters(void)
{
    enum { NUM_THREADS = 4, PER_THREAD = 5000 };
    CounterContext ctx;
    SDL_Thread *threads[NUM_THREADS];

    SDL_zero(ctx);
    ctx.per_thread = PER_THREAD;

    for (int t = 0; t < NUM_THREADS; ++t) {
        threads[t] = SDL_CreateThread(CounterWorkerThread, "atomic_ctr_worker", &ctx);
        CHECK(threads[t] != NULL);
    }
    for (int t = 0; t < NUM_THREADS; ++t) {
        int status = -1;
        SDL_WaitThread(threads[t], &status);
        CHECK_INT(status, 0);
    }

    CHECK_INT(SDL_GetAtomicIntWithOrder(&ctx.relaxed_int, SDL_MEMORY_ORDER_ACQUIRE), NUM_THREADS * PER_THREAD);
    CHECK_INT(SDL_GetAtomicU32WithOrder(&ctx.relaxed_u32, SDL_MEMORY_ORDER_ACQUIRE), (Uint32)(NUM_THREADS * PER_THREAD));
    CHECK_INT(SDL_GetAtomicIntWithOrder(&ctx.cas_int, SDL_MEMORY_ORDER_ACQUIRE), NUM_THREADS * PER_THREAD);
    CHECK_INT(SDL_GetAtomicU32WithOrder(&ctx.cas_u32, SDL_MEMORY_ORDER_ACQUIRE), (Uint32)(NUM_THREADS * PER_THREAD));
    CHECK_INT(SDL_GetAtomicIntWithOrder(&ctx.refcount, SDL_MEMORY_ORDER_ACQUIRE), NUM_THREADS * PER_THREAD);

    for (int i = 0; i < (NUM_THREADS * PER_THREAD) - 1; ++i) {
        CHECK(!SDL_AtomicDecRefWithOrder(&ctx.refcount, SDL_MEMORY_ORDER_ACQ_REL));
    }
    CHECK(SDL_AtomicDecRefWithOrder(&ctx.refcount, SDL_MEMORY_ORDER_ACQ_REL));
    CHECK_INT(SDL_GetAtomicIntWithOrder(&ctx.refcount, SDL_MEMORY_ORDER_ACQUIRE), 0);
}

static const RegressionCase cases[] = {
    { "all_orders_int_u32_ptr", all_orders_int_u32_ptr },
    { "readonly_page_loads", readonly_page_loads },
    { "mt_acquire_release_spsc", mt_acquire_release_spsc },
    { "mt_relaxed_and_weak_cas_counters", mt_relaxed_and_weak_cas_counters },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return result;
}
