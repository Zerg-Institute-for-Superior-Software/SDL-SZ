/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The functions of libpipewire that SDL_pipewire.c uses. The real headers are used, so the objects have to
   work with their inline functions. */

#include "fakepipewire.h"

#include <errno.h>
#include <stdlib.h>
#include <pipewire/extensions/metadata.h>
#include <spa/param/props.h>

#define METADATA_ID 1000

typedef struct Job Job;

/* Something that a loop has to do, usually an event from the daemon */
struct Job
{
    void (*run)(const Job *job);
    void *object; /* the job is dropped when this is destroyed */
    uint32_t id;
    int seq;
    const char *key;
    const char *value;
    void *data;
    SDL_Semaphore *started;
    Job *next;
};

struct pw_thread_loop
{
    struct pw_loop loop; /* has to be the first member */
    SDL_Thread *thread;
    SDL_AtomicInt quit;
    SDL_Semaphore *wakeup;
    SDL_Mutex *lock;
    SDL_Condition *cond;
    int num_signals;
    SDL_Mutex *jobs_lock;
    Job *jobs;
    struct pw_stream *stream;
};

struct pw_context
{
    struct pw_thread_loop *loop;
};

/* Proxies for the registry, nodes and so on. The core isn't one here. */
struct pw_proxy
{
    struct spa_interface iface; /* has to be the first member */
    struct spa_hook_list listeners;
    uint32_t id;
    void *user_data;
};

struct pw_core
{
    struct spa_interface iface; /* has to be the first member */
    struct spa_hook_list listeners;
    struct pw_thread_loop *loop;
    int seq;
};

struct pw_stream
{
    struct pw_thread_loop *loop;
    const struct pw_stream_events *events;
    void *data;
    enum pw_direction direction;
    enum pw_stream_state state;
    struct pw_buffer buffer;
    struct spa_buffer spa_buffer;
    struct spa_data spa_data;
    struct spa_chunk chunk;
    Uint8 mem[65536];
    bool buffer_is_queued; /* it's waiting to be filled by the daemon, if this is a recording stream */
    bool buffer_is_filled; /* it's waiting to be read by the client, if this is a recording stream */
    struct pw_stream_control volume_control;
    float volume_values[SPA_AUDIO_MAX_CHANNELS];
    bool has_volume_control;
};

FakePipeWireServer fakepipewire;

static struct pw_core core;
static struct pw_proxy *registry;
static struct pw_proxy *metadata;
static struct pw_stream *recording_stream;
static struct pw_stream *playback_stream;
static bool fail_next_playback_dequeue;
static uint32_t last_queued_size;
static bool playback_queued_this_cycle;

/* Loops */

static Job *PopJob(struct pw_thread_loop *loop)
{
    Job *job;

    SDL_LockMutex(loop->jobs_lock);
    job = loop->jobs;
    if (job) {
        loop->jobs = job->next;
    }
    SDL_UnlockMutex(loop->jobs_lock);
    return job;
}

static void PostJob(struct pw_thread_loop *loop, const Job *template)
{
    Job **tail;
    Job *job = (Job *)malloc(sizeof(*job));

    *job = *template;
    job->next = NULL;
    SDL_LockMutex(loop->jobs_lock);
    for (tail = &loop->jobs; *tail; tail = &(*tail)->next) {
    }
    *tail = job;
    SDL_UnlockMutex(loop->jobs_lock);
    SDL_SignalSemaphore(loop->wakeup);
}

/* Sends an event to the client. */
static void SendEvent(const Job *job)
{
    if (!fakepipewire.connection_lost) {
        PostJob(core.loop, job);
    }
}

static void DropJobs(struct pw_thread_loop *loop, const void *object)
{
    Job **i;

    SDL_LockMutex(loop->jobs_lock);
    for (i = &loop->jobs; *i;) {
        Job *job = *i;
        if (!object || job->object == object) {
            *i = job->next;
            free(job);
        } else {
            i = &job->next;
        }
    }
    SDL_UnlockMutex(loop->jobs_lock);
}

