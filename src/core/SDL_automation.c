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
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "SDL_internal.h"
#include "SDL_automation_c.h"

#ifndef SDL_SZ_AUTOMATION_BRIDGE

/* ========================================================================= */
/* Compile-Out Stubs (Default Release Build: -DSDL_SZ_AUTOMATION_BRIDGE=OFF) */
/* ========================================================================= */

static bool automation_disabled_error(void)
{
    return SDL_SetError("SDL-SZ Automation Bridge is disabled at compile time (-DSDL_SZ_AUTOMATION_BRIDGE=OFF)");
}

void SDL_InitAutomationFromHints(void)
{
}

void SDL_QuitAutomation(void)
{
}

bool SDL_AutomationIsCompiledIn(void)
{
    return false;
}

bool SDL_StartAutomationBridge(const SDL_AutomationBridgeConfig *config)
{
    (void)config;
    return automation_disabled_error();
}

void SDL_StopAutomationBridge(void)
{
}

bool SDL_AutomationIsActive(void)
{
    return false;
}

bool SDL_GetAutomationEndpoint(char *buf, size_t maxlen)
{
    (void)buf;
    (void)maxlen;
    return automation_disabled_error();
}

bool SDL_GetAutomationToken(char *buf, size_t maxlen)
{
    (void)buf;
    (void)maxlen;
    return automation_disabled_error();
}

bool SDL_RegisterAutomationState(const char *namespace_name, SDL_PropertiesID props)
{
    (void)namespace_name;
    (void)props;
    return automation_disabled_error();
}

bool SDL_RegisterAutomationRenderer(SDL_Renderer *renderer)
{
    (void)renderer;
    return automation_disabled_error();
}

bool SDL_RegisterAutomationSurface(SDL_Surface *surface)
{
    (void)surface;
    return automation_disabled_error();
}

bool SDL_RegisterAutomationCaptureCallback(SDL_AutomationCaptureCallback callback, void *userdata)
{
    (void)callback;
    (void)userdata;
    return automation_disabled_error();
}

int SDL_PumpAutomationRequests(void)
{
    return 0;
}

bool SDL_ExecuteAutomationCommand(const char *auth_token, const char *request_json, char **response_json_out)
{
    (void)auth_token;
    (void)request_json;
    if (response_json_out) {
        *response_json_out = NULL;
    }
    return automation_disabled_error();
}

#else /* SDL_SZ_AUTOMATION_BRIDGE */

/* ========================================================================= */
/* Full Local-Only Automation & AI-Agent IPC Bridge                          */
/* ========================================================================= */

#include "../events/SDL_latency_c.h"
#include "../audio/SDL_audiodsp_c.h"
#include "../video/SDL_surface_c.h"

#ifdef SDL_PLATFORM_WINDOWS
#include "windows/SDL_windows.h"
#ifndef PIPE_REJECT_REMOTE_CLIENTS
#define PIPE_REJECT_REMOTE_CLIENTS 0x00000008
#endif
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#define AUTOMATION_MAX_LINE_BYTES       (256u * 1024u)
#define AUTOMATION_DEFAULT_MAX_FRAME    (32u * 1024u * 1024u)
#define AUTOMATION_MAX_STATE_NAMESPACES 32
#define AUTOMATION_MAX_ENDPOINT         256
#define AUTOMATION_MAX_TOKEN            128
#define AUTOMATION_MAIN_TIMEOUT_MS      2000

SDL_AtomicInt SDL_sz_automation_pending_requests = { 0 };

typedef struct AutomationStateSlot
{
    bool used;
    char name[64];
    SDL_PropertiesID props;
} AutomationStateSlot;

typedef enum AutomationMainReqKind
{
    AUTO_REQ_NONE = 0,
    AUTO_REQ_INTROSPECT = 1,
    AUTO_REQ_CAPTURE_FRAME = 2
} AutomationMainReqKind;

typedef struct AutomationBridgeState
{
    SDL_Mutex *lock;
    SDL_Mutex *req_lock;
    SDL_Condition *req_cond;
    SDL_Thread *ipc_thread;
    SDL_AtomicInt active;
    SDL_AtomicInt stop_requested;

    char endpoint[AUTOMATION_MAX_ENDPOINT];
    char token[AUTOMATION_MAX_TOKEN];
    Uint32 max_frame_bytes;

    SDL_Renderer *capture_renderer;
    SDL_Surface *capture_surface;
    SDL_AutomationCaptureCallback capture_callback;
    void *capture_userdata;

    AutomationStateSlot states[AUTOMATION_MAX_STATE_NAMESPACES];

    /* Main-thread marshaling slot */
    bool req_in_flight;
    bool req_executing;
    bool req_done;
    Uint64 req_seq;
    AutomationMainReqKind req_kind;
    bool req_capture_rgba; /* false = PNG, true = raw RGBA */
    char *req_response_json;

#ifdef SDL_PLATFORM_WINDOWS
    HANDLE stop_event;
    HANDLE pipe_handle;
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
    int listen_fd;
    bool unlinked_socket;
    char auto_socket_dir[AUTOMATION_MAX_ENDPOINT];
#endif
} AutomationBridgeState;

static AutomationBridgeState g_auto;
static SDL_InitState g_auto_init;
static SDL_AtomicInt g_auto_in_flight = { 0 };
static SDL_AtomicInt g_auto_ready = { 0 };

static bool automation_enter_in_flight(void)
{
    SDL_AddAtomicInt(&g_auto_in_flight, 1);
    if (SDL_GetAtomicInt(&g_auto_ready) == 0) {
        SDL_AddAtomicInt(&g_auto_in_flight, -1);
        return false;
    }
    return true;
}

static void automation_leave_in_flight(void)
{
    SDL_AddAtomicInt(&g_auto_in_flight, -1);
}

static bool automation_ensure_locks(void)
{
    if (SDL_ShouldInit(&g_auto_init)) {
        SDL_zero(g_auto);
#ifdef SDL_PLATFORM_WINDOWS
        g_auto.pipe_handle = INVALID_HANDLE_VALUE;
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
        g_auto.listen_fd = -1;
#endif
        g_auto.lock = SDL_CreateMutex();
        g_auto.req_lock = SDL_CreateMutex();
        g_auto.req_cond = SDL_CreateCondition();
        const bool ok = (g_auto.lock != NULL && g_auto.req_lock != NULL && g_auto.req_cond != NULL);
        if (ok) {
            SDL_SetAtomicInt(&g_auto_ready, 1);
        } else {
            if (g_auto.req_cond) {
                SDL_DestroyCondition(g_auto.req_cond);
                g_auto.req_cond = NULL;
            }
            if (g_auto.req_lock) {
                SDL_DestroyMutex(g_auto.req_lock);
                g_auto.req_lock = NULL;
            }
            if (g_auto.lock) {
                SDL_DestroyMutex(g_auto.lock);
                g_auto.lock = NULL;
            }
        }
        SDL_SetInitialized(&g_auto_init, ok);
        return ok;
    }
    return (SDL_GetAtomicInt(&g_auto_ready) != 0);
}

/* ========================================================================= */
/* CSPRNG & Constant-Time Authentication                                     */
/* ========================================================================= */

static bool automation_random_bytes(Uint8 *out, size_t len)
{
#ifdef SDL_PLATFORM_WINDOWS
    typedef LONG(WINAPI *pfnBCryptGenRandom)(void *, PUCHAR, ULONG, ULONG);
    HMODULE bcrypt = LoadLibraryA("bcrypt.dll");
    if (bcrypt) {
        pfnBCryptGenRandom fn = (pfnBCryptGenRandom)(void *)GetProcAddress(bcrypt, "BCryptGenRandom");
        const bool ok = (fn != NULL && fn(NULL, (PUCHAR)out, (ULONG)len, 0x00000002u) == 0);
        FreeLibrary(bcrypt);
        if (ok) {
            return true;
        }
    }
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t got = 0;
        while (got < len) {
            ssize_t n = read(fd, out + got, len - got);
            if (n <= 0) {
                break;
            }
            got += (size_t)n;
        }
        close(fd);
        if (got == len) {
            return true;
        }
    }
#endif
    /* Fallback entropy mix if OS CSPRNG unavailable */
    Uint64 state = SDL_GetTicksNS() ^ ((Uint64)(uintptr_t)out * SDL_UINT64_C(0x9E3779B97F4A7C15)) ^ (Uint64)SDL_GetPerformanceCounter();
    for (size_t i = 0; i < len; ++i) {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        out[i] = (Uint8)((state * SDL_UINT64_C(2685821657736338717)) >> 56);
    }
    return true;
}

static void automation_hex_encode(const Uint8 *bytes, size_t len, char *out, size_t out_cap)
{
    static const char hex[] = "0123456789abcdef";
    size_t pos = 0;
    for (size_t i = 0; i < len && pos + 2u < out_cap; ++i) {
        out[pos++] = hex[(bytes[i] >> 4) & 0x0Fu];
        out[pos++] = hex[bytes[i] & 0x0Fu];
    }
    if (out_cap > 0) {
        out[pos] = '\0';
    }
}

/* Constant-time string comparison resistant to timing side-channels */
static bool automation_ct_streq(const char *a, const char *b)
{
    if (!a || !b) {
        return false;
    }
    const size_t la = SDL_strlen(a);
    const size_t lb = SDL_strlen(b);
    const size_t n = (la > lb) ? la : lb;
    volatile Uint32 diff = (Uint32)(la ^ lb);
    for (size_t i = 0; i < n; ++i) {
        const Uint8 ca = (i < la) ? (Uint8)a[i] : 0u;
        const Uint8 cb = (i < lb) ? (Uint8)b[i] : 0u;
        diff |= (Uint32)(ca ^ cb);
    }
    return (diff == 0u) && (la > 0u);
}

