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

#include <pthread.h>

#ifdef __GLIBC__
// glibc's default pthread_rwlock_t prefers readers, so recursive read locks do
// not deadlock when a writer is waiting.
#include <errno.h>

struct SDL_RWLock
{
    pthread_rwlock_t id;
};


SDL_RWLock *SDL_CreateRWLock(void)
{
    SDL_RWLock *rwlock;

    // Allocate the structure
    rwlock = (SDL_RWLock *)SDL_calloc(1, sizeof(*rwlock));
    if (rwlock) {
        if (pthread_rwlock_init(&rwlock->id, NULL) != 0) {
            SDL_SetError("pthread_rwlock_init() failed");
            SDL_free(rwlock);
            rwlock = NULL;
        }
    }
    return rwlock;
}

void SDL_DestroyRWLock(SDL_RWLock *rwlock)
{
    if (rwlock) {
        pthread_rwlock_destroy(&rwlock->id);
        SDL_free(rwlock);
    }
}

void SDL_LockRWLockForReading(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        const int rc = pthread_rwlock_rdlock(&rwlock->id);
        SDL_assert(rc == 0);  // assume we're in a lot of trouble if this assert fails.
        (void)rc;
    }
}

void SDL_LockRWLockForWriting(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        const int rc = pthread_rwlock_wrlock(&rwlock->id);
        SDL_assert(rc == 0);  // assume we're in a lot of trouble if this assert fails.
        (void)rc;
    }
}

bool SDL_TryLockRWLockForReading(SDL_RWLock *rwlock)
{
    bool result = true;

    if (rwlock) {
        const int rc = pthread_rwlock_tryrdlock(&rwlock->id);
        if (rc != 0) {
            result = false;
            if (rc != EBUSY) {
                SDL_assert(!"Error trying to lock rwlock for reading");  // assume we're in a lot of trouble if this assert fails.
            }
        }
    }

    return result;
}

bool SDL_TryLockRWLockForWriting(SDL_RWLock *rwlock)
{
    bool result = true;

    if (rwlock) {
        const int rc = pthread_rwlock_trywrlock(&rwlock->id);
        if (rc != 0) {
            result = false;
            if (rc != EBUSY) {
                SDL_assert(!"Error trying to lock rwlock for writing");  // assume we're in a lot of trouble if this assert fails.
            }
        }
    }

    return result;
}

void SDL_UnlockRWLock(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        const int rc = pthread_rwlock_unlock(&rwlock->id);
        SDL_assert(rc == 0);  // assume we're in a lot of trouble if this assert fails.
        (void)rc;
    }
}

#else
// POSIX allows pthread_rwlock_rdlock() to block a recursive reader behind a waiting
// writer (macOS/Darwin and several BSD/libc implementations do this), which deadlocks
// callers relying on SDL's documented recursive read-lock guarantee. Protect the
// reader/writer state with a mutex and condition variable so readers only wait while
// a writer actively holds the lock.
struct SDL_RWLock
{
    pthread_mutex_t lock;
    pthread_cond_t unlocked;
    int num_readers;
    int num_waiters;
    bool write_locked;
};

SDL_RWLock *SDL_CreateRWLock(void)
{
    SDL_RWLock *rwlock = (SDL_RWLock *)SDL_calloc(1, sizeof(*rwlock));
    if (rwlock) {
        if (pthread_mutex_init(&rwlock->lock, NULL) != 0) {
            SDL_SetError("pthread_mutex_init() failed");
            SDL_free(rwlock);
            return NULL;
        }
        if (pthread_cond_init(&rwlock->unlocked, NULL) != 0) {
            SDL_SetError("pthread_cond_init() failed");
            pthread_mutex_destroy(&rwlock->lock);
            SDL_free(rwlock);
            return NULL;
        }
    }
    return rwlock;
}

void SDL_DestroyRWLock(SDL_RWLock *rwlock)
{
    if (rwlock) {
        pthread_cond_destroy(&rwlock->unlocked);
        pthread_mutex_destroy(&rwlock->lock);
        SDL_free(rwlock);
    }
}

void SDL_LockRWLockForReading(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        int rc = pthread_mutex_lock(&rwlock->lock);
        SDL_assert(rc == 0);
        while (rwlock->write_locked) {
            rwlock->num_waiters++;
            rc = pthread_cond_wait(&rwlock->unlocked, &rwlock->lock);
            rwlock->num_waiters--;
            SDL_assert(rc == 0);
        }
        rwlock->num_readers++;
        rc = pthread_mutex_unlock(&rwlock->lock);
        SDL_assert(rc == 0);
        (void)rc;
    }
}

void SDL_LockRWLockForWriting(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        int rc = pthread_mutex_lock(&rwlock->lock);
        SDL_assert(rc == 0);
        while (rwlock->write_locked || rwlock->num_readers > 0) {
            rwlock->num_waiters++;
            rc = pthread_cond_wait(&rwlock->unlocked, &rwlock->lock);
            rwlock->num_waiters--;
            SDL_assert(rc == 0);
        }
        rwlock->write_locked = true;
        rc = pthread_mutex_unlock(&rwlock->lock);
        SDL_assert(rc == 0);
        (void)rc;
    }
}

bool SDL_TryLockRWLockForReading(SDL_RWLock *rwlock)
{
    bool result = true;

    if (rwlock) {
        int rc = pthread_mutex_lock(&rwlock->lock);
        SDL_assert(rc == 0);
        if (!rwlock->write_locked) {
            rwlock->num_readers++;
        } else {
            result = false;
        }
        rc = pthread_mutex_unlock(&rwlock->lock);
        SDL_assert(rc == 0);
        (void)rc;
    }

    return result;
}

bool SDL_TryLockRWLockForWriting(SDL_RWLock *rwlock)
{
    bool result = true;

    if (rwlock) {
        int rc = pthread_mutex_lock(&rwlock->lock);
        SDL_assert(rc == 0);
        if (!rwlock->write_locked && rwlock->num_readers == 0) {
            rwlock->write_locked = true;
        } else {
            result = false;
        }
        rc = pthread_mutex_unlock(&rwlock->lock);
        SDL_assert(rc == 0);
        (void)rc;
    }

    return result;
}

void SDL_UnlockRWLock(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS  // clang doesn't know about NULL mutexes
{
    if (rwlock) {
        int rc = pthread_mutex_lock(&rwlock->lock);
        SDL_assert(rc == 0);
        if (rwlock->write_locked) {
            rwlock->write_locked = false;
        } else if (rwlock->num_readers > 0) {
            rwlock->num_readers--;
        } else {
            SDL_assert(!"Unlocking an unlocked rwlock");
        }
        if (rwlock->num_readers == 0 && rwlock->num_waiters > 0) {
            // Broadcast before unlocking so a waking waiter cannot destroy the rwlock mid-broadcast.
            rc = pthread_cond_broadcast(&rwlock->unlocked);
            SDL_assert(rc == 0);
        }
        rc = pthread_mutex_unlock(&rwlock->lock);
        SDL_assert(rc == 0);
        (void)rc;
    }
}
#endif

