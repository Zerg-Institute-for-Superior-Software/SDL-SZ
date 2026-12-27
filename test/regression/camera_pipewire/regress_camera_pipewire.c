/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the PipeWire camera backend. The first half of this file is a PipeWire daemon and client library in one:
   the functions of libpipewire that the backend uses. The real headers are used, so the objects have to work with
   their inline functions. */

#include "SDL_internal.h"

#undef SDL_CAMERA_DRIVER_PIPEWIRE_DYNAMIC
#undef SDL_CAMERA_DRIVER_V4L2
#undef SDL_CAMERA_DRIVER_DUMMY

#ifdef HAVE_DBUS_DBUS_H
#include "core/linux/SDL_dbus.h"
#undef SDL_USE_LIBDBUS /* don't ask the portal for access */
#endif

#include "camera/SDL_camera.c"
#include "camera/pipewire/SDL_camera_pipewire.c"

#include <spa/param/video/format-utils.h>

#include "regression.h"

#define NUM_BUFFERS 4

/* A camera */
typedef struct FakeNode
{
    uint32_t id;
    const char *serial;
    const char *name;
    const char *description;
    uint32_t format; /* enum spa_video_format, or 0 for MJPG */
    int w, h;
    int stride;
    int image_size;
    Uint8 seed;      /* to tell the pictures of the cameras apart */
    bool plugged;
} FakeNode;

typedef struct Job Job;

/* Something that the loop has to do, usually an event from the daemon */
struct Job
{
    void (*run)(const Job *job);
    void *object; /* the job is dropped when this is destroyed */
    FakeNode *node;
    int seq;
    SDL_Semaphore *started;
    SDL_Semaphore *done;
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
};

/* Proxies for the registry and the nodes. The core isn't one here. */
struct pw_proxy
{
    struct spa_interface iface; /* has to be the first member */
    struct spa_hook_list object_listeners;
    struct spa_hook_list proxy_listeners;
    FakeNode *node;
    int refcount;
    void *user_data;
    struct pw_proxy *next;
};

struct pw_core
{
    struct spa_interface iface; /* has to be the first member */
    struct spa_hook_list listeners;
    int seq;
};

typedef struct FakeBuffer
{
    struct pw_buffer buffer; /* has to be the first member */
    struct spa_buffer spa_buffer;
    struct spa_data spa_data;
    struct spa_chunk chunk;
    int picture; /* the number of the picture in it that waits for the client, or 0 */
    bool dequeued;
} FakeBuffer;

struct pw_stream
{
    struct spa_hook_list listeners;
    enum pw_stream_state state;
    FakeNode *node; /* the camera that it is linked to */
    FakeBuffer buffers[NUM_BUFFERS];
    int num_pictures;
    int num_update_params;
    uint32_t last_update_param_id;
};

typedef struct FakeProperties
{
    struct pw_properties properties; /* has to be the first member */
    char target_object[64];
} FakeProperties;

static FakeNode nodes[4]; /* everything here is protected by the lock of the loop */
static struct pw_thread_loop *loop;
static struct pw_core core;
static struct pw_proxy *registry;
static struct pw_proxy *proxies;
static struct pw_stream *stream;

static SDL_AtomicInt num_properties; /* how many of them exist */

static int connect_error; /* the result of the next pw_stream_connect() call */
static bool connection_lost; /* the daemon quits right after it has accepted the connection */

static SDL_ThreadID camera_thread; /* while this isn't 0, before_lock_hook is called when this thread takes the lock of the loop */
static void (*before_lock_hook)(void);

/* The loop */

static void PostJob(const Job *template)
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

static Job *PopJob(void)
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