static bool automation_validate_local_endpoint(const char *endpoint)
{
    if (!endpoint || !endpoint[0]) {
        return false;
    }
    const size_t len = SDL_strlen(endpoint);
    if (len >= AUTOMATION_MAX_ENDPOINT) {
        return false;
    }
    /* Strictly disallow any URI/network transport scheme */
    if (SDL_strstr(endpoint, "://") != NULL) {
        return false;
    }
#ifdef SDL_PLATFORM_WINDOWS
    static const char prefix[] = "\\\\.\\pipe\\";
    const size_t plen = sizeof(prefix) - 1u;
    if (len <= plen || SDL_strncmp(endpoint, prefix, plen) != 0) {
        return false;
    }
    /* Reject path separators or traversal after pipe prefix */
    for (size_t i = plen; i < len; ++i) {
        if (endpoint[i] == '\\' || endpoint[i] == '/') {
            return false;
        }
    }
    return true;
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
    struct sockaddr_un dummy;
    if (len >= sizeof(dummy.sun_path)) {
        return false;
    }
    /* Require an absolute local filesystem path with no parent traversal or host:port schemes */
    if (endpoint[0] != '/' || SDL_strstr(endpoint, "/../") != NULL ||
        (len >= 3u && SDL_strcmp(endpoint + len - 3u, "/..") == 0)) {
        return false;
    }
    return true;
#else
    return true;
#endif
}

/* ========================================================================= */
/* Minimal Hardened JSON Writer & Flat Object Parser                         */
/* ========================================================================= */

typedef struct JsonBuf
{
    char *data;
    size_t len;
    size_t cap;
    bool oom;
} JsonBuf;

static void jbuf_init(JsonBuf *jb, size_t initial_cap)
{
    SDL_zerop(jb);
    if (initial_cap < 256u) {
        initial_cap = 256u;
    }
    jb->data = (char *)SDL_malloc(initial_cap);
    if (!jb->data) {
        jb->oom = true;
        return;
    }
    jb->cap = initial_cap;
    jb->data[0] = '\0';
}

static bool jbuf_reserve(JsonBuf *jb, size_t extra)
{
    if (jb->oom) {
        return false;
    }
    if (extra > SIZE_MAX - jb->len - 1u) {
        jb->oom = true;
        return false;
    }
    const size_t needed = jb->len + extra + 1u;
    if (needed <= jb->cap) {
        return true;
    }
    size_t new_cap = jb->cap ? jb->cap : 256u;
    while (new_cap < needed) {
        if (new_cap > SIZE_MAX / 2u) {
            new_cap = needed;
            break;
        }
        new_cap *= 2u;
    }
    char *p = (char *)SDL_realloc(jb->data, new_cap);
    if (!p) {
        jb->oom = true;
        return false;
    }
    jb->data = p;
    jb->cap = new_cap;
    return true;
}

static void jbuf_append_raw(JsonBuf *jb, const char *s, size_t n)
{
    if (!jbuf_reserve(jb, n)) {
        return;
    }
    SDL_memcpy(jb->data + jb->len, s, n);
    jb->len += n;
    jb->data[jb->len] = '\0';
}

static void jbuf_append_str(JsonBuf *jb, const char *s)
{
    if (s) {
        jbuf_append_raw(jb, s, SDL_strlen(s));
    }
}

static void jbuf_append_quoted(JsonBuf *jb, const char *s)
{
    jbuf_append_raw(jb, "\"", 1u);
    if (s) {
        for (const Uint8 *p = (const Uint8 *)s; *p; ++p) {
            const Uint8 c = *p;
            if (c == '"') {
                jbuf_append_raw(jb, "\\\"", 2u);
            } else if (c == '\\') {
                jbuf_append_raw(jb, "\\\\", 2u);
            } else if (c == '\b') {
                jbuf_append_raw(jb, "\\b", 2u);
            } else if (c == '\f') {
                jbuf_append_raw(jb, "\\f", 2u);
            } else if (c == '\n') {
                jbuf_append_raw(jb, "\\n", 2u);
            } else if (c == '\r') {
                jbuf_append_raw(jb, "\\r", 2u);
            } else if (c == '\t') {
                jbuf_append_raw(jb, "\\t", 2u);
            } else if (c < 0x20u) {
                char esc[7];
                SDL_snprintf(esc, sizeof(esc), "\\u%04x", (unsigned int)c);
                jbuf_append_raw(jb, esc, 6u);
            } else {
                const char ch = (char)c;
                jbuf_append_raw(jb, &ch, 1u);
            }
        }
    }
    jbuf_append_raw(jb, "\"", 1u);
}

static void jbuf_append_i64(JsonBuf *jb, Sint64 v)
{
    char tmp[32];
    const int n = SDL_snprintf(tmp, sizeof(tmp), "%" SDL_PRIs64, v);
    if (n > 0) {
        const size_t wlen = ((size_t)n < sizeof(tmp) - 1u) ? (size_t)n : (sizeof(tmp) - 1u);
        jbuf_append_raw(jb, tmp, wlen);
    }
}

static void jbuf_append_u64(JsonBuf *jb, Uint64 v)
{
    char tmp[32];
    const int n = SDL_snprintf(tmp, sizeof(tmp), "%" SDL_PRIu64, v);
    if (n > 0) {
        const size_t wlen = ((size_t)n < sizeof(tmp) - 1u) ? (size_t)n : (sizeof(tmp) - 1u);
        jbuf_append_raw(jb, tmp, wlen);
    }
}

static void jbuf_append_double(JsonBuf *jb, double v)
{
    if (SDL_isnan(v) || SDL_isinf(v)) {
        jbuf_append_str(jb, "0");
        return;
    }
    char tmp[64];
    const int n = (SDL_fabs(v) < 1e15)
        ? SDL_snprintf(tmp, sizeof(tmp), "%.6f", v)
        : SDL_snprintf(tmp, sizeof(tmp), "%.9g", v);
    if (n > 0) {
        const size_t wlen = ((size_t)n < sizeof(tmp) - 1u) ? (size_t)n : (sizeof(tmp) - 1u);
        jbuf_append_raw(jb, tmp, wlen);
    }
}

static void jbuf_append_base64(JsonBuf *jb, const Uint8 *src, size_t len)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (len > (SIZE_MAX / 4u) * 3u - 2u) {
        jb->oom = true;
        return;
    }
    const size_t out_len = ((len + 2u) / 3u) * 4u;
    if (!jbuf_reserve(jb, out_len)) {
        return;
    }
    char *dst = jb->data + jb->len;
    size_t i = 0;
    size_t o = 0;
    while (i + 3u <= len) {
        const Uint32 v = ((Uint32)src[i] << 16) | ((Uint32)src[i + 1] << 8) | (Uint32)src[i + 2];
        dst[o++] = b64[(v >> 18) & 0x3Fu];
        dst[o++] = b64[(v >> 12) & 0x3Fu];
        dst[o++] = b64[(v >> 6) & 0x3Fu];
        dst[o++] = b64[v & 0x3Fu];
        i += 3u;
    }
    const size_t rem = len - i;
    if (rem == 1u) {
        const Uint32 v = (Uint32)src[i] << 16;
        dst[o++] = b64[(v >> 18) & 0x3Fu];
        dst[o++] = b64[(v >> 12) & 0x3Fu];
        dst[o++] = '=';
        dst[o++] = '=';
    } else if (rem == 2u) {
        const Uint32 v = ((Uint32)src[i] << 16) | ((Uint32)src[i + 1] << 8);
        dst[o++] = b64[(v >> 18) & 0x3Fu];
        dst[o++] = b64[(v >> 12) & 0x3Fu];
        dst[o++] = b64[(v >> 6) & 0x3Fu];
        dst[o++] = '=';
    }
    jb->len += o;
    jb->data[jb->len] = '\0';
}

static char *jbuf_finish(JsonBuf *jb)
{
    if (jb->oom) {
        SDL_free(jb->data);
        jb->data = NULL;
        return NULL;
    }
    return jb->data;
}

static char *automation_make_error_json(const char *msg)
{
    JsonBuf jb;
    jbuf_init(&jb, 128u);
    jbuf_append_str(&jb, "{\"ok\":false,\"error\":");
    jbuf_append_quoted(&jb, msg ? msg : "unknown_error");
    jbuf_append_str(&jb, "}");
    return jbuf_finish(&jb);
}

/* Locate a top-level field value in a JSON object string (returns pointer to value start). */
static const char *json_skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    return p;
}

static const char *json_skip_string(const char *p)
{
    if (*p != '"') {
        return NULL;
    }
    ++p;
    while (*p) {
        if (*p == '\\') {
            ++p;
            if (!*p) {
                return NULL;
            }
            ++p;
            continue;
        }
        if (*p == '"') {
            return p + 1;
        }
        ++p;
    }
    return NULL;
}

static const char *json_skip_value(const char *p, int depth)
{
    if (depth > 16) {
        return NULL;
    }
    p = json_skip_ws(p);
    if (*p == '"') {
        return json_skip_string(p);
    }
    if (*p == '{' || *p == '[') {
        const char close_ch = (*p == '{') ? '}' : ']';
        ++p;
        while (*p) {
            p = json_skip_ws(p);
            if (*p == close_ch) {
                return p + 1;
            }
            if (*p == '"') {
                p = json_skip_string(p);
                if (!p) {
                    return NULL;
                }
            } else if (*p == '{' || *p == '[') {
                p = json_skip_value(p, depth + 1);
                if (!p) {
                    return NULL;
                }
            } else {
                ++p;
            }
        }
        return NULL;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        ++p;
    }
    return p;
}

static const char *json_find_field(const char *json, const char *key)
{
    if (!json || !key) {
        return NULL;
    }
    const char *p = json_skip_ws(json);
    if (*p != '{') {
        return NULL;
    }
    ++p;
    const size_t key_len = SDL_strlen(key);
    while (*p) {
        p = json_skip_ws(p);
        if (*p == '}') {
            return NULL;
        }
        if (*p == ',') {
            ++p;
            continue;
        }
        if (*p != '"') {
            return NULL;
        }
        const char *kstart = p + 1;
        const char *kend = json_skip_string(p);
        if (!kend) {
            return NULL;
        }
        const size_t klen = (size_t)((kend - 1) - kstart);
        p = json_skip_ws(kend);
        if (*p != ':') {
            return NULL;
        }
        ++p;
        p = json_skip_ws(p);
        if (klen == key_len && SDL_strncmp(kstart, key, key_len) == 0) {
            return p;
        }
        p = json_skip_value(p, 0);
        if (!p) {
            return NULL;
        }
    }
    return NULL;
}

static bool json_is_delim(char c)
{
    return (c == '\0' || c == ',' || c == '}' || c == ']' || c == ' ' || c == '\t' || c == '\r' || c == '\n');
}

