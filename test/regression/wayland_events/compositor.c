/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "SDL_internal.h"

#include "compositor.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* Compiled into SDL from the same files that it uses itself */
extern const struct wl_interface wl_compositor_interface;
extern const struct wl_interface wl_subcompositor_interface;
extern const struct wl_interface wl_output_interface;
extern const struct wl_interface wl_seat_interface;
extern const struct wl_interface xdg_wm_base_interface;
extern const struct wl_interface zxdg_decoration_manager_v1_interface;

#define WL_BUFFER_RELEASE_EVENT 0

struct CompositorGlobal
{
    struct wl_global *global;
    const struct wl_interface *interface;
    const char *name;
    uint32_t capabilities;          /* For seats */
    int x, y, width, height, scale; /* For outputs */
    CompositorGlobal *next;
};

typedef struct Surface
{
    struct wl_resource *xdg_surface;
    struct wl_resource *xdg_toplevel;
    struct wl_resource *pending_buffer;
    bool configured;
} Surface;

/* The user data of every resource, except for those that belong to libwayland */
typedef struct Object
{
    struct wl_resource *resource;
    const struct wl_interface *interface;
    const CompositorGlobal *global; /* The global that this is */
    Surface *surface;               /* The surface that this is, or belongs to */
    bool committed;                 /* For the frame callbacks of a surface */
    struct Object *next;
} Object;

static struct wl_display *display;
static struct wl_client *client;
static struct wl_listener client_destroyed;
static CompositorGlobal *globals;
static CompositorGlobal *first_output;
static Object *objects;
static RequestHook request_hook;
static bool skip_fullscreen_configure;
static bool no_constraints;
static uint32_t last_serial;
static int icc_fd = -1;
static uint32_t icc_size;
static bool frames_held;
static pthread_mutex_t mutex;
static pthread_t thread;
static bool stopping;

static void Fail(const char *problem, const char *subject)
{
    printf("compositor: %s: %s\n", problem, subject);
    fflush(stdout);
    _exit(1);
}

void LockCompositor(void)
{
    pthread_mutex_lock(&mutex);
}

void UnlockCompositor(void)
{
    wl_display_flush_clients(display);
    pthread_mutex_unlock(&mutex);
}

uint32_t NextSerial(void)
{
    return ++last_serial;
}