static void DropJobs(const void *object)
{
    Job **i;

    SDL_LockMutex(loop->jobs_lock);
    for (i = &loop->jobs; *i;) {
        Job *job = *i;
        if (job->object == object) {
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
    while (!SDL_GetAtomicInt(&loop->quit)) {
        Job *job;

        SDL_WaitSemaphore(loop->wakeup);
        SDL_LockMutex(loop->lock);
        while ((job = PopJob()) != NULL) {
            if (job->started) {
                SDL_SignalSemaphore(job->started);
            }
            job->run(job);
            if (job->done) {
                SDL_SignalSemaphore(job->done);
            }
            free(job);
        }
        SDL_UnlockMutex(loop->lock);
    }
    return 0;
}

struct pw_thread_loop *pw_thread_loop_new(const char *name, const struct spa_dict *props)
{
    loop = (struct pw_thread_loop *)calloc(1, sizeof(*loop));
    loop->wakeup = SDL_CreateSemaphore(0);
    loop->lock = SDL_CreateMutex();
    loop->cond = SDL_CreateCondition();
    loop->jobs_lock = SDL_CreateMutex();
    return loop;
}

int pw_thread_loop_start(struct pw_thread_loop *l)
{
    loop->thread = SDL_CreateThread(LoopThread, "FakePipeWire", NULL);
    return loop->thread ? 0 : -1;
}

void pw_thread_loop_stop(struct pw_thread_loop *l)
{
    if (loop->thread) {
        SDL_SetAtomicInt(&loop->quit, 1);
        SDL_SignalSemaphore(loop->wakeup);
        SDL_WaitThread(loop->thread, NULL);
        loop->thread = NULL;
    }
}

void pw_thread_loop_destroy(struct pw_thread_loop *l)
{
    Job *job;

    pw_thread_loop_stop(l);
    while ((job = PopJob()) != NULL) {
        free(job);
    }
    SDL_DestroySemaphore(loop->wakeup);
    SDL_DestroyMutex(loop->lock);
    SDL_DestroyCondition(loop->cond);
    SDL_DestroyMutex(loop->jobs_lock);
    free(loop);
    loop = NULL;
}

struct pw_loop *pw_thread_loop_get_loop(struct pw_thread_loop *l)
{
    return &l->loop;
}

void pw_thread_loop_lock(struct pw_thread_loop *l)
{
    if (camera_thread && SDL_GetCurrentThreadID() == camera_thread) {
        before_lock_hook();
    }
    SDL_LockMutex(l->lock);
}

void pw_thread_loop_unlock(struct pw_thread_loop *l)
{
    SDL_UnlockMutex(l->lock);
}

void pw_thread_loop_signal(struct pw_thread_loop *l, bool wait_for_accept)
{
    l->num_signals++;
    SDL_BroadcastCondition(l->cond);
}

void pw_thread_loop_wait(struct pw_thread_loop *l)
{
    const int num_signals = l->num_signals;

    while (l->num_signals == num_signals) {
        SDL_WaitCondition(l->cond, l->lock);
    }
}

int pw_thread_loop_timed_wait(struct pw_thread_loop *l, int wait_max_sec)
{
    const int num_signals = l->num_signals;

    /* Closing a camera waits for this. Don't take that long, it's only a time limit. */
    SDL_WaitConditionTimeout(l->cond, l->lock, wait_max_sec * 20);
    return (l->num_signals == num_signals) ? ETIMEDOUT : 0;
}

/* Events from the daemon */

#define NUM_NODE_PROPS 5

static struct spa_dict GetNodeProps(const FakeNode *node, struct spa_dict_item *items)
{
    items[0] = SPA_DICT_ITEM_INIT(PW_KEY_MEDIA_CLASS, "Video/Source");
    items[1] = SPA_DICT_ITEM_INIT(PW_KEY_NODE_NAME, node->name);
    items[2] = SPA_DICT_ITEM_INIT(PW_KEY_NODE_DESCRIPTION, node->description);
    items[3] = SPA_DICT_ITEM_INIT(PW_KEY_OBJECT_SERIAL, node->serial);
    items[4] = SPA_DICT_ITEM_INIT(PW_KEY_MEDIA_ROLE, "Camera");
    return SPA_DICT_INIT(items, NUM_NODE_PROPS);
}

static void SendCoreInfo(const Job *job)
{
    struct pw_core_info info;

    SDL_zero(info);
    info.version = "1.0.5";
    spa_hook_list_call(&core.listeners, struct pw_core_events, info, 0, &info);
}

static void SendCoreDone(const Job *job)
{
    spa_hook_list_call(&core.listeners, struct pw_core_events, done, 0, PW_ID_CORE, job->seq);
}

static void SendConnectionError(const Job *job)
{
    spa_hook_list_call(&core.listeners, struct pw_core_events, error, 0, PW_ID_CORE, 0, -EPIPE, "connection error");
}

static void SendGlobal(const Job *job)
{
    struct spa_dict_item items[NUM_NODE_PROPS];
    const struct spa_dict props = GetNodeProps(job->node, items);

    spa_hook_list_call(&registry->object_listeners, struct pw_registry_events, global, 0, job->node->id, PW_PERM_ALL, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, &props);
}

static void SendNodeInfo(const Job *job)
{
    struct pw_proxy *proxy = (struct pw_proxy *)job->object;
    struct spa_dict_item items[NUM_NODE_PROPS];
    struct spa_dict props = GetNodeProps(proxy->node, items);
    struct spa_param_info param = SPA_PARAM_INFO(SPA_PARAM_EnumFormat, SPA_PARAM_INFO_READ);
    struct pw_node_info info;

    SDL_zero(info);
    info.id = proxy->node->id;
    info.change_mask = PW_NODE_CHANGE_MASK_ALL;
    info.props = &props;
    info.params = &param;
    info.n_params = 1;
    spa_hook_list_call(&proxy->object_listeners, struct pw_node_events, info, 0, &info);
}

static void SendNodeFormat(const Job *job)
{
    struct pw_proxy *proxy = (struct pw_proxy *)job->object;
    const FakeNode *node = proxy->node;
    const struct spa_rectangle size = SPA_RECTANGLE((uint32_t)node->w, (uint32_t)node->h);
    const struct spa_fraction rate = SPA_FRACTION(30, 1);
    Uint8 buffer[1024];
    struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    struct spa_pod_frame frame;
    const struct spa_pod *param;

    spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(&builder,
                        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
                        SPA_FORMAT_mediaSubtype, SPA_POD_Id(node->format ? SPA_MEDIA_SUBTYPE_raw : SPA_MEDIA_SUBTYPE_mjpg),
                        0);
    if (node->format) {
        spa_pod_builder_add(&builder, SPA_FORMAT_VIDEO_format, SPA_POD_Id(node->format), 0);
    }
    spa_pod_builder_add(&builder,
                        SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&size),
                        SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&rate),
                        0);
    param = (const struct spa_pod *)spa_pod_builder_pop(&builder, &frame);
    spa_hook_list_call(&proxy->object_listeners, struct pw_node_events, param, 0, job->seq, SPA_PARAM_EnumFormat, 0, 1, param);
}

/* Proxies */

static void UnrefProxy(struct pw_proxy *proxy)
{
    if (--proxy->refcount == 0) {
        free(proxy->user_data);
        free(proxy);
    }
}