static bool json_get_string(const char *json, const char *key, char *out, size_t cap)
{
    const char *v = json_find_field(json, key);
    if (!v || *v != '"' || !out || cap == 0) {
        return false;
    }
    ++v;
    size_t pos = 0;
    bool truncated = false;
    while (*v && *v != '"') {
        char c = *v++;
        if (c == '\\') {
            if (!*v) {
                return false;
            }
            const char esc = *v++;
            switch (esc) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            default: c = esc; break;
            }
        }
        if (pos + 1u < cap) {
            out[pos++] = c;
        } else {
            truncated = true;
        }
    }
    out[pos] = '\0';
    return (*v == '"') && !truncated;
}

static bool json_get_int64(const char *json, const char *key, Sint64 *out)
{
    const char *v = json_find_field(json, key);
    if (!v || !out) {
        return false;
    }
    if (!(*v == '-' || (*v >= '0' && *v <= '9'))) {
        return false;
    }
    char *endp = NULL;
    const Sint64 val = SDL_strtoll(v, &endp, 10);
    if (endp == v) {
        return false;
    }
    *out = val;
    return true;
}

static bool json_get_double(const char *json, const char *key, double *out)
{
    const char *v = json_find_field(json, key);
    if (!v || !out) {
        return false;
    }
    if (!(*v == '-' || (*v >= '0' && *v <= '9'))) {
        return false;
    }
    char *endp = NULL;
    const double val = SDL_strtod(v, &endp);
    if (endp == v) {
        return false;
    }
    *out = val;
    return true;
}

static bool json_get_bool(const char *json, const char *key, bool *out)
{
    const char *v = json_find_field(json, key);
    if (!v || !out) {
        return false;
    }
    if (SDL_strncmp(v, "true", 4u) == 0 && json_is_delim(v[4])) {
        *out = true;
        return true;
    }
    if (SDL_strncmp(v, "false", 5u) == 0 && json_is_delim(v[5])) {
        *out = false;
        return true;
    }
    if (*v == '1' && json_is_delim(v[1])) {
        *out = true;
        return true;
    }
    if (*v == '0' && json_is_delim(v[1])) {
        *out = false;
        return true;
    }
    return false;
}

/* ========================================================================= */
/* Command Execution Helpers                                                 */
/* ========================================================================= */

typedef struct PropEnumCtx
{
    JsonBuf *jb;
    bool first;
} PropEnumCtx;

static void SDLCALL automation_enum_prop_cb(void *userdata, SDL_PropertiesID props, const char *name)
{
    PropEnumCtx *ctx = (PropEnumCtx *)userdata;
    if (!ctx->first) {
        jbuf_append_str(ctx->jb, ",");
    }
    ctx->first = false;
    jbuf_append_quoted(ctx->jb, name);
    jbuf_append_str(ctx->jb, ":");

    switch (SDL_GetPropertyType(props, name)) {
    case SDL_PROPERTY_TYPE_STRING:
        jbuf_append_quoted(ctx->jb, SDL_GetStringProperty(props, name, ""));
        break;
    case SDL_PROPERTY_TYPE_NUMBER:
        jbuf_append_i64(ctx->jb, SDL_GetNumberProperty(props, name, 0));
        break;
    case SDL_PROPERTY_TYPE_FLOAT:
        jbuf_append_double(ctx->jb, (double)SDL_GetFloatProperty(props, name, 0.0f));
        break;
    case SDL_PROPERTY_TYPE_BOOLEAN:
        jbuf_append_str(ctx->jb, SDL_GetBooleanProperty(props, name, false) ? "true" : "false");
        break;
    case SDL_PROPERTY_TYPE_POINTER: {
        char pbuf[32];
        SDL_snprintf(pbuf, sizeof(pbuf), "0x%" SDL_PRIx64, (Uint64)(uintptr_t)SDL_GetPointerProperty(props, name, NULL));
        jbuf_append_quoted(ctx->jb, pbuf);
        break;
    }
    default:
        jbuf_append_str(ctx->jb, "null");
        break;
    }
}

/* Must execute on the main thread (queries SDL_GetWindows safely). */
static char *automation_exec_introspect_main(void)
{
    JsonBuf jb;
    jbuf_init(&jb, 1024u);
    jbuf_append_str(&jb, "{\"ok\":true,\"cmd\":\"introspect\",\"simd_backend\":");
    jbuf_append_quoted(&jb, SDL_GetSIMDDispatchBackend());

    /* Windows & geometry */
    jbuf_append_str(&jb, ",\"windows\":[");
    int win_count = 0;
    SDL_Window **wins = SDL_GetWindows(&win_count);
    if (wins) {
        for (int i = 0; i < win_count; ++i) {
            if (i > 0) {
                jbuf_append_str(&jb, ",");
            }
            int x = 0, y = 0, w = 0, h = 0;
            SDL_GetWindowPosition(wins[i], &x, &y);
            SDL_GetWindowSize(wins[i], &w, &h);
            const char *title = SDL_GetWindowTitle(wins[i]);
            jbuf_append_str(&jb, "{\"id\":");
            jbuf_append_u64(&jb, (Uint64)SDL_GetWindowID(wins[i]));
            jbuf_append_str(&jb, ",\"title\":");
            jbuf_append_quoted(&jb, title ? title : "");
            jbuf_append_str(&jb, ",\"x\":");
            jbuf_append_i64(&jb, x);
            jbuf_append_str(&jb, ",\"y\":");
            jbuf_append_i64(&jb, y);
            jbuf_append_str(&jb, ",\"w\":");
            jbuf_append_i64(&jb, w);
            jbuf_append_str(&jb, ",\"h\":");
            jbuf_append_i64(&jb, h);
            jbuf_append_str(&jb, ",\"flags\":");
            jbuf_append_u64(&jb, (Uint64)SDL_GetWindowFlags(wins[i]));
            jbuf_append_str(&jb, "}");
        }
        SDL_free(wins);
    }
    jbuf_append_str(&jb, "]");

    /* X-Ray telemetry */
    SDL_XRayFrameStats xstats;
    SDL_zero(xstats);
    (void)SDL_XRayGetStats(&xstats);
    jbuf_append_str(&jb, ",\"xray\":{\"frame_number\":");
    jbuf_append_u64(&jb, xstats.frame_number);
    jbuf_append_str(&jb, ",\"fps\":");
    jbuf_append_double(&jb, (double)xstats.fps);
    jbuf_append_str(&jb, ",\"avg_frame_ms\":");
    jbuf_append_double(&jb, (double)xstats.avg_frame_ms);
    jbuf_append_str(&jb, ",\"low_1pct_ms\":");
    jbuf_append_double(&jb, (double)xstats.low_1pct_ms);
    jbuf_append_str(&jb, ",\"low_0_1pct_ms\":");
    jbuf_append_double(&jb, (double)xstats.low_0_1pct_ms);
    jbuf_append_str(&jb, ",\"gpu_stall_warnings\":");
    jbuf_append_u64(&jb, xstats.gpu_stall_warnings);
    jbuf_append_str(&jb, ",\"frame_allocs\":");
    jbuf_append_u64(&jb, xstats.frame_alloc_count);
    jbuf_append_str(&jb, ",\"memory_total_bytes\":");
    jbuf_append_u64(&jb, xstats.surface_memory_bytes + xstats.gpu_memory_bytes);
    jbuf_append_str(&jb, ",\"audio_xrun_count\":");
    jbuf_append_u64(&jb, xstats.audio_xrun_count);
    jbuf_append_str(&jb, "}");

    /* Latency stats */
    SDL_LatencyStats lstats;
    SDL_zero(lstats);
    const bool have_lat = SDL_LatencyGetLatestGlobalStats(&lstats);
    jbuf_append_str(&jb, ",\"latency\":{\"available\":");
    jbuf_append_str(&jb, have_lat ? "true" : "false");
    jbuf_append_str(&jb, ",\"total_ms\":");
    jbuf_append_double(&jb, (double)lstats.avg_total_ms);
    jbuf_append_str(&jb, ",\"p95_total_ms\":");
    jbuf_append_double(&jb, (double)lstats.p95_total_ms);
    jbuf_append_str(&jb, ",\"p99_total_ms\":");
    jbuf_append_double(&jb, (double)lstats.p99_total_ms);
    jbuf_append_str(&jb, "}");

    /* Audio DSP RMS activity */
    jbuf_append_str(&jb, ",\"audio\":{\"rms\":");
    jbuf_append_double(&jb, (double)SDL_AudioDSP_GetLastGlobalRMS());
    jbuf_append_str(&jb, "}");

    /* FlightRecorder mode */
    jbuf_append_str(&jb, ",\"flight_recorder\":{\"mode\":");
    jbuf_append_i64(&jb, (Sint64)SDL_GetFlightRecorderMode());
    jbuf_append_str(&jb, "}");

    /* Registered SDL_PropertiesID state trees */
    jbuf_append_str(&jb, ",\"state\":{");
    SDL_LockMutex(g_auto.lock);
    bool first_ns = true;
    for (int i = 0; i < AUTOMATION_MAX_STATE_NAMESPACES; ++i) {
        if (!g_auto.states[i].used || g_auto.states[i].props == 0) {
            continue;
        }
        if (!first_ns) {
            jbuf_append_str(&jb, ",");
        }
        first_ns = false;
        jbuf_append_quoted(&jb, g_auto.states[i].name);
        jbuf_append_str(&jb, ":{");
        PropEnumCtx pctx;
        pctx.jb = &jb;
        pctx.first = true;
        (void)SDL_EnumerateProperties(g_auto.states[i].props, automation_enum_prop_cb, &pctx);
        jbuf_append_str(&jb, "}");
    }
    SDL_UnlockMutex(g_auto.lock);
    jbuf_append_str(&jb, "}}");

    return jbuf_finish(&jb);
}

