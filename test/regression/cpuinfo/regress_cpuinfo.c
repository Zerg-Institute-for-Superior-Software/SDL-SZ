/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Several threads that ask for the features of the CPU while they are not known yet */

#include "SDL_internal.h"

/* Called in the middle of the detection, as if the thread was interrupted there */
static void DetectionStep(void);

static const char *GetFakeHint(const char *name)
{
    DetectionStep();
    return "-mmx,-altivec,-arm-simd,-lsx";
}

static Uint32 GetMaximum(Uint32 a, Uint32 b)
{
    DetectionStep();
    return (a > b) ? a : b;
}

#undef SDL_GetHint
#define SDL_GetHint GetFakeHint
#undef SDL_max
#define SDL_max(a, b) GetMaximum(a, b)

#include "../../../src/cpuinfo/SDL_cpuinfo.c"

#include "../regression.h"

#ifdef TEST_USES_FORK
#include <sys/wait.h>
#include <unistd.h>
#endif

typedef struct
{
    Uint32 alignment;
    Uint32 features;
} CPUInfo;

static void QueryCPU(CPUInfo *info)
{
    static bool (SDLCALL * const functions[])(void) = {
        SDL_HasAltiVec, SDL_HasMMX, SDL_HasSSE, SDL_HasSSE2, SDL_HasSSE3, SDL_HasSSE41, SDL_HasSSE42, SDL_HasAVX,
        SDL_HasAVX2, SDL_HasAVX512F, SDL_HasARMSIMD, SDL_HasNEON, SDL_HasLSX, SDL_HasLASX, SDL_HasSVE2
    };
    int i;

    info->alignment = (Uint32)SDL_GetSIMDAlignment();
    info->features = 0;
    for (i = 0; i < SDL_arraysize(functions); ++i) {
        if (functions[i]()) {
            info->features |= (1u << i);
        }
    }
}

static bool SameCPU(const CPUInfo *a, const CPUInfo *b)
{
    return a->alignment == b->alignment && a->features == b->features;
}

/* One thread is interrupted at every step of the detection, and another one asks for the features */

#define TIMEOUT_MS 10000

static SDL_ThreadID detecting_thread;
static int num_steps;
static int interrupted_step = -1;
static SDL_Semaphore *start_query;
static SDL_Semaphore *query_done;
static CPUInfo other_result;

static void DetectionStep(void)
{
    if (SDL_GetCurrentThreadID() == detecting_thread && num_steps++ == interrupted_step) {
        SDL_SignalSemaphore(start_query);
        /* It's fine if the other thread waits until the detection is done */
        if (SDL_WaitSemaphoreTimeout(query_done, 100)) {
            SDL_SignalSemaphore(query_done);
        }
    }
}

static int SDLCALL QueryWhenInterrupted(void *data)
{
    if (SDL_WaitSemaphoreTimeout(start_query, TIMEOUT_MS)) {
        QueryCPU(&other_result);
        SDL_SignalSemaphore(query_done);
    }
    return 0;
}

static void interrupted_detection(void)
{
    CPUInfo expected, result;
    int steps, i;

    detecting_thread = SDL_GetCurrentThreadID();
    SDL_QuitCPUInfo();
    num_steps = 0;
    QueryCPU(&expected);
    steps = num_steps;
    REQUIRE(steps > 0);

    for (i = 0; i < steps; ++i) {
        SDL_Thread *thread;

        start_query = SDL_CreateSemaphore(0);
        query_done = SDL_CreateSemaphore(0);
        thread = SDL_CreateThread(QueryWhenInterrupted, "query", NULL);
        REQUIRE(start_query && query_done && thread);
        SDL_zero(other_result);

        SDL_QuitCPUInfo();
        num_steps = 0;
        interrupted_step = i;
        QueryCPU(&result);
        interrupted_step = -1;

        REQUIRE(SDL_WaitSemaphoreTimeout(query_done, TIMEOUT_MS));
        SDL_WaitThread(thread, NULL);
        SDL_DestroySemaphore(start_query);
        SDL_DestroySemaphore(query_done);

        if (!SameCPU(&result, &expected) || !SameCPU(&other_result, &expected)) {
            printf("step %d of %d:\n", i + 1, steps);
        }
        CHECK_INT(result.alignment, expected.alignment);
        CHECK_INT(result.features, expected.features);
        CHECK_INT(other_result.alignment, expected.alignment);
        CHECK_INT(other_result.features, expected.features);
    }
}

#ifdef TEST_USES_FORK

/* The registers of the CPU are only read once in a process, and there is no way to interrupt that.
   So this uses many new processes, in which several threads start at the same time. */

#define NUM_PROCESSES 200
#define NUM_THREADS   8
#define MAX_TIME_MS   5000 /* on a busy machine, fewer processes have to be enough */

static SDL_AtomicInt num_waiting;

static int SDLCALL QueryAtTheSameTime(void *data)
{
    SDL_AddAtomicInt(&num_waiting, -1);
    while (SDL_GetAtomicInt(&num_waiting) > 0) {
        /* wait for the others */
    }
    QueryCPU((CPUInfo *)data);
    return 0;
}