static struct pw_proxy *NewProxy(const char *type, const void *methods, size_t user_data_size)
{
    struct pw_proxy *proxy = (struct pw_proxy *)calloc(1, sizeof(*proxy));

    proxy->iface = SPA_INTERFACE_INIT(type, 0, methods, proxy);
    spa_hook_list_init(&proxy->object_listeners);
    spa_hook_list_init(&proxy->proxy_listeners);
    proxy->user_data = calloc(1, user_data_size ? user_data_size : 1);
    proxy->refcount = 1;
    proxy->next = proxies;
    proxies = proxy;
    return proxy;
}

/* The daemon or the connection to it has destroyed the object. The client usually destroys the proxy then. */
static void RemoveProxy(struct pw_proxy *proxy)
{
    proxy->refcount++;
    spa_hook_list_call(&proxy->proxy_listeners, struct pw_proxy_events, removed, 0);
    UnrefProxy(proxy);
}

void pw_proxy_add_listener(struct pw_proxy *proxy, struct spa_hook *listener, const struct pw_proxy_events *events, void *data)
{
    spa_hook_list_append(&proxy->proxy_listeners, listener, events, data);
}

void pw_proxy_add_object_listener(struct pw_proxy *proxy, struct spa_hook *listener, const void *funcs, void *data)
{
    spa_hook_list_append(&proxy->object_listeners, listener, funcs, data);
}

void *pw_proxy_get_user_data(struct pw_proxy *proxy)
{
    return proxy->user_data;
}

void pw_proxy_destroy(struct pw_proxy *proxy)
{
    struct pw_proxy **i;

    DropJobs(proxy);
    for (i = &proxies; *i != proxy; i = &(*i)->next) {
    }
    *i = proxy->next;
    if (proxy == registry) {
        registry = NULL;
    }
    spa_hook_list_call(&proxy->proxy_listeners, struct pw_proxy_events, destroy, 0);
    UnrefProxy(proxy);
}

static int NodeEnumParams(void *object, int seq, uint32_t id, uint32_t start, uint32_t num, const struct spa_pod *filter)
{
    Job job = { SendNodeFormat, object };

    if (id == SPA_PARAM_EnumFormat) {
        job.seq = seq;
        PostJob(&job);
    }
    return 0;
}

static const struct pw_node_methods node_methods = { PW_VERSION_NODE_METHODS, .enum_params = NodeEnumParams };

static int RegistryAddListener(void *object, struct spa_hook *listener, const struct pw_registry_events *events, void *data)
{
    Job job = { SendGlobal, object };
    int i;

    pw_proxy_add_object_listener((struct pw_proxy *)object, listener, events, data);
    for (i = 0; i < SDL_arraysize(nodes); i++) {
        if (nodes[i].plugged) {
            job.node = &nodes[i];
            PostJob(&job);
        }
    }
    return 0;
}

static void *RegistryBind(void *object, uint32_t id, const char *type, uint32_t version, size_t user_data_size)
{
    Job job = { SendNodeInfo };
    struct pw_proxy *proxy = NewProxy(type, &node_methods, user_data_size);
    int i;

    for (i = 0; i < SDL_arraysize(nodes); i++) {
        if (nodes[i].plugged && nodes[i].id == id) {
            proxy->node = &nodes[i];
        }
    }
    job.object = proxy;
    PostJob(&job);
    return proxy;
}

static const struct pw_registry_methods registry_methods = { PW_VERSION_REGISTRY_METHODS, .add_listener = RegistryAddListener, .bind = RegistryBind };

/* The connection */

static int CoreAddListener(void *object, struct spa_hook *listener, const struct pw_core_events *events, void *data)
{
    spa_hook_list_append(&core.listeners, listener, events, data);
    return 0;
}

static int CoreSync(void *object, uint32_t id, int seq)
{
    Job job = { SendCoreDone, object };

    job.seq = ++core.seq;
    if (!connection_lost) {
        PostJob(&job);
    }
    return job.seq;
}

static struct pw_registry *CoreGetRegistry(void *object, uint32_t version, size_t user_data_size)
{
    registry = NewProxy(PW_TYPE_INTERFACE_Registry, &registry_methods, user_data_size);
    return (struct pw_registry *)registry;
}

static const struct pw_core_methods core_methods = { PW_VERSION_CORE_METHODS, .add_listener = CoreAddListener, .sync = CoreSync, .get_registry = CoreGetRegistry };

struct pw_context *pw_context_new(struct pw_loop *main_loop, struct pw_properties *props, size_t user_data_size)
{
    return (struct pw_context *)calloc(1, 1);
}

void pw_context_destroy(struct pw_context *context)
{
    free(context);
}

struct pw_core *pw_context_connect(struct pw_context *context, struct pw_properties *properties, size_t user_data_size)
{
    const Job job = { connection_lost ? SendConnectionError : SendCoreInfo, &core };

    core.iface = SPA_INTERFACE_INIT(PW_TYPE_INTERFACE_Core, PW_VERSION_CORE, &core_methods, &core);
    spa_hook_list_init(&core.listeners);
    PostJob(&job);
    return &core;
}

int pw_core_disconnect(struct pw_core *c)
{
    struct pw_proxy *proxy, *next;

    DropJobs(&core);
    for (proxy = proxies; proxy; proxy = next) {
        next = proxy->next;
        RemoveProxy(proxy);
    }
    return 0;
}

/* Copies of the information about nodes */