static int SDLCALL LoopThread(void *data)
{
    struct pw_thread_loop *loop = (struct pw_thread_loop *)data;

    while (!SDL_GetAtomicInt(&loop->quit)) {
        Job *job;

        SDL_WaitSemaphoreTimeout(loop->wakeup, 5);

        pw_thread_loop_lock(loop);
        while ((job = PopJob(loop)) != NULL) {
            if (job->started) {
                SDL_SignalSemaphore(job->started);
            }
            job->run(job);
            free(job);
        }
        if (!fakepipewire.manual_playback && loop->stream && loop->stream->state == PW_STREAM_STATE_STREAMING && loop->stream->direction == PW_DIRECTION_OUTPUT) {
            loop->stream->events->process(loop->stream->data);
        }
        pw_thread_loop_unlock(loop);
    }
    return 0;
}

struct pw_thread_loop *pw_thread_loop_new(const char *name, const struct spa_dict *props)
{
    struct pw_thread_loop *loop = (struct pw_thread_loop *)calloc(1, sizeof(*loop));

    loop->wakeup = SDL_CreateSemaphore(0);
    loop->lock = SDL_CreateMutex();
    loop->cond = SDL_CreateCondition();
    loop->jobs_lock = SDL_CreateMutex();
    return loop;
}

void pw_thread_loop_destroy(struct pw_thread_loop *loop)
{
    pw_thread_loop_stop(loop);
    DropJobs(loop, NULL);
    SDL_DestroySemaphore(loop->wakeup);
    SDL_DestroyMutex(loop->lock);
    SDL_DestroyCondition(loop->cond);
    SDL_DestroyMutex(loop->jobs_lock);
    free(loop);
}

struct pw_loop *pw_thread_loop_get_loop(struct pw_thread_loop *loop)
{
    return &loop->loop;
}

int pw_thread_loop_start(struct pw_thread_loop *loop)
{
    loop->thread = SDL_CreateThread(LoopThread, "FakePipeWire", loop);
    return loop->thread ? 0 : -1;
}

void pw_thread_loop_stop(struct pw_thread_loop *loop)
{
    if (loop->thread) {
        SDL_SetAtomicInt(&loop->quit, 1);
        SDL_SignalSemaphore(loop->wakeup);
        SDL_WaitThread(loop->thread, NULL);
        loop->thread = NULL;
    }
}

void pw_thread_loop_lock(struct pw_thread_loop *loop)
{
    SDL_LockMutex(loop->lock);
}

void pw_thread_loop_unlock(struct pw_thread_loop *loop)
{
    SDL_UnlockMutex(loop->lock);
}

void pw_thread_loop_signal(struct pw_thread_loop *loop, bool wait_for_accept)
{
    loop->num_signals++;
    SDL_BroadcastCondition(loop->cond);
}

void pw_thread_loop_wait(struct pw_thread_loop *loop)
{
    const int num_signals = loop->num_signals;

    while (loop->num_signals == num_signals) {
        SDL_WaitCondition(loop->cond, loop->lock);
    }
}

int pw_thread_loop_timed_wait(struct pw_thread_loop *loop, int wait_max_sec)
{
    const int num_signals = loop->num_signals;
    const Uint64 end = SDL_GetTicks() + wait_max_sec * 1000;

    while (loop->num_signals == num_signals) {
        const Uint64 now = SDL_GetTicks();
        if (now >= end) {
            return ETIMEDOUT;
        }
        SDL_WaitConditionTimeout(loop->cond, loop->lock, (Sint32)(end - now));
    }
    return 0;
}

/* Proxies, and the events that the daemon sends for them */

static const struct pw_node_info *GetNodeInfo(const FakePipeWireNode *node, struct pw_node_info *info, struct spa_dict *props, struct spa_dict_item *items)
{
    uint32_t n_items = 4;
    items[0] = SPA_DICT_ITEM_INIT(PW_KEY_MEDIA_CLASS, node->media_class);
    items[1] = SPA_DICT_ITEM_INIT(PW_KEY_NODE_NAME, node->name);
    items[2] = SPA_DICT_ITEM_INIT(PW_KEY_NODE_DESCRIPTION, node->description);
    items[3] = SPA_DICT_ITEM_INIT(PW_KEY_AUDIO_CHANNELS, "2");
    if (node->prop_audio_rate) {
        items[n_items++] = SPA_DICT_ITEM_INIT(PW_KEY_AUDIO_RATE, node->prop_audio_rate);
    }
    *props = SPA_DICT_INIT(items, n_items);
    SDL_zerop(info);
    info->id = node->id;
    info->change_mask = PW_NODE_CHANGE_MASK_ALL;
    info->props = props;
    return info;
}