/* Must execute on the main thread (touches SDL_Renderer / SDL_GPU callback). */
static char *automation_exec_capture_main(bool raw_rgba)
{
    SDL_LockMutex(g_auto.lock);
    SDL_AutomationCaptureCallback cb = g_auto.capture_callback;
    void *cb_ud = g_auto.capture_userdata;
    SDL_Renderer *ren = g_auto.capture_renderer;
    SDL_Surface *surf = g_auto.capture_surface;
    const Uint32 max_bytes = g_auto.max_frame_bytes ? g_auto.max_frame_bytes : AUTOMATION_DEFAULT_MAX_FRAME;
    SDL_UnlockMutex(g_auto.lock);

    SDL_Surface *snap = NULL;
    if (cb) {
        snap = cb(cb_ud);
    } else if (ren) {
        snap = SDL_RenderReadPixels(ren, NULL);
    } else if (surf) {
        snap = SDL_DuplicateSurface(surf);
    } else {
        return automation_make_error_json("no_capture_target_registered");
    }

    if (!snap) {
        return automation_make_error_json("capture_failed");
    }

    const int w = snap->w;
    const int h = snap->h;
    char *result = NULL;

    if (raw_rgba) {
        SDL_Surface *rgba = (snap->format == SDL_PIXELFORMAT_RGBA32) ? snap : SDL_ConvertSurface(snap, SDL_PIXELFORMAT_RGBA32);
        if (!rgba) {
            SDL_DestroySurface(snap);
            return automation_make_error_json("rgba_convert_failed");
        }
        if (w <= 0 || h <= 0 ||
            (size_t)w > (size_t)max_bytes / 4u ||
            (size_t)h > ((size_t)max_bytes / 4u) / (size_t)w ||
            (size_t)w * 4u * (size_t)h > ((SIZE_MAX - 256u) / 4u) * 3u - 2u) {
            if (rgba != snap) {
                SDL_DestroySurface(rgba);
            }
            SDL_DestroySurface(snap);
            return automation_make_error_json("frame_exceeds_max_bytes");
        }
        const size_t row_bytes = (size_t)w * 4u;
        const size_t total_bytes = row_bytes * (size_t)h;
        if (SDL_MUSTLOCK(rgba) && !SDL_LockSurface(rgba)) {
            if (rgba != snap) {
                SDL_DestroySurface(rgba);
            }
            SDL_DestroySurface(snap);
            return automation_make_error_json("surface_lock_failed");
        }
        if (!rgba->pixels || rgba->pitch < 0 || (size_t)rgba->pitch < row_bytes) {
            if (SDL_MUSTLOCK(rgba)) {
                SDL_UnlockSurface(rgba);
            }
            if (rgba != snap) {
                SDL_DestroySurface(rgba);
            }
            SDL_DestroySurface(snap);
            return automation_make_error_json("invalid_surface_layout");
        }
        Uint8 *packed = (Uint8 *)SDL_malloc(total_bytes);
        if (!packed) {
            if (SDL_MUSTLOCK(rgba)) {
                SDL_UnlockSurface(rgba);
            }
            if (rgba != snap) {
                SDL_DestroySurface(rgba);
            }
            SDL_DestroySurface(snap);
            return automation_make_error_json("oom");
        }
        for (int y = 0; y < h; ++y) {
            SDL_memcpy(packed + (size_t)y * row_bytes,
                       (const Uint8 *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
                       row_bytes);
        }
        if (SDL_MUSTLOCK(rgba)) {
            SDL_UnlockSurface(rgba);
        }
        JsonBuf jb;
        jbuf_init(&jb, 256u + ((total_bytes + 2u) / 3u) * 4u);
        jbuf_append_str(&jb, "{\"ok\":true,\"cmd\":\"capture_frame\",\"format\":\"rgba\",\"width\":");
        jbuf_append_i64(&jb, w);
        jbuf_append_str(&jb, ",\"height\":");
        jbuf_append_i64(&jb, h);
        jbuf_append_str(&jb, ",\"byte_len\":");
        jbuf_append_u64(&jb, (Uint64)total_bytes);
        jbuf_append_str(&jb, ",\"data_base64\":\"");
        jbuf_append_base64(&jb, packed, total_bytes);
        jbuf_append_str(&jb, "\"}");
        result = jbuf_finish(&jb);
        SDL_free(packed);
        if (rgba != snap) {
            SDL_DestroySurface(rgba);
        }
        SDL_DestroySurface(snap);
        return result;
    }

    /* Default: PNG capture via SDL_SavePNG_IO */
    SDL_IOStream *io = SDL_IOFromDynamicMem();
    if (!io) {
        SDL_DestroySurface(snap);
        return automation_make_error_json("oom");
    }
    const bool saved = SDL_SavePNG_IO(snap, io, false);
    const Sint64 png_size = saved ? SDL_TellIO(io) : -1;
    const size_t max_b64_src = ((SIZE_MAX - 256u) / 4u) * 3u - 2u;
    if (!saved || png_size <= 0 || (Uint64)png_size > (Uint64)max_bytes || (Uint64)png_size > (Uint64)max_b64_src) {
        SDL_CloseIO(io);
        SDL_DestroySurface(snap);
        return automation_make_error_json(saved ? "frame_exceeds_max_bytes" : "png_encode_failed");
    }

    Uint8 *png_bytes = (Uint8 *)SDL_malloc((size_t)png_size);
    if (!png_bytes) {
        SDL_CloseIO(io);
        SDL_DestroySurface(snap);
        return automation_make_error_json("oom");
    }
    const bool read_ok = (SDL_SeekIO(io, 0, SDL_IO_SEEK_SET) == 0) &&
                         (SDL_ReadIO(io, png_bytes, (size_t)png_size) == (size_t)png_size);
    SDL_CloseIO(io);
    SDL_DestroySurface(snap);

    if (!read_ok) {
        SDL_free(png_bytes);
        return automation_make_error_json("png_readback_failed");
    }

    JsonBuf jb;
    jbuf_init(&jb, 256u + (((size_t)png_size + 2u) / 3u) * 4u);
    jbuf_append_str(&jb, "{\"ok\":true,\"cmd\":\"capture_frame\",\"format\":\"png\",\"width\":");
    jbuf_append_i64(&jb, w);
    jbuf_append_str(&jb, ",\"height\":");
    jbuf_append_i64(&jb, h);
    jbuf_append_str(&jb, ",\"byte_len\":");
    jbuf_append_u64(&jb, (Uint64)png_size);
    jbuf_append_str(&jb, ",\"data_base64\":\"");
    jbuf_append_base64(&jb, png_bytes, (size_t)png_size);
    jbuf_append_str(&jb, "\"}");
    result = jbuf_finish(&jb);
    SDL_free(png_bytes);
    return result;
}

static char *automation_dispatch_main_thread(AutomationMainReqKind kind, bool raw_rgba)
{
    if (SDL_IsMainThread()) {
        if (kind == AUTO_REQ_INTROSPECT) {
            return automation_exec_introspect_main();
        }
        return automation_exec_capture_main(raw_rgba);
    }

    SDL_LockMutex(g_auto.req_lock);
    while (g_auto.req_in_flight && SDL_GetAtomicInt(&g_auto.stop_requested) == 0) {
        SDL_WaitConditionTimeout(g_auto.req_cond, g_auto.req_lock, 25);
    }
    if (SDL_GetAtomicInt(&g_auto.stop_requested) != 0) {
        SDL_UnlockMutex(g_auto.req_lock);
        return automation_make_error_json("bridge_stopping");
    }

    g_auto.req_in_flight = true;
    g_auto.req_done = false;
    const Uint64 my_seq = ++g_auto.req_seq;
    g_auto.req_kind = kind;
    g_auto.req_capture_rgba = raw_rgba;
    g_auto.req_response_json = NULL;
    SDL_AddAtomicInt(&SDL_sz_automation_pending_requests, 1);

    const Uint64 deadline = SDL_GetTicks() + (Uint64)AUTOMATION_MAIN_TIMEOUT_MS;
    while (!g_auto.req_done && SDL_GetAtomicInt(&g_auto.stop_requested) == 0) {
        const Uint64 now = SDL_GetTicks();
        if (now >= deadline) {
            break;
        }
        SDL_WaitConditionTimeout(g_auto.req_cond, g_auto.req_lock, (Sint32)(deadline - now));
    }

    char *resp = NULL;
    if (g_auto.req_done && g_auto.req_seq == my_seq) {
        resp = g_auto.req_response_json;
        g_auto.req_response_json = NULL;
    } else {
        /* Cancelled / timed out before main thread pumped; advance seq so late main-thread completion is discarded */
        ++g_auto.req_seq;
        if (SDL_GetAtomicInt(&SDL_sz_automation_pending_requests) > 0) {
            SDL_AddAtomicInt(&SDL_sz_automation_pending_requests, -1);
        }
        resp = automation_make_error_json("main_thread_pump_timeout");
    }
    g_auto.req_kind = AUTO_REQ_NONE;
    g_auto.req_in_flight = false;
    g_auto.req_done = false;
    SDL_BroadcastCondition(g_auto.req_cond);
    SDL_UnlockMutex(g_auto.req_lock);
    return resp;
}

static char *automation_exec_inject_input(const char *json)
{
    char input_type[32];
    if (!json_get_string(json, "input", input_type, sizeof(input_type))) {
        return automation_make_error_json("missing_input_type");
    }

    SDL_Event ev;
    SDL_zero(ev);
    ev.common.timestamp = SDL_GetTicksNS();

    Sint64 win_id = 0;
    (void)json_get_int64(json, "window_id", &win_id);

    if (SDL_strcmp(input_type, "key") == 0) {
        bool down = true;
        bool repeat = false;
        Sint64 sc = 0, key = 0, mod = 0;
        (void)json_get_bool(json, "down", &down);
        (void)json_get_bool(json, "repeat", &repeat);
        (void)json_get_int64(json, "scancode", &sc);
        (void)json_get_int64(json, "key", &key);
        (void)json_get_int64(json, "mod", &mod);
        ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        ev.key.windowID = (SDL_WindowID)win_id;
        ev.key.scancode = (SDL_Scancode)sc;
        ev.key.key = (SDL_Keycode)key;
        ev.key.mod = (SDL_Keymod)mod;
        ev.key.down = down;
        ev.key.repeat = repeat;
    } else if (SDL_strcmp(input_type, "mouse_motion") == 0) {
        double x = 0.0, y = 0.0, xrel = 0.0, yrel = 0.0;
        Sint64 state = 0;
        (void)json_get_double(json, "x", &x);
        (void)json_get_double(json, "y", &y);
        (void)json_get_double(json, "xrel", &xrel);
        (void)json_get_double(json, "yrel", &yrel);
        (void)json_get_int64(json, "state", &state);
        ev.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.windowID = (SDL_WindowID)win_id;
        ev.motion.state = (SDL_MouseButtonFlags)state;
        ev.motion.x = (float)x;
        ev.motion.y = (float)y;
        ev.motion.xrel = (float)xrel;
        ev.motion.yrel = (float)yrel;
    } else if (SDL_strcmp(input_type, "mouse_button") == 0) {
        bool down = true;
        Sint64 button = 1, clicks = 1;
        double x = 0.0, y = 0.0;
        (void)json_get_bool(json, "down", &down);
        (void)json_get_int64(json, "button", &button);
        (void)json_get_int64(json, "clicks", &clicks);
        (void)json_get_double(json, "x", &x);
        (void)json_get_double(json, "y", &y);
        ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        ev.button.windowID = (SDL_WindowID)win_id;
        ev.button.button = (Uint8)button;
        ev.button.down = down;
        ev.button.clicks = (Uint8)clicks;
        ev.button.x = (float)x;
        ev.button.y = (float)y;
    } else if (SDL_strcmp(input_type, "mouse_wheel") == 0) {
        double x = 0.0, y = 0.0;
        (void)json_get_double(json, "x", &x);
        (void)json_get_double(json, "y", &y);
        ev.type = SDL_EVENT_MOUSE_WHEEL;
        ev.wheel.windowID = (SDL_WindowID)win_id;
        ev.wheel.x = (float)x;
        ev.wheel.y = (float)y;
    } else if (SDL_strcmp(input_type, "gamepad_button") == 0) {
        bool down = true;
        Sint64 which = 0, button = 0;
        (void)json_get_bool(json, "down", &down);
        (void)json_get_int64(json, "which", &which);
        (void)json_get_int64(json, "button", &button);
        ev.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
        ev.gbutton.which = (SDL_JoystickID)which;
        ev.gbutton.button = (Uint8)button;
        ev.gbutton.down = down;
    } else if (SDL_strcmp(input_type, "gamepad_axis") == 0) {
        Sint64 which = 0, axis = 0, value = 0;
        (void)json_get_int64(json, "which", &which);
        (void)json_get_int64(json, "axis", &axis);
        (void)json_get_int64(json, "value", &value);
        ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        ev.gaxis.which = (SDL_JoystickID)which;
        ev.gaxis.axis = (Uint8)axis;
        ev.gaxis.value = (Sint16)SDL_clamp(value, -32768, 32767);
    } else if (SDL_strcmp(input_type, "pen") == 0) {
        char action[16] = "motion";
        Sint64 which = 1;
        double x = 0.0, y = 0.0;
        (void)json_get_string(json, "action", action, sizeof(action));
        (void)json_get_int64(json, "which", &which);
        (void)json_get_double(json, "x", &x);
        (void)json_get_double(json, "y", &y);
        if (SDL_strcmp(action, "down") == 0) {
            ev.type = SDL_EVENT_PEN_DOWN;
            ev.ptouch.windowID = (SDL_WindowID)win_id;
            ev.ptouch.which = (SDL_PenID)which;
            ev.ptouch.pen_state = SDL_PEN_INPUT_DOWN;
            ev.ptouch.down = true;
            ev.ptouch.x = (float)x;
            ev.ptouch.y = (float)y;
        } else if (SDL_strcmp(action, "up") == 0) {
            ev.type = SDL_EVENT_PEN_UP;
            ev.ptouch.windowID = (SDL_WindowID)win_id;
            ev.ptouch.which = (SDL_PenID)which;
            ev.ptouch.x = (float)x;
            ev.ptouch.y = (float)y;
        } else {
            ev.type = SDL_EVENT_PEN_MOTION;
            ev.pmotion.windowID = (SDL_WindowID)win_id;
            ev.pmotion.which = (SDL_PenID)which;
            ev.pmotion.x = (float)x;
            ev.pmotion.y = (float)y;
        }
    } else if (SDL_strcmp(input_type, "touch") == 0) {
        char action[16] = "down";
        Sint64 touch_id = 1, finger_id = 1;
        double x = 0.0, y = 0.0, dx = 0.0, dy = 0.0, pressure = 1.0;
        (void)json_get_string(json, "action", action, sizeof(action));
        (void)json_get_int64(json, "touch_id", &touch_id);
        (void)json_get_int64(json, "finger_id", &finger_id);
        (void)json_get_double(json, "x", &x);
        (void)json_get_double(json, "y", &y);
        (void)json_get_double(json, "dx", &dx);
        (void)json_get_double(json, "dy", &dy);
        (void)json_get_double(json, "pressure", &pressure);
        if (SDL_strcmp(action, "up") == 0) {
            ev.type = SDL_EVENT_FINGER_UP;
        } else if (SDL_strcmp(action, "motion") == 0) {
            ev.type = SDL_EVENT_FINGER_MOTION;
        } else {
            ev.type = SDL_EVENT_FINGER_DOWN;
        }
        ev.tfinger.touchID = (SDL_TouchID)touch_id;
        ev.tfinger.fingerID = (SDL_FingerID)finger_id;
        ev.tfinger.x = (float)x;
        ev.tfinger.y = (float)y;
        ev.tfinger.dx = (float)dx;
        ev.tfinger.dy = (float)dy;
        ev.tfinger.pressure = (float)pressure;
        ev.tfinger.windowID = (SDL_WindowID)win_id;
    } else {
        return automation_make_error_json("unsupported_input_type");
    }

    if (!SDL_PushEvent(&ev)) {
        return automation_make_error_json("push_event_failed");
    }

    JsonBuf jb;
    jbuf_init(&jb, 128u);
    jbuf_append_str(&jb, "{\"ok\":true,\"cmd\":\"inject_input\",\"event_type\":");
    jbuf_append_u64(&jb, (Uint64)ev.type);
    jbuf_append_str(&jb, "}");
    return jbuf_finish(&jb);
}

static char *automation_handle_request_line(const char *override_token, const char *request_json)
{
    if (!request_json) {
        return automation_make_error_json("empty_request");
    }

    /* Extract auth token from request or override_token and verify in constant time */
    char req_token[AUTOMATION_MAX_TOKEN];
    const char *supplied_token = override_token;
    if (!supplied_token) {
        if (!json_get_string(request_json, "token", req_token, sizeof(req_token))) {
            return automation_make_error_json("unauthorized");
        }
        supplied_token = req_token;
    }

    char expected_token[AUTOMATION_MAX_TOKEN];
    SDL_LockMutex(g_auto.lock);
    SDL_strlcpy(expected_token, g_auto.token, sizeof(expected_token));
    SDL_UnlockMutex(g_auto.lock);

    if (!automation_ct_streq(supplied_token, expected_token)) {
        return automation_make_error_json("unauthorized");
    }

    char cmd[64];
    if (!json_get_string(request_json, "cmd", cmd, sizeof(cmd))) {
        return automation_make_error_json("missing_cmd");
    }

    if (SDL_strcmp(cmd, "ping") == 0) {
        JsonBuf jb;
        jbuf_init(&jb, 128u);
        jbuf_append_str(&jb, "{\"ok\":true,\"cmd\":\"ping\",\"sdl_version\":");
        jbuf_append_i64(&jb, SDL_GetVersion());
        jbuf_append_str(&jb, ",\"simd_backend\":");
        jbuf_append_quoted(&jb, SDL_GetSIMDDispatchBackend());
        jbuf_append_str(&jb, "}");
        return jbuf_finish(&jb);
    }

    if (SDL_strcmp(cmd, "introspect") == 0) {
        return automation_dispatch_main_thread(AUTO_REQ_INTROSPECT, false);
    }

    if (SDL_strcmp(cmd, "inject_input") == 0) {
        return automation_exec_inject_input(request_json);
    }

    if (SDL_strcmp(cmd, "capture_frame") == 0) {
        char fmt[16] = "png";
        (void)json_get_string(request_json, "format", fmt, sizeof(fmt));
        const bool raw_rgba = (SDL_strcmp(fmt, "rgba") == 0);
        if (!raw_rgba && SDL_strcmp(fmt, "png") != 0) {
            return automation_make_error_json("unsupported_capture_format");
        }
        return automation_dispatch_main_thread(AUTO_REQ_CAPTURE_FRAME, raw_rgba);
    }

    if (SDL_strcmp(cmd, "flight_recorder") == 0) {
        char action[32] = "status";
        (void)json_get_string(request_json, "action", action, sizeof(action));
        if (SDL_strcmp(action, "marker") == 0) {
            char label[128] = "automation_marker";
            (void)json_get_string(request_json, "label", label, sizeof(label));
            const bool ok = SDL_AddFlightRecorderMarker(label);
            JsonBuf jb;
            jbuf_init(&jb, 128u);
            jbuf_append_str(&jb, ok ? "{\"ok\":true,\"cmd\":\"flight_recorder\",\"action\":\"marker\"}"
                                    : "{\"ok\":false,\"error\":\"marker_failed\"}");
            return jbuf_finish(&jb);
        }
        if (SDL_strcmp(action, "step_frame") == 0) {
            const bool ok = SDL_StepFlightRecorderFrame();
            JsonBuf jb;
            jbuf_init(&jb, 128u);
            jbuf_append_str(&jb, ok ? "{\"ok\":true,\"cmd\":\"flight_recorder\",\"action\":\"step_frame\"}"
                                    : "{\"ok\":false,\"error\":\"step_frame_failed\"}");
            return jbuf_finish(&jb);
        }
        SDL_FlightRecorderStats fstats;
        SDL_zero(fstats);
        (void)SDL_GetFlightRecorderStats(&fstats);
        JsonBuf jb;
        jbuf_init(&jb, 192u);
        jbuf_append_str(&jb, "{\"ok\":true,\"cmd\":\"flight_recorder\",\"mode\":");
        jbuf_append_i64(&jb, (Sint64)SDL_GetFlightRecorderMode());
        jbuf_append_str(&jb, ",\"frames\":");
        jbuf_append_u64(&jb, fstats.frame_count);
        jbuf_append_str(&jb, ",\"events\":");
        jbuf_append_u64(&jb, fstats.event_count);
        jbuf_append_str(&jb, "}");
        return jbuf_finish(&jb);
    }

    return automation_make_error_json("unknown_cmd");
}

/* ========================================================================= */
/* Platform Local-Only IPC Listener Thread                                   */
/* ========================================================================= */

#ifdef SDL_PLATFORM_WINDOWS

static HANDLE automation_win_create_pipe(const char *endpoint)
{
    HANDLE hToken = NULL;
    PTOKEN_USER pTokenUser = NULL;
    PACL pAcl = NULL;
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    LPSECURITY_ATTRIBUTES pSa = NULL;

    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        DWORD needed = 0;
        (void)GetTokenInformation(hToken, TokenUser, NULL, 0, &needed);
        if (needed > 0) {
            pTokenUser = (PTOKEN_USER)SDL_malloc(needed);
            if (pTokenUser && GetTokenInformation(hToken, TokenUser, pTokenUser, needed, &needed) && pTokenUser->User.Sid) {
                const DWORD sid_len = GetLengthSid(pTokenUser->User.Sid);
                const DWORD acl_size = (DWORD)(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + sid_len);
                pAcl = (PACL)SDL_malloc(acl_size);
                if (pAcl &&
                    InitializeAcl(pAcl, acl_size, ACL_REVISION) &&
                    AddAccessAllowedAce(pAcl, ACL_REVISION, GENERIC_READ | GENERIC_WRITE | FILE_ALL_ACCESS, pTokenUser->User.Sid) &&
                    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) &&
                    SetSecurityDescriptorDacl(&sd, TRUE, pAcl, FALSE)) {
                    SDL_zero(sa);
                    sa.nLength = sizeof(sa);
                    sa.lpSecurityDescriptor = &sd;
                    sa.bInheritHandle = FALSE;
                    pSa = &sa;
                }
            }
        }
        CloseHandle(hToken);
    }

    HANDLE pipe = INVALID_HANDLE_VALUE;
    if (pSa) {
        pipe = CreateNamedPipeA(
            endpoint,
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1,
            65536,
            65536,
            0,
            pSa);
    }

    SDL_free(pAcl);
    SDL_free(pTokenUser);
    return pipe;
}