struct pw_node_info *pw_node_info_merge(struct pw_node_info *info, const struct pw_node_info *update, bool reset)
{
    uint32_t i;

    if (!info) {
        info = (struct pw_node_info *)calloc(1, sizeof(*info));
        info->id = update->id;
    }
    info->change_mask = update->change_mask | (reset ? 0 : info->change_mask);
    free(info->params);
    info->n_params = update->n_params;
    info->params = (struct spa_param_info *)calloc(update->n_params, sizeof(*info->params));
    for (i = 0; i < update->n_params; i++) {
        info->params[i] = update->params[i];
        info->params[i].user = 1;
    }
    return info;
}

void pw_node_info_free(struct pw_node_info *info)
{
    free(info->params);
    free(info);
}

/* Properties */

static FakeProperties *NewProperties(void)
{
    SDL_AddAtomicInt(&num_properties, 1);
    return (FakeProperties *)calloc(1, sizeof(FakeProperties));
}

struct pw_properties *pw_properties_new(const char *key, ...)
{
    FakeProperties *props = NewProperties();
    va_list ap;

    va_start(ap, key);
    while (key) {
        const char *value = va_arg(ap, const char *);
        if (SDL_strcmp(key, PW_KEY_TARGET_OBJECT) == 0) {
            SDL_strlcpy(props->target_object, value, sizeof(props->target_object));
        }
        key = va_arg(ap, const char *);
    }
    va_end(ap);
    return &props->properties;
}

struct pw_properties *pw_properties_new_dict(const struct spa_dict *dict)
{
    return &NewProperties()->properties;
}

