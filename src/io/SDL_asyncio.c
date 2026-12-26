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
#include "SDL_sysasyncio.h"
#include "SDL_asyncio_c.h"
#include "../core/SDL_flightrecorder_c.h"
#include "../timer/SDL_timer_c.h"

static const char *AsyncFileModeValid(const char *mode, bool *readonly)
{
    static const struct { const char *valid; const char *with_binary; bool readonly; } mode_map[] = {
        { "r", "rb", true },
        { "w", "wb", false },
        { "r+","r+b", false },
        { "w+", "w+b", false }
    };

    for (int i = 0; i < SDL_arraysize(mode_map); i++) {
        if (SDL_strcmp(mode, mode_map[i].valid) == 0) {
            *readonly = mode_map[i].readonly;
            return mode_map[i].with_binary;
        }
    }

    *readonly = false;
    return NULL;
}

SDL_AsyncIO *SDL_AsyncIOFromFile(const char *file, const char *mode)
{
    CHECK_PARAM(!file) {
        SDL_InvalidParamError("file");
        return NULL;
    }
    CHECK_PARAM(!mode) {
        SDL_InvalidParamError("mode");
        return NULL;
    }

    bool readonly = false;
    const char *binary_mode = AsyncFileModeValid(mode, &readonly);
    if (!binary_mode) {
        SDL_SetError("Unsupported file mode");
        return NULL;
    }

    SDL_AsyncIO *asyncio = (SDL_AsyncIO *)SDL_calloc(1, sizeof(*asyncio));
    if (!asyncio) {
        return NULL;
    }

    asyncio->readonly = readonly;

    asyncio->lock = SDL_CreateMutex();
    if (!asyncio->lock) {
        SDL_free(asyncio);
        return NULL;
    }

    if (!SDL_SYS_AsyncIOFromFile(file, binary_mode, asyncio)) {
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
        return NULL;
    }

    return asyncio;
}

Sint64 SDL_GetAsyncIOSize(SDL_AsyncIO *asyncio)
{
    CHECK_PARAM(!asyncio) {
        SDL_InvalidParamError("asyncio");
        return -1;
    }
    return asyncio->iface.size(asyncio->userdata);
}

static void UnrefAsyncIOQueue(SDL_AsyncIOQueue *queue);

static bool RequestAsyncIO(bool reading, SDL_AsyncIO *asyncio, void *ptr, Uint64 offset, Uint64 size, SDL_AsyncIOQueue *queue, void *userdata)
{
    CHECK_PARAM(!asyncio) {
        return SDL_InvalidParamError("asyncio");
    }
    CHECK_PARAM(!ptr) {
        return SDL_InvalidParamError("ptr");
    }
    CHECK_PARAM(!queue) {
        return SDL_InvalidParamError("queue");
    }

    SDL_AsyncIOTask *task = (SDL_AsyncIOTask *) SDL_calloc(1, sizeof (*task));
    if (!task) {
        return false;
    }

    task->asyncio = asyncio;
    task->type = reading ? SDL_ASYNCIO_TASK_READ : SDL_ASYNCIO_TASK_WRITE;
    task->offset = offset;
    task->buffer = ptr;
    task->requested_size = size;
    task->app_userdata = userdata;
    task->queue = queue;
    if (SDL_FlightRecorder_AsyncIOHookActive()) {
        task->flight_seq_id = SDL_FlightRecorder_NextAsyncIOSeqID();
    }

    SDL_LockMutex(asyncio->lock);
    if (asyncio->closing) {
        SDL_free(task);
        SDL_UnlockMutex(asyncio->lock);
        return SDL_SetError("SDL_AsyncIO is closing, can't start new tasks");
    }
    LINKED_LIST_PREPEND(task, asyncio->tasks, asyncio);
    SDL_AddAtomicInt(&queue->tasks_inflight, 1);
    SDL_UnlockMutex(asyncio->lock);

    const bool queued = reading ? asyncio->iface.read(asyncio->userdata, task) : asyncio->iface.write(asyncio->userdata, task);
    if (!queued) {
        SDL_AddAtomicInt(&queue->tasks_inflight, -1);
        SDL_LockMutex(asyncio->lock);
        LINKED_LIST_UNLINK(task, asyncio);
        SDL_AsyncIOTask *closing = asyncio->closing;
        SDL_AsyncIOQueue *closing_queue = NULL;
        if (closing && (LINKED_LIST_START(asyncio->tasks, asyncio) == NULL)) {
            closing_queue = closing->queue;
            LINKED_LIST_PREPEND(closing, asyncio->tasks, asyncio);
            SDL_AddAtomicInt(&closing_queue->tasks_inflight, 1);
            const bool async_close_task_was_queued = asyncio->iface.close(asyncio->userdata, closing);
            if (!async_close_task_was_queued) {
                SDL_AddAtomicInt(&closing_queue->tasks_inflight, -1);
                LINKED_LIST_UNLINK(closing, asyncio);
            }
        }
        SDL_UnlockMutex(asyncio->lock);
        if (closing_queue) {
            UnrefAsyncIOQueue(closing_queue);
        }
        SDL_free(task);
        task = NULL;
    }

    return (task != NULL);
}

