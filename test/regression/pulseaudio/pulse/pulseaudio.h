/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A stand-in for <pulse/pulseaudio.h> with only what SDL_pulseaudio.c uses, see fakepulse.c */

#ifndef fake_pulseaudio_h_
#define fake_pulseaudio_h_

#include <stddef.h>
#include <stdint.h>

#define PA_PROTOCOL_VERSION 35
#define PA_INVALID_INDEX ((uint32_t)-1)
#define PA_CHANNELS_MAX 32U
#define PA_PROP_APPLICATION_ICON_NAME "application.icon_name"

typedef struct pa_threaded_mainloop pa_threaded_mainloop;
typedef struct pa_mainloop_api pa_mainloop_api;
typedef struct pa_defer_event pa_defer_event;
typedef struct pa_context pa_context;
typedef struct pa_stream pa_stream;
typedef struct pa_operation pa_operation;
typedef struct pa_proplist pa_proplist;
typedef struct pa_spawn_api pa_spawn_api;
typedef struct pa_cvolume pa_cvolume;

typedef enum pa_sample_format
{
    PA_SAMPLE_U8,
    PA_SAMPLE_ALAW,
    PA_SAMPLE_ULAW,
    PA_SAMPLE_S16LE,
    PA_SAMPLE_S16BE,
    PA_SAMPLE_FLOAT32LE,
    PA_SAMPLE_FLOAT32BE,
    PA_SAMPLE_S32LE,
    PA_SAMPLE_S32BE,
    PA_SAMPLE_INVALID = -1
} pa_sample_format_t;

typedef struct pa_sample_spec
{
    pa_sample_format_t format;
    uint32_t rate;
    uint8_t channels;
} pa_sample_spec;

typedef enum pa_channel_position
{
    PA_CHANNEL_POSITION_INVALID = -1,
    PA_CHANNEL_POSITION_MONO = 0,
    PA_CHANNEL_POSITION_FRONT_LEFT,
    PA_CHANNEL_POSITION_FRONT_RIGHT,
    PA_CHANNEL_POSITION_FRONT_CENTER,
    PA_CHANNEL_POSITION_REAR_CENTER,
    PA_CHANNEL_POSITION_REAR_LEFT,
    PA_CHANNEL_POSITION_REAR_RIGHT,
    PA_CHANNEL_POSITION_LFE,
    PA_CHANNEL_POSITION_FRONT_LEFT_OF_CENTER,
    PA_CHANNEL_POSITION_FRONT_RIGHT_OF_CENTER,
    PA_CHANNEL_POSITION_SIDE_LEFT,
    PA_CHANNEL_POSITION_SIDE_RIGHT
} pa_channel_position_t;

typedef struct pa_channel_map
{
    uint8_t channels;
    pa_channel_position_t map[PA_CHANNELS_MAX];
} pa_channel_map;

typedef int pa_channel_map_def_t;

typedef enum pa_operation_state
{
    PA_OPERATION_RUNNING,
    PA_OPERATION_DONE,
    PA_OPERATION_CANCELLED
} pa_operation_state_t;

typedef enum pa_context_state
{
    PA_CONTEXT_UNCONNECTED,
    PA_CONTEXT_CONNECTING,
    PA_CONTEXT_AUTHORIZING,
    PA_CONTEXT_SETTING_NAME,
    PA_CONTEXT_READY,
    PA_CONTEXT_FAILED,
    PA_CONTEXT_TERMINATED
} pa_context_state_t;

#define PA_CONTEXT_IS_GOOD(x) ((x) >= PA_CONTEXT_CONNECTING && (x) <= PA_CONTEXT_READY)

typedef enum pa_stream_state
{
    PA_STREAM_UNCONNECTED,
    PA_STREAM_CREATING,
    PA_STREAM_READY,
    PA_STREAM_FAILED,
    PA_STREAM_TERMINATED
} pa_stream_state_t;

#define PA_STREAM_IS_GOOD(x) ((x) == PA_STREAM_CREATING || (x) == PA_STREAM_READY)

typedef int pa_context_flags_t;
typedef int pa_stream_flags_t;
#define PA_STREAM_ADJUST_LATENCY 0x2000