void pw_properties_free(struct pw_properties *properties)
{
    SDL_AddAtomicInt(&num_properties, -1);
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

/* Streams */

static void SetStreamState(enum pw_stream_state state)
{
    const enum pw_stream_state old = stream->state;

    stream->state = state;
    spa_hook_list_call(&stream->listeners, struct pw_stream_events, state_changed, 0, old, state, NULL);
}

static void AddBuffers(void)
{
    int i;

    for (i = 0; i < NUM_BUFFERS; i++) {
        FakeBuffer *buffer = &stream->buffers[i];
        SDL_zerop(buffer);
        buffer->buffer.buffer = &buffer->spa_buffer;
        buffer->spa_buffer.n_datas = 1;
        buffer->spa_buffer.datas = &buffer->spa_data;
        buffer->spa_data.chunk = &buffer->chunk;
        buffer->spa_data.maxsize = (uint32_t)stream->node->image_size + 100;
        buffer->spa_data.data = malloc(buffer->spa_data.maxsize);
        spa_hook_list_call(&stream->listeners, struct pw_stream_events, add_buffer, 0, &buffer->buffer);
    }
}

static void RemoveBuffers(void)
{
    int i;

    for (i = 0; i < NUM_BUFFERS; i++) {
        FakeBuffer *buffer = &stream->buffers[i];
        if (buffer->spa_data.data) {
            spa_hook_list_call(&stream->listeners, struct pw_stream_events, remove_buffer, 0, &buffer->buffer);
            SDL_memset(buffer->spa_data.data, 0xDD, buffer->spa_data.maxsize);
            free(buffer->spa_data.data);
            SDL_zerop(buffer);
        }
    }
}

static void StartStream(const Job *job)
{
    if (stream->node) {
        SetStreamState(PW_STREAM_STATE_PAUSED);
        AddBuffers();
        SetStreamState(PW_STREAM_STATE_STREAMING);
    }
}

struct pw_stream *pw_stream_new(struct pw_core *c, const char *name, struct pw_properties *props)
{
    const char *target = ((FakeProperties *)props)->target_object;
    int i;

    stream = (struct pw_stream *)calloc(1, sizeof(*stream));
    spa_hook_list_init(&stream->listeners);

    /* Like the usual session manager, link it to some other camera if there is no such object. */
    for (i = 0; i < SDL_arraysize(nodes); i++) {
        FakeNode *node = &nodes[i];
        if (node->plugged) {
            if (SDL_strcmp(node->name, target) == 0 || SDL_strcmp(node->serial, target) == 0) {
                stream->node = node;
                break;
            } else if (!stream->node) {
                stream->node = node;
            }
        }
    }
    pw_properties_free(props);
    return stream;
}

void pw_stream_add_listener(struct pw_stream *s, struct spa_hook *listener, const struct pw_stream_events *events, void *data)
{
    spa_hook_list_append(&s->listeners, listener, events, data);
}

int pw_stream_connect(struct pw_stream *s, enum pw_direction direction, uint32_t target_id, enum pw_stream_flags flags, const struct spa_pod **params, uint32_t n_params)
{
    const Job job = { StartStream, s };

    if (connect_error) {
        const int result = connect_error;
        connect_error = 0;
        return result;
    }
    SetStreamState(PW_STREAM_STATE_CONNECTING);
    PostJob(&job);
    return 0;
}

int pw_stream_update_params(struct pw_stream *s, const struct spa_pod **params, uint32_t n_params)
{
    s->num_update_params++;
    if (params && n_params > 0 && params[0]) {
        s->last_update_param_id = SPA_POD_OBJECT_ID(params[0]);
    }
    return 0;
}

void pw_stream_destroy(struct pw_stream *s)
{
    DropJobs(s);
    RemoveBuffers();
    if (s->state != PW_STREAM_STATE_UNCONNECTED) {
        SetStreamState(PW_STREAM_STATE_UNCONNECTED);
    }
    free(s);
    stream = NULL;
}

enum pw_stream_state pw_stream_get_state(struct pw_stream *s, const char **error)
{
    return s->state;
}

struct pw_buffer *pw_stream_dequeue_buffer(struct pw_stream *s)
{
    FakeBuffer *oldest = NULL;
    int i;

    for (i = 0; i < NUM_BUFFERS; i++) {
        FakeBuffer *buffer = &s->buffers[i];
        if (buffer->picture && (!oldest || buffer->picture < oldest->picture)) {
            oldest = buffer;
        }
    }
    if (!oldest) {
        return NULL;
    }
    oldest->picture = 0;
    oldest->dequeued = true;
    return &oldest->buffer;
}

int pw_stream_queue_buffer(struct pw_stream *s, struct pw_buffer *buffer)
{
    ((FakeBuffer *)buffer)->dequeued = false;
    return 0;
}

/* The rest */

const char *pw_get_library_version(void)
{
    return "1.0.5";
}

bool pw_check_library_version(int major, int minor, int micro)
{
    return true;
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

struct pw_loop *pw_main_loop_get_loop(struct pw_main_loop *l)
{
    return NULL;
}

int pw_main_loop_run(struct pw_main_loop *l)
{
    return -1;
}

int pw_main_loop_quit(struct pw_main_loop *l)
{
    return -1;
}

void pw_main_loop_destroy(struct pw_main_loop *l)
{
}

/* What the tests do with the daemon */

/* Lets the thread of the loop do something, and waits until that and everything before it is done. */
static void RunOnLoop(void (*run)(const Job *job), FakeNode *node)
{
    Job job = { run };

    job.node = node;
    job.done = SDL_CreateSemaphore(0);
    PostJob(&job);
    REQUIRE(SDL_WaitSemaphoreTimeout(job.done, 10000));
    SDL_DestroySemaphore(job.done);
}

static void PlugNode(const Job *job)
{
    job->node->plugged = true;
    SendGlobal(job);
}

static void UnplugNode(const Job *job)
{
    struct pw_proxy *proxy, *next;

    job->node->plugged = false;
    if (stream && stream->node == job->node) {
        RemoveBuffers();
        SetStreamState(PW_STREAM_STATE_PAUSED);
        stream->node = NULL;
    }
    for (proxy = proxies; proxy; proxy = next) {
        next = proxy->next;
        if (proxy->node == job->node) {
            RemoveProxy(proxy);
        }
    }
    spa_hook_list_call(&registry->object_listeners, struct pw_registry_events, global_remove, 0, job->node->id);
}

/* The bytes of the pictures aren't pixels that make sense, but every camera has its own. */
static Uint8 GetPictureByte(const FakeNode *node, int i)
{
    return (Uint8)(node->seed + i * 7 + i / 256);
}

static void TakePicture(const Job *job)
{
    int i, j;

    if (!stream || stream->state != PW_STREAM_STATE_STREAMING) {
        return;
    }
    for (i = 0; i < NUM_BUFFERS; i++) {
        FakeBuffer *buffer = &stream->buffers[i];
        if (!buffer->picture && !buffer->dequeued) {
            Uint8 *data = (Uint8 *)buffer->spa_data.data;
            for (j = 0; j < stream->node->image_size; j++) {
                data[j] = GetPictureByte(stream->node, j);
            }
            buffer->chunk.size = (uint32_t)stream->node->image_size;
            buffer->chunk.stride = stream->node->stride;
#if PW_CHECK_VERSION(1, 0, 5)
            buffer->buffer.time = SDL_GetTicksNS();
#endif
            buffer->picture = ++stream->num_pictures;
            spa_hook_list_call(&stream->listeners, struct pw_stream_events, process, 0);
            break;
        }
    }
}

/* Waits for something that other threads do. Usually this takes a few milliseconds. */
#define WAIT_FOR(cond)                                          \
    do {                                                        \
        int wait_i;                                             \
        for (wait_i = 0; wait_i < 1000 && !(cond); wait_i++) {  \
            SDL_PumpEvents();                                   \
            SDL_Delay(5);                                       \
        }                                                       \
    } while (0)

static void SetupNode(FakeNode *node, const char *description, uint32_t format, int w, int h, int stride, int image_size)
{
    static const char * const serials[] = { "1040", "1041", "1042", "1043" };
    const int i = (int)(node - nodes);

    SDL_zerop(node);
    node->id = 40 + i;
    node->serial = serials[i];
    node->name = node->description = description;
    node->format = format;
    node->w = w;
    node->h = h;
    node->stride = stride;
    node->image_size = image_size;
    node->seed = (Uint8)(i * 50);
    node->plugged = true;
}

static void SetupRGB(FakeNode *node, const char *description)
{
    SetupNode(node, description, SPA_VIDEO_FORMAT_RGBx, 32, 24, 32 * 4, 32 * 4 * 24);
}

static void StartCameras(void)
{
    SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "pipewire", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_CAMERA));
}

static SDL_CameraID FindCamera(const char *description)
{
    SDL_CameraID *ids = SDL_GetCameras(NULL);
    SDL_CameraID result = 0;
    int i;

    for (i = 0; ids && ids[i]; i++) {
        const char *name = SDL_GetCameraName(ids[i]);
        if (name && SDL_strcmp(name, description) == 0) {
            result = ids[i];
        }
    }
    SDL_free(ids);
    return result;
}