bool SDL_ReadAsyncIO(SDL_AsyncIO *asyncio, void *ptr, Uint64 offset, Uint64 size, SDL_AsyncIOQueue *queue, void *userdata)
{
    return RequestAsyncIO(true, asyncio, ptr, offset, size, queue, userdata);
}

bool SDL_WriteAsyncIO(SDL_AsyncIO *asyncio, void *ptr, Uint64 offset, Uint64 size, SDL_AsyncIOQueue *queue, void *userdata)
{
    return RequestAsyncIO(false, asyncio, ptr, offset, size, queue, userdata);
}

bool SDL_CloseAsyncIO(SDL_AsyncIO *asyncio, bool flush, SDL_AsyncIOQueue *queue, void *userdata)
{
    CHECK_PARAM(!asyncio) {
        return SDL_InvalidParamError("asyncio");
    }
    CHECK_PARAM(!queue) {
        return SDL_InvalidParamError("queue");
    }

    SDL_LockMutex(asyncio->lock);
    if (asyncio->closing) {
        SDL_UnlockMutex(asyncio->lock);
        return SDL_SetError("Already closing");
    }

    SDL_AsyncIOTask *task = (SDL_AsyncIOTask *) SDL_calloc(1, sizeof (*task));
    if (task) {
        task->asyncio = asyncio;
        task->type = SDL_ASYNCIO_TASK_CLOSE;
        task->app_userdata = userdata;
        task->queue = queue;
        task->flush = flush;
        if (SDL_FlightRecorder_AsyncIOHookActive() && !asyncio->oneshot) {
            task->flight_seq_id = SDL_FlightRecorder_NextAsyncIOSeqID();
        }

        asyncio->closing = task;

        if (LINKED_LIST_START(asyncio->tasks, asyncio) == NULL) { // no tasks? Queue the close task now.
            LINKED_LIST_PREPEND(task, asyncio->tasks, asyncio);
            SDL_AddAtomicInt(&queue->tasks_inflight, 1);
            if (!asyncio->iface.close(asyncio->userdata, task)) {
                // uhoh, maybe they can try again later...?
                SDL_AddAtomicInt(&queue->tasks_inflight, -1);
                LINKED_LIST_UNLINK(task, asyncio);
                SDL_free(task);
                task = asyncio->closing = NULL;
            }
        } else {
            SDL_AtomicIncRef(&queue->refcount);  // the app might destroy the queue before the close task is queued.
        }
    }

    SDL_UnlockMutex(asyncio->lock);

    return (task != NULL);
}

SDL_AsyncIOQueue *SDL_CreateAsyncIOQueue(void)
{
    SDL_AsyncIOQueue *queue = SDL_calloc(1, sizeof (*queue));
    if (queue) {
        SDL_SetAtomicInt(&queue->tasks_inflight, 0);
        SDL_SetAtomicInt(&queue->refcount, 1);
        if (!SDL_SYS_CreateAsyncIOQueue(queue)) {
            SDL_free(queue);
            return NULL;
        }
    }
    return queue;
}

