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

#include <SDL3/SDL.h>
#include "regression.h"

#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

static int b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

static Uint8 *decode_base64_field(const char *json, size_t *out_len)
{
    *out_len = 0;
    const char *key = "\"data_base64\":\"";
    const char *p = SDL_strstr(json, key);
    if (!p) {
        return NULL;
    }
    p += SDL_strlen(key);
    const char *end = SDL_strchr(p, '"');
    if (!end || end <= p) {
        return NULL;
    }
    const size_t slen = (size_t)(end - p);
    Uint8 *out = (Uint8 *)SDL_malloc((slen * 3u) / 4u + 4u);
    if (!out) {
        return NULL;
    }
    size_t o = 0;
    for (size_t i = 0; i + 3u < slen; i += 4u) {
        const int a = b64_val(p[i]);
        const int b = b64_val(p[i + 1]);
        const int c = (p[i + 2] == '=') ? 0 : b64_val(p[i + 2]);
        const int d = (p[i + 3] == '=') ? 0 : b64_val(p[i + 3]);
        if (a < 0 || b < 0 || c < 0 || d < 0) {
            SDL_free(out);
            return NULL;
        }
        const Uint32 v = ((Uint32)a << 18) | ((Uint32)b << 12) | ((Uint32)c << 6) | (Uint32)d;
        out[o++] = (Uint8)((v >> 16) & 0xFFu);
        if (p[i + 2] != '=') {
            out[o++] = (Uint8)((v >> 8) & 0xFFu);
        }
        if (p[i + 3] != '=') {
            out[o++] = (Uint8)(v & 0xFFu);
        }
    }
    *out_len = o;
    return out;
}

static SDL_Surface *SDLCALL mock_gpu_capture_cb(void *userdata)
{
    SDL_Surface *src = (SDL_Surface *)userdata;
    return src ? SDL_DuplicateSurface(src) : NULL;
}

/* ------------------------------------------------------------------------- */
/* Case 1: Compile-time Gate & Local-Only Endpoint Security                  */
/* ------------------------------------------------------------------------- */

