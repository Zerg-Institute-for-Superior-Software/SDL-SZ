/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "fakepulse.h"

#include <stdlib.h>

typedef enum OperationType
{
    OPERATION_SUBSCRIBE,
    OPERATION_SINK_INFO,
    OPERATION_SOURCE_INFO,
    OPERATION_SERVER_INFO
} OperationType;

struct pa_defer_event
{
    pa_defer_event_cb_t callback;
    void *userdata;
    bool fired;
    pa_defer_event *next;
};

struct pa_threaded_mainloop
{
    SDL_Mutex *lock;
    SDL_Condition *cond;
    SDL_Thread *thread;
    SDL_ThreadID thread_id;
    bool quit;
    int waiting;      /* threads in pa_threaded_mainloop_wait() that haven't been signaled */
    int num_signals;
    pa_defer_event *defer_events;
};

struct pa_proplist
{
    int unused;
};

struct pa_operation
{
    int refcount;
    pa_operation_state_t state;
    pa_operation_notify_cb_t state_callback;
    void *state_userdata;
    OperationType type;
    uint32_t index; /* PA_INVALID_INDEX for all */
    pa_sink_info_cb_t sink_callback;
    pa_source_info_cb_t source_callback;
    pa_server_info_cb_t server_callback;
    void *userdata;
    pa_operation *next;
};

struct pa_context
{
    pa_context_state_t state;
    pa_context_notify_cb_t state_callback;
    void *state_userdata;
    pa_context_subscribe_cb_t subscribe_callback;
    void *subscribe_userdata;
};

struct pa_stream
{
    pa_stream_state_t state;
    pa_stream_notify_cb_t state_callback;
    void *state_userdata;
    pa_stream_request_cb_t request_callback; /* the write or the read callback */
    void *request_userdata;
    bool recording;
    pa_buffer_attr attr;
    void *buffer;
    size_t requested; /* bytes that the server asked for in total */
    size_t written;   /* bytes that the client wrote in total */
    size_t readable;
    pa_stream *next;
};

typedef struct Event
{
    pa_subscription_event_type_t type;
    uint32_t index;
} Event;

FakePulseServer fakepulse;

static pa_threaded_mainloop mainloop;
static pa_mainloop_api mainloop_api;
static pa_proplist proplist;
static pa_context *context;
static pa_operation *operations;
static pa_stream *streams;
static Event events[16];
static int num_events;
static __thread int lock_depth; /* how often this thread has locked the main loop */

/* The server. All of this runs on the main loop's thread with the lock held, like the callbacks of libpulse. */

static void FillSampleSpec(pa_sample_spec *spec)
{
    spec->format = PA_SAMPLE_FLOAT32LE;
    spec->rate = 48000;
    spec->channels = 2;
}

static void RunOperation(pa_operation *o)
{
    int i;

    switch (o->type) {
    case OPERATION_SUBSCRIBE:
        break;
    case OPERATION_SINK_INFO:
        for (i = 0; i < FAKEPULSE_MAX_DEVICES; i++) {
            const FakePulseDevice *device = &fakepulse.sinks[i];
            if (device->name && (o->index == PA_INVALID_INDEX || o->index == device->index)) {
                pa_sink_info info;
                SDL_zero(info);
                info.name = device->name;
                info.description = device->description;
                info.index = device->index;
                FillSampleSpec(&info.sample_spec);
                o->sink_callback(context, &info, 0, o->userdata);
                if (fakepulse.sink_info_hook) {
                    fakepulse.sink_info_hook();
                }
            }
        }
        o->sink_callback(context, NULL, 1, o->userdata);
        break;
    case OPERATION_SOURCE_INFO:
        for (i = 0; i < FAKEPULSE_MAX_DEVICES; i++) {
            const FakePulseDevice *device = &fakepulse.sources[i];
            if (device->name && (o->index == PA_INVALID_INDEX || o->index == device->index)) {
                pa_source_info info;
                SDL_zero(info);
                info.name = device->name;
                info.description = device->description;
                info.index = device->index;
                info.monitor_of_sink = PA_INVALID_INDEX;
                FillSampleSpec(&info.sample_spec);
                o->source_callback(context, &info, 0, o->userdata);
            }
        }
        o->source_callback(context, NULL, 1, o->userdata);
        break;
    case OPERATION_SERVER_INFO:
    {
        pa_server_info info;
        SDL_zero(info);
        info.default_sink_name = fakepulse.default_sink;
        info.default_source_name = fakepulse.default_source;
        o->server_callback(context, fakepulse.server_info_error ? NULL : &info, o->userdata);
        break;
    }
    }

    o->state = PA_OPERATION_DONE;
    if (o->state_callback) {
        o->state_callback(o, o->state_userdata);
    }
}