uint32_t CompositorTime(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)((uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

void SkipNextFullscreenConfigure(void)
{
    skip_fullscreen_configure = true;
}

void SetRequestHook(RequestHook hook)
{
    request_hook = hook;
}

void SetICCProfile(int fd, uint32_t size)
{
    icc_fd = fd;
    icc_size = size;
}

void SetPointerConstraints(bool enabled)
{
    no_constraints = !enabled;
}

static Object *LookUp(const char *interface, int index)
{
    for (Object *object = objects; object; object = object->next) {
        if (strcmp(object->interface->name, interface) == 0 && index-- == 0) {
            return object;
        }
    }
    return NULL;
}

struct wl_resource *FindObject(const char *interface, int index)
{
    Object *object = LookUp(interface, index);
    if (!object) {
        Fail("the client has no such object", interface);
    }
    return object->resource;
}

int CountObjects(const char *interface)
{
    int count = 0;
    while (LookUp(interface, count)) {
        ++count;
    }
    return count;
}

struct wl_resource *FindObjectByID(uint32_t id)
{
    struct wl_resource *resource = client ? wl_client_get_object(client, id) : NULL;
    if (!resource) {
        Fail("the client has no such object", "by ID");
    }
    return resource;
}

void SendEvent(struct wl_resource *resource, const char *event, ...)
{
    const struct wl_interface *interface = ((Object *)wl_resource_get_user_data(resource))->interface;
    const struct wl_message *message = interface->events;
    const struct wl_message *end = message + interface->event_count;
    union wl_argument args[20];
    int count = 0;
    va_list ap;

    while (message != end && strcmp(message->name, event) != 0) {
        ++message;
    }
    if (message == end) {
        Fail("no such event", event);
    }
    if (atoi(message->signature) > wl_resource_get_version(resource)) {
        return;
    }

    va_start(ap, event);
    for (const char *type = message->signature; *type; ++type) {
        switch (*type) {
        case 'i':
        case 'h':
            args[count++].i = va_arg(ap, int32_t);
            break;
        case 'u':
            args[count++].u = va_arg(ap, uint32_t);
            break;
        case 'f':
            args[count++].f = wl_fixed_from_double(va_arg(ap, double));
            break;
        case 's':
            args[count++].s = va_arg(ap, const char *);
            break;
        case 'o':
        case 'n':
            args[count++].o = (struct wl_object *)va_arg(ap, struct wl_resource *);
            break;
        case 'a':
            args[count++].a = va_arg(ap, struct wl_array *);
            break;
        default: /* The version and the marks for optional arguments */
            break;
        }
    }
    va_end(ap);

    wl_resource_post_event_array(resource, (uint32_t)(message - interface->events), args);
}

static void HandleObjectDestroyed(struct wl_resource *resource)
{
    Object *object = wl_resource_get_user_data(resource);
    Object **link = &objects;

    while (*link != object) {
        link = &(*link)->next;
    }
    *link = object->next;

    if (object->surface) {
        Surface *surface = object->surface;
        if (surface->xdg_surface == resource) {
            surface->xdg_surface = NULL;
        } else if (surface->xdg_toplevel == resource) {
            surface->xdg_toplevel = NULL;
        } else if (strcmp(object->interface->name, "wl_surface") == 0) {
            for (Object *other = objects; other; other = other->next) {
                if (other->surface == surface) {
                    other->surface = NULL;
                }
            }
            free(surface);
        }
    }
    free(object);
}

static int HandleRequest(const void *implementation, void *target, uint32_t opcode, const struct wl_message *message, union wl_argument *args);

static Object *CreateObject(const struct wl_interface *interface, int version, uint32_t id, Surface *surface)
{
    Object *object = calloc(1, sizeof(*object));
    Object **link = &objects;

    object->resource = wl_resource_create(client, interface, version, id);
    object->interface = interface;
    object->surface = surface;
    wl_resource_set_dispatcher(object->resource, HandleRequest, NULL, object, HandleObjectDestroyed);

    while (*link) {
        link = &(*link)->next;
    }
    *link = object;
    return object;
}

struct wl_resource *CreateServerObject(const struct wl_interface *interface, int version)
{
    return CreateObject(interface, version, 0, NULL)->resource;
}

static void ConfigureToplevel(Surface *surface, int32_t width, int32_t height, bool fullscreen)
{
    struct wl_array states;

    wl_array_init(&states);
    *(uint32_t *)wl_array_add(&states, sizeof(uint32_t)) = 4; /* activated */
    if (fullscreen) {
        *(uint32_t *)wl_array_add(&states, sizeof(uint32_t)) = 2;
    }
    SendEvent(surface->xdg_toplevel, "configure", width, height, &states);
    SendEvent(surface->xdg_surface, "configure", NextSerial());
    wl_array_release(&states);
    surface->configured = true;
}

static void HandleSurfaceRequest(Surface *surface, const char *request, const union wl_argument *args)
{
    if (strcmp(request, "attach") == 0) {
        surface->pending_buffer = (struct wl_resource *)args[0].o;
    } else if (strcmp(request, "commit") == 0) {
        for (Object *object = objects; object; object = object->next) {
            if (object->surface == surface && strcmp(object->interface->name, "wl_callback") == 0) {
                object->committed = true;
            }
        }
        if (surface->pending_buffer) {
            /* Nothing is drawn, so the buffer isn't needed any more */
            wl_resource_post_event(surface->pending_buffer, WL_BUFFER_RELEASE_EVENT);
            surface->pending_buffer = NULL;
        }
        if (surface->xdg_toplevel && !surface->configured) {
            ConfigureToplevel(surface, 0, 0, false);
        }
    }
}

/* The output in the arguments of a request. The client can leave it out if the compositor may choose one. */
static const CompositorGlobal *GetOutput(const union wl_argument *arg)
{
    if (!arg->o) {
        return first_output;
    }
    return ((Object *)wl_resource_get_user_data((struct wl_resource *)arg->o))->global;
}

static int HandleRequest(const void *implementation, void *target, uint32_t opcode, const struct wl_message *message, union wl_argument *args)
{
    struct wl_resource *resource = target;
    Object *object = wl_resource_get_user_data(resource);
    const char *interface = object->interface->name;
    const char *request = message->name;
    Surface *surface = object->surface;
    Object *created = NULL;
    const CompositorGlobal *output;
    int fd = -1;
    int i = 0;

    if (request_hook) {
        request_hook(resource, interface, request, args);
    }

    if (strcmp(request, "create_surface") == 0) {
        surface = calloc(1, sizeof(*surface));
    }
    for (const char *type = message->signature; *type; ++type) {
        switch (*type) {
        case 'i':
        case 'u':
        case 'f':
        case 's':
        case 'a':
            ++i;
            break;
        case 'o':
            if (args[i].o && message->types[i] && strcmp(message->types[i]->name, "wl_surface") == 0) {
                surface = ((Object *)wl_resource_get_user_data((struct wl_resource *)args[i].o))->surface;
            }
            ++i;
            break;
        case 'n':
            created = CreateObject(message->types[i], wl_resource_get_version(resource), args[i].n, NULL);
            ++i;
            break;
        case 'h':
            fd = args[i++].h;
            break;
        default:
            break;
        }
    }
    if (created) {
        created->surface = surface;
    }

    if (strcmp(interface, "wl_surface") == 0) {
        HandleSurfaceRequest(surface, request, args);
    } else if (strcmp(request, "get_xdg_surface") == 0) {
        surface->xdg_surface = created->resource;
        surface->configured = false;
    } else if (strcmp(request, "get_toplevel") == 0) {
        surface->xdg_toplevel = created->resource;
    } else if (strcmp(request, "get_toplevel_decoration") == 0) {
        SendEvent(created->resource, "configure", 2u); /* The compositor draws them */
    } else if (skip_fullscreen_configure && (strcmp(request, "set_fullscreen") == 0 || strcmp(request, "unset_fullscreen") == 0)) {
        skip_fullscreen_configure = false;
    } else if (strcmp(request, "set_fullscreen") == 0) {
        output = GetOutput(&args[0]);
        ConfigureToplevel(surface, output->width / output->scale, output->height / output->scale, true);
    } else if (strcmp(request, "unset_fullscreen") == 0) {
        ConfigureToplevel(surface, 0, 0, false);
    } else if (strcmp(request, "get_xdg_output") == 0) {
        output = GetOutput(&args[1]);
        SendEvent(created->resource, "logical_position", output->x, output->y);
        SendEvent(created->resource, "logical_size", output->width / output->scale, output->height / output->scale);
        SendEvent((struct wl_resource *)args[1].o, "done");
    } else if (strcmp(request, "get_image_description") == 0 || strcmp(request, "get_preferred") == 0) {
        SendEvent(created->resource, "ready", 1u);
    } else if (strcmp(request, "get_information") == 0) {
        if (icc_fd >= 0) {
            SendEvent(created->resource, "icc_file", icc_fd, icc_size);
        }
        SendEvent(created->resource, "done");
        wl_resource_destroy(created->resource);
    } else if (no_constraints) {
        /* The rest of the requests is about constraints */
    } else if (strcmp(request, "lock_pointer") == 0) {
        SendEvent(created->resource, "locked");
    } else if (strcmp(request, "confine_pointer") == 0) {
        SendEvent(created->resource, "confined");
    }

    if (fd >= 0) {
        close(fd);
    }
    if (strcmp(request, "destroy") == 0 || strcmp(request, "release") == 0) {
        wl_resource_destroy(resource);
    }
    return 0;
}

static void BindGlobal(struct wl_client *binding_client, void *data, uint32_t version, uint32_t id)
{
    const CompositorGlobal *global = data;
    Object *object = CreateObject(global->interface, (int)version, id, NULL);
    struct wl_resource *resource = object->resource;

    object->global = global;
    if (global->interface == &wl_seat_interface) {
        SendEvent(resource, "capabilities", global->capabilities);
        SendEvent(resource, "name", global->name);
    } else if (global->interface == &wl_output_interface) {
        SendEvent(resource, "geometry", global->x, global->y, 600, 340, 0, "SDL", "test output", 0);
        SendEvent(resource, "mode", 3u, global->width, global->height, 60000);
        SendEvent(resource, "scale", global->scale);
        SendEvent(resource, "name", global->name);
        SendEvent(resource, "done");
    }
}

static CompositorGlobal *CreateGlobal(const struct wl_interface *interface, int version, const char *name, uint32_t capabilities)
{
    CompositorGlobal *global = calloc(1, sizeof(*global));

    global->interface = interface;
    global->name = name;
    global->capabilities = capabilities;
    global->global = wl_global_create(display, interface, version, global, BindGlobal);
    global->next = globals;
    globals = global;
    return global;
}

CompositorGlobal *AddGlobal(const struct wl_interface *interface, int version)
{
    return CreateGlobal(interface, version, NULL, 0);
}

CompositorGlobal *AddSeat(const char *name, uint32_t capabilities, int version)
{
    return CreateGlobal(&wl_seat_interface, version, name, capabilities);
}

CompositorGlobal *AddOutput(const char *name, int x, int y, int width, int height, int scale)
{
    CompositorGlobal *global = CreateGlobal(&wl_output_interface, 4, name, 0);

    global->x = x;
    global->y = y;
    global->width = width;
    global->height = height;
    global->scale = scale;
    return global;
}

void RemoveGlobal(CompositorGlobal *global)
{
    wl_global_remove(global->global);
}

static void FinishFrames(void)
{
    Object *object = objects;

    while (object) {
        Object *next = object->next;
        if (object->committed) {
            SendEvent(object->resource, "done", CompositorTime());
            wl_resource_destroy(object->resource);
        }
        object = next;
    }
}

void HoldFrames(bool hold)
{
    frames_held = hold;
    if (!hold) {
        FinishFrames();
    }
}

static void *RunCompositor(void *unused)
{
    struct wl_event_loop *loop = wl_display_get_event_loop(display);
    struct pollfd fd = { wl_event_loop_get_fd(loop), POLLIN, 0 };
    uint32_t last_frame = 0;
    bool done = false;

    while (!done) {
        poll(&fd, 1, 5);

        LockCompositor();
        wl_event_loop_dispatch(loop, 0);
        if (!frames_held && CompositorTime() - last_frame >= 10) {
            last_frame = CompositorTime();
            FinishFrames();
        }
        done = stopping;
        UnlockCompositor();
    }
    return NULL;
}

void StartCompositor(void)
{
    pthread_mutexattr_t attr;

    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&mutex, &attr);
    pthread_mutexattr_destroy(&attr);

    display = wl_display_create();
    if (!display) {
        Fail("can't start", "wl_display_create()");
    }
    wl_display_init_shm(display);
    AddGlobal(&wl_compositor_interface, 5);
    AddGlobal(&wl_subcompositor_interface, 1);
    first_output = AddOutput("TEST-1", 0, 0, OUTPUT_WIDTH, OUTPUT_HEIGHT, 1);
    AddGlobal(&xdg_wm_base_interface, 5);
    AddGlobal(&zxdg_decoration_manager_v1_interface, 1);

    stopping = false;
    if (pthread_create(&thread, NULL, RunCompositor, NULL) != 0) {
        Fail("can't start", "pthread_create()");
    }
}

static void HandleClientDestroyed(struct wl_listener *listener, void *data)
{
    client = NULL;
}

void ConnectToCompositor(void)
{
    int fds[2];
    char value[16];

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        Fail("can't connect", strerror(errno));
    }

    LockCompositor();
    client = wl_client_create(display, fds[0]);
    if (!client) {
        Fail("can't connect", "wl_client_create()");
    }
    client_destroyed.notify = HandleClientDestroyed;
    wl_client_add_destroy_listener(client, &client_destroyed);
    UnlockCompositor();

    snprintf(value, sizeof(value), "%d", fds[1]);
    setenv("WAYLAND_SOCKET", value, 1);
}

void DisconnectClient(void)
{
    /* The event loop destroys the client. That isn't possible here, because this can be called for one of its requests. */
    wl_display_flush_clients(display);
    shutdown(wl_client_get_fd(client), SHUT_RDWR);
}

void StopCompositor(void)
{
    LockCompositor();
    stopping = true;
    UnlockCompositor();
    pthread_join(thread, NULL);

    wl_display_destroy_clients(display);
    wl_display_destroy(display);
    while (globals) {
        CompositorGlobal *next = globals->next;
        free(globals);
        globals = next;
    }
    display = NULL;
    request_hook = NULL;
    skip_fullscreen_configure = false;
    pthread_mutex_destroy(&mutex);
}
