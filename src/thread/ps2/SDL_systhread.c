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

#ifdef SDL_THREAD_PS2

// PS2 thread management routines for SDL

#include <stdio.h>
#include <stdlib.h>

#include "../SDL_systhread.h"
#include "../SDL_thread_c.h"
#include <kernel.h>

typedef struct DetachedThread
{
    int handle;
    int sema;
    struct DetachedThread *next;
} DetachedThread;

// The detached threads that haven't been cleaned up
static void *detached_threads;

static void FinishThread(int handle, int sema)
{
    ee_thread_status_t info;
    int res;

    res = ReferThreadStatus(handle, &info);
    TerminateThread(handle);
    DeleteThread(handle);
    DeleteSema(sema);

    if (res > 0) {
        SDL_free(info.stack);
    }
}

static void AddDetachedThread(DetachedThread *detached)
{
    do {
        detached->next = (DetachedThread *)SDL_GetAtomicPointer(&detached_threads);
    } while (!SDL_CompareAndSwapAtomicPointer(&detached_threads, detached->next, detached));
}

// A thread can't free its own stack, so this is done when another one is created
static void CleanupDetachedThreads(void)
{
    DetachedThread *detached = (DetachedThread *)SDL_SetAtomicPointer(&detached_threads, NULL);

    while (detached) {
        DetachedThread *next = detached->next;
        if (PollSema(detached->sema) >= 0) {
            FinishThread(detached->handle, detached->sema);
            SDL_free(detached);
        } else {
            AddDetachedThread(detached);
        }
        detached = next;
    }
}

static int childThread(void *arg)
{
    SDL_Thread *thread = (SDL_Thread *)arg;
    const int sema = (int)thread->endfunc;

    SDL_RunThread(thread);

    // The SDL_Thread may be gone now
    SignalSema(sema);
    return 0;
}

bool SDL_SYS_CreateThread(SDL_Thread *thread,
                          SDL_FunctionPointer pfnBeginThread,
                          SDL_FunctionPointer pfnEndThread)
{
    ee_thread_status_t status;
    ee_thread_t eethread;
    ee_sema_t sema;
    int sema_id;
    size_t stack_size;
    int priority = 32;

    CleanupDetachedThreads();

    // Set priority of new thread to the same as the current thread
    // status.size = sizeof(ee_thread_t);
    if (ReferThreadStatus(GetThreadId(), &status) == 0) {
        priority = status.current_priority;
    }

    stack_size = thread->stacksize ? ((int)thread->stacksize) : 0x1800;

    // Create EE Thread
    eethread.attr = 0;
    eethread.option = 0;
    eethread.func = &childThread;
    eethread.stack = SDL_malloc(stack_size);
    if (!eethread.stack) {
        return false;
    }
    eethread.stack_size = stack_size;
    eethread.gp_reg = &_gp;
    eethread.initial_priority = priority;
    thread->handle = CreateThread(&eethread);

    if (thread->handle < 0) {
        SDL_free(eethread.stack);
        return SDL_SetError("CreateThread() failed");
    }

    // Prepare el semaphore for the ending function
    sema.init_count = 0;
    sema.max_count = 1;
    sema.option = 0;
    sema_id = CreateSema(&sema);
    if (sema_id < 0) {
        DeleteThread(thread->handle);
        SDL_free(eethread.stack);
        return SDL_SetError("CreateSema() failed");
    }
    thread->endfunc = (void *)sema_id;

    if (StartThread(thread->handle, thread) < 0) {
        DeleteSema(sema_id);
        DeleteThread(thread->handle);
        SDL_free(eethread.stack);
        return SDL_SetError("StartThread() failed");
    }

    thread->threadid = (SDL_ThreadID) thread->handle;

    return true;
}

void SDL_SYS_SetupThread(const char *name)
{
    // Do nothing.
}

SDL_ThreadID SDL_GetCurrentThreadID(void)
{
    return (SDL_ThreadID)GetThreadId();
}

void SDL_SYS_WaitThread(SDL_Thread *thread)
{
    WaitSema((int)thread->endfunc);
    ReleaseWaitThread(thread->handle);
    FinishThread(thread->handle, (int)thread->endfunc);
}

void SDL_SYS_DetachThread(SDL_Thread *thread)
{
    DetachedThread *detached = (DetachedThread *)SDL_malloc(sizeof(*detached));

    if (detached) {
        detached->handle = thread->handle;
        detached->sema = (int)thread->endfunc;
        AddDetachedThread(detached);
    }
}

bool SDL_SYS_SetThreadPriority(SDL_ThreadPriority priority)
{
    int value;

    if (priority == SDL_THREAD_PRIORITY_LOW) {
        value = 111;
    } else if (priority == SDL_THREAD_PRIORITY_HIGH) {
        value = 32;
    } else if (priority == SDL_THREAD_PRIORITY_TIME_CRITICAL) {
        value = 16;
    } else {
        value = 50;
    }

    if (ChangeThreadPriority(GetThreadId(), value) < 0) {
        return SDL_SetError("ChangeThreadPriority() failed");
    }
    return true;
}

bool SDL_SYS_GetCurrentThreadName(char *buf, int buflen)
{
    return false;  // no thread names on this platform.
}

#endif // SDL_THREAD_PS2