static void RunStream(pa_stream *s)
{
    if (s->state == PA_STREAM_CREATING) {
        s->state = PA_STREAM_READY;
        s->state_callback(s, s->state_userdata);
    } else if (s->state != PA_STREAM_READY || fakepulse.suspended) {
        return;
    } else if (s->recording) {
        if (s->readable == 0) {
            s->readable = s->attr.fragsize / 2;
            s->request_callback(s, s->readable, s->request_userdata);
        }
    } else if (s->written == s->requested) {
        s->requested += s->attr.tlength;
        s->request_callback(s, s->attr.tlength, s->request_userdata);
    }
}

static int SDLCALL MainloopThread(void *data)
{
    bool quit = false;

    pa_threaded_mainloop_lock(&mainloop);
    mainloop.thread_id = SDL_GetCurrentThreadID();
    pa_threaded_mainloop_unlock(&mainloop);

    while (!quit) {
        int i;
        pa_stream *s;

        pa_threaded_mainloop_lock(&mainloop);
        if (context && context->state == PA_CONTEXT_CONNECTING) {
            context->state = PA_CONTEXT_READY;
            context->state_callback(context, context->state_userdata);
        }
        while (operations) {
            pa_operation *o = operations;
            operations = o->next;
            RunOperation(o);
            pa_operation_unref(o);
        }
        if (context && context->subscribe_callback) {
            for (i = 0; i < num_events; i++) {
                context->subscribe_callback(context, events[i].type, events[i].index, context->subscribe_userdata);
            }
            num_events = 0;
        }
        for (s = streams; s; s = s->next) {
            RunStream(s);
        }
        while (mainloop.defer_events) {
            pa_defer_event *e = mainloop.defer_events;
            while (e && e->fired) {
                e = e->next;
            }
            if (!e) {
                break;
            }
            e->fired = true;
            e->callback(&mainloop_api, e, e->userdata);
        }
        quit = mainloop.quit;
        pa_threaded_mainloop_unlock(&mainloop);
        SDL_Delay(1);
    }

    if (fakepulse.mainloop_exit_hook) {
        fakepulse.mainloop_exit_hook();
    }
    return 0;
}

/* The interface for the tests */

void FakePulse_Lock(void)
{
    pa_threaded_mainloop_lock(&mainloop);
}

void FakePulse_Unlock(void)
{
    pa_threaded_mainloop_unlock(&mainloop);
}

void FakePulse_SendEvent(pa_subscription_event_type_t type, uint32_t index)
{
    pa_threaded_mainloop_lock(&mainloop);
    SDL_assert_release(num_events < SDL_arraysize(events));
    events[num_events].type = type;
    events[num_events].index = index;
    num_events++;
    pa_threaded_mainloop_unlock(&mainloop);
}

int FakePulse_GetNumWaitingThreads(void)
{
    int result;

    pa_threaded_mainloop_lock(&mainloop);
    result = mainloop.waiting;
    pa_threaded_mainloop_unlock(&mainloop);
    return result;
}

bool FakePulse_GetStreamRequest(void **userdata, size_t *nbytes)
{
    if (!streams) {
        return false;
    }
    *userdata = streams->request_userdata;
    *nbytes = streams->requested - streams->written;
    return true;
}

int FakePulse_GetNumStreams(void)
{
    int result = 0;
    const pa_stream *s;

    pa_threaded_mainloop_lock(&mainloop);
    for (s = streams; s; s = s->next) {
        result++;
    }
    pa_threaded_mainloop_unlock(&mainloop);
    return result;
}

