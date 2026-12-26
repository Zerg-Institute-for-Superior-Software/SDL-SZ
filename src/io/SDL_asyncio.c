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

static void PushAuxCompletedTask(SDL_AsyncIOQueue *queue, SDL_AsyncIOTask *task)
{
    // Track in-flight signal() calls before exposing the task so UnrefAsyncIOQueue()
    // cannot destroy and free `queue` while we are still calling queue->iface.signal().
    SDL_AddAtomicInt(&queue->aux_signaling, 1);
    SDL_LockSpinlock(&queue->aux_completed_lock);
    task->aux_next = NULL;
    if (queue->aux_completed_tail) {
        queue->aux_completed_tail->aux_next = task;
        queue->aux_completed_tail = task;
    } else {
        queue->aux_completed_head = task;
        queue->aux_completed_tail = task;
    }
    SDL_UnlockSpinlock(&queue->aux_completed_lock);
    queue->iface.signal(queue->userdata);
    SDL_AddAtomicInt(&queue->aux_signaling, -1);
}

static SDL_AsyncIOTask *PopAuxCompletedTask(SDL_AsyncIOQueue *queue)
{
    SDL_AsyncIOTask *task = NULL;
    SDL_LockSpinlock(&queue->aux_completed_lock);
    if (queue->aux_completed_head) {
        task = queue->aux_completed_head;
        queue->aux_completed_head = task->aux_next;
        if (!queue->aux_completed_head) {
            queue->aux_completed_tail = NULL;
        }
        task->aux_next = NULL;
    }
    SDL_UnlockSpinlock(&queue->aux_completed_lock);
    return task;
}

typedef struct AuxIOStreamAsyncData
{
    SDL_Mutex *lock;
    SDL_IOStream *io;
} AuxIOStreamAsyncData;

static void ExecuteAuxAsyncIOTask(SDL_AsyncIOTask *task)
{
    if (task->type == SDL_ASYNCIO_TASK_OPEN) {
        const bool ok = SDL_SYS_AsyncIOFromFile(task->open_path, task->open_mode, task->asyncio);
        SDL_free(task->open_path);
        task->open_path = NULL;
        task->result = ok ? SDL_ASYNCIO_COMPLETE : SDL_ASYNCIO_FAILURE;
        PushAuxCompletedTask(task->queue, task);
        return;
    }

    AuxIOStreamAsyncData *data = (AuxIOStreamAsyncData *)task->asyncio->userdata;
    SDL_LockMutex(data->lock);
    SDL_IOStream *io = data->io;
    if (!io) {
        task->result = SDL_ASYNCIO_FAILURE;
    } else if (task->type == SDL_ASYNCIO_TASK_CLOSE) {
        bool okay = true;
        if (task->flush) {
            okay = SDL_FlushIO(io);
        }
        okay = SDL_CloseIO(io) && okay;
        data->io = NULL;
        task->result = okay ? SDL_ASYNCIO_COMPLETE : SDL_ASYNCIO_FAILURE;
    } else if (task->offset > (Uint64)SDL_MAX_SINT64 || task->requested_size > (Uint64)SDL_SIZE_MAX ||
               SDL_SeekIO(io, (Sint64)task->offset, SDL_IO_SEEK_SET) < 0) {
        task->result = SDL_ASYNCIO_FAILURE;
    } else {
        const size_t size = (size_t)task->requested_size;
        const bool writing = (task->type == SDL_ASYNCIO_TASK_WRITE);
        task->result_size = (Uint64)(writing ? SDL_WriteIO(io, task->buffer, size) : SDL_ReadIO(io, task->buffer, size));
        if (task->result_size == task->requested_size) {
            task->result = SDL_ASYNCIO_COMPLETE;
        } else if (writing) {
            task->result = SDL_ASYNCIO_FAILURE;
        } else {
            const SDL_IOStatus status = SDL_GetIOStatus(io);
            task->result = (status == SDL_IO_STATUS_EOF) ? SDL_ASYNCIO_COMPLETE : SDL_ASYNCIO_FAILURE;
        }
    }
    SDL_UnlockMutex(data->lock);

    PushAuxCompletedTask(task->queue, task);
}