static void compile_time_gate_and_endpoint_validation(void)
{
    SDL_AutomationBridgeConfig cfg;
    SDL_zero(cfg);

    if (!SDL_AutomationIsCompiledIn()) {
        /* Default release build: must cleanly fail and remain inactive */
        cfg.auth_token = "release-token";
        CHECK(!SDL_StartAutomationBridge(&cfg));
        CHECK(!SDL_AutomationIsActive());
        char buf[64];
        CHECK(!SDL_GetAutomationEndpoint(buf, sizeof(buf)));
        CHECK(!SDL_GetAutomationToken(buf, sizeof(buf)));
        char *resp = NULL;
        CHECK(!SDL_ExecuteAutomationCommand("release-token", "{\"cmd\":\"ping\"}", &resp));
        CHECK(resp == NULL);
        SDL_StopAutomationBridge();
        return;
    }

    /* Compiled in: reject missing token when auto_generate_token is false */
    CHECK(!SDL_StartAutomationBridge(&cfg));
    CHECK(!SDL_AutomationIsActive());

    /* Reject any network/TCP/HTTP/UNC endpoints strictly */
    cfg.auth_token = "unit-test-secret";
    cfg.endpoint = "tcp://127.0.0.1:4444";
    CHECK(!SDL_StartAutomationBridge(&cfg));
    cfg.endpoint = "http://localhost:8080/auto";
    CHECK(!SDL_StartAutomationBridge(&cfg));
#ifdef SDL_PLATFORM_WINDOWS
    cfg.endpoint = "\\\\remotehost\\pipe\\sdl-sz-evil";
    CHECK(!SDL_StartAutomationBridge(&cfg));
    cfg.endpoint = "\\\\.\\pipe\\sub\\dir\\evil";
    CHECK(!SDL_StartAutomationBridge(&cfg));
#else
    cfg.endpoint = "127.0.0.1:8080";
    CHECK(!SDL_StartAutomationBridge(&cfg));
    cfg.endpoint = "/tmp/../sdl-sz-traversal.sock";
    CHECK(!SDL_StartAutomationBridge(&cfg));
#endif

    /* Auto-generate CSPRNG token and local endpoint */
    SDL_zero(cfg);
    cfg.auto_generate_token = true;
    REQUIRE(SDL_StartAutomationBridge(&cfg));
    CHECK(SDL_AutomationIsActive());

    char ep[256], tok[128];
    REQUIRE(SDL_GetAutomationEndpoint(ep, sizeof(ep)));
    REQUIRE(SDL_GetAutomationToken(tok, sizeof(tok)));
    CHECK(SDL_strlen(ep) > 8u);
    CHECK(SDL_strlen(tok) == 32u);

    SDL_StopAutomationBridge();
    CHECK(!SDL_AutomationIsActive());

    /* Regression: 127-char auth token MUST NOT be bypassable via suffix truncation in JSON token parsing */
    char max_tok[128];
    SDL_memset(max_tok, 'A', 127u);
    max_tok[127] = '\0';
    SDL_zero(cfg);
    cfg.auth_token = max_tok;
    REQUIRE(SDL_StartAutomationBridge(&cfg));

    char attack_req[256];
    SDL_snprintf(attack_req, sizeof(attack_req), "{\"token\":\"%sEVIL_SUFFIX\",\"cmd\":\"ping\"}", max_tok);
    char *attack_resp = NULL;
    REQUIRE(SDL_ExecuteAutomationCommand(NULL, attack_req, &attack_resp));
    REQUIRE(attack_resp != NULL);
    CHECK(SDL_strstr(attack_resp, "\"ok\":false") != NULL);
    CHECK(SDL_strstr(attack_resp, "\"unauthorized\"") != NULL);
    SDL_free(attack_resp);

    char valid_req[256];
    SDL_snprintf(valid_req, sizeof(valid_req), "{\"token\":\"%s\",\"cmd\":\"ping\"}", max_tok);
    char *valid_resp = NULL;
    REQUIRE(SDL_ExecuteAutomationCommand(NULL, valid_req, &valid_resp));
    REQUIRE(valid_resp != NULL);
    CHECK(SDL_strstr(valid_resp, "\"ok\":true") != NULL);
    SDL_free(valid_resp);

    SDL_StopAutomationBridge();
    CHECK(!SDL_AutomationIsActive());
}

/* ------------------------------------------------------------------------- */
/* Case 2: Auth, Introspection, Input Injection + FlightRecorder, Capture    */
/* ------------------------------------------------------------------------- */