static bool automation_win_write_all(HANDLE pipe, HANDLE io_ev, const char *buf, size_t len)
{
    size_t sent = 0;
    const Uint64 deadline_ns = SDL_GetTicksNS() + SDL_MS_TO_NS(5000);
    while (sent < len) {
        if (SDL_GetAtomicInt(&g_auto.stop_requested) != 0) {
            return false;
        }
        const size_t rem = len - sent;
        const DWORD chunk = (rem > 65536u) ? 65536u : (DWORD)rem;
        DWORD written = 0;
        OVERLAPPED wov;
        SDL_zero(wov);
        ResetEvent(io_ev);
        wov.hEvent = io_ev;
        BOOL ok = WriteFile(pipe, buf + sent, chunk, &written, &wov);
        if (!ok) {
            if (GetLastError() == ERROR_IO_PENDING) {
                const Uint64 now_ns = SDL_GetTicksNS();
                if (now_ns >= deadline_ns) {
                    CancelIo(pipe);
                    (void)GetOverlappedResult(pipe, &wov, &written, TRUE);
                    return false;
                }
                const Uint64 rem_ms = (deadline_ns - now_ns + 999999ULL) / 1000000ULL;
                const DWORD wait_ms = (rem_ms > 5000u) ? 5000u : (DWORD)rem_ms;
                HANDLE wwaits[2] = { io_ev, g_auto.stop_event };
                const DWORD wwr = WaitForMultipleObjects(2, wwaits, FALSE, wait_ms);
                if (wwr == WAIT_OBJECT_0) {
                    ok = GetOverlappedResult(pipe, &wov, &written, FALSE);
                } else {
                    CancelIo(pipe);
                    (void)GetOverlappedResult(pipe, &wov, &written, TRUE);
                    return false;
                }
            }
        }
        if (!ok || written == 0) {
            return false;
        }
        sent += (size_t)written;
    }
    return true;
}