static bool GetAsyncIOTaskOutcome(SDL_AsyncIOTask *task, SDL_AsyncIOOutcome *outcome)
{
    if (!task || !outcome) {
        return false;
    }

    SDL_AsyncIO *asyncio = task->asyncio;

    SDL_zerop(outcome);
    outcome->asyncio = asyncio->oneshot ? NULL : asyncio;
    outcome->result = task->result;
    outcome->type = task->type;
    outcome->buffer = task->buffer;
    outcome->offset = task->offset;
    outcome->bytes_requested = task->requested_size;
    outcome->bytes_transferred = task->result_size;
    outcome->userdata = task->app_userdata;

    // Take the completed task out of the SDL_AsyncIO that created it.
    SDL_Mutex *lock = asyncio->lock;
    SDL_LockMutex(lock);
    LINKED_LIST_UNLINK(task, asyncio);
    // see if it's time to queue a pending close request (close requested and no other pending tasks)
    SDL_AsyncIOTask *closing = asyncio->closing;
    SDL_AsyncIOQueue *closing_queue = NULL;
    if (closing && (task != closing) && (LINKED_LIST_START(asyncio->tasks, asyncio) == NULL)) {
        closing_queue = closing->queue;
        LINKED_LIST_PREPEND(closing, asyncio->tasks, asyncio);
        SDL_AddAtomicInt(&closing_queue->tasks_inflight, 1);
        const bool async_close_task_was_queued = asyncio->iface.close(asyncio->userdata, closing);
        SDL_assert(async_close_task_was_queued);  // !!! FIXME: if this fails to queue the task, we're leaking resources!
        if (!async_close_task_was_queued) {
            SDL_AddAtomicInt(&closing_queue->tasks_inflight, -1);
            LINKED_LIST_UNLINK(closing, asyncio);
        }
    }
    SDL_UnlockMutex(lock);

    // was this the result of a closing task? Finally destroy the asyncio.
    bool retval = true;
    if (closing && (task == closing)) {
        if (asyncio->oneshot) {
            retval = false;  // don't send the close task results on to the app, just the read task for these.
        }
        asyncio->iface.destroy(asyncio->userdata);
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
    }

    SDL_AddAtomicInt(&task->queue->tasks_inflight, -1);
    SDL_free(task);

    if (closing_queue) {
        UnrefAsyncIOQueue(closing_queue);  // the close task is counted in tasks_inflight now.
    }

    return retval;
}

static void StashAsyncIOTask(SDL_AsyncIOQueue *queue, SDL_AsyncIOTask *task)
{
    SDL_LockSpinlock(&queue->flight_stash_lock);
    task->flight_next = NULL;
    if (queue->flight_stashed_tail) {
        queue->flight_stashed_tail->flight_next = task;
        queue->flight_stashed_tail = task;
    } else {
        queue->flight_stashed_head = task;
        queue->flight_stashed_tail = task;
    }
    SDL_UnlockSpinlock(&queue->flight_stash_lock);
}

static SDL_AsyncIOTask *PopStashedAsyncIOTask(SDL_AsyncIOQueue *queue, Uint64 seq_id)
{
    SDL_AsyncIOTask *found = NULL;
    SDL_LockSpinlock(&queue->flight_stash_lock);
    SDL_AsyncIOTask *prev = NULL;
    for (SDL_AsyncIOTask *cur = queue->flight_stashed_head; cur; prev = cur, cur = cur->flight_next) {
        if (seq_id == 0 || cur->flight_seq_id == seq_id) {
            if (prev) {
                prev->flight_next = cur->flight_next;
            } else {
                queue->flight_stashed_head = cur->flight_next;
            }
            if (queue->flight_stashed_tail == cur) {
                queue->flight_stashed_tail = prev;
            }
            cur->flight_next = NULL;
            found = cur;
            break;
        }
    }
    SDL_UnlockSpinlock(&queue->flight_stash_lock);
    return found;
}

// block until any pending tasks complete.
static void DrainAsyncIOQueue(SDL_AsyncIOQueue *queue)
{
    SDL_AsyncIOTask *stashed;
    while ((stashed = PopStashedAsyncIOTask(queue, 0)) != NULL) {
        if (stashed->asyncio->oneshot) {
            SDL_free(stashed->buffer);
            stashed->buffer = NULL;
        }
        SDL_AsyncIOOutcome outcome;
        GetAsyncIOTaskOutcome(stashed, &outcome);
    }

    while (SDL_GetAtomicInt(&queue->tasks_inflight) > 0) {
        SDL_AsyncIOTask *task = queue->iface.wait_results(queue->userdata, -1);
        if (task) {
            if (task->asyncio->oneshot) {
                SDL_free(task->buffer);  // throw away the buffer from SDL_LoadFileAsync that will never be consumed/freed by app.
                task->buffer = NULL;
            }
            SDL_AsyncIOOutcome outcome;
            GetAsyncIOTaskOutcome(task, &outcome);  // this frees the task, and does other upkeep.
        }
    }
}