static void in_process_auth_introspect_input_and_capture(void)
{
    if (!SDL_AutomationIsCompiledIn()) {
        SKIP("Automation bridge compiled out (-DSDL_SZ_AUTOMATION_BRIDGE=OFF)");
    }

    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));

    SDL_Window *win = SDL_CreateWindow("SDL-SZ AutoWin", 320, 240, 0);
    REQUIRE(win != NULL);

    SDL_Surface *surf = SDL_CreateSurface(16, 12, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(surf != NULL);
    /* Paint deterministic pixel pattern: solid (0x11, 0x22, 0x33, 0xFF) with bright red top-left pixel */
    Uint8 *px = (Uint8 *)surf->pixels;
    for (int y = 0; y < surf->h; ++y) {
        for (int x = 0; x < surf->w; ++x) {
            Uint8 *p = px + (size_t)y * (size_t)surf->pitch + (size_t)x * 4u;
            p[0] = (x == 0 && y == 0) ? 0xFEu : 0x11u;
            p[1] = (x == 0 && y == 0) ? 0x05u : 0x22u;
            p[2] = (x == 0 && y == 0) ? 0x09u : 0x33u;
            p[3] = 0xFFu;
        }
    }

    SDL_PropertiesID game_props = SDL_CreateProperties();
    REQUIRE(game_props != 0);
    REQUIRE(SDL_SetStringProperty(game_props, "scene", "boss_arena"));
    REQUIRE(SDL_SetNumberProperty(game_props, "hp", 87));
    REQUIRE(SDL_SetFloatProperty(game_props, "speed", 12.5f));
    REQUIRE(SDL_SetFloatProperty(game_props, "huge", 1.5e38f));
    REQUIRE(SDL_SetFloatProperty(game_props, "nanval", SDL_sqrtf(-1.0f)));
    REQUIRE(SDL_SetBooleanProperty(game_props, "paused", false));

    SDL_AutomationBridgeConfig cfg;
    SDL_zero(cfg);
    cfg.auth_token = "super-secret-token-999";
    REQUIRE(SDL_StartAutomationBridge(&cfg));
    REQUIRE(SDL_RegisterAutomationState("game", game_props));
    REQUIRE(SDL_RegisterAutomationSurface(surf));

    /* 1. Unauthorized token rejection */
    char *resp = NULL;
    REQUIRE(SDL_ExecuteAutomationCommand("wrong-token", "{\"cmd\":\"ping\"}", &resp));
    REQUIRE(resp != NULL);
    CHECK(SDL_strstr(resp, "\"ok\":false") != NULL);
    CHECK(SDL_strstr(resp, "\"unauthorized\"") != NULL);
    SDL_free(resp);

    /* 2. Authorized ping */
    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999", "{\"cmd\":\"ping\"}", &resp));
    REQUIRE(resp != NULL);
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    CHECK(SDL_strstr(resp, "\"simd_backend\"") != NULL);
    SDL_free(resp);

    /* 3. Live introspection (window + X-Ray + custom properties + audio RMS) */
    const bool xray_ok = SDL_XRayEnable(SDL_XRAY_FLAG_ALL);
    if (xray_ok) {
        SDL_XRayMarkFrame();
    }
    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999", "{\"cmd\":\"introspect\"}", &resp));
    REQUIRE(resp != NULL);
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    CHECK(SDL_strstr(resp, "\"SDL-SZ AutoWin\"") != NULL);
    CHECK(SDL_strstr(resp, "\"boss_arena\"") != NULL);
    CHECK(SDL_strstr(resp, "\"hp\":87") != NULL);
    CHECK(SDL_strstr(resp, "\"paused\":false") != NULL);
    CHECK(SDL_strstr(resp, "\"xray\"") != NULL);
    CHECK(SDL_strstr(resp, "\"latency\"") != NULL);
    CHECK(SDL_strstr(resp, "\"audio\"") != NULL);
    SDL_free(resp);
    if (xray_ok) {
        SDL_XRayDisable();
    }

    /* 4. Deterministic virtual input injection + FlightRecorder integration */
    REQUIRE(SDL_StartFlightRingBuffer(NULL));
    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999",
        "{\"cmd\":\"inject_input\",\"input\":\"key\",\"scancode\":4,\"key\":97,\"down\":true}", &resp));
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    SDL_free(resp);

    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999",
        "{\"cmd\":\"inject_input\",\"input\":\"mouse_motion\",\"x\":123.5,\"y\":45.25,\"xrel\":3.0,\"yrel\":-2.0}", &resp));
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    SDL_free(resp);

    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999",
        "{\"cmd\":\"inject_input\",\"input\":\"gamepad_button\",\"which\":1,\"button\":0,\"down\":true}", &resp));
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    SDL_free(resp);

    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999",
        "{\"cmd\":\"inject_input\",\"input\":\"touch\",\"action\":\"down\",\"touch_id\":1,\"finger_id\":2,\"x\":0.5,\"y\":0.25,\"pressure\":0.9}", &resp));
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    SDL_free(resp);

    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999",
        "{\"cmd\":\"flight_recorder\",\"action\":\"marker\",\"label\":\"ai_agent_step_1\"}", &resp));
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    SDL_free(resp);

    bool saw_key = false, saw_mouse = false, saw_pad = false, saw_touch = false;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_A) {
            saw_key = true;
        } else if (ev.type == SDL_EVENT_MOUSE_MOTION && SDL_fabsf(ev.motion.x - 123.5f) < 0.01f) {
            saw_mouse = true;
        } else if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == 0) {
            saw_pad = true;
        } else if (ev.type == SDL_EVENT_FINGER_DOWN && ev.tfinger.fingerID == 2) {
            saw_touch = true;
        }
    }
    CHECK(saw_key);
    CHECK(saw_mouse);
    CHECK(saw_pad);
    CHECK(saw_touch);
    CHECK(SDL_StopFlightRecorder());

    /* 5. Direct framebuffer capture: raw RGBA */
    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999", "{\"cmd\":\"capture_frame\",\"format\":\"rgba\"}", &resp));
    REQUIRE(resp != NULL);
    CHECK(SDL_strstr(resp, "\"ok\":true") != NULL);
    CHECK(SDL_strstr(resp, "\"width\":16") != NULL);
    CHECK(SDL_strstr(resp, "\"height\":12") != NULL);
    size_t rgba_len = 0;
    Uint8 *rgba = decode_base64_field(resp, &rgba_len);
    REQUIRE(rgba != NULL);
    CHECK_INT(rgba_len, 16u * 12u * 4u);
    CHECK_INT(rgba[0], 0xFE);
    CHECK_INT(rgba[1], 0x05);
    CHECK_INT(rgba[2], 0x09);
    CHECK_INT(rgba[3], 0xFF);
    CHECK_INT(rgba[4], 0x11);
    CHECK_INT(rgba[5], 0x22);
    CHECK_INT(rgba[6], 0x33);
    SDL_free(rgba);
    SDL_free(resp);

    /* 6. Direct framebuffer capture: PNG via custom SDL_GPU-style capture callback */
    REQUIRE(SDL_RegisterAutomationCaptureCallback(mock_gpu_capture_cb, surf));
    REQUIRE(SDL_ExecuteAutomationCommand("super-secret-token-999", "{\"cmd\":\"capture_frame\",\"format\":\"png\"}", &resp));
    REQUIRE(resp != NULL);
    CHECK(SDL_strstr(resp, "\"format\":\"png\"") != NULL);
    size_t png_len = 0;
    Uint8 *png = decode_base64_field(resp, &png_len);
    REQUIRE(png != NULL && png_len > 8u);
    CHECK_INT(png[0], 0x89);
    CHECK_INT(png[1], 'P');
    CHECK_INT(png[2], 'N');
    CHECK_INT(png[3], 'G');
    SDL_IOStream *png_io = SDL_IOFromConstMem(png, png_len);
    REQUIRE(png_io != NULL);
    SDL_Surface *decoded = SDL_LoadPNG_IO(png_io, true);
    REQUIRE(decoded != NULL);
    CHECK_INT(decoded->w, 16);
    CHECK_INT(decoded->h, 12);
    SDL_DestroySurface(decoded);
    SDL_free(png);
    SDL_free(resp);

    REQUIRE(SDL_RegisterAutomationCaptureCallback(NULL, NULL));
    REQUIRE(SDL_RegisterAutomationSurface(NULL));
    REQUIRE(SDL_RegisterAutomationState("game", 0));
    SDL_StopAutomationBridge();
    SDL_DestroyProperties(game_props);
    SDL_DestroySurface(surf);
    SDL_DestroyWindow(win);
    SDL_Quit();
}