static const FakePipeWireNode *FindNode(uint32_t id)
{
    int i;

    for (i = 0; i < FAKEPIPEWIRE_MAX_NODES; i++) {
        if (fakepipewire.nodes[i].id == id) {
            return &fakepipewire.nodes[i];
        }
    }
    return NULL;
}

static void SendCoreInfo(const Job *job)
{
    struct pw_core_info info;

    SDL_zero(info);
    info.version = "1.0.0";
    spa_hook_list_call(&core.listeners, struct pw_core_events, info, 0, &info);
}

static void SendCoreDone(const Job *job)
{
    spa_hook_list_call(&core.listeners, struct pw_core_events, done, 0, job->id, job->seq);
}

static void SendConnectionError(const Job *job)
{
    spa_hook_list_call(&core.listeners, struct pw_core_events, error, 0, PW_ID_CORE, 0, -EPIPE, "connection error");
}

static void SendGlobal(const Job *job)
{
    if (job->id == METADATA_ID) {
        spa_hook_list_call(&registry->listeners, struct pw_registry_events, global, 0, METADATA_ID, PW_PERM_ALL, PW_TYPE_INTERFACE_Metadata, PW_VERSION_METADATA, NULL);
    } else {
        struct pw_node_info info;
        struct spa_dict props;
        struct spa_dict_item items[5];
        GetNodeInfo(FindNode(job->id), &info, &props, items);
        spa_hook_list_call(&registry->listeners, struct pw_registry_events, global, 0, job->id, PW_PERM_ALL, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, &props);
    }
}

static void SendGlobalRemove(const Job *job)
{
    spa_hook_list_call(&registry->listeners, struct pw_registry_events, global_remove, 0, job->id);
}

static void SendNodeInfo(const Job *job)
{
    struct pw_proxy *proxy = (struct pw_proxy *)job->object;
    struct pw_node_info info;
    struct spa_dict props;
    struct spa_dict_item items[5];
    struct spa_param_info params[2];
    const FakePipeWireNode *node = FindNode(proxy->id);
    uint32_t n_params = 0;

    if (node->enum_range_default || node->enum_choice_rate) {
        params[n_params++] = SPA_PARAM_INFO(SPA_PARAM_EnumFormat, SPA_PARAM_INFO_READ);
    }
    params[n_params++] = SPA_PARAM_INFO(SPA_PARAM_Format, SPA_PARAM_INFO_READ);

    GetNodeInfo(node, &info, &props, items);
    info.params = params;
    info.n_params = n_params;
    spa_hook_list_call(&proxy->listeners, struct pw_node_events, info, 0, &info);
}

static void SendNodeEnumFormat(const Job *job)
{
    struct pw_proxy *proxy = (struct pw_proxy *)job->object;
    const FakePipeWireNode *node = FindNode(proxy->id);
    Uint8 buffer[1024];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    struct spa_pod *pod = NULL;

    if (node->enum_range_default) {
        pod = (struct spa_pod *)spa_pod_builder_add_object(
            &b,
            SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
            SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_audio),
            SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_AUDIO_rate, SPA_POD_CHOICE_RANGE_Int((int32_t)node->enum_range_default, 8000, 192000),
            SPA_FORMAT_AUDIO_channels, SPA_POD_Int(2));
    } else if (node->enum_choice_rate) {
        pod = (struct spa_pod *)spa_pod_builder_add_object(
            &b,
            SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
            SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_audio),
            SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_AUDIO_rate, SPA_POD_CHOICE_ENUM_Int(2, (int32_t)node->enum_choice_rate, 48000),
            SPA_FORMAT_AUDIO_channels, SPA_POD_Int(2));
    }
    if (pod) {
        spa_hook_list_call(&proxy->listeners, struct pw_node_events, param, 0, job->seq, SPA_PARAM_EnumFormat, 0, 1, pod);
    }
}

static void SendNodeFormat(const Job *job)
{
    struct pw_proxy *proxy = (struct pw_proxy *)job->object;
    const FakePipeWireNode *node = FindNode(proxy->id);
    const uint32_t rate = node->rate ? node->rate : 48000;
    struct spa_audio_info_raw format = SPA_AUDIO_INFO_RAW_INIT(.format = node->format, .rate = rate, .channels = 2);
    Uint8 buffer[1024];
    struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));

    spa_hook_list_call(&proxy->listeners, struct pw_node_events, param, 0, job->seq, SPA_PARAM_Format, 0, 1,
                       spa_format_audio_raw_build(&builder, SPA_PARAM_Format, &format));
}