static void automation_win_serve_client(HANDLE pipe)
{
    char *line = (char *)SDL_malloc(AUTOMATION_MAX_LINE_BYTES + 1u);
    if (!line) {
        return;
    }
    HANDLE io_ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!io_ev) {
        SDL_free(line);
        return;
    }

    char rxbuf[4096];
    size_t rx_pos = 0;
    size_t rx_len = 0;

    for (;;) {
        if (SDL_GetAtomicInt(&g_auto.stop_requested) != 0) {
            break;
        }
        size_t pos = 0;
        bool got_line = false;
        bool overflow = false;
        bool has_nul = false;
        Uint32 idle_ticks = 0;

        while (SDL_GetAtomicInt(&g_auto.stop_requested) == 0) {
            if (rx_pos >= rx_len) {
                DWORD nread = 0;
                OVERLAPPED ov;
                SDL_zero(ov);
                ResetEvent(io_ev);
                ov.hEvent = io_ev;
                BOOL ok = ReadFile(pipe, rxbuf, (DWORD)sizeof(rxbuf), &nread, &ov);
                if (!ok) {
                    const DWORD err = GetLastError();
                    if (err == ERROR_IO_PENDING) {
                        HANDLE waits[2] = { io_ev, g_auto.stop_event };
                        const DWORD wr = WaitForMultipleObjects(2, waits, FALSE, 250);
                        if (wr == WAIT_OBJECT_0) {
                            ok = GetOverlappedResult(pipe, &ov, &nread, FALSE);
                        } else if (wr == WAIT_TIMEOUT) {
                            CancelIo(pipe);
                            ok = GetOverlappedResult(pipe, &ov, &nread, TRUE);
                            if (!ok || nread == 0) {
                                idle_ticks++;
                                if ((pos == 0 && idle_ticks < 120u) || (pos > 0 && idle_ticks < 20u)) {
                                    continue;
                                }
                                goto done;
                            }
                        } else {
                            CancelIo(pipe);
                            (void)GetOverlappedResult(pipe, &ov, &nread, TRUE);
                            goto done;
                        }
                    }
                }
                if (!ok || nread == 0) {
                    if (pos > 0) {
                        got_line = true;
                    }
                    break;
                }
                rx_pos = 0;
                rx_len = (size_t)nread;
                idle_ticks = 0;
            }

            while (rx_pos < rx_len) {
                const char ch = rxbuf[rx_pos++];
                if (ch == '\0') {
                    has_nul = true;
                    continue;
                }
                if (ch == '\n') {
                    got_line = true;
                    break;
                }
                if (ch != '\r') {
                    if (pos < AUTOMATION_MAX_LINE_BYTES) {
                        line[pos++] = ch;
                    } else {
                        overflow = true;
                    }
                }
            }
            if (got_line) {
                break;
            }
        }

        if (!got_line) {
            break;
        }
        line[pos] = '\0';

        char *resp = overflow ? automation_make_error_json("request_too_large")
                              : (has_nul ? automation_make_error_json("invalid_request")
                                         : automation_handle_request_line(NULL, line));
        if (resp) {
            const size_t rlen = SDL_strlen(resp);
            const char nl = '\n';
            const bool wrote_ok = automation_win_write_all(pipe, io_ev, resp, rlen) &&
                                  automation_win_write_all(pipe, io_ev, &nl, 1u);
            SDL_free(resp);
            if (!wrote_ok) {
                break;
            }
        }
    }

done:
    CloseHandle(io_ev);
    SDL_free(line);
}

static int SDLCALL automation_ipc_thread_fn(void *data)
{
    (void)data;
    HANDLE pipe = g_auto.pipe_handle;
    if (pipe == INVALID_HANDLE_VALUE || pipe == NULL) {
        return 0;
    }

    HANDLE conn_ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!conn_ev) {
        return 0;
    }

    while (SDL_GetAtomicInt(&g_auto.stop_requested) == 0) {
        OVERLAPPED ov;
        SDL_zero(ov);
        ResetEvent(conn_ev);
        ov.hEvent = conn_ev;

        BOOL connected = ConnectNamedPipe(pipe, &ov);
        if (!connected) {
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = TRUE;
            } else if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { conn_ev, g_auto.stop_event };
                const DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr == WAIT_OBJECT_0) {
                    DWORD dummy = 0;
                    connected = GetOverlappedResult(pipe, &ov, &dummy, FALSE);
                } else {
                    DWORD dummy = 0;
                    CancelIo(pipe);
                    (void)GetOverlappedResult(pipe, &ov, &dummy, TRUE);
                }
            } else {
                SDL_Delay(20);
                continue;
            }
        }

        if (connected && SDL_GetAtomicInt(&g_auto.stop_requested) == 0) {
            automation_win_serve_client(pipe);
        }
        if (connected) {
            DisconnectNamedPipe(pipe);
        }
    }

    CloseHandle(conn_ev);
    return 0;
}

#elif !defined(SDL_PLATFORM_EMSCRIPTEN)

static bool automation_posix_send_all(int cfd, const char *buf, size_t len)
{
#ifdef MSG_NOSIGNAL
    const int send_flags = MSG_NOSIGNAL;
#else
    const int send_flags = 0;
#endif
    size_t sent = 0;
    const Uint64 deadline_ns = SDL_GetTicksNS() + SDL_MS_TO_NS(5000);
    while (sent < len) {
        if (SDL_GetAtomicInt(&g_auto.stop_requested) != 0) {
            return false;
        }
        const ssize_t w = send(cfd, buf + sent, len - sent, send_flags);
        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (SDL_GetTicksNS() >= deadline_ns) {
                    return false;
                }
                struct pollfd pfd;
                pfd.fd = cfd;
                pfd.events = POLLOUT;
                pfd.revents = 0;
                const int pr = poll(&pfd, 1, 50);
                if (pr < 0 && errno != EINTR) {
                    return false;
                }
                continue;
            }
            return false;
        }
        if (w == 0) {
            return false;
        }
        sent += (size_t)w;
    }
    return true;
}