/* ------------------------------------------------------------------------- */
/* Case 3: Real OS Local IPC (Windows Named Pipe / POSIX AF_UNIX 0600) E2E   */
/* ------------------------------------------------------------------------- */

typedef struct IpcClientCtx
{
    char endpoint[256];
    char token[128];
    bool ok_unauth_rejected;
    bool ok_nul_rejected;
    bool ok_ping;
    bool ok_inject;
    bool ok_introspect;
    bool ok_capture_png;
    SDL_AtomicInt done;
} IpcClientCtx;

#ifdef SDL_PLATFORM_WINDOWS
static bool ipc_roundtrip(HANDLE h, const char *req_line, char *out, size_t cap)
{
    DWORD written = 0;
    const DWORD wlen = (DWORD)SDL_strlen(req_line);
    if (!WriteFile(h, req_line, wlen, &written, NULL) || written != wlen) {
        return false;
    }
    size_t pos = 0;
    while (pos + 1u < cap) {
        char ch = 0;
        DWORD nread = 0;
        if (!ReadFile(h, &ch, 1, &nread, NULL) || nread == 0) {
            break;
        }
        if (ch == '\n') {
            break;
        }
        out[pos++] = ch;
    }
    out[pos] = '\0';
    return pos > 0;
}
#else
static bool ipc_roundtrip(int fd, const char *req_line, char *out, size_t cap)
{
    const size_t wlen = SDL_strlen(req_line);
    size_t sent = 0;
    while (sent < wlen) {
        const ssize_t w = write(fd, req_line + sent, wlen - sent);
        if (w <= 0) {
            return false;
        }
        sent += (size_t)w;
    }
    size_t pos = 0;
    while (pos + 1u < cap) {
        char ch = 0;
        const ssize_t n = read(fd, &ch, 1);
        if (n <= 0) {
            break;
        }
        if (ch == '\n') {
            break;
        }
        out[pos++] = ch;
    }
    out[pos] = '\0';
    return pos > 0;
}
#endif