static SDL_Camera *OpenCamera(const char *description)
{
    SDL_Camera *camera;

    WAIT_FOR(FindCamera(description));
    camera = SDL_OpenCamera(FindCamera(description), NULL);
    REQUIRE(camera != NULL);
    return camera;
}

static SDL_Surface *WaitForPicture(SDL_Camera *camera)
{
    SDL_Surface *frame = NULL;
    int i;

    for (i = 0; !frame && i < 1000; i++) {
        RunOnLoop(TakePicture, NULL);
        SDL_Delay(5);
        frame = SDL_AcquireCameraFrame(camera, NULL);
    }
    REQUIRE(frame != NULL);
    return frame;
}

static int CountCameras(void)
{
    int count = 0;

    SDL_free(SDL_GetCameras(&count));
    return count;
}

/* Returns the number of events of this type for the camera, and removes them from the queue. */
static int TakeCameraEvents(Uint32 type, SDL_CameraID id)
{
    SDL_Event event;
    int count = 0;

    SDL_PumpEvents();
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) > 0) {
        count += (event.cdevice.which == id);
    }
    return count;
}

/* There has to be one such event for both cameras, and no other. */
static void CheckRemovedEvents(SDL_CameraID id1, SDL_CameraID id2)
{
    SDL_Event event;
    int count1 = 0, count2 = 0, count = 0;

    SDL_PumpEvents();
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_CAMERA_DEVICE_REMOVED, SDL_EVENT_CAMERA_DEVICE_REMOVED) > 0) {
        count++;
        count1 += (event.cdevice.which == id1);
        count2 += (event.cdevice.which == id2);
    }
    CHECK_INT(count, 2);
    CHECK_INT(count1, 1);
    CHECK_INT(count2, 1);
}

static bool HasQueuedFrame(SDL_Camera *camera)
{
    bool result;

    SDL_LockMutex(camera->lock);
    result = (camera->filled_output_surfaces.next != NULL);
    SDL_UnlockMutex(camera->lock);
    return result;
}

static bool IsBlank(const SDL_Surface *frame)
{
    int i;

    for (i = 0; i < frame->pitch * frame->h; i++) {
        if (((const Uint8 *)frame->pixels)[i] != 0) {
            return false;
        }
    }
    return true;
}

static bool IsPictureOf(SDL_Surface *frame, const FakeNode *node)
{
    int i;

    for (i = 0; i < node->image_size; i++) {
        if (((const Uint8 *)frame->pixels)[i] != GetPictureByte(node, i)) {
            return false;
        }
    }
    return true;
}

/* The tests */

static void capture(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGBX32, SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_MJPG };
    int i;

    SetupRGB(&nodes[0], "RGB");
    SetupNode(&nodes[1], "NV12", SPA_VIDEO_FORMAT_NV12, 32, 25, 40, 40 * 25 + 40 * 13);
    SetupNode(&nodes[2], "I420", SPA_VIDEO_FORMAT_I420, 32, 24, 32, 32 * 24 * 3 / 2);
    SetupNode(&nodes[3], "MJPG", 0, 32, 24, 0, 777);
    StartCameras();

    for (i = 0; i < SDL_arraysize(nodes); i++) {
        SDL_Camera *camera = OpenCamera(nodes[i].name);
        SDL_Surface *frame = WaitForPicture(camera);

        CHECK_INT(frame->format, formats[i]);
        CHECK_INT(frame->w, nodes[i].w);
        CHECK_INT(frame->h, nodes[i].h);
        CHECK_INT(frame->pitch, nodes[i].stride ? nodes[i].stride : nodes[i].image_size);
        CHECK(IsPictureOf(frame, &nodes[i]));
        SDL_ReleaseCameraFrame(camera, frame);

        /* The camera goes on for longer than there are buffers. */
        frame = WaitForPicture(camera);
        SDL_ReleaseCameraFrame(camera, frame);
        frame = WaitForPicture(camera);
        SDL_ReleaseCameraFrame(camera, frame);
        frame = WaitForPicture(camera);
        SDL_ReleaseCameraFrame(camera, frame);
        frame = WaitForPicture(camera);
        CHECK(IsPictureOf(frame, &nodes[i]));
        SDL_ReleaseCameraFrame(camera, frame);

        SDL_CloseCamera(camera);
    }
    SDL_Quit();
}

static int SDLCALL InitCameraThread(void *data)
{
    *(bool *)data = SDL_InitSubSystem(SDL_INIT_CAMERA);
    return 0;
}

static void daemon_quits_during_init(void)
{
    static bool result = true;
    SDL_Thread *thread;
    int i;

    SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "pipewire", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    connection_lost = true;
    thread = SDL_CreateThread(InitCameraThread, "InitCamera", &result);
    REQUIRE(thread != NULL);
    /* Don't pump events here, that isn't allowed while another thread sets up the cameras. */
    for (i = 0; i < 1000 && SDL_GetThreadState(thread) != SDL_THREAD_COMPLETE; i++) {
        SDL_Delay(5);
    }
    REQUIRE(SDL_GetThreadState(thread) == SDL_THREAD_COMPLETE);
    SDL_WaitThread(thread, NULL);
    CHECK(!result);

    /* It works when the daemon is back. */
    connection_lost = false;
    SetupRGB(&nodes[0], "Webcam");
    StartCameras();
    CHECK_INT(CountCameras(), 1);
    SDL_Quit();
}