static void automation_posix_serve_client(int cfd)
{
#ifdef SO_NOSIGPIPE
    int one = 1;
    (void)setsockopt(cfd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    {
        const int fl = fcntl(cfd, F_GETFL, 0);
        if (fl >= 0) {
            (void)fcntl(cfd, F_SETFL, fl | O_NONBLOCK);
        }
    }

    char *line = (char *)SDL_malloc(AUTOMATION_MAX_LINE_BYTES + 1u);
    if (!line) {
        return;
    }

    char rxbuf[4096];
    size_t rx_pos = 0;
    size_t rx_len = 0;

    for (;;) {
        if (SDL_GetAtomicInt(&g_auto.stop_requested) != 0) {
            break;
        }
        size_t pos = 0;
        bool got_line = false;
        bool overflow = false;
        bool has_nul = false;
        Uint64 last_activity_ms = SDL_GetTicks();

        while (SDL_GetAtomicInt(&g_auto.stop_requested) == 0) {
            if (rx_pos >= rx_len) {
                struct pollfd pfd;
                pfd.fd = cfd;
                pfd.events = POLLIN;
                pfd.revents = 0;
                const int pr = poll(&pfd, 1, 50);
                if (pr == 0) {
                    const Uint64 elapsed = SDL_GetTicks() - last_activity_ms;
                    if ((pos == 0 && elapsed > 30000u) || (pos > 0 && elapsed > 5000u)) {
                        goto done;
                    }
                    continue;
                }
                if (pr < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    goto done;
                }
                const ssize_t n = read(cfd, rxbuf, sizeof(rxbuf));
                if (n < 0) {
                    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                        continue;
                    }
                    goto done;
                }
                if (n == 0) {
                    if (pos > 0) {
                        got_line = true;
                    }
                    break;
                }
                rx_pos = 0;
                rx_len = (size_t)n;
                last_activity_ms = SDL_GetTicks();
            }

            while (rx_pos < rx_len) {
                const char ch = rxbuf[rx_pos++];
                if (ch == '\0') {
                    has_nul = true;
                    continue;
                }
                if (ch == '\n') {
                    got_line = true;
                    break;
                }
                if (ch != '\r') {
                    if (pos < AUTOMATION_MAX_LINE_BYTES) {
                        line[pos++] = ch;
                    } else {
                        overflow = true;
                    }
                }
            }
            if (got_line) {
                break;
            }
        }

        if (!got_line) {
            break;
        }
        line[pos] = '\0';

        char *resp = overflow ? automation_make_error_json("request_too_large")
                              : (has_nul ? automation_make_error_json("invalid_request")
                                         : automation_handle_request_line(NULL, line));
        if (resp) {
            const size_t rlen = SDL_strlen(resp);
            const char nl = '\n';
            const bool ok_send = automation_posix_send_all(cfd, resp, rlen) &&
                                 automation_posix_send_all(cfd, &nl, 1u);
            SDL_free(resp);
            if (!ok_send) {
                break;
            }
        }
    }

done:
    SDL_free(line);
}

static int SDLCALL automation_ipc_thread_fn(void *data)
{
    (void)data;
    while (SDL_GetAtomicInt(&g_auto.stop_requested) == 0) {
        struct pollfd pfd;
        pfd.fd = g_auto.listen_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        const int pr = poll(&pfd, 1, 25);
        if (pr <= 0) {
            continue;
        }
        const int cfd = accept(g_auto.listen_fd, NULL, NULL);
        if (cfd >= 0) {
            automation_posix_serve_client(cfd);
            close(cfd);
        }
    }
    return 0;
}

#else

static int SDLCALL automation_ipc_thread_fn(void *data)
{
    (void)data;
    return 0;
}

#endif

/* ========================================================================= */
/* Public & Internal Lifecycle APIs                                          */
/* ========================================================================= */

bool SDL_AutomationIsCompiledIn(void)
{
    return true;
}

bool SDL_StartAutomationBridge(const SDL_AutomationBridgeConfig *config)
{
    if (!config) {
        return SDL_InvalidParamError("config");
    }
    if (!automation_ensure_locks()) {
        return false;
    }

    SDL_LockMutex(g_auto.lock);
    if (SDL_GetAtomicInt(&g_auto.active) != 0) {
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("SDL-SZ Automation Bridge is already running");
    }

    /* Validate or auto-generate per-session secret token */
    char token_buf[AUTOMATION_MAX_TOKEN];
    SDL_zeroa(token_buf);
    if (config->auth_token && config->auth_token[0]) {
        if (SDL_strlen(config->auth_token) >= sizeof(token_buf)) {
            SDL_UnlockMutex(g_auto.lock);
            return SDL_SetError("Automation auth_token exceeds maximum length");
        }
        SDL_strlcpy(token_buf, config->auth_token, sizeof(token_buf));
    } else if (config->auto_generate_token) {
        Uint8 raw[16];
        (void)automation_random_bytes(raw, sizeof(raw));
        automation_hex_encode(raw, sizeof(raw), token_buf, sizeof(token_buf));
    } else {
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Automation bridge requires a non-empty auth_token or auto_generate_token=true");
    }

    /* Validate or auto-generate local-only IPC endpoint */
    char ep_buf[AUTOMATION_MAX_ENDPOINT];
    SDL_zeroa(ep_buf);
    bool created_auto_dir = false;
#if !defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_EMSCRIPTEN)
    char auto_dir_buf[AUTOMATION_MAX_ENDPOINT];
    SDL_zeroa(auto_dir_buf);
#endif
    if (config->endpoint && config->endpoint[0]) {
        SDL_strlcpy(ep_buf, config->endpoint, sizeof(ep_buf));
    } else {
        Uint8 rnd[6];
        char rhex[13];
        (void)automation_random_bytes(rnd, sizeof(rnd));
        automation_hex_encode(rnd, sizeof(rnd), rhex, sizeof(rhex));
#ifdef SDL_PLATFORM_WINDOWS
        SDL_snprintf(ep_buf, sizeof(ep_buf), "\\\\.\\pipe\\sdl-sz-auto-%lu-%s", (unsigned long)GetCurrentProcessId(), rhex);
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
        SDL_snprintf(auto_dir_buf, sizeof(auto_dir_buf), "/tmp/sdl-sz-auto-%d-%s", (int)getpid(), rhex);
        if (mkdir(auto_dir_buf, 0700) != 0) {
            SDL_UnlockMutex(g_auto.lock);
            return SDL_SetError("Failed to create private AF_UNIX directory at %s", auto_dir_buf);
        }
        created_auto_dir = true;
        SDL_snprintf(ep_buf, sizeof(ep_buf), "%s/auto.sock", auto_dir_buf);
#else
        SDL_snprintf(ep_buf, sizeof(ep_buf), "/tmp/sdl-sz-auto-%d-%s.sock", (int)getpid(), rhex);
#endif
    }
    (void)created_auto_dir;

    if (!automation_validate_local_endpoint(ep_buf)) {
#if !defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_EMSCRIPTEN)
        if (created_auto_dir) {
            (void)rmdir(auto_dir_buf);
        }
#endif
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Automation endpoint must be a valid local Named Pipe (\\\\.\\pipe\\...) or AF_UNIX socket path");
    }

    SDL_strlcpy(g_auto.endpoint, ep_buf, sizeof(g_auto.endpoint));
    SDL_strlcpy(g_auto.token, token_buf, sizeof(g_auto.token));
    g_auto.max_frame_bytes = config->max_frame_bytes ? config->max_frame_bytes : AUTOMATION_DEFAULT_MAX_FRAME;
    SDL_SetAtomicInt(&g_auto.stop_requested, 0);

#ifdef SDL_PLATFORM_WINDOWS
    g_auto.stop_event = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!g_auto.stop_event) {
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Failed to create automation stop event");
    }
    g_auto.pipe_handle = automation_win_create_pipe(g_auto.endpoint);
    if (g_auto.pipe_handle == INVALID_HANDLE_VALUE) {
        CloseHandle(g_auto.stop_event);
        g_auto.stop_event = NULL;
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Failed to create exclusive owner-only Named Pipe at %s", g_auto.endpoint);
    }
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        if (created_auto_dir) {
            (void)rmdir(auto_dir_buf);
        }
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Failed to create AF_UNIX socket");
    }
    struct sockaddr_un addr;
    SDL_zero(addr);
    addr.sun_family = AF_UNIX;
    if (SDL_strlen(g_auto.endpoint) >= sizeof(addr.sun_path)) {
        close(fd);
        if (created_auto_dir) {
            (void)rmdir(auto_dir_buf);
        }
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("AF_UNIX socket path exceeds sun_path limit");
    }
    SDL_strlcpy(addr.sun_path, g_auto.endpoint, sizeof(addr.sun_path));
    if (!created_auto_dir) {
        struct stat lst;
        if (lstat(g_auto.endpoint, &lst) == 0) {
            if (S_ISSOCK(lst.st_mode)) {
                (void)unlink(g_auto.endpoint);
            } else {
                close(fd);
                SDL_UnlockMutex(g_auto.lock);
                return SDL_SetError("Refusing to overwrite non-socket file at %s", g_auto.endpoint);
            }
        }
    }
    (void)fchmod(fd, 0600);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        if (created_auto_dir) {
            (void)rmdir(auto_dir_buf);
        }
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Failed to bind AF_UNIX socket at %s", g_auto.endpoint);
    }
    (void)chmod(g_auto.endpoint, 0600);
    if (listen(fd, 4) != 0) {
        close(fd);
        (void)unlink(g_auto.endpoint);
        if (created_auto_dir) {
            (void)rmdir(auto_dir_buf);
        }
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Failed to listen on AF_UNIX socket");
    }
    g_auto.listen_fd = fd;
    g_auto.unlinked_socket = false;
    SDL_strlcpy(g_auto.auto_socket_dir, created_auto_dir ? auto_dir_buf : "", sizeof(g_auto.auto_socket_dir));
#endif

    SDL_SetAtomicInt(&g_auto.active, 1);
    g_auto.ipc_thread = SDL_CreateThread(automation_ipc_thread_fn, "SDL_SZ_Automation", NULL);
    if (!g_auto.ipc_thread) {
        SDL_SetAtomicInt(&g_auto.active, 0);
#ifdef SDL_PLATFORM_WINDOWS
        if (g_auto.pipe_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(g_auto.pipe_handle);
            g_auto.pipe_handle = INVALID_HANDLE_VALUE;
        }
        CloseHandle(g_auto.stop_event);
        g_auto.stop_event = NULL;
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
        close(g_auto.listen_fd);
        g_auto.listen_fd = -1;
        (void)unlink(g_auto.endpoint);
        if (g_auto.auto_socket_dir[0]) {
            (void)rmdir(g_auto.auto_socket_dir);
            g_auto.auto_socket_dir[0] = '\0';
        }
#endif
        SDL_UnlockMutex(g_auto.lock);
        return false;
    }

    SDL_UnlockMutex(g_auto.lock);
    return true;
}