static void SendMetadataProperty(const Job *job)
{
    struct pw_proxy *proxy = (struct pw_proxy *)job->object;

    spa_hook_list_call(&proxy->listeners, struct pw_metadata_events, property, 0, PW_ID_CORE, job->key, "Spa:String:JSON", job->value);
}

static struct pw_proxy *NewProxy(const char *type, const void *methods, uint32_t id, size_t user_data_size)
{
    struct pw_proxy *proxy = (struct pw_proxy *)calloc(1, sizeof(*proxy));

    proxy->iface = SPA_INTERFACE_INIT(type, 0, methods, proxy);
    spa_hook_list_init(&proxy->listeners);
    proxy->id = id;
    proxy->user_data = calloc(1, user_data_size);
    return proxy;
}

void pw_proxy_add_object_listener(struct pw_proxy *proxy, struct spa_hook *listener, const void *funcs, void *data)
{
    spa_hook_list_append(&proxy->listeners, listener, funcs, data);
}

void *pw_proxy_get_user_data(struct pw_proxy *proxy)
{
    return proxy->user_data;
}

void pw_proxy_destroy(struct pw_proxy *proxy)
{
    DropJobs(core.loop, proxy);
    if (proxy == registry) {
        registry = NULL;
    } else if (proxy == metadata) {
        metadata = NULL;
    }
    free(proxy->user_data);
    free(proxy);
}

static int NodeEnumParams(void *object, int seq, uint32_t id, uint32_t start, uint32_t num, const struct spa_pod *filter)
{
    const struct pw_proxy *proxy = (const struct pw_proxy *)object;
    const FakePipeWireNode *node = FindNode(proxy->id);

    if (id == SPA_PARAM_EnumFormat && (node->enum_range_default || node->enum_choice_rate)) {
        Job job = { SendNodeEnumFormat, object };
        job.seq = seq;
        SendEvent(&job);
    } else if (id == SPA_PARAM_Format && node->format != SPA_AUDIO_FORMAT_UNKNOWN) {
        Job job = { SendNodeFormat, object };
        job.seq = seq;
        SendEvent(&job);
    }
    return 0;
}

static const struct pw_node_methods node_methods = { PW_VERSION_NODE_METHODS, .enum_params = NodeEnumParams };
static const struct pw_metadata_methods metadata_methods = { PW_VERSION_METADATA_METHODS };

static int RegistryAddListener(void *object, struct spa_hook *listener, const struct pw_registry_events *events, void *data)
{
    int i;
    Job job = { SendGlobal, object };

    pw_proxy_add_object_listener((struct pw_proxy *)object, listener, events, data);
    for (i = 0; i < FAKEPIPEWIRE_MAX_NODES; i++) {
        if (fakepipewire.nodes[i].id) {
            job.id = fakepipewire.nodes[i].id;
            SendEvent(&job);
        }
    }
    job.id = METADATA_ID;
    SendEvent(&job);
    return 0;
}

static void *RegistryBind(void *object, uint32_t id, const char *type, uint32_t version, size_t user_data_size)
{
    struct pw_proxy *proxy;

    if (id == METADATA_ID) {
        Job job = { SendMetadataProperty };
        proxy = metadata = NewProxy(type, &metadata_methods, id, user_data_size);
        job.object = proxy;
        if (fakepipewire.default_sink) {
            job.key = "default.audio.sink";
            job.value = fakepipewire.default_sink;
            SendEvent(&job);
        }
        if (fakepipewire.default_source) {
            job.key = "default.audio.source";
            job.value = fakepipewire.default_source;
            SendEvent(&job);
        }
    } else {
        Job job = { SendNodeInfo };
        proxy = NewProxy(type, &node_methods, id, user_data_size);
        job.object = proxy;
        SendEvent(&job);
    }
    return proxy;
}

static const struct pw_registry_methods registry_methods = { PW_VERSION_REGISTRY_METHODS, .add_listener = RegistryAddListener, .bind = RegistryBind };

static int CoreAddListener(void *object, struct spa_hook *listener, const struct pw_core_events *events, void *data)
{
    spa_hook_list_append(&core.listeners, listener, events, data);
    return 0;
}

static int CoreSync(void *object, uint32_t id, int seq)
{
    Job job = { SendCoreDone, object };

    job.id = id;
    job.seq = ++core.seq;
    SendEvent(&job);
    return job.seq;
}