typedef int pa_seek_mode_t;
#define PA_SEEK_RELATIVE 0

typedef int pa_subscription_mask_t;
#define PA_SUBSCRIPTION_MASK_SINK   0x0001
#define PA_SUBSCRIPTION_MASK_SOURCE 0x0002
#define PA_SUBSCRIPTION_MASK_SERVER 0x0080

typedef int pa_subscription_event_type_t;
#define PA_SUBSCRIPTION_EVENT_SINK          0x0000
#define PA_SUBSCRIPTION_EVENT_SOURCE        0x0001
#define PA_SUBSCRIPTION_EVENT_SERVER        0x0007
#define PA_SUBSCRIPTION_EVENT_FACILITY_MASK 0x000F
#define PA_SUBSCRIPTION_EVENT_NEW           0x0000
#define PA_SUBSCRIPTION_EVENT_CHANGE        0x0010
#define PA_SUBSCRIPTION_EVENT_REMOVE        0x0020
#define PA_SUBSCRIPTION_EVENT_TYPE_MASK     0x0030

typedef struct pa_buffer_attr
{
    uint32_t maxlength;
    uint32_t tlength;
    uint32_t prebuf;
    uint32_t minreq;
    uint32_t fragsize;
} pa_buffer_attr;

typedef struct pa_sink_info
{
    const char *name;
    uint32_t index;
    const char *description;
    pa_sample_spec sample_spec;
    pa_proplist *proplist;
} pa_sink_info;

typedef struct pa_source_info
{
    const char *name;
    uint32_t index;
    const char *description;
    pa_sample_spec sample_spec;
    uint32_t monitor_of_sink;
    pa_proplist *proplist;
} pa_source_info;

typedef struct pa_server_info
{
    const char *default_sink_name;
    const char *default_source_name;
} pa_server_info;

typedef void (*pa_operation_notify_cb_t)(pa_operation *o, void *userdata);
typedef void (*pa_context_notify_cb_t)(pa_context *c, void *userdata);
typedef void (*pa_context_success_cb_t)(pa_context *c, int success, void *userdata);
typedef void (*pa_context_subscribe_cb_t)(pa_context *c, pa_subscription_event_type_t t, uint32_t idx, void *userdata);
typedef void (*pa_sink_info_cb_t)(pa_context *c, const pa_sink_info *i, int eol, void *userdata);
typedef void (*pa_source_info_cb_t)(pa_context *c, const pa_source_info *i, int eol, void *userdata);
typedef void (*pa_server_info_cb_t)(pa_context *c, const pa_server_info *i, void *userdata);
typedef void (*pa_stream_notify_cb_t)(pa_stream *s, void *userdata);
typedef void (*pa_stream_request_cb_t)(pa_stream *s, size_t nbytes, void *userdata);
typedef void (*pa_stream_success_cb_t)(pa_stream *s, int success, void *userdata);
typedef void (*pa_free_cb_t)(void *p);
typedef void (*pa_defer_event_cb_t)(pa_mainloop_api *a, pa_defer_event *e, void *userdata);

struct pa_mainloop_api
{
    pa_defer_event *(*defer_new)(pa_mainloop_api *a, pa_defer_event_cb_t cb, void *userdata);
    void (*defer_free)(pa_defer_event *e);
};

extern const char *pa_get_library_version(void);
extern pa_channel_map *pa_channel_map_init_auto(pa_channel_map *m, unsigned channels, pa_channel_map_def_t def);
extern const char *pa_strerror(int error);

extern pa_proplist *pa_proplist_new(void);
extern void pa_proplist_free(pa_proplist *p);
extern int pa_proplist_sets(pa_proplist *p, const char *key, const char *value);
extern const char *pa_proplist_gets(const pa_proplist *p, const char *key);

