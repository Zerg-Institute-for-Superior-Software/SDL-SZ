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
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

/**
 * Implementation based on Slim Reader/Writer (SRW) Locks for Win 7 and newer.
 */

// This header makes sure SRWLOCK and CONDITION_VARIABLE are actually declared, even on ancient WinSDKs.
#include "SDL_sysmutex_c.h"

typedef VOID (WINAPI *pfnInitializeSRWLock)(PSRWLOCK);
typedef VOID (WINAPI *pfnReleaseSRWLockExclusive)(PSRWLOCK);
typedef VOID (WINAPI *pfnAcquireSRWLockExclusive)(PSRWLOCK);
typedef VOID (WINAPI *pfnInitializeConditionVariable)(PCONDITION_VARIABLE);
typedef VOID (WINAPI *pfnWakeAllConditionVariable)(PCONDITION_VARIABLE);
typedef BOOL (WINAPI *pfnSleepConditionVariableSRW)(PCONDITION_VARIABLE, PSRWLOCK, DWORD, ULONG);

static pfnInitializeSRWLock pInitializeSRWLock = NULL;
static pfnReleaseSRWLockExclusive pReleaseSRWLockExclusive = NULL;
static pfnAcquireSRWLockExclusive pAcquireSRWLockExclusive = NULL;
static pfnInitializeConditionVariable pInitializeConditionVariable = NULL;
static pfnWakeAllConditionVariable pWakeAllConditionVariable = NULL;
static pfnSleepConditionVariableSRW pSleepConditionVariableSRW = NULL;

typedef SDL_RWLock *(*pfnSDL_CreateRWLock)(void);
typedef void (*pfnSDL_DestroyRWLock)(SDL_RWLock *);
typedef void (*pfnSDL_LockRWLockForReading)(SDL_RWLock *);
typedef void (*pfnSDL_LockRWLockForWriting)(SDL_RWLock *);
typedef bool (*pfnSDL_TryLockRWLockForReading)(SDL_RWLock *);
typedef bool (*pfnSDL_TryLockRWLockForWriting)(SDL_RWLock *);
typedef void (*pfnSDL_UnlockRWLock)(SDL_RWLock *);

typedef struct SDL_rwlock_impl_t
{
    pfnSDL_CreateRWLock Create;
    pfnSDL_DestroyRWLock Destroy;
    pfnSDL_LockRWLockForReading LockForReading;
    pfnSDL_LockRWLockForWriting LockForWriting;
    pfnSDL_TryLockRWLockForReading TryLockForReading;
    pfnSDL_TryLockRWLockForWriting TryLockForWriting;
    pfnSDL_UnlockRWLock Unlock;
} SDL_rwlock_impl_t;

// Implementation will be chosen at runtime based on available Kernel features
static SDL_rwlock_impl_t SDL_rwlock_impl_active = { 0 };
static SDL_AtomicInt SDL_rwlock_impl_init_state;

// rwlock implementation using Win7+ slim read/write locks (SRWLOCK) with a
// lock-free atomic fast path for uncontended reader/writer acquire and release.

/* State bit layout:
 *   bits  0..29 : active reader count (up to RWLOCK_READER_MASK)
 *   bit   30    : RWLOCK_WAITERS_BIT (threads sleeping on `unlocked` under `srw`)
 *   bit   31    : RWLOCK_WRITER_BIT  (exclusive writer holds the lock)
 *
 * Readers may acquire via the lock-free CAS even while RWLOCK_WAITERS_BIT is set,
 * preserving recursive read-lock re-entrancy while a writer is waiting.
 * Writers and the last reader unlocking while RWLOCK_WAITERS_BIT is set synchronize
 * through `srw` so WakeAllConditionVariable completes before another owner can
 * acquire and destroy the rwlock.
 */
#define RWLOCK_READER_MASK 0x3FFFFFFFL
#define RWLOCK_WAITERS_BIT 0x40000000L
#define RWLOCK_WRITER_BIT  ((LONG)0x80000000UL)

typedef struct SDL_rwlock_srw
{
    volatile LONG state;
    SRWLOCK srw;
    CONDITION_VARIABLE unlocked;
    Uint32 waiters;
} SDL_rwlock_srw;

static SDL_RWLock *SDL_CreateRWLock_srw(void)
{
    SDL_rwlock_srw *rwlock = (SDL_rwlock_srw *)SDL_calloc(1, sizeof(*rwlock));
    if (rwlock) {
        pInitializeSRWLock(&rwlock->srw);
        pInitializeConditionVariable(&rwlock->unlocked);
    }
    return (SDL_RWLock *)rwlock;
}

static void SDL_DestroyRWLock_srw(SDL_RWLock *_rwlock)
{
    SDL_rwlock_srw *rwlock = (SDL_rwlock_srw *) _rwlock;
    // There are no kernel allocated resources
    SDL_free(rwlock);
}