static struct pw_registry *CoreGetRegistry(void *object, uint32_t version, size_t user_data_size)
{
    registry = NewProxy(PW_TYPE_INTERFACE_Registry, &registry_methods, 0, user_data_size);
    return (struct pw_registry *)registry;
}

static const struct pw_core_methods core_methods = { PW_VERSION_CORE_METHODS, .add_listener = CoreAddListener, .sync = CoreSync, .get_registry = CoreGetRegistry };

struct pw_context *pw_context_new(struct pw_loop *main_loop, struct pw_properties *props, size_t user_data_size)
{
    struct pw_context *context = (struct pw_context *)calloc(1, sizeof(*context));

    context->loop = (struct pw_thread_loop *)main_loop;
    pw_properties_free(props);
    if (fakepipewire.context_hook) {
        fakepipewire.context_hook();
    }
    return context;
}

void pw_context_destroy(struct pw_context *context)
{
    free(context);
}

struct pw_core *pw_context_connect(struct pw_context *context, struct pw_properties *properties, size_t user_data_size)
{
    const Job info = { SendCoreInfo, &core };
    const Job error = { SendConnectionError, &core };

    core.iface = SPA_INTERFACE_INIT(PW_TYPE_INTERFACE_Core, PW_VERSION_CORE, &core_methods, &core);
    spa_hook_list_init(&core.listeners);
    core.loop = context->loop;
    PostJob(core.loop, fakepipewire.connection_lost ? &error : &info);
    return &core;
}

int pw_core_disconnect(struct pw_core *c)
{
    DropJobs(c->loop, NULL);
    return 0;
}

/* Streams */

static void SetStreamState(struct pw_stream *stream, enum pw_stream_state state, const char *error)
{
    const enum pw_stream_state old = stream->state;

    stream->state = state;
    stream->events->state_changed(stream->data, old, state, error);
}

/* The data that the daemon has recorded */
typedef struct Recording
{
    const void *data;
    size_t size;
    bool result;
    SDL_Semaphore *done;
} Recording;

static void RecordData(const Job *job)
{
    struct pw_stream *stream = (struct pw_stream *)job->object;
    Recording *recording = (Recording *)job->data;

    if (stream->state == PW_STREAM_STATE_STREAMING && stream->buffer_is_queued) {
        stream->chunk.offset = 64; /* the data doesn't have to be at the start */
        SDL_memcpy(stream->mem + stream->chunk.offset, recording->data, recording->size);
        stream->chunk.size = (uint32_t)recording->size;
        stream->buffer_is_queued = false;
        stream->buffer_is_filled = true;
        stream->events->process(stream->data);
        recording->result = stream->buffer_is_queued;
    }
    SDL_SignalSemaphore(recording->done);
}

static void StartStream(const Job *job)
{
    struct pw_stream *stream = (struct pw_stream *)job->object;

    SetStreamState(stream, PW_STREAM_STATE_PAUSED, NULL);
    stream->events->add_buffer(stream->data, &stream->buffer);
    SetStreamState(stream, PW_STREAM_STATE_STREAMING, NULL);
}

struct pw_stream *pw_stream_new_simple(struct pw_loop *loop, const char *name, struct pw_properties *props, const struct pw_stream_events *events, void *data)
{
    struct pw_stream *stream = (struct pw_stream *)calloc(1, sizeof(*stream));

    stream->loop = (struct pw_thread_loop *)loop;
    stream->loop->stream = stream;
    stream->events = events;
    stream->data = data;
    stream->buffer.buffer = &stream->spa_buffer;
    stream->spa_buffer.n_datas = 1;
    stream->spa_buffer.datas = &stream->spa_data;
    stream->spa_data.maxsize = sizeof(stream->mem);
    stream->spa_data.data = stream->mem;
    stream->spa_data.chunk = &stream->chunk;
    stream->buffer_is_queued = true;
    pw_properties_free(props);
    return stream;
}

void pw_stream_destroy(struct pw_stream *stream)
{
    if (stream->state != PW_STREAM_STATE_UNCONNECTED) {
        SetStreamState(stream, PW_STREAM_STATE_UNCONNECTED, NULL);
    }
    DropJobs(stream->loop, stream);
    stream->loop->stream = NULL;
    if (stream == recording_stream) {
        recording_stream = NULL;
    }
    if (stream == playback_stream) {
        playback_stream = NULL;
    }
    free(stream);
}