#if !(defined(SDL_PLATFORM_EMSCRIPTEN) && !defined(__EMSCRIPTEN_PTHREADS__))
static SDL_InitState aux_worker_init;
static SDL_Mutex *aux_worker_lock = NULL;
static SDL_Condition *aux_worker_cond = NULL;
static SDL_Thread *aux_worker_thread = NULL;
static bool aux_worker_stop = false;
static SDL_AsyncIOTask *aux_pending_head = NULL;
static SDL_AsyncIOTask *aux_pending_tail = NULL;

static int SDLCALL AuxAsyncIOWorkerFunc(void *userdata)
{
    (void)userdata;
    SDL_LockMutex(aux_worker_lock);
    while (true) {
        while (!aux_pending_head && !aux_worker_stop) {
            SDL_WaitCondition(aux_worker_cond, aux_worker_lock);
        }
        if (!aux_pending_head && aux_worker_stop) {
            break;
        }
        SDL_AsyncIOTask *task = aux_pending_head;
        aux_pending_head = task->aux_next;
        if (!aux_pending_head) {
            aux_pending_tail = NULL;
        }
        task->aux_next = NULL;
        SDL_UnlockMutex(aux_worker_lock);

        ExecuteAuxAsyncIOTask(task);

        SDL_LockMutex(aux_worker_lock);
    }
    SDL_UnlockMutex(aux_worker_lock);
    return 0;
}

static bool EnsureAuxAsyncIOWorker(void)
{
    if (SDL_ShouldInit(&aux_worker_init)) {
        aux_worker_stop = false;
        aux_pending_head = NULL;
        aux_pending_tail = NULL;
        aux_worker_lock = SDL_CreateMutex();
        aux_worker_cond = aux_worker_lock ? SDL_CreateCondition() : NULL;
        aux_worker_thread = aux_worker_cond ? SDL_CreateThread(AuxAsyncIOWorkerFunc, "SDLasyncioAux", NULL) : NULL;
        if (!aux_worker_thread) {
            if (aux_worker_cond) {
                SDL_DestroyCondition(aux_worker_cond);
                aux_worker_cond = NULL;
            }
            if (aux_worker_lock) {
                SDL_DestroyMutex(aux_worker_lock);
                aux_worker_lock = NULL;
            }
            SDL_SetInitialized(&aux_worker_init, false);
            return false;
        }
        SDL_SetInitialized(&aux_worker_init, true);
    }
    return true;
}

static bool QueueAuxAsyncIOTask(SDL_AsyncIOTask *task)
{
    if (!EnsureAuxAsyncIOWorker()) {
        return false;
    }
    SDL_LockMutex(aux_worker_lock);
    if (aux_worker_stop) {
        SDL_UnlockMutex(aux_worker_lock);
        return SDL_SetError("AsyncIO worker is shutting down");
    }
    task->aux_next = NULL;
    if (aux_pending_tail) {
        aux_pending_tail->aux_next = task;
        aux_pending_tail = task;
    } else {
        aux_pending_head = task;
        aux_pending_tail = task;
    }
    SDL_SignalCondition(aux_worker_cond);
    SDL_UnlockMutex(aux_worker_lock);
    return true;
}