static void SDL_LockRWLockForReading_srw(SDL_RWLock *_rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    SDL_rwlock_srw *rwlock = (SDL_rwlock_srw *) _rwlock;
    for (;;) {
        LONG s = rwlock->state;
        if ((s & RWLOCK_WRITER_BIT) == 0 && (s & RWLOCK_READER_MASK) < RWLOCK_READER_MASK) {
            if (InterlockedCompareExchange(&rwlock->state, s + 1, s) == s) {
                return;
            }
            continue;
        }

        // Slow path: writer owns the lock (or reader count saturated)
        pAcquireSRWLockExclusive(&rwlock->srw);
        rwlock->waiters++;
        InterlockedOr(&rwlock->state, RWLOCK_WAITERS_BIT);
        for (;;) {
            s = rwlock->state;
            if ((s & RWLOCK_WRITER_BIT) == 0 && (s & RWLOCK_READER_MASK) < RWLOCK_READER_MASK) {
                LONG next = s + 1;
                if (rwlock->waiters == 1) {
                    next &= ~RWLOCK_WAITERS_BIT;
                }
                if (InterlockedCompareExchange(&rwlock->state, next, s) == s) {
                    rwlock->waiters--;
                    pReleaseSRWLockExclusive(&rwlock->srw);
                    return;
                }
                continue;
            }
            pSleepConditionVariableSRW(&rwlock->unlocked, &rwlock->srw, INFINITE, 0);
        }
    }
}

static void SDL_LockRWLockForWriting_srw(SDL_RWLock *_rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    SDL_rwlock_srw *rwlock = (SDL_rwlock_srw *) _rwlock;

    // Fast path only when completely uncontended (no readers, no writer, no waiters)
    if (rwlock->state == 0) {
        if (InterlockedCompareExchange(&rwlock->state, RWLOCK_WRITER_BIT, 0) == 0) {
            return;
        }
    }

    pAcquireSRWLockExclusive(&rwlock->srw);
    rwlock->waiters++;
    InterlockedOr(&rwlock->state, RWLOCK_WAITERS_BIT);
    for (;;) {
        LONG s = rwlock->state;
        if ((s & (RWLOCK_WRITER_BIT | RWLOCK_READER_MASK)) == 0) {
            LONG next = s | RWLOCK_WRITER_BIT;
            if (rwlock->waiters == 1) {
                next &= ~RWLOCK_WAITERS_BIT;
            }
            if (InterlockedCompareExchange(&rwlock->state, next, s) == s) {
                rwlock->waiters--;
                pReleaseSRWLockExclusive(&rwlock->srw);
                return;
            }
            continue;
        }
        pSleepConditionVariableSRW(&rwlock->unlocked, &rwlock->srw, INFINITE, 0);
    }
}

static bool SDL_TryLockRWLockForReading_srw(SDL_RWLock *_rwlock)
{
    SDL_rwlock_srw *rwlock = (SDL_rwlock_srw *) _rwlock;
    for (;;) {
        LONG s = rwlock->state;
        if ((s & RWLOCK_WRITER_BIT) != 0 || (s & RWLOCK_READER_MASK) >= RWLOCK_READER_MASK) {
            return false;
        }
        if (InterlockedCompareExchange(&rwlock->state, s + 1, s) == s) {
            return true;
        }
    }
}

static bool SDL_TryLockRWLockForWriting_srw(SDL_RWLock *_rwlock)
{
    SDL_rwlock_srw *rwlock = (SDL_rwlock_srw *) _rwlock;
    LONG s = rwlock->state;
    if (s == 0) {
        if (InterlockedCompareExchange(&rwlock->state, RWLOCK_WRITER_BIT, 0) == 0) {
            return true;
        }
        s = rwlock->state;
    }
    if ((s & (RWLOCK_WRITER_BIT | RWLOCK_READER_MASK)) != 0) {
        return false;
    }

    // RWLOCK_WAITERS_BIT is set: synchronize through srw so we don't race an unlocking thread's WakeAll
    bool result = false;
    pAcquireSRWLockExclusive(&rwlock->srw);
    for (;;) {
        s = rwlock->state;
        if ((s & (RWLOCK_WRITER_BIT | RWLOCK_READER_MASK)) != 0) {
            break;
        }
        if (InterlockedCompareExchange(&rwlock->state, s | RWLOCK_WRITER_BIT, s) == s) {
            result = true;
            break;
        }
    }
    pReleaseSRWLockExclusive(&rwlock->srw);
    return result;
}