static void daemon_quits_while_open(void)
{
    SDL_Camera *camera;
    SDL_CameraID open_id, other_id;
    SDL_Surface *frame = NULL;
    int i;

    SetupRGB(&nodes[0], "Front");
    SetupRGB(&nodes[1], "Back");
    StartCameras();
    other_id = FindCamera("Front");
    CHECK(other_id != 0);
    camera = OpenCamera("Back");
    open_id = SDL_GetCameraID(camera);
    SDL_ReleaseCameraFrame(camera, WaitForPicture(camera));
    while ((frame = SDL_AcquireCameraFrame(camera, NULL)) != NULL) {
        SDL_ReleaseCameraFrame(camera, frame);
    }

    /* There are no events for the cameras then, only this error. */
    RunOnLoop(SendConnectionError, NULL);
    WAIT_FOR(FindCamera("Front") == 0);
    CHECK_INT(FindCamera("Front"), 0);
    for (i = 0; i < 3; i++) {
        WAIT_FOR((frame = SDL_AcquireCameraFrame(camera, NULL)) != NULL);
        REQUIRE(frame != NULL);
        CHECK(IsBlank(frame));
        SDL_ReleaseCameraFrame(camera, frame);
    }
    SDL_CloseCamera(camera);
    CHECK_INT(CountCameras(), 0);
    CheckRemovedEvents(open_id, other_id);
    SDL_Quit();
}

static void failed_connect(void)
{
    SDL_Camera *camera;
    SDL_Surface *frame;

    SetupRGB(&nodes[0], "Webcam");
    StartCameras();
    connect_error = -ENOMEM;
    CHECK(SDL_OpenCamera(FindCamera("Webcam"), NULL) == NULL);
    CHECK_INT(connect_error, 0);

    /* PipeWire still works. */
    RunOnLoop(TakePicture, NULL);
    camera = OpenCamera("Webcam");
    frame = WaitForPicture(camera);
    CHECK(IsPictureOf(frame, &nodes[0]));
    SDL_ReleaseCameraFrame(camera, frame);
    SDL_CloseCamera(camera);
    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&num_properties), 0);
}

static void open_second_camera(void)
{
    SDL_Camera *camera;
    SDL_Surface *frame;

    /* The description is the name for the user, it doesn't identify the camera. */
    SetupRGB(&nodes[0], "Integrated Camera");
    SetupRGB(&nodes[1], "USB Camera");
    nodes[0].name = "v4l2_input.pci-0000_00_14.0-usb-0_1_1.0";
    nodes[1].name = "v4l2_input.pci-0000_00_14.0-usb-0_2_1.0";
    StartCameras();

    camera = OpenCamera("USB Camera");
    frame = WaitForPicture(camera);
    CHECK(IsPictureOf(frame, &nodes[1]));
    SDL_ReleaseCameraFrame(camera, frame);
    SDL_CloseCamera(camera);

    camera = OpenCamera("Integrated Camera");
    frame = WaitForPicture(camera);
    CHECK(IsPictureOf(frame, &nodes[0]));
    SDL_ReleaseCameraFrame(camera, frame);
    SDL_CloseCamera(camera);
    SDL_Quit();
}

static void open_unplugged_camera(void)
{
    SDL_CameraID id;

    SetupRGB(&nodes[0], "Integrated Camera");
    SetupRGB(&nodes[1], "USB Camera");
    StartCameras();
    id = FindCamera("USB Camera");

    /* SDL hasn't handled this yet when the app opens the camera. It mustn't get the other one instead. */
    RunOnLoop(UnplugNode, &nodes[1]);
    CHECK(SDL_OpenCamera(id, NULL) == NULL);
    SDL_Quit();
}

static SDL_Semaphore *restart_started;
static SDL_AtomicInt num_restarts;

static void RestartStream(const Job *job)
{
    SetStreamState(PW_STREAM_STATE_PAUSED);
    SetStreamState(PW_STREAM_STATE_STREAMING);
    SDL_AddAtomicInt(&num_restarts, 1);
}

static void RestartStreamBeforeLock(void)
{
    static int calls;

    /* One of two calls is for a new frame, the other one waits for it. */
    if (calls < 4) {
        Job job = { RestartStream };
        calls++;
        job.started = restart_started;
        PostJob(&job);
        SDL_WaitSemaphore(restart_started);
    }
}

static void stream_restarts(void)
{
    SDL_Camera *camera;
    SDL_CameraID id;
    SDL_Surface *frame;

    SetupRGB(&nodes[0], "Webcam");
    StartCameras();
    camera = OpenCamera("Webcam");
    id = SDL_GetCameraID(camera);
    SDL_ReleaseCameraFrame(camera, WaitForPicture(camera));
    CHECK_INT(TakeCameraEvents(SDL_EVENT_CAMERA_DEVICE_APPROVED, id), 1);

    /* This happens when the session manager suspends the camera or links it again, for example. */
    restart_started = SDL_CreateSemaphore(0);
    before_lock_hook = RestartStreamBeforeLock;
    camera_thread = SDL_GetThreadID(camera->thread);
    WAIT_FOR(SDL_GetAtomicInt(&num_restarts) == 4);
    REQUIRE(SDL_GetAtomicInt(&num_restarts) == 4);

    frame = WaitForPicture(camera);
    CHECK(IsPictureOf(frame, &nodes[0]));
    SDL_ReleaseCameraFrame(camera, frame);
    CHECK_INT(TakeCameraEvents(SDL_EVENT_CAMERA_DEVICE_APPROVED, id), 0);
    SDL_CloseCamera(camera);
    SDL_Quit();
    SDL_DestroySemaphore(restart_started);
}