void SDL_StopAutomationBridge(void)
{
    if (!automation_enter_in_flight()) {
        return;
    }

    SDL_Thread *thr = NULL;
    SDL_LockMutex(g_auto.lock);
    if (SDL_GetAtomicInt(&g_auto.active) == 0 && !g_auto.ipc_thread) {
        SDL_UnlockMutex(g_auto.lock);
        automation_leave_in_flight();
        return;
    }
    SDL_SetAtomicInt(&g_auto.stop_requested, 1);
#ifdef SDL_PLATFORM_WINDOWS
    if (g_auto.stop_event) {
        SetEvent(g_auto.stop_event);
    }
#endif
    thr = g_auto.ipc_thread;
    g_auto.ipc_thread = NULL;
    SDL_UnlockMutex(g_auto.lock);

    /* Wake any blocked main-thread marshal wait */
    SDL_LockMutex(g_auto.req_lock);
    SDL_BroadcastCondition(g_auto.req_cond);
    SDL_UnlockMutex(g_auto.req_lock);

    if (thr) {
        SDL_WaitThread(thr, NULL);
    }

    SDL_LockMutex(g_auto.lock);
#ifdef SDL_PLATFORM_WINDOWS
    if (g_auto.pipe_handle != INVALID_HANDLE_VALUE && g_auto.pipe_handle != NULL) {
        CloseHandle(g_auto.pipe_handle);
        g_auto.pipe_handle = INVALID_HANDLE_VALUE;
    }
    if (g_auto.stop_event) {
        CloseHandle(g_auto.stop_event);
        g_auto.stop_event = NULL;
    }
#elif !defined(SDL_PLATFORM_EMSCRIPTEN)
    if (g_auto.listen_fd >= 0) {
        close(g_auto.listen_fd);
        g_auto.listen_fd = -1;
    }
    if (g_auto.endpoint[0] && !g_auto.unlinked_socket) {
        (void)unlink(g_auto.endpoint);
        g_auto.unlinked_socket = true;
    }
    if (g_auto.auto_socket_dir[0]) {
        (void)rmdir(g_auto.auto_socket_dir);
        g_auto.auto_socket_dir[0] = '\0';
    }
#endif
    SDL_SetAtomicInt(&g_auto.active, 0);
    SDL_SetAtomicInt(&SDL_sz_automation_pending_requests, 0);
    SDL_zeroa(g_auto.token);
    SDL_zeroa(g_auto.endpoint);
    SDL_UnlockMutex(g_auto.lock);
    automation_leave_in_flight();
}

bool SDL_AutomationIsActive(void)
{
    return SDL_GetAtomicInt(&g_auto.active) != 0;
}

bool SDL_GetAutomationEndpoint(char *buf, size_t maxlen)
{
    if (!buf || maxlen == 0) {
        return SDL_InvalidParamError("buf");
    }
    if (!automation_enter_in_flight()) {
        buf[0] = '\0';
        return SDL_SetError("SDL-SZ Automation Bridge is not active");
    }
    if (SDL_GetAtomicInt(&g_auto.active) == 0) {
        automation_leave_in_flight();
        buf[0] = '\0';
        return SDL_SetError("SDL-SZ Automation Bridge is not active");
    }
    SDL_LockMutex(g_auto.lock);
    SDL_strlcpy(buf, g_auto.endpoint, maxlen);
    SDL_UnlockMutex(g_auto.lock);
    automation_leave_in_flight();
    return true;
}

bool SDL_GetAutomationToken(char *buf, size_t maxlen)
{
    if (!buf || maxlen == 0) {
        return SDL_InvalidParamError("buf");
    }
    if (!automation_enter_in_flight()) {
        buf[0] = '\0';
        return SDL_SetError("SDL-SZ Automation Bridge is not active");
    }
    if (SDL_GetAtomicInt(&g_auto.active) == 0) {
        automation_leave_in_flight();
        buf[0] = '\0';
        return SDL_SetError("SDL-SZ Automation Bridge is not active");
    }
    SDL_LockMutex(g_auto.lock);
    SDL_strlcpy(buf, g_auto.token, maxlen);
    SDL_UnlockMutex(g_auto.lock);
    automation_leave_in_flight();
    return true;
}

bool SDL_RegisterAutomationState(const char *namespace_name, SDL_PropertiesID props)
{
    if (!namespace_name || !namespace_name[0]) {
        return SDL_InvalidParamError("namespace_name");
    }
    if (!automation_ensure_locks()) {
        return false;
    }
    SDL_LockMutex(g_auto.lock);
    int free_idx = -1;
    for (int i = 0; i < AUTOMATION_MAX_STATE_NAMESPACES; ++i) {
        if (g_auto.states[i].used && SDL_strcmp(g_auto.states[i].name, namespace_name) == 0) {
            if (props == 0) {
                g_auto.states[i].used = false;
                g_auto.states[i].props = 0;
                g_auto.states[i].name[0] = '\0';
            } else {
                g_auto.states[i].props = props;
            }
            SDL_UnlockMutex(g_auto.lock);
            return true;
        }
        if (!g_auto.states[i].used && free_idx < 0) {
            free_idx = i;
        }
    }
    if (props == 0) {
        SDL_UnlockMutex(g_auto.lock);
        return true;
    }
    if (free_idx < 0) {
        SDL_UnlockMutex(g_auto.lock);
        return SDL_SetError("Maximum automation state namespaces reached");
    }
    g_auto.states[free_idx].used = true;
    SDL_strlcpy(g_auto.states[free_idx].name, namespace_name, sizeof(g_auto.states[free_idx].name));
    g_auto.states[free_idx].props = props;
    SDL_UnlockMutex(g_auto.lock);
    return true;
}

bool SDL_RegisterAutomationRenderer(SDL_Renderer *renderer)
{
    if (!automation_ensure_locks()) {
        return false;
    }
    SDL_LockMutex(g_auto.lock);
    g_auto.capture_renderer = renderer;
    SDL_UnlockMutex(g_auto.lock);
    return true;
}

bool SDL_RegisterAutomationSurface(SDL_Surface *surface)
{
    if (!automation_ensure_locks()) {
        return false;
    }
    SDL_LockMutex(g_auto.lock);
    g_auto.capture_surface = surface;
    SDL_UnlockMutex(g_auto.lock);
    return true;
}

bool SDL_RegisterAutomationCaptureCallback(SDL_AutomationCaptureCallback callback, void *userdata)
{
    if (!automation_ensure_locks()) {
        return false;
    }
    SDL_LockMutex(g_auto.lock);
    g_auto.capture_callback = callback;
    g_auto.capture_userdata = userdata;
    SDL_UnlockMutex(g_auto.lock);
    return true;
}

int SDL_PumpAutomationRequests(void)
{
    if (SDL_GetAtomicInt(&SDL_sz_automation_pending_requests) <= 0) {
        return 0;
    }
    if (!automation_enter_in_flight()) {
        return 0;
    }

    int serviced = 0;
    SDL_LockMutex(g_auto.req_lock);
    if (g_auto.req_in_flight && !g_auto.req_executing && !g_auto.req_done && g_auto.req_kind != AUTO_REQ_NONE) {
        const AutomationMainReqKind kind = g_auto.req_kind;
        const bool raw_rgba = g_auto.req_capture_rgba;
        const Uint64 seq = g_auto.req_seq;
        g_auto.req_executing = true;
        SDL_UnlockMutex(g_auto.req_lock);

        char *resp = (kind == AUTO_REQ_INTROSPECT)
                         ? automation_exec_introspect_main()
                         : automation_exec_capture_main(raw_rgba);

        SDL_LockMutex(g_auto.req_lock);
        g_auto.req_executing = false;
        if (g_auto.req_in_flight && !g_auto.req_done && g_auto.req_seq == seq) {
            g_auto.req_response_json = resp;
            g_auto.req_done = true;
            if (SDL_GetAtomicInt(&SDL_sz_automation_pending_requests) > 0) {
                SDL_AddAtomicInt(&SDL_sz_automation_pending_requests, -1);
            }
            serviced = 1;
            SDL_BroadcastCondition(g_auto.req_cond);
        } else {
            SDL_free(resp);
        }
    }
    SDL_UnlockMutex(g_auto.req_lock);
    automation_leave_in_flight();
    return serviced;
}

bool SDL_ExecuteAutomationCommand(const char *auth_token, const char *request_json, char **response_json_out)
{
    if (!request_json || !response_json_out) {
        return SDL_InvalidParamError(!request_json ? "request_json" : "response_json_out");
    }
    *response_json_out = NULL;
    if (!automation_enter_in_flight()) {
        return SDL_SetError("SDL-SZ Automation Bridge is not active");
    }
    if (SDL_GetAtomicInt(&g_auto.active) == 0) {
        automation_leave_in_flight();
        return SDL_SetError("SDL-SZ Automation Bridge is not active");
    }
    char *resp = automation_handle_request_line(auth_token, request_json);
    automation_leave_in_flight();
    if (!resp) {
        return SDL_OutOfMemory();
    }
    *response_json_out = resp;
    return true;
}

void SDL_InitAutomationFromHints(void)
{
    const char *ep = SDL_GetHint(SDL_HINT_SZ_AUTOMATION_ENDPOINT);
    const char *tok = SDL_GetHint(SDL_HINT_SZ_AUTOMATION_TOKEN);
    if (ep && ep[0] && tok && tok[0]) {
        SDL_AutomationBridgeConfig cfg;
        SDL_zero(cfg);
        cfg.endpoint = ep;
        cfg.auth_token = tok;
        (void)SDL_StartAutomationBridge(&cfg);
    }
}

void SDL_QuitAutomation(void)
{
    SDL_StopAutomationBridge();
    if (SDL_ShouldQuit(&g_auto_init)) {
        SDL_SetAtomicInt(&g_auto_ready, 0);
        while (SDL_GetAtomicInt(&g_auto_in_flight) > 0) {
            SDL_CPUPauseInstruction();
        }
        if (g_auto.lock) {
            SDL_LockMutex(g_auto.lock);
            g_auto.capture_renderer = NULL;
            g_auto.capture_surface = NULL;
            g_auto.capture_callback = NULL;
            g_auto.capture_userdata = NULL;
            SDL_zeroa(g_auto.states);
            SDL_UnlockMutex(g_auto.lock);
            SDL_DestroyMutex(g_auto.lock);
            g_auto.lock = NULL;
        }
        if (g_auto.req_cond) {
            SDL_DestroyCondition(g_auto.req_cond);
            g_auto.req_cond = NULL;
        }
        if (g_auto.req_lock) {
            SDL_DestroyMutex(g_auto.req_lock);
            g_auto.req_lock = NULL;
        }
        SDL_SetInitialized(&g_auto_init, false);
    }
}

#endif /* SDL_SZ_AUTOMATION_BRIDGE */