static void SDL_UnlockRWLock_srw(SDL_RWLock *_rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    SDL_rwlock_srw *rwlock = (SDL_rwlock_srw *) _rwlock;
    for (;;) {
        LONG s = rwlock->state;
        if (s & RWLOCK_WRITER_BIT) {
            if ((s & RWLOCK_WAITERS_BIT) == 0) {
                if (InterlockedCompareExchange(&rwlock->state, s & ~RWLOCK_WRITER_BIT, s) == s) {
                    return;
                }
                continue;
            }
            pAcquireSRWLockExclusive(&rwlock->srw);
            for (;;) {
                s = rwlock->state;
                if (InterlockedCompareExchange(&rwlock->state, s & ~RWLOCK_WRITER_BIT, s) == s) {
                    break;
                }
            }
            if (rwlock->waiters > 0) {
                // Wake before releasing SRWLOCK, the next owner may destroy the rwlock.
                pWakeAllConditionVariable(&rwlock->unlocked);
            }
            pReleaseSRWLockExclusive(&rwlock->srw);
            return;
        } else {
            LONG readers = (s & RWLOCK_READER_MASK);
            SDL_assert(readers > 0);
            if (readers == 0) {
                return;
            }
            if (readers > 1 || (s & RWLOCK_WAITERS_BIT) == 0) {
                if (InterlockedCompareExchange(&rwlock->state, s - 1, s) == s) {
                    return;
                }
                continue;
            }
            // Last reader unlocking while waiters are present
            pAcquireSRWLockExclusive(&rwlock->srw);
            LONG new_s;
            for (;;) {
                s = rwlock->state;
                new_s = s - 1;
                if (InterlockedCompareExchange(&rwlock->state, new_s, s) == s) {
                    break;
                }
            }
            if ((new_s & RWLOCK_READER_MASK) == 0 && rwlock->waiters > 0) {
                pWakeAllConditionVariable(&rwlock->unlocked);
            }
            pReleaseSRWLockExclusive(&rwlock->srw);
            return;
        }
    }
}

static const SDL_rwlock_impl_t SDL_rwlock_impl_srw = {
    &SDL_CreateRWLock_srw,
    &SDL_DestroyRWLock_srw,
    &SDL_LockRWLockForReading_srw,
    &SDL_LockRWLockForWriting_srw,
    &SDL_TryLockRWLockForReading_srw,
    &SDL_TryLockRWLockForWriting_srw,
    &SDL_UnlockRWLock_srw
};


#include "../generic/SDL_sysrwlock_c.h"

// Generic rwlock implementation using SDL_Mutex, SDL_Condition, and SDL_AtomicInt
static const SDL_rwlock_impl_t SDL_rwlock_impl_generic = {
    &SDL_CreateRWLock_generic,
    &SDL_DestroyRWLock_generic,
    &SDL_LockRWLockForReading_generic,
    &SDL_LockRWLockForWriting_generic,
    &SDL_TryLockRWLockForReading_generic,
    &SDL_TryLockRWLockForWriting_generic,
    &SDL_UnlockRWLock_generic
};

SDL_RWLock *SDL_CreateRWLock(void)
{
    if (SDL_AtomicLoadIntAcquire(&SDL_rwlock_impl_init_state) != 2) {
        if (SDL_CompareAndSwapAtomicInt(&SDL_rwlock_impl_init_state, 0, 1)) {
            // Default to generic implementation, works with all mutex implementations
            const SDL_rwlock_impl_t *impl = &SDL_rwlock_impl_generic;
            {
                HMODULE kernel32 = GetModuleHandle(TEXT("kernel32.dll"));
                if (kernel32) {
                    bool okay = true;
                    #define LOOKUP_SRW_SYM(sym) if (okay) { if ((p##sym = (pfn##sym)GetProcAddress(kernel32, #sym)) == NULL) { okay = false; } }
                    LOOKUP_SRW_SYM(InitializeSRWLock);
                    LOOKUP_SRW_SYM(ReleaseSRWLockExclusive);
                    LOOKUP_SRW_SYM(AcquireSRWLockExclusive);
                    LOOKUP_SRW_SYM(InitializeConditionVariable);
                    LOOKUP_SRW_SYM(WakeAllConditionVariable);
                    LOOKUP_SRW_SYM(SleepConditionVariableSRW);
                    #undef LOOKUP_SRW_SYM
                    if (okay) {
                        impl = &SDL_rwlock_impl_srw;  // Use the Windows provided API instead of generic fallback
                    }
                }
            }

            SDL_copyp(&SDL_rwlock_impl_active, impl);
            SDL_SetAtomicInt(&SDL_rwlock_impl_init_state, 2);
        } else {
            while (SDL_AtomicLoadIntAcquire(&SDL_rwlock_impl_init_state) != 2) {
                SwitchToThread();
            }
        }
    }
    return SDL_rwlock_impl_active.Create();
}

void SDL_DestroyRWLock(SDL_RWLock *rwlock)
{
    if (rwlock) {
        SDL_rwlock_impl_active.Destroy(rwlock);
    }
}

void SDL_LockRWLockForReading(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        SDL_rwlock_impl_active.LockForReading(rwlock);
    }
}

void SDL_LockRWLockForWriting(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        SDL_rwlock_impl_active.LockForWriting(rwlock);
    }
}

bool SDL_TryLockRWLockForReading(SDL_RWLock *rwlock)
{
    bool result = true;
    if (rwlock) {
        result = SDL_rwlock_impl_active.TryLockForReading(rwlock);
    }
    return result;
}

bool SDL_TryLockRWLockForWriting(SDL_RWLock *rwlock)
{
    bool result = true;
    if (rwlock) {
        result = SDL_rwlock_impl_active.TryLockForWriting(rwlock);
    }
    return result;
}

void SDL_UnlockRWLock(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        SDL_rwlock_impl_active.Unlock(rwlock);
    }
}