static void UnrefAsyncIOQueue(SDL_AsyncIOQueue *queue)
{
    if (SDL_AtomicDecRef(&queue->refcount)) {
        DrainAsyncIOQueue(queue);
        queue->iface.destroy(queue->userdata);
        SDL_free(queue);
    }
}

bool SDL_GetAsyncIOResult(SDL_AsyncIOQueue *queue, SDL_AsyncIOOutcome *outcome)
{
    if (!queue || !outcome) {
        return false;
    }

    if (SDL_FlightRecorder_IsReplayingAsyncIO()) {
        Uint64 expected_seq = 0;
        if (SDL_FlightRecorder_PeekExpectedAsyncIOSeqID(&expected_seq)) {
            SDL_AsyncIOTask *matched = PopStashedAsyncIOTask(queue, expected_seq);
            if (matched) {
                SDL_FlightRecorder_ConsumeExpectedAsyncIOSeqID();
                return GetAsyncIOTaskOutcome(matched, outcome);
            }
            SDL_AsyncIOTask *task;
            while ((task = queue->iface.get_results(queue->userdata)) != NULL) {
                if (task->asyncio->oneshot && task->type == SDL_ASYNCIO_TASK_CLOSE) {
                    SDL_AsyncIOOutcome dummy;
                    GetAsyncIOTaskOutcome(task, &dummy);
                    continue;
                }
                if (task->flight_seq_id == expected_seq) {
                    SDL_FlightRecorder_ConsumeExpectedAsyncIOSeqID();
                    return GetAsyncIOTaskOutcome(task, outcome);
                }
                StashAsyncIOTask(queue, task);
            }
            return false;
        }
    }

    /* Drain any leftover stashed tasks if replay has finished or was stopped */
    SDL_AsyncIOTask *stashed = PopStashedAsyncIOTask(queue, 0);
    if (stashed) {
        const Uint64 seq_id = stashed->flight_seq_id;
        if (GetAsyncIOTaskOutcome(stashed, outcome)) {
            if (SDL_FlightRecorder_IsRecordingAsyncIO()) {
                SDL_FlightRecorder_OnAsyncIOCompleted(seq_id, outcome);
            }
            return true;
        }
    }

    SDL_AsyncIOTask *task;
    while ((task = queue->iface.get_results(queue->userdata)) != NULL) {
        const Uint64 seq_id = task->flight_seq_id;
        if (GetAsyncIOTaskOutcome(task, outcome)) {
            if (SDL_FlightRecorder_IsRecordingAsyncIO()) {
                SDL_FlightRecorder_OnAsyncIOCompleted(seq_id, outcome);
            }
            return true;
        }
        // this was the close task of an SDL_LoadFileAsync, which isn't reported. There might be other results.
    }
    return false;
}