static int SDLCALL ipc_client_thread_fn(void *data)
{
    IpcClientCtx *ctx = (IpcClientCtx *)data;
    char *resp = (char *)SDL_malloc(128u * 1024u);
    if (!resp) {
        SDL_SetAtomicInt(&ctx->done, 1);
        return 1;
    }

#ifdef SDL_PLATFORM_WINDOWS
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 50; ++attempt) {
        h = CreateFileA(ctx->endpoint, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            break;
        }
        SDL_Delay(10);
    }
    if (h != INVALID_HANDLE_VALUE) {
#else
    int h = -1;
    for (int attempt = 0; attempt < 50; ++attempt) {
        const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd >= 0) {
            struct sockaddr_un addr;
            SDL_zero(addr);
            addr.sun_family = AF_UNIX;
            SDL_strlcpy(addr.sun_path, ctx->endpoint, sizeof(addr.sun_path));
            if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
                h = fd;
                break;
            }
            close(fd);
        }
        SDL_Delay(10);
    }
    if (h >= 0) {
#endif
        char req[512];

        /* 1. Unauthenticated rejected */
        if (ipc_roundtrip(h, "{\"token\":\"bad\",\"cmd\":\"ping\"}\n", resp, 128u * 1024u)) {
            ctx->ok_unauth_rejected = (SDL_strstr(resp, "\"unauthorized\"") != NULL);
        }

        /* 1b. Embedded NUL byte rejected cleanly (request smuggling regression) */
        {
            char nul_req[128];
            const int n1 = SDL_snprintf(nul_req, sizeof(nul_req), "{\"token\":\"%s\",\"cmd\":\"ping\"}", ctx->token);
            if (n1 > 0 && (size_t)n1 + 3u < sizeof(nul_req)) {
                nul_req[n1] = '\0';
                nul_req[n1 + 1] = 'X';
                nul_req[n1 + 2] = '\n';
#ifdef SDL_PLATFORM_WINDOWS
                DWORD nw = 0;
                if (WriteFile(h, nul_req, (DWORD)(n1 + 3), &nw, NULL) && nw == (DWORD)(n1 + 3)) {
                    size_t pos = 0;
                    while (pos + 1u < 1024u) {
                        char ch = 0;
                        DWORD nr = 0;
                        if (!ReadFile(h, &ch, 1, &nr, NULL) || nr == 0 || ch == '\n') {
                            break;
                        }
                        resp[pos++] = ch;
                    }
                    resp[pos] = '\0';
                    ctx->ok_nul_rejected = (SDL_strstr(resp, "\"ok\":false") != NULL);
                }
#else
                if (write(h, nul_req, (size_t)(n1 + 3)) == (ssize_t)(n1 + 3)) {
                    size_t pos = 0;
                    while (pos + 1u < 1024u) {
                        char ch = 0;
                        if (read(h, &ch, 1) <= 0 || ch == '\n') {
                            break;
                        }
                        resp[pos++] = ch;
                    }
                    resp[pos] = '\0';
                    ctx->ok_nul_rejected = (SDL_strstr(resp, "\"ok\":false") != NULL);
                }
#endif
            }
        }

        /* 2. Authenticated ping */
        SDL_snprintf(req, sizeof(req), "{\"token\":\"%s\",\"cmd\":\"ping\"}\n", ctx->token);
        if (ipc_roundtrip(h, req, resp, 128u * 1024u)) {
            ctx->ok_ping = (SDL_strstr(resp, "\"ok\":true") != NULL);
        }

        /* 3. Authenticated inject_input */
        SDL_snprintf(req, sizeof(req), "{\"token\":\"%s\",\"cmd\":\"inject_input\",\"input\":\"key\",\"scancode\":5,\"key\":98,\"down\":true}\n", ctx->token);
        if (ipc_roundtrip(h, req, resp, 128u * 1024u)) {
            ctx->ok_inject = (SDL_strstr(resp, "\"ok\":true") != NULL);
        }

        /* 4. Authenticated introspect (marshaled to main thread via SDL_PumpEvents!) */
        SDL_snprintf(req, sizeof(req), "{\"token\":\"%s\",\"cmd\":\"introspect\"}\n", ctx->token);
        if (ipc_roundtrip(h, req, resp, 128u * 1024u)) {
            ctx->ok_introspect = (SDL_strstr(resp, "\"ok\":true") != NULL) && (SDL_strstr(resp, "\"IPC E2E Win\"") != NULL);
        }

        /* 5. Authenticated capture_frame PNG (marshaled to main thread via SDL_PumpEvents!) */
        SDL_snprintf(req, sizeof(req), "{\"token\":\"%s\",\"cmd\":\"capture_frame\",\"format\":\"png\"}\n", ctx->token);
        if (ipc_roundtrip(h, req, resp, 128u * 1024u)) {
            size_t png_len = 0;
            Uint8 *png = decode_base64_field(resp, &png_len);
            if (png && png_len > 8u && png[0] == 0x89u && png[1] == 'P' && png[2] == 'N' && png[3] == 'G') {
                ctx->ok_capture_png = true;
            }
            SDL_free(png);
        }

        /* 6. Send ping and abruptly close socket before reading response (SIGPIPE / broken pipe regression) */
        SDL_snprintf(req, sizeof(req), "{\"token\":\"%s\",\"cmd\":\"ping\"}\n", ctx->token);
#ifdef SDL_PLATFORM_WINDOWS
        {
            DWORD nw = 0;
            (void)WriteFile(h, req, (DWORD)SDL_strlen(req), &nw, NULL);
        }
        CloseHandle(h);
#else
        {
            const ssize_t nw = write(h, req, SDL_strlen(req));
            (void)nw;
        }
        close(h);
#endif
    }

    SDL_free(resp);
    SDL_SetAtomicInt(&ctx->done, 1);
    return 0;
}

