/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of libctru that the tests need */
#ifndef fake_3ds_h_
#define fake_3ds_h_

#include <stdio.h>
#include <stdlib.h>

/* Locks. There is only one real thread, so waiting for a lock would never end. */

extern int fake_thread; /* the thread that runs now, not 0 */

typedef struct
{
    int thread;
    int counter;
} RecursiveLock;

static inline void RecursiveLock_Init(RecursiveLock *lock)
{
    lock->thread = 0;
    lock->counter = 0;
}

/* Returns zero on success, non-zero on failure */
static inline int RecursiveLock_TryLock(RecursiveLock *lock)
{
    if (lock->counter > 0 && lock->thread != fake_thread) {
        return 1;
    }
    lock->thread = fake_thread;
    ++lock->counter;
    return 0;
}

static inline void RecursiveLock_Lock(RecursiveLock *lock)
{
    if (RecursiveLock_TryLock(lock) != 0) {
        printf("deadlock: thread %d waits for thread %d\n", fake_thread, lock->thread);
        exit(1);
    }
}

static inline void RecursiveLock_Unlock(RecursiveLock *lock)
{
    if (lock->counter == 0 || lock->thread != fake_thread) {
        printf("thread %d unlocks a lock that it doesn't own\n", fake_thread);
        exit(1);
    }
    --lock->counter;
}

#endif /* fake_3ds_h_ */