static void properties_are_freed(void)
{
    SDL_Camera *camera;

    SetupRGB(&nodes[0], "Webcam");
    StartCameras();
    camera = OpenCamera("Webcam");
    SDL_CloseCamera(camera);
    RunOnLoop(UnplugNode, &nodes[0]);
    RunOnLoop(PlugNode, &nodes[0]);
    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&num_properties), 0);
}

static void unplug(void)
{
    SDL_CameraID front, back;

    SetupRGB(&nodes[0], "Front");
    SetupRGB(&nodes[1], "Back");
    StartCameras();
    front = FindCamera("Front");
    back = FindCamera("Back");
    CHECK(front != 0);
    CHECK(back != 0);

    RunOnLoop(UnplugNode, &nodes[0]);
    WAIT_FOR(CountCameras() == 1);
    CHECK_INT(CountCameras(), 1);
    CHECK_INT(FindCamera("Back"), back);
    CHECK_INT(TakeCameraEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED, front), 1);

    /* It has the same ID in PipeWire when it is back. */
    RunOnLoop(PlugNode, &nodes[0]);
    WAIT_FOR(CountCameras() == 2);
    CHECK_INT(CountCameras(), 2);
    CHECK_INT(FindCamera("Back"), back);
    CHECK(FindCamera("Front") != 0);
    CHECK(FindCamera("Front") != front);

    SDL_Quit();
}

static void unplug_before_quit(void)
{
    SetupRGB(&nodes[0], "Webcam");
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    StartCameras();
    CHECK_INT(CountCameras(), 1);

    /* SDL doesn't get to handle this before the cameras are shut down, and there is another camera afterwards. */
    RunOnLoop(UnplugNode, &nodes[0]);
    SDL_QuitSubSystem(SDL_INIT_CAMERA);
    nodes[0].plugged = true;
    StartCameras();
    SDL_PumpEvents();
    CHECK_INT(CountCameras(), 1);

    SDL_Quit();
}

static void unplug_while_open(void)
{
    SDL_Camera *camera;
    SDL_CameraID id;
    SDL_Surface *held, *frame = NULL;
    int i;

    SetupRGB(&nodes[0], "Webcam");
    StartCameras();
    camera = OpenCamera("Webcam");
    id = SDL_GetCameraID(camera);

    /* The app keeps one frame, and SDL has another one. */
    held = WaitForPicture(camera);
    RunOnLoop(TakePicture, NULL);
    WAIT_FOR(HasQueuedFrame(camera));
    CHECK(HasQueuedFrame(camera));

    RunOnLoop(UnplugNode, &nodes[0]);
    CHECK(IsPictureOf(held, &nodes[0]));
    WAIT_FOR(SDL_HasEvent(SDL_EVENT_CAMERA_DEVICE_REMOVED));
    CHECK_INT(TakeCameraEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED, id), 1);

    WAIT_FOR((frame = SDL_AcquireCameraFrame(camera, NULL)) != NULL);
    REQUIRE(frame != NULL);
    CHECK(IsPictureOf(frame, &nodes[0]));
    SDL_ReleaseCameraFrame(camera, frame);

    for (i = 0; i < 3; i++) {
        WAIT_FOR((frame = SDL_AcquireCameraFrame(camera, NULL)) != NULL);
        REQUIRE(frame != NULL);
        CHECK(IsBlank(frame));
        SDL_ReleaseCameraFrame(camera, frame);
    }
    CHECK(IsPictureOf(held, &nodes[0]));
    SDL_ReleaseCameraFrame(camera, held);

    SDL_CloseCamera(camera);
    CHECK_INT(CountCameras(), 0);
    SDL_Quit();
}

static void SendStreamFormatParamChanged(const Job *job)
{
    Uint8 buffer[256];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    struct spa_video_info_raw info;
    struct spa_pod *param;

    SDL_zero(info);
    info.format = stream->node->format;
    info.size.width = (uint32_t)stream->node->w;
    info.size.height = (uint32_t)stream->node->h;
    info.framerate.num = 30;
    info.framerate.denom = 1;
    param = spa_format_video_raw_build(&b, SPA_PARAM_Format, &info);
    spa_hook_list_call(&stream->listeners, struct pw_stream_events, param_changed, 0, SPA_PARAM_Format, param);
}

static void param_changed_updates_buffers(void)
{
    SDL_Camera *camera;
    const Job job = { SendStreamFormatParamChanged, NULL };

    SetupRGB(&nodes[0], "Webcam");
    StartCameras();
    camera = OpenCamera("Webcam");
    REQUIRE(stream != NULL);
    RunOnLoop(job.run, NULL);
    CHECK(stream->num_update_params >= 1);
    CHECK_INT((int)stream->last_update_param_id, SPA_PARAM_Buffers);
    SDL_CloseCamera(camera);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "capture", capture },
    { "daemon_quits_during_init", daemon_quits_during_init },
    { "daemon_quits_while_open", daemon_quits_while_open },
    { "failed_connect", failed_connect },
    { "open_second_camera", open_second_camera },
    { "open_unplugged_camera", open_unplugged_camera },
    { "param_changed_updates_buffers", param_changed_updates_buffers },
    { "properties_are_freed", properties_are_freed },
    { "stream_restarts", stream_restarts },
    { "unplug", unplug },
    { "unplug_before_quit", unplug_before_quit },
    { "unplug_while_open", unplug_while_open },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