static void ShutdownAuxAsyncIOWorker(void)
{
    if (SDL_ShouldQuit(&aux_worker_init)) {
        SDL_LockMutex(aux_worker_lock);
        aux_worker_stop = true;
        SDL_BroadcastCondition(aux_worker_cond);
        SDL_UnlockMutex(aux_worker_lock);

        SDL_WaitThread(aux_worker_thread, NULL);
        aux_worker_thread = NULL;
        SDL_DestroyCondition(aux_worker_cond);
        aux_worker_cond = NULL;
        SDL_DestroyMutex(aux_worker_lock);
        aux_worker_lock = NULL;
        aux_worker_stop = false;
        SDL_SetInitialized(&aux_worker_init, false);
    }
}
#else
static bool QueueAuxAsyncIOTask(SDL_AsyncIOTask *task)
{
    ExecuteAuxAsyncIOTask(task);
    return true;
}
static void ShutdownAuxAsyncIOWorker(void)
{
}
#endif

static Sint64 aux_iostream_asyncio_size(void *userdata)
{
    AuxIOStreamAsyncData *data = (AuxIOStreamAsyncData *)userdata;
    SDL_LockMutex(data->lock);
    const Sint64 sz = data->io ? SDL_GetIOSize(data->io) : -1;
    SDL_UnlockMutex(data->lock);
    return sz;
}

static bool aux_iostream_asyncio_io(void *userdata, SDL_AsyncIOTask *task)
{
    (void)userdata;
    return QueueAuxAsyncIOTask(task);
}

static void aux_iostream_asyncio_destroy(void *userdata)
{
    AuxIOStreamAsyncData *data = (AuxIOStreamAsyncData *)userdata;
    if (data) {
        if (data->io) {
            SDL_CloseIO(data->io);
        }
        SDL_DestroyMutex(data->lock);
        SDL_free(data);
    }
}

SDL_AsyncIO *SDL_AsyncIOFromIOStream_Internal(SDL_IOStream *io, bool readonly)
{
    if (!io) {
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

    AuxIOStreamAsyncData *data = (AuxIOStreamAsyncData *)SDL_calloc(1, sizeof(*data));
    if (!data) {
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
        return NULL;
    }
    data->lock = SDL_CreateMutex();
    if (!data->lock) {
        SDL_free(data);
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
        return NULL;
    }
    data->io = io;

    static const SDL_AsyncIOInterface aux_iface = {
        aux_iostream_asyncio_size,
        aux_iostream_asyncio_io,
        aux_iostream_asyncio_io,
        aux_iostream_asyncio_io,
        aux_iostream_asyncio_destroy
    };
    SDL_copyp(&asyncio->iface, &aux_iface);
    asyncio->userdata = data;
    return asyncio;
}

bool SDL_AsyncIOFromFileAsync(const char *file, const char *mode, SDL_AsyncIOQueue *queue, void *userdata)
{
    CHECK_PARAM(!file) {
        return SDL_InvalidParamError("file");
    }
    CHECK_PARAM(!mode) {
        return SDL_InvalidParamError("mode");
    }
    CHECK_PARAM(!queue) {
        return SDL_InvalidParamError("queue");
    }

    bool readonly = false;
    const char *binary_mode = AsyncFileModeValid(mode, &readonly);
    if (!binary_mode) {
        return SDL_SetError("Unsupported file mode");
    }

    SDL_AsyncIO *asyncio = (SDL_AsyncIO *)SDL_calloc(1, sizeof(*asyncio));
    if (!asyncio) {
        return false;
    }
    asyncio->readonly = readonly;
    asyncio->lock = SDL_CreateMutex();
    if (!asyncio->lock) {
        SDL_free(asyncio);
        return false;
    }

    SDL_AsyncIOTask *task = (SDL_AsyncIOTask *)SDL_calloc(1, sizeof(*task));
    if (!task) {
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
        return false;
    }

    task->open_path = SDL_strdup(file);
    if (!task->open_path) {
        SDL_free(task);
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
        return false;
    }

    task->asyncio = asyncio;
    task->type = SDL_ASYNCIO_TASK_OPEN;
    task->open_mode = binary_mode;
    task->app_userdata = userdata;
    task->queue = queue;
    if (SDL_FlightRecorder_AsyncIOHookActive()) {
        task->flight_seq_id = SDL_FlightRecorder_NextAsyncIOSeqID();
    }

    SDL_LockMutex(asyncio->lock);
    LINKED_LIST_PREPEND(task, asyncio->tasks, asyncio);
    SDL_AddAtomicInt(&queue->tasks_inflight, 1);
    SDL_UnlockMutex(asyncio->lock);

    bool queued = SDL_SYS_AsyncIOOpenFile_TryNative(task);
    if (!queued) {
        queued = QueueAuxAsyncIOTask(task);
    }

    if (!queued) {
        SDL_AddAtomicInt(&queue->tasks_inflight, -1);
        SDL_LockMutex(asyncio->lock);
        LINKED_LIST_UNLINK(task, asyncio);
        SDL_UnlockMutex(asyncio->lock);
        SDL_free(task->open_path);
        SDL_free(task);
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
        return false;
    }

    return true;
}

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

    // was this the result of a closing task or failed open task? Finally destroy the asyncio.
    bool retval = true;
    if (task->open_path) {
        SDL_free(task->open_path);
        task->open_path = NULL;
    }
    if (task->type == SDL_ASYNCIO_TASK_OPEN && task->result != SDL_ASYNCIO_COMPLETE) {
        outcome->asyncio = NULL;
        SDL_DestroyMutex(asyncio->lock);
        SDL_free(asyncio);
    } else if (closing && (task == closing)) {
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
        SDL_AsyncIOTask *task = PopAuxCompletedTask(queue);
        if (!task) {
            task = queue->iface.wait_results(queue->userdata, -1);
        }
        if (!task) {
            task = PopAuxCompletedTask(queue);
        }
        if (task) {
            if (task->asyncio->oneshot) {
                SDL_free(task->buffer);  // throw away the buffer from SDL_LoadFileAsync that will never be consumed/freed by app.
                task->buffer = NULL;
            }
            SDL_AsyncIOOutcome outcome;
            if (GetAsyncIOTaskOutcome(task, &outcome) &&
                outcome.type == SDL_ASYNCIO_TASK_OPEN &&
                outcome.result == SDL_ASYNCIO_COMPLETE &&
                outcome.asyncio) {
                SDL_CloseAsyncIO(outcome.asyncio, false, queue, NULL);
            }
        }
    }
}