static void local_ipc_pipe_or_unix_socket_e2e(void)
{
    if (!SDL_AutomationIsCompiledIn()) {
        SKIP("Automation bridge compiled out (-DSDL_SZ_AUTOMATION_BRIDGE=OFF)");
    }

    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
    SDL_Window *win = SDL_CreateWindow("IPC E2E Win", 640, 480, 0);
    REQUIRE(win != NULL);
    SDL_Surface *surf = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(surf != NULL);
    SDL_memset(surf->pixels, 0xCC, (size_t)surf->pitch * (size_t)surf->h);

    SDL_AutomationBridgeConfig cfg;
    SDL_zero(cfg);
    cfg.auto_generate_token = true;
    REQUIRE(SDL_StartAutomationBridge(&cfg));
    REQUIRE(SDL_RegisterAutomationSurface(surf));

    IpcClientCtx ctx;
    SDL_zero(ctx);
    REQUIRE(SDL_GetAutomationEndpoint(ctx.endpoint, sizeof(ctx.endpoint)));
    REQUIRE(SDL_GetAutomationToken(ctx.token, sizeof(ctx.token)));

#ifndef SDL_PLATFORM_WINDOWS
    /* Verify AF_UNIX socket file permissions are strictly owner-only (0600) */
    struct stat st;
    REQUIRE(stat(ctx.endpoint, &st) == 0);
    CHECK_INT(st.st_mode & 0777, 0600);
#endif

    SDL_Thread *client = SDL_CreateThread(ipc_client_thread_fn, "IPC_Client", &ctx);
    REQUIRE(client != NULL);

    /* Main thread pumps events, automatically servicing marshaled introspect & capture_frame */
    bool saw_injected_b = false;
    const Uint64 deadline = SDL_GetTicks() + 5000u;
    while (SDL_GetAtomicInt(&ctx.done) == 0 && SDL_GetTicks() < deadline) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_B) {
                saw_injected_b = true;
            }
        }
        SDL_Delay(2);
    }
    SDL_WaitThread(client, NULL);

    /* Drain any final event */
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_B) {
            saw_injected_b = true;
        }
    }

    CHECK(ctx.ok_unauth_rejected);
    CHECK(ctx.ok_nul_rejected);
    CHECK(ctx.ok_ping);
    CHECK(ctx.ok_inject);
    CHECK(ctx.ok_introspect);
    CHECK(ctx.ok_capture_png);
    CHECK(saw_injected_b);

    SDL_StopAutomationBridge();