/* The client library */

const char *pa_get_library_version(void)
{
    return "0.0.0";
}

pa_channel_map *pa_channel_map_init_auto(pa_channel_map *m, unsigned channels, pa_channel_map_def_t def)
{
    return NULL;
}

const char *pa_strerror(int error)
{
    return "error";
}

pa_proplist *pa_proplist_new(void)
{
    return &proplist;
}

void pa_proplist_free(pa_proplist *p)
{
}

int pa_proplist_sets(pa_proplist *p, const char *key, const char *value)
{
    return 0;
}

const char *pa_proplist_gets(const pa_proplist *p, const char *key)
{
    return NULL;
}

static pa_defer_event *FakePulse_DeferNew(pa_mainloop_api *a, pa_defer_event_cb_t cb, void *userdata)
{
    pa_defer_event **tail = &mainloop.defer_events;
    pa_defer_event *e = (pa_defer_event *)calloc(1, sizeof(*e));

    (void)a;
    if (!e) {
        return NULL;
    }
    e->callback = cb;
    e->userdata = userdata;
    while (*tail) {
        tail = &(*tail)->next;
    }
    *tail = e;
    return e;
}

static void FakePulse_DeferFree(pa_defer_event *e)
{
    pa_defer_event **cur = &mainloop.defer_events;

    while (*cur) {
        if (*cur == e) {
            *cur = e->next;
            free(e);
            return;
        }
        cur = &(*cur)->next;
    }
}

pa_threaded_mainloop *pa_threaded_mainloop_new(void)
{
    mainloop.lock = SDL_CreateMutex();
    mainloop.cond = SDL_CreateCondition();
    mainloop.thread_id = 0;
    mainloop.quit = false;
    mainloop.waiting = 0;
    mainloop.defer_events = NULL;
    num_events = 0;
    mainloop_api.defer_new = FakePulse_DeferNew;
    mainloop_api.defer_free = FakePulse_DeferFree;
    return &mainloop;
}

void pa_threaded_mainloop_set_name(pa_threaded_mainloop *m, const char *name)
{
}

pa_mainloop_api *pa_threaded_mainloop_get_api(pa_threaded_mainloop *m)
{
    return &mainloop_api;
}

int pa_threaded_mainloop_start(pa_threaded_mainloop *m)
{
    m->thread = SDL_CreateThread(MainloopThread, "FakePulse", NULL);
    return m->thread ? 0 : -1;
}

void pa_threaded_mainloop_stop(pa_threaded_mainloop *m)
{
    pa_threaded_mainloop_lock(m);
    m->quit = true;
    pa_threaded_mainloop_unlock(m);
    SDL_WaitThread(m->thread, NULL);
    m->thread = NULL;
}

void pa_threaded_mainloop_lock(pa_threaded_mainloop *m)
{
    SDL_LockMutex(m->lock);
    lock_depth++;
}

void pa_threaded_mainloop_unlock(pa_threaded_mainloop *m)
{
    if (fakepulse.unlock_hook) {
        fakepulse.unlock_hook();
    }
    lock_depth--;
    SDL_UnlockMutex(m->lock);
}

void pa_threaded_mainloop_wait(pa_threaded_mainloop *m)
{
    const int num_signals = m->num_signals;

    m->waiting++;
    while (m->num_signals == num_signals) {
        SDL_WaitCondition(m->cond, m->lock);
    }
}

void pa_threaded_mainloop_signal(pa_threaded_mainloop *m, int wait_for_accept)
{
    m->waiting = 0;
    m->num_signals++;
    SDL_BroadcastCondition(m->cond);
}

int pa_threaded_mainloop_in_thread(pa_threaded_mainloop *m)
{
    return (m->thread_id != 0 && SDL_GetCurrentThreadID() == m->thread_id) ? 1 : 0;
}

void pa_threaded_mainloop_free(pa_threaded_mainloop *m)
{
    while (m->defer_events) {
        pa_defer_event *e = m->defer_events;
        m->defer_events = e->next;
        free(e);
    }
    SDL_DestroyCondition(m->cond);
    SDL_DestroyMutex(m->lock);
}