static void QueryInNewProcess(int num_threads, CPUInfo *results)
{
    const size_t size = num_threads * sizeof(*results);
    int fds[2];
    int status = -1;
    pid_t child;

    REQUIRE(pipe(fds) == 0);
    child = fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        SDL_Thread *threads[NUM_THREADS];
        int i;

        SDL_SetAtomicInt(&num_waiting, num_threads);
        for (i = 0; i < num_threads; ++i) {
            threads[i] = SDL_CreateThread(QueryAtTheSameTime, "query", &results[i]);
            if (!threads[i]) {
                _exit(1);
            }
        }
        for (i = 0; i < num_threads; ++i) {
            SDL_WaitThread(threads[i], NULL);
        }
        _exit((write(fds[1], results, size) == (ssize_t)size) ? 0 : 1);
    }
    close(fds[1]); /* so that read() doesn't block if the child fails */
    REQUIRE(read(fds[0], results, size) == (ssize_t)size);
    REQUIRE(waitpid(child, &status, 0) == child);
    REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    close(fds[0]);
}

static void first_detection_in_all_threads(void)
{
    CPUInfo expected;
    CPUInfo results[NUM_THREADS];
    int wrong = 0;
    int i, j;
    const Uint64 end = SDL_GetTicks() + MAX_TIME_MS;

    QueryInNewProcess(1, &expected);

    for (i = 0; i < NUM_PROCESSES && SDL_GetTicks() < end; ++i) {
        SDL_zeroa(results);
        QueryInNewProcess(NUM_THREADS, results);
        for (j = 0; j < NUM_THREADS; ++j) {
            if (!SameCPU(&results[j], &expected)) {
                if (!wrong) {
                    printf("alignment %d and features 0x%x, expected %d and 0x%x\n",
                           (int)results[j].alignment, (unsigned int)results[j].features,
                           (int)expected.alignment, (unsigned int)expected.features);
                }
                ++wrong;
            }
        }
    }
    CHECK_INT(wrong, 0);
}

#endif /* TEST_USES_FORK */

static void cpuid_preserves_state(void)
{
#if (defined(__x86_64__) && !defined(__arm64ec__)) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    Uint64 guard_before[16];
    Uint64 guard_after[16];
    int a1 = 0, b1 = 0, c1 = 0, d1 = 0;
    int a2 = 0, b2 = 0, c2 = 0, d2 = 0;
    int i;

    for (i = 0; i < (int)SDL_arraysize(guard_before); ++i) {
        guard_before[i] = 0x5A5A5A5A5A5A5A5AULL ^ (Uint64)(i + 1);
        guard_after[i] = 0xA5A5A5A5A5A5A5A5ULL ^ (Uint64)(i + 1);
    }

    CHECK_INT(CPU_haveCPUID(), 1);
    cpuid(0, a1, b1, c1, d1);
    cpuid(0, a2, b2, c2, d2);

    REQUIRE(a1 > 0);
    CHECK_INT(a1, a2);
    CHECK_INT(b1, b2);
    CHECK_INT(c1, c2);
    CHECK_INT(d1, d2);
    REQUIRE((b1 | c1 | d1) != 0);

    for (i = 0; i < (int)SDL_arraysize(guard_before); ++i) {
        REQUIRE(guard_before[i] == (0x5A5A5A5A5A5A5A5AULL ^ (Uint64)(i + 1)));
        REQUIRE(guard_after[i] == (0xA5A5A5A5A5A5A5A5ULL ^ (Uint64)(i + 1)));
    }
#else
    SKIP("CPUID check only applies to x86/x86-64");
#endif
}

static void sve2_detection(void)
{
#if defined(SDL_PLATFORM_WINDOWS) && (defined(_M_ARM64) || defined(__aarch64__))
    CHECK_INT(PF_ARM_SVE2_INSTRUCTIONS_AVAILABLE, 47);
    CHECK(SDL_HasSVE2() == (IsProcessorFeaturePresent(PF_ARM_SVE2_INSTRUCTIONS_AVAILABLE) != 0));
#elif defined(__aarch64__) && ((defined(SDL_PLATFORM_LINUX) && defined(HAVE_GETAUXVAL)) || defined(SDL_PLATFORM_ANDROID))
    CHECK(SDL_HasSVE2() == ((getauxval(AT_HWCAP2) & HWCAP2_SVE2) != 0 && (getauxval(AT_HWCAP) & HWCAP_SVE) != 0));
#else
    CHECK(!SDL_HasSVE2());
#endif
}

static const RegressionCase cases[] = {
#ifdef TEST_USES_FORK
    /* Before the others, which already read the registers */
    { "first_detection_in_all_threads", first_detection_in_all_threads },
#endif
    { "sve2_detection", sve2_detection },
    { "interrupted_detection", interrupted_detection },
    { "cpuid_preserves_state", cpuid_preserves_state },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