#ifndef SDL_PLATFORM_WINDOWS
    /* Verify socket file was cleanly unlinked on stop */
    CHECK(stat(ctx.endpoint, &st) != 0);
#endif

    SDL_DestroySurface(surf);
    SDL_DestroyWindow(win);
    SDL_Quit();
}

typedef struct ReentrantCaptureCtx
{
    SDL_Surface *surf;
    int calls;
} ReentrantCaptureCtx;

static SDL_Surface *SDLCALL reentrant_capture_cb(void *userdata)
{
    ReentrantCaptureCtx *rc = (ReentrantCaptureCtx *)userdata;
    rc->calls++;
    /* Calling SDL_PumpEvents() inside the capture callback previously triggered
     * infinite recursive re-entry into SDL_PumpAutomationRequests(). */
    SDL_PumpEvents();
    return rc->surf ? SDL_DuplicateSurface(rc->surf) : NULL;
}

typedef struct LargeIpcClientCtx
{
    char endpoint[256];
    char token[128];
    SDL_AtomicInt done;
    bool ok_large_rgba;
    bool ok_second_client;
} LargeIpcClientCtx;

static bool send_and_read_large_line(const char *endpoint, const char *req, char *out_buf, size_t out_cap, size_t *out_len)
{
    *out_len = 0;
#ifdef SDL_PLATFORM_WINDOWS
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 40; ++i) {
        h = CreateFileA(endpoint, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            break;
        }
        SDL_Delay(15);
    }
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD nw = 0;
    const BOOL wok = WriteFile(h, req, (DWORD)SDL_strlen(req), &nw, NULL);
    if (!wok || nw != (DWORD)SDL_strlen(req)) {
        CloseHandle(h);
        return false;
    }
    size_t pos = 0;
    while (pos + 1u < out_cap) {
        char chunk[4096];
        DWORD nr = 0;
        if (!ReadFile(h, chunk, (DWORD)SDL_min(sizeof(chunk), out_cap - 1u - pos), &nr, NULL) || nr == 0) {
            break;
        }
        bool got_nl = false;
        for (DWORD i = 0; i < nr; ++i) {
            if (chunk[i] == '\n') {
                got_nl = true;
                break;
            }
            out_buf[pos++] = chunk[i];
        }
        if (got_nl) {
            break;
        }
    }
    CloseHandle(h);
    out_buf[pos] = '\0';
    *out_len = pos;
    return pos > 0;
#else
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }
    struct sockaddr_un addr;
    SDL_zero(addr);
    addr.sun_family = AF_UNIX;
    SDL_strlcpy(addr.sun_path, endpoint, sizeof(addr.sun_path));
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return false;
    }
    const size_t rlen = SDL_strlen(req);
    size_t sent = 0;
    while (sent < rlen) {
        const ssize_t w = write(fd, req + sent, rlen - sent);
        if (w <= 0) {
            close(fd);
            return false;
        }
        sent += (size_t)w;
    }
    size_t pos = 0;
    while (pos + 1u < out_cap) {
        char chunk[4096];
        const ssize_t n = read(fd, chunk, SDL_min(sizeof(chunk), out_cap - 1u - pos));
        if (n <= 0) {
            break;
        }
        bool got_nl = false;
        for (ssize_t i = 0; i < n; ++i) {
            if (chunk[i] == '\n') {
                got_nl = true;
                break;
            }
            out_buf[pos++] = chunk[i];
        }
        if (got_nl) {
            break;
        }
    }
    close(fd);
    out_buf[pos] = '\0';
    *out_len = pos;
    return pos > 0;