static pa_operation *NewOperation(OperationType type, uint32_t index, void *userdata)
{
    pa_operation **tail = &operations;
    pa_operation *o = (pa_operation *)calloc(1, sizeof(*o));

    o->refcount = 2; /* one for the caller, one for the main loop */
    o->type = type;
    o->index = index;
    o->userdata = userdata;
    while (*tail) {
        tail = &(*tail)->next;
    }
    *tail = o;
    return o;
}

pa_operation_state_t pa_operation_get_state(const pa_operation *o)
{
    return o->state;
}

void pa_operation_set_state_callback(pa_operation *o, pa_operation_notify_cb_t cb, void *userdata)
{
    o->state_callback = cb;
    o->state_userdata = userdata;
}

void pa_operation_cancel(pa_operation *o)
{
}

void pa_operation_unref(pa_operation *o)
{
    if (--o->refcount == 0) {
        free(o);
    }
}

pa_context *pa_context_new_with_proplist(pa_mainloop_api *api, const char *name, const pa_proplist *p)
{
    context = (pa_context *)calloc(1, sizeof(*context));
    return context;
}

void pa_context_set_state_callback(pa_context *c, pa_context_notify_cb_t cb, void *userdata)
{
    c->state_callback = cb;
    c->state_userdata = userdata;
}

int pa_context_connect(pa_context *c, const char *server, pa_context_flags_t flags, const pa_spawn_api *api)
{
    c->state = PA_CONTEXT_CONNECTING;
    return 0;
}

void pa_context_disconnect(pa_context *c)
{
    c->state = PA_CONTEXT_TERMINATED;
}

void pa_context_unref(pa_context *c)
{
    while (operations) {
        pa_operation *o = operations;
        operations = o->next;
        pa_operation_unref(o);
    }
    context = NULL;
    free(c);
}

pa_context_state_t pa_context_get_state(const pa_context *c)
{
    return c->state;
}

pa_operation *pa_context_get_sink_info_list(pa_context *c, pa_sink_info_cb_t cb, void *userdata)
{
    return pa_context_get_sink_info_by_index(c, PA_INVALID_INDEX, cb, userdata);
}

pa_operation *pa_context_get_source_info_list(pa_context *c, pa_source_info_cb_t cb, void *userdata)
{
    return pa_context_get_source_info_by_index(c, PA_INVALID_INDEX, cb, userdata);
}

pa_operation *pa_context_get_sink_info_by_index(pa_context *c, uint32_t idx, pa_sink_info_cb_t cb, void *userdata)
{
    pa_operation *o = NewOperation(OPERATION_SINK_INFO, idx, userdata);
    o->sink_callback = cb;
    return o;
}

pa_operation *pa_context_get_source_info_by_index(pa_context *c, uint32_t idx, pa_source_info_cb_t cb, void *userdata)
{
    pa_operation *o = NewOperation(OPERATION_SOURCE_INFO, idx, userdata);
    o->source_callback = cb;
    return o;
}

pa_operation *pa_context_get_server_info(pa_context *c, pa_server_info_cb_t cb, void *userdata)
{
    pa_operation *o = NewOperation(OPERATION_SERVER_INFO, 0, userdata);
    o->server_callback = cb;
    return o;
}

pa_operation *pa_context_subscribe(pa_context *c, pa_subscription_mask_t m, pa_context_success_cb_t cb, void *userdata)
{
    return NewOperation(OPERATION_SUBSCRIBE, 0, userdata);
}

void pa_context_set_subscribe_callback(pa_context *c, pa_context_subscribe_cb_t cb, void *userdata)
{
    c->subscribe_callback = cb;
    c->subscribe_userdata = userdata;
}

/* Everything that belongs to a threaded main loop may only be used with its lock held. */
static void CheckLock(void)
{
    if (lock_depth == 0) {
        SDL_AddAtomicInt(&fakepulse.num_unlocked_calls, 1);
    }
}