int pw_stream_connect(struct pw_stream *stream, enum pw_direction direction, uint32_t target_id, enum pw_stream_flags flags, const struct spa_pod **params, uint32_t n_params)
{
    const Job job = { StartStream, stream };

    stream->direction = direction;
    if (direction == PW_DIRECTION_INPUT) {
        recording_stream = stream;
    } else {
        playback_stream = stream;
    }
    SDL_zero(fakepipewire.stream_format);
    spa_format_audio_raw_parse(params[0], &fakepipewire.stream_format);
    SetStreamState(stream, PW_STREAM_STATE_CONNECTING, NULL);
    PostJob(stream->loop, &job);
    return 0;
}

enum pw_stream_state pw_stream_get_state(struct pw_stream *stream, const char **error)
{
    if (error) {
        *error = NULL;
    }
    return stream->state;
}

struct pw_buffer *pw_stream_dequeue_buffer(struct pw_stream *stream)
{
    if (stream->direction == PW_DIRECTION_INPUT) {
        if (!stream->buffer_is_filled) {
            return NULL;
        }
        stream->buffer_is_filled = false;
    } else if (fail_next_playback_dequeue) {
        return NULL;
    }
    return &stream->buffer;
}

int pw_stream_queue_buffer(struct pw_stream *stream, struct pw_buffer *buffer)
{
    stream->buffer_is_queued = true;
    if (stream->direction == PW_DIRECTION_OUTPUT && buffer && buffer->buffer && buffer->buffer->datas[0].chunk) {
        last_queued_size = buffer->buffer->datas[0].chunk->size;
        playback_queued_this_cycle = true;
    }
    return 0;
}

int pw_stream_update_properties(struct pw_stream *stream, const struct spa_dict *dict)
{
    return 0;
}

int pw_stream_set_control(struct pw_stream *stream, uint32_t id, uint32_t n_values, float *values, ...)
{
    if (!stream || id != SPA_PROP_channelVolumes || n_values == 0 || !values || fakepipewire.fail_set_control) {
        return -EINVAL;
    }
    if (n_values > SPA_AUDIO_MAX_CHANNELS) {
        n_values = SPA_AUDIO_MAX_CHANNELS;
    }
    for (uint32_t i = 0; i < n_values; ++i) {
        stream->volume_values[i] = values[i];
    }
    stream->volume_control.values = stream->volume_values;
    stream->volume_control.n_values = n_values;
    stream->volume_control.max_values = SPA_AUDIO_MAX_CHANNELS;
    stream->has_volume_control = true;
    fakepipewire.last_control_channels = n_values;
    fakepipewire.last_control_gain = values[0];
    return 0;
}

const struct pw_stream_control *pw_stream_get_control(struct pw_stream *stream, uint32_t id)
{
    if (!stream || id != SPA_PROP_channelVolumes || !stream->has_volume_control) {
        return NULL;
    }
    return &stream->volume_control;
}

/* Properties. Nothing looks at them. */

struct pw_properties *pw_properties_new(const char *key, ...)
{
    return (struct pw_properties *)calloc(1, sizeof(struct pw_properties));
}

void pw_properties_free(struct pw_properties *properties)
{
    free(properties);
}

int pw_properties_set(struct pw_properties *properties, const char *key, const char *value)
{
    return 0;
}

int pw_properties_setf(struct pw_properties *properties, const char *key, const char *format, ...)
{
    return 0;
}

/* The rest is loaded by SDL, but not used for audio. */

const char *pw_get_library_version(void)
{
    return "1.0.0";
}

void pw_init(int *argc, char **argv[])
{
}

void pw_deinit(void)
{
}

struct pw_main_loop *pw_main_loop_new(const struct spa_dict *props)
{
    return NULL;
}

struct pw_loop *pw_main_loop_get_loop(struct pw_main_loop *loop)
{
    return NULL;
}

int pw_main_loop_run(struct pw_main_loop *loop)
{
    return -1;
}

int pw_main_loop_quit(struct pw_main_loop *loop)
{
    return -1;
}

void pw_main_loop_destroy(struct pw_main_loop *loop)
{
}

/* The interface for the tests */

bool FakePipeWire_Record(const void *data, size_t size)
{
    Recording recording = { data, size, false, NULL };
    Job job = { RecordData, recording_stream };

    recording.done = SDL_CreateSemaphore(0);
    job.data = &recording;
    PostJob(recording_stream->loop, &job);
    SDL_WaitSemaphore(recording.done);
    SDL_DestroySemaphore(recording.done);
    return recording.result;
}

