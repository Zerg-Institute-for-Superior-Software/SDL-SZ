/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A thread asks for the size of the cache lines while another one reads the type of the CPU, which
   the size depends on. There is nothing to hook between the instructions that store the type, so the
   processor runs them in single steps. A signal handler takes the place of the other thread. */

#include "SDL_internal.h"

#include "regression.h"

#if defined(SDL_PLATFORM_LINUX) && (defined(__x86_64__) || defined(__i386__))

#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#define TRAP_FLAG 0x100 /* in the flags register, a SIGTRAP follows each instruction if it is set */

static volatile sig_atomic_t in_handler;
static sigjmp_buf handler_waits;

static void LockSpinlock(SDL_SpinLock *lock)
{
    if (!in_handler) {
        SDL_LockSpinlock(lock);
    } else if (!SDL_TryLockSpinlock(lock)) {
        siglongjmp(handler_waits, 1); /* another thread would wait until the interrupted one is done */
    }
}

#undef SDL_LockSpinlock
#define SDL_LockSpinlock LockSpinlock

/* With these, the size is right on Linux even if the type isn't */
#undef SDL_PLATFORM_LINUX
#undef _SC_LEVEL1_DCACHE_LINESIZE

#include "../../../src/cpuinfo/SDL_cpuinfo.c"

typedef struct
{
    int num_steps;
    int size;       /* for the thread that is interrupted */
    int other_size; /* for the other one */
} Result;

static Result *result; /* shared with the new processes */
static int interrupted_step;
static volatile sig_atomic_t single_steps;
static volatile sig_atomic_t finished;

static void OnTrap(int sig, siginfo_t *info, void *context)
{
    greg_t *flags = &((ucontext_t *)context)->uc_mcontext.gregs[REG_EFL];

    if (!single_steps) {
        single_steps = 1;
        *flags |= TRAP_FLAG;
    } else if (finished) {
        *flags &= ~TRAP_FLAG;
    } else if (result->num_steps++ == interrupted_step) {
        *flags &= ~TRAP_FLAG;
        in_handler = 1;
        if (sigsetjmp(handler_waits, 0) == 0) {
            result->other_size = SDL_GetCPUCacheLineSize();
        }
        in_handler = 0;
    }
}

/* The type is only read once in a process */
static void GetSizeInNewProcess(int step)
{
    int status = -1;
    pid_t child;

    SDL_zerop(result);
    interrupted_step = step;
    child = fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        struct sigaction action;

        SDL_zero(action);
        action.sa_sigaction = OnTrap;
        action.sa_flags = SA_SIGINFO;
        if (sigaction(SIGTRAP, &action, NULL) != 0) {
            _exit(1);
        }
        raise(SIGTRAP);
        result->size = SDL_GetCPUCacheLineSize();
        finished = 1;
        if (!result->other_size) {
            result->other_size = SDL_GetCPUCacheLineSize();
        }
        _exit(0);
    }
    REQUIRE(waitpid(child, &status, 0) == child);
    REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void interrupted_type(void)
{
    int steps, size, i;

    result = (Result *)mmap(NULL, sizeof(*result), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    REQUIRE(result != MAP_FAILED);
    SDL_HasSSE2(); /* the features are known already, that takes fewer steps */

    GetSizeInNewProcess(-1);
    steps = result->num_steps;
    size = result->size;
    printf("%d bytes after %d steps\n", size, steps);
    if (steps == 0) {
        SKIP("the processor doesn't support single steps");
    }
    CHECK(size > 0);

    for (i = 0; i < steps; ++i) {
        GetSizeInNewProcess(i);
        if (result->size != size || result->other_size != size) {
            printf("interrupted after step %d of %d:\n", i + 1, steps);
        }
        CHECK_INT(result->size, size);
        CHECK_INT(result->other_size, size);
    }
    munmap(result, sizeof(*result));
}

#else

static void interrupted_type(void)
{
    SKIP("this needs Linux on an x86 processor");
}

#endif

static const RegressionCase cases[] = {
    { "interrupted_type", interrupted_type },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