pa_stream *pa_stream_new(pa_context *c, const char *name, const pa_sample_spec *ss, const pa_channel_map *map)
{
    CheckLock();
    return (pa_stream *)calloc(1, sizeof(pa_stream));
}

void pa_stream_unref(pa_stream *s)
{
    CheckLock();
    free(s->buffer);
    free(s);
}

pa_stream_state_t pa_stream_get_state(const pa_stream *s)
{
    CheckLock();
    return s->state;
}

void pa_stream_set_state_callback(pa_stream *s, pa_stream_notify_cb_t cb, void *userdata)
{
    CheckLock();
    s->state_callback = cb;
    s->state_userdata = userdata;
}

void pa_stream_set_write_callback(pa_stream *s, pa_stream_request_cb_t cb, void *userdata)
{
    CheckLock();
    s->request_callback = cb;
    s->request_userdata = userdata;
}

void pa_stream_set_read_callback(pa_stream *s, pa_stream_request_cb_t cb, void *userdata)
{
    CheckLock();
    s->request_callback = cb;
    s->request_userdata = userdata;
}

static int ConnectStream(pa_stream *s, const pa_buffer_attr *attr, bool recording)
{
    CheckLock();
    s->recording = recording;
    s->attr = *attr;
    if (fakepulse.tlength_factor > 0) {
        s->attr.tlength *= fakepulse.tlength_factor;
    }
    s->buffer = calloc(1, recording ? s->attr.fragsize : s->attr.tlength);
    s->state = PA_STREAM_CREATING;
    s->next = streams;
    streams = s;
    return 0;
}

int pa_stream_connect_playback(pa_stream *s, const char *dev, const pa_buffer_attr *attr, pa_stream_flags_t flags, const pa_cvolume *volume, pa_stream *sync_stream)
{
    return ConnectStream(s, attr, false);
}

int pa_stream_connect_record(pa_stream *s, const char *dev, const pa_buffer_attr *attr, pa_stream_flags_t flags)
{
    return ConnectStream(s, attr, true);
}

int pa_stream_disconnect(pa_stream *s)
{
    pa_stream **i;

    CheckLock();
    for (i = &streams; *i; i = &(*i)->next) {
        if (*i == s) {
            *i = s->next;
            break;
        }
    }
    s->state = PA_STREAM_TERMINATED;
    return 0;
}

const pa_buffer_attr *pa_stream_get_buffer_attr(pa_stream *s)
{
    CheckLock();
    return &s->attr;
}

size_t pa_stream_writable_size(const pa_stream *s)
{
    CheckLock();
    return s->requested - s->written;
}

size_t pa_stream_readable_size(const pa_stream *s)
{
    CheckLock();
    return s->readable;
}

int pa_stream_begin_write(pa_stream *s, void **data, size_t *nbytes)
{
    CheckLock();
    if (fakepulse.kill_stream_before_write && *nbytes > 0) {
        s->state = PA_STREAM_FAILED;
    }
    if (s->state != PA_STREAM_READY || *nbytes == 0) {
        return -1;
    }
    *nbytes = SDL_min(*nbytes, s->attr.tlength);
    *data = s->buffer;
    return 0;
}

int pa_stream_write(pa_stream *s, const void *data, size_t nbytes, pa_free_cb_t free_cb, int64_t offset, pa_seek_mode_t seek)
{
    CheckLock();
    if (s->state != PA_STREAM_READY) {
        return -1;
    }
    s->written += nbytes;
    fakepulse.num_writes++;
    return 0;
}

int pa_stream_peek(pa_stream *s, const void **data, size_t *nbytes)
{
    CheckLock();
    *data = s->readable ? s->buffer : NULL;
    *nbytes = s->readable;
    return 0;
}

int pa_stream_drop(pa_stream *s)
{
    CheckLock();
    s->readable = 0;
    return 0;
}

pa_operation *pa_stream_drain(pa_stream *s, pa_stream_success_cb_t cb, void *userdata)
{
    return NULL;
}

pa_operation *pa_stream_flush(pa_stream *s, pa_stream_success_cb_t cb, void *userdata)
{
    return NULL;
}