extern pa_threaded_mainloop *pa_threaded_mainloop_new(void);
extern void pa_threaded_mainloop_set_name(pa_threaded_mainloop *m, const char *name);
extern pa_mainloop_api *pa_threaded_mainloop_get_api(pa_threaded_mainloop *m);
extern int pa_threaded_mainloop_start(pa_threaded_mainloop *m);
extern void pa_threaded_mainloop_stop(pa_threaded_mainloop *m);
extern void pa_threaded_mainloop_lock(pa_threaded_mainloop *m);
extern void pa_threaded_mainloop_unlock(pa_threaded_mainloop *m);
extern void pa_threaded_mainloop_wait(pa_threaded_mainloop *m);
extern void pa_threaded_mainloop_signal(pa_threaded_mainloop *m, int wait_for_accept);
extern int pa_threaded_mainloop_in_thread(pa_threaded_mainloop *m);
extern void pa_threaded_mainloop_free(pa_threaded_mainloop *m);

extern pa_operation_state_t pa_operation_get_state(const pa_operation *o);
extern void pa_operation_set_state_callback(pa_operation *o, pa_operation_notify_cb_t cb, void *userdata);
extern void pa_operation_cancel(pa_operation *o);
extern void pa_operation_unref(pa_operation *o);

extern pa_context *pa_context_new_with_proplist(pa_mainloop_api *api, const char *name, const pa_proplist *p);
extern void pa_context_set_state_callback(pa_context *c, pa_context_notify_cb_t cb, void *userdata);
extern int pa_context_connect(pa_context *c, const char *server, pa_context_flags_t flags, const pa_spawn_api *api);
extern void pa_context_disconnect(pa_context *c);
extern void pa_context_unref(pa_context *c);
extern pa_context_state_t pa_context_get_state(const pa_context *c);
extern pa_operation *pa_context_get_sink_info_list(pa_context *c, pa_sink_info_cb_t cb, void *userdata);
extern pa_operation *pa_context_get_source_info_list(pa_context *c, pa_source_info_cb_t cb, void *userdata);
extern pa_operation *pa_context_get_sink_info_by_index(pa_context *c, uint32_t idx, pa_sink_info_cb_t cb, void *userdata);
extern pa_operation *pa_context_get_source_info_by_index(pa_context *c, uint32_t idx, pa_source_info_cb_t cb, void *userdata);
extern pa_operation *pa_context_get_server_info(pa_context *c, pa_server_info_cb_t cb, void *userdata);
extern pa_operation *pa_context_subscribe(pa_context *c, pa_subscription_mask_t m, pa_context_success_cb_t cb, void *userdata);
extern void pa_context_set_subscribe_callback(pa_context *c, pa_context_subscribe_cb_t cb, void *userdata);

extern pa_stream *pa_stream_new(pa_context *c, const char *name, const pa_sample_spec *ss, const pa_channel_map *map);
extern void pa_stream_unref(pa_stream *s);
extern pa_stream_state_t pa_stream_get_state(const pa_stream *s);
extern void pa_stream_set_state_callback(pa_stream *s, pa_stream_notify_cb_t cb, void *userdata);
extern void pa_stream_set_write_callback(pa_stream *s, pa_stream_request_cb_t cb, void *userdata);
extern void pa_stream_set_read_callback(pa_stream *s, pa_stream_request_cb_t cb, void *userdata);
extern int pa_stream_connect_playback(pa_stream *s, const char *dev, const pa_buffer_attr *attr, pa_stream_flags_t flags, const pa_cvolume *volume, pa_stream *sync_stream);
extern int pa_stream_connect_record(pa_stream *s, const char *dev, const pa_buffer_attr *attr, pa_stream_flags_t flags);
extern int pa_stream_disconnect(pa_stream *s);
extern const pa_buffer_attr *pa_stream_get_buffer_attr(pa_stream *s);
extern size_t pa_stream_writable_size(const pa_stream *s);
extern size_t pa_stream_readable_size(const pa_stream *s);
extern int pa_stream_begin_write(pa_stream *s, void **data, size_t *nbytes);
extern int pa_stream_write(pa_stream *s, const void *data, size_t nbytes, pa_free_cb_t free_cb, int64_t offset, pa_seek_mode_t seek);
extern int pa_stream_peek(pa_stream *s, const void **data, size_t *nbytes);
extern int pa_stream_drop(pa_stream *s);
extern pa_operation *pa_stream_drain(pa_stream *s, pa_stream_success_cb_t cb, void *userdata);
extern pa_operation *pa_stream_flush(pa_stream *s, pa_stream_success_cb_t cb, void *userdata);

#endif /* fake_pulseaudio_h_ */