bool SDL_WaitAsyncIOResult(SDL_AsyncIOQueue *queue, SDL_AsyncIOOutcome *outcome, Sint32 timeoutMS)
{
    if (!queue || !outcome) {
        return false;
    }

    if (SDL_FlightRecorder_IsReplayingAsyncIO()) {
        Uint64 expected_seq = 0;
        if (SDL_FlightRecorder_PeekExpectedAsyncIOSeqID(&expected_seq)) {
            SDL_AsyncIOTask *matched = PopStashedAsyncIOTask(queue, expected_seq);
            if (matched) {
                SDL_FlightRecorder_ConsumeExpectedAsyncIOSeqID();
                return GetAsyncIOTaskOutcome(matched, outcome);
            }
            const Uint64 start_ns = (timeoutMS > 0) ? SDL_GetTicksNS_Raw() : 0;
            const Uint64 timeout_ns = (timeoutMS > 0) ? SDL_MS_TO_NS((Uint64)timeoutMS) : 0;
            for (;;) {
                Sint32 rem_ms = timeoutMS;
                if (timeoutMS > 0) {
                    const Uint64 elapsed = SDL_GetTicksNS_Raw() - start_ns;
                    if (elapsed >= timeout_ns) {
                        return false;
                    }
                    rem_ms = (Sint32)SDL_NS_TO_MS(timeout_ns - elapsed);
                    if (rem_ms == 0) {
                        rem_ms = 1;
                    }
                }
                SDL_AsyncIOTask *task = queue->iface.wait_results(queue->userdata, rem_ms);
                if (!task) {
                    return false;
                }
                if (task->asyncio->oneshot && task->type == SDL_ASYNCIO_TASK_CLOSE) {
                    SDL_AsyncIOOutcome dummy;
                    GetAsyncIOTaskOutcome(task, &dummy);
                    continue;
                }
                if (task->flight_seq_id == expected_seq) {
                    SDL_FlightRecorder_ConsumeExpectedAsyncIOSeqID();
                    return GetAsyncIOTaskOutcome(task, outcome);
                }
                StashAsyncIOTask(queue, task);
            }
        }
    }

    SDL_AsyncIOTask *stashed = PopStashedAsyncIOTask(queue, 0);
    if (stashed) {
        const Uint64 seq_id = stashed->flight_seq_id;
        if (GetAsyncIOTaskOutcome(stashed, outcome)) {
            if (SDL_FlightRecorder_IsRecordingAsyncIO()) {
                SDL_FlightRecorder_OnAsyncIOCompleted(seq_id, outcome);
            }
            return true;
        }
    }

    const Uint64 start_ns = (timeoutMS > 0) ? SDL_GetTicksNS() : 0;
    const Uint64 timeout_ns = (timeoutMS > 0) ? SDL_MS_TO_NS((Uint64)timeoutMS) : 0;
    for (;;) {
        Sint32 rem_ms = timeoutMS;
        if (timeoutMS > 0) {
            const Uint64 elapsed = SDL_GetTicksNS() - start_ns;
            if (elapsed >= timeout_ns) {
                rem_ms = 0;
            } else {
                rem_ms = (Sint32)SDL_NS_TO_MS(timeout_ns - elapsed);
                if (rem_ms == 0) {
                    rem_ms = 1;
                }
            }
        }
        SDL_AsyncIOTask *task = queue->iface.wait_results(queue->userdata, rem_ms);
        if (!task) {
            return false;
        }
        const Uint64 seq_id = task->flight_seq_id;
        if (GetAsyncIOTaskOutcome(task, outcome)) {
            if (SDL_FlightRecorder_IsRecordingAsyncIO()) {
                SDL_FlightRecorder_OnAsyncIOCompleted(seq_id, outcome);
            }
            return true;
        }
        // Hidden internal task (e.g., oneshot close from SDL_LoadFileAsync) was consumed; keep waiting within remaining timeout.
        if (timeoutMS > 0 && (SDL_GetTicksNS() - start_ns) >= timeout_ns) {
            return false;
        }
    }
}

void SDL_SignalAsyncIOQueue(SDL_AsyncIOQueue *queue)
{
    if (queue) {
        queue->iface.signal(queue->userdata);
    }
}

void SDL_DestroyAsyncIOQueue(SDL_AsyncIOQueue *queue)
{
    if (queue) {
        DrainAsyncIOQueue(queue);
        UnrefAsyncIOQueue(queue);  // this keeps the queue for close tasks that still wait for tasks in other queues. The last one destroys it.
    }
}

void SDL_QuitAsyncIO(void)
{
    SDL_SYS_QuitAsyncIO();
}

bool SDL_LoadFileAsync(const char *file, SDL_AsyncIOQueue *queue, void *userdata)
{
    CHECK_PARAM(!file) {
        return SDL_InvalidParamError("file");
    }
    CHECK_PARAM(!queue) {
        return SDL_InvalidParamError("queue");
    }

    bool retval = false;
    SDL_AsyncIO *asyncio = SDL_AsyncIOFromFile(file, "r");
    if (asyncio) {
        asyncio->oneshot = true;

        Uint8 *ptr = NULL;
        const Sint64 flen = SDL_GetAsyncIOSize(asyncio);
        if (flen >= 0) {
            if ((Uint64) flen >= SDL_SIZE_MAX) {
                SDL_SetError("File is too large for the address space");
            } else {
                ptr = (Uint8 *) SDL_malloc((size_t) flen + 1);  // over-allocate by one so we can add a null-terminator.
            }
            if (ptr) {
                ptr[flen] = '\0';
                retval = SDL_ReadAsyncIO(asyncio, ptr, 0, (Uint64) flen, queue, userdata);
                if (!retval) {
                    SDL_free(ptr);
                }
            }
        }

        SDL_CloseAsyncIO(asyncio, false, queue, userdata);  // if this fails, we'll have a resource leak, but this would already be a dramatic system failure.
    }

    return retval;
}