#endif
}

static int SDLCALL large_ipc_client_thread_fn(void *userdata)
{
    LargeIpcClientCtx *ctx = (LargeIpcClientCtx *)userdata;
    const size_t cap = 512u * 1024u;
    char *resp = (char *)SDL_malloc(cap);
    if (resp) {
        char req[512];
        size_t rlen = 0;

        /* 1. Request a 192x192 raw RGBA capture (~147 KB raw -> ~196 KB base64 > 64 KB Win32 pipe buffer!) */
        SDL_snprintf(req, sizeof(req), "{\"token\":\"%s\",\"cmd\":\"capture_frame\",\"format\":\"rgba\"}\n", ctx->token);
        if (send_and_read_large_line(ctx->endpoint, req, resp, cap, &rlen)) {
            size_t decoded_len = 0;
            Uint8 *decoded = decode_base64_field(resp, &decoded_len);
            if (decoded && decoded_len == 192u * 192u * 4u && SDL_strstr(resp, "\"ok\":true") != NULL) {
                ctx->ok_large_rgba = (decoded[0] == 0x5Au && decoded[decoded_len - 1u] == 0x5Au);
            }
            SDL_free(decoded);
        }

        /* 2. Connect a second sequential client to verify DisconnectNamedPipe reuse without squatting window */
        SDL_snprintf(req, sizeof(req), "{\"token\":\"%s\",\"cmd\":\"ping\"}\n", ctx->token);
        if (send_and_read_large_line(ctx->endpoint, req, resp, cap, &rlen)) {
            ctx->ok_second_client = (SDL_strstr(resp, "\"ok\":true") != NULL);
        }
        SDL_free(resp);
    }
    SDL_SetAtomicInt(&ctx->done, 1);
    return 0;
}

static void reentrant_capture_and_large_ipc_response(void)
{
    if (!SDL_AutomationIsCompiledIn()) {
        SKIP("Automation bridge compiled out (-DSDL_SZ_AUTOMATION_BRIDGE=OFF)");
    }

    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
    SDL_Surface *surf = SDL_CreateSurface(192, 192, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(surf != NULL);
    SDL_memset(surf->pixels, 0x5A, (size_t)surf->pitch * (size_t)surf->h);

    ReentrantCaptureCtx rctx;
    rctx.surf = surf;
    rctx.calls = 0;

    SDL_AutomationBridgeConfig cfg;
    SDL_zero(cfg);
    cfg.auto_generate_token = true;
    REQUIRE(SDL_StartAutomationBridge(&cfg));
    REQUIRE(SDL_RegisterAutomationCaptureCallback(reentrant_capture_cb, &rctx));

    LargeIpcClientCtx cctx;
    SDL_zero(cctx);
    REQUIRE(SDL_GetAutomationEndpoint(cctx.endpoint, sizeof(cctx.endpoint)));
    REQUIRE(SDL_GetAutomationToken(cctx.token, sizeof(cctx.token)));

    SDL_Thread *client = SDL_CreateThread(large_ipc_client_thread_fn, "LargeIPCClient", &cctx);
    REQUIRE(client != NULL);

    const Uint64 deadline = SDL_GetTicks() + 6000u;
    while (SDL_GetAtomicInt(&cctx.done) == 0 && SDL_GetTicks() < deadline) {
        SDL_PumpEvents();
        SDL_Delay(2);
    }
    SDL_WaitThread(client, NULL);

    CHECK(cctx.ok_large_rgba);
    CHECK(cctx.ok_second_client);
    CHECK_INT(rctx.calls, 1);

    SDL_StopAutomationBridge();
    SDL_DestroySurface(surf);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "compile_time_gate_and_endpoint_validation", compile_time_gate_and_endpoint_validation },
    { "in_process_auth_introspect_input_and_capture", in_process_auth_introspect_input_and_capture },
    { "local_ipc_pipe_or_unix_socket_e2e", local_ipc_pipe_or_unix_socket_e2e },
    { "reentrant_capture_and_large_ipc_response", reentrant_capture_and_large_ipc_response },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