typedef struct PlaybackRequest
{
    uint64_t requested_frames;
    uint32_t maxsize;
    bool fail_dequeue;
    void *out_data;
    size_t out_cap;
    int result_size;
    SDL_Semaphore *done;
} PlaybackRequest;

static void PlayData(const Job *job)
{
    struct pw_stream *stream = (struct pw_stream *)job->object;
    PlaybackRequest *req = (PlaybackRequest *)job->data;
    uint32_t saved_maxsize = stream->spa_data.maxsize;

    req->result_size = -1;
    if (stream->state == PW_STREAM_STATE_STREAMING) {
#if PW_CHECK_VERSION(0, 3, 49)
        stream->buffer.requested = req->requested_frames;
#endif
        if (req->maxsize > 0 && req->maxsize <= sizeof(stream->mem)) {
            stream->spa_data.maxsize = req->maxsize;
        }
        fail_next_playback_dequeue = req->fail_dequeue;
        playback_queued_this_cycle = false;
        last_queued_size = 0;
        SDL_memset(stream->mem, 0xA5, stream->spa_data.maxsize);
        stream->events->process(stream->data);
        fail_next_playback_dequeue = false;
        if (playback_queued_this_cycle) {
            req->result_size = (int)last_queued_size;
            if (req->out_data && req->out_cap > 0) {
                const size_t n = SDL_min(req->out_cap, (size_t)last_queued_size);
                SDL_memcpy(req->out_data, stream->mem, n);
            }
        }
        stream->spa_data.maxsize = saved_maxsize;
    }
    SDL_SignalSemaphore(req->done);
}

int FakePipeWire_Play(uint64_t requested_frames, uint32_t maxsize, bool fail_dequeue, void *out_data, size_t out_cap)
{
    PlaybackRequest req = { requested_frames, maxsize, fail_dequeue, out_data, out_cap, -1, NULL };
    Job job = { PlayData, playback_stream };

    req.done = SDL_CreateSemaphore(0);
    job.data = &req;
    PostJob(playback_stream->loop, &job);
    SDL_WaitSemaphore(req.done);
    SDL_DestroySemaphore(req.done);
    return req.result_size;
}

void FakePipeWire_RemoveNode(uint32_t id)
{
    Job job = { SendGlobalRemove, registry };

    job.id = id;
    SendEvent(&job);
}

void FakePipeWire_SetDefaultSink(const char *value, SDL_Semaphore *started)
{
    Job job = { SendMetadataProperty, metadata };

    job.key = "default.audio.sink";
    job.value = value;
    job.started = started;
    SendEvent(&job);
}

typedef struct StreamGainUpdate
{
    float gain;
    bool result;
    SDL_Semaphore *done;
} StreamGainUpdate;

static void ApplyStreamGain(const Job *job)
{
    struct pw_stream *stream = (struct pw_stream *)job->object;
    StreamGainUpdate *upd = (StreamGainUpdate *)job->data;

    if (stream && stream->state == PW_STREAM_STATE_STREAMING) {
        uint32_t n = stream->has_volume_control ? stream->volume_control.n_values : 2;
        if (n == 0 || n > SPA_AUDIO_MAX_CHANNELS) {
            n = 2;
        }
        for (uint32_t i = 0; i < n; ++i) {
            stream->volume_values[i] = upd->gain;
        }
        stream->volume_control.values = stream->volume_values;
        stream->volume_control.n_values = n;
        stream->volume_control.max_values = SPA_AUDIO_MAX_CHANNELS;
        stream->has_volume_control = true;
        if (stream->events && stream->events->control_info) {
            stream->events->control_info(stream->data, SPA_PROP_channelVolumes, &stream->volume_control);
        }
        upd->result = true;
    }
    SDL_SignalSemaphore(upd->done);
}

bool FakePipeWire_SetStreamGain(bool recording, float gain)
{
    struct pw_stream *stream = recording ? recording_stream : playback_stream;
    StreamGainUpdate upd = { gain, false, NULL };
    Job job = { ApplyStreamGain, stream };

    if (!stream) {
        return false;
    }
    upd.done = SDL_CreateSemaphore(0);
    job.data = &upd;
    PostJob(stream->loop, &job);
    SDL_WaitSemaphore(upd.done);
    SDL_DestroySemaphore(upd.done);
    return upd.result;
}