static void UnrefAsyncIOQueue(SDL_AsyncIOQueue *queue)
{
    if (SDL_AtomicDecRef(&queue->refcount)) {
        DrainAsyncIOQueue(queue);
        while (SDL_GetAtomicInt(&queue->aux_signaling) > 0) {
            SDL_DelayNS(100000);
        }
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
    while ((task = PopAuxCompletedTask(queue)) != NULL || (task = queue->iface.get_results(queue->userdata)) != NULL) {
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
        SDL_AsyncIOTask *task = PopAuxCompletedTask(queue);
        if (!task) {
            task = queue->iface.wait_results(queue->userdata, rem_ms);
        }
        if (!task) {
            task = PopAuxCompletedTask(queue);
        }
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
    ShutdownAuxAsyncIOWorker();
    SDL_SYS_QuitAsyncIO();
}

bool SDL_LoadAsyncIOOneshot_Internal(SDL_AsyncIO *asyncio, SDL_AsyncIOQueue *queue, void *userdata)
{
    bool retval = false;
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

bool SDL_LoadFileAsync(const char *file, SDL_AsyncIOQueue *queue, void *userdata)
{
    CHECK_PARAM(!file) {
        return SDL_InvalidParamError("file");
    }
    CHECK_PARAM(!queue) {
        return SDL_InvalidParamError("queue");
    }

    SDL_AsyncIO *asyncio = SDL_AsyncIOFromFile(file, "r");
    return SDL_LoadAsyncIOOneshot_Internal(asyncio, queue, userdata);
}

