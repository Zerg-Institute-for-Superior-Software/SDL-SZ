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

#ifdef SDL_JOYSTICK_DSU

/* Opt-in Cemuhook DSU (DualShock UDP) client joystick driver */

#include "SDL_dsujoystick_c.h"
#include "../SDL_joystick_c.h"

// Cygwin supplies POSIX sockets, whose fd_set and select conflict with Winsock.
#if defined(SDL_PLATFORM_WINDOWS) && !defined(__CYGWIN__)
#define SDL_DSU_USE_WINSOCK 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET dsu_socket_t;
#define DSU_INVALID_SOCKET INVALID_SOCKET
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
typedef int dsu_socket_t;
#define DSU_INVALID_SOCKET (-1)
#endif

#define DSU_POLL_TIMEOUT_MS         20
#define DSU_KEEPALIVE_INTERVAL_MS   2000
#define DSU_SLOT_TIMEOUT_MS         5000
#define DSU_MAX_PACKETS_PER_POLL    64
#define DSU_TOUCHPAD_WIDTH          1920.0f
#define DSU_TOUCHPAD_HEIGHT         943.0f

#ifdef SDL_DSU_USE_WINSOCK
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET 0x9800000Cu
#endif
#endif

/* Wire little-endian helpers (alignment-safe, zero packed structs) */
static Uint16 DSU_ReadU16LE(const Uint8 *p)
{
    return (Uint16)(((Uint16)p[0]) | ((Uint16)p[1] << 8));
}

static Uint32 DSU_ReadU32LE(const Uint8 *p)
{
    return ((Uint32)p[0]) |
           ((Uint32)p[1] << 8) |
           ((Uint32)p[2] << 16) |
           ((Uint32)p[3] << 24);
}

static Uint64 DSU_ReadU64LE(const Uint8 *p)
{
    return ((Uint64)DSU_ReadU32LE(p)) |
           (((Uint64)DSU_ReadU32LE(p + 4)) << 32);
}

static float DSU_ReadFloatLE(const Uint8 *p)
{
    Uint32 bits = DSU_ReadU32LE(p);
    float value = 0.0f;
    if ((bits & 0x7F800000u) == 0x7F800000u) {
        return 0.0f; /* Reject NaN / Inf from untrusted peer */
    }
    SDL_memcpy(&value, &bits, sizeof(value));
    return value;
}

static void DSU_WriteU16LE(Uint8 *p, Uint16 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
}

static void DSU_WriteU32LE(Uint8 *p, Uint32 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
    p[2] = (Uint8)((v >> 16) & 0xFFu);
    p[3] = (Uint8)((v >> 24) & 0xFFu);
}

/* Overflow-safe axis scaling */
static Sint16 DSU_ScaleStickX(Uint8 value)
{
    if (value <= 128) {
        return (Sint16)(((int)value - 128) * 256);
    }
    return (Sint16)((((int)value - 128) * 32767) / 127);
}

static Sint16 DSU_ScaleStickY(Uint8 value)
{
    if (value >= 128) {
        return (Sint16)(((128 - (int)value) * 32768) / 127);
    }
    return (Sint16)(((128 - (int)value) * 32767) / 128);
}

static Sint16 DSU_ScaleTrigger(Uint8 value)
{
    return (Sint16)(((int)value * 257) - 32768);
}

#ifdef SDL_DSU_USE_WINSOCK
typedef int (WSAAPI *PFN_WSAStartup)(WORD, LPWSADATA);
typedef int (WSAAPI *PFN_WSACleanup)(void);
typedef int (WSAAPI *PFN_WSAGetLastError)(void);
typedef int (WSAAPI *PFN_WSAPoll)(LPWSAPOLLFD, ULONG, INT);
typedef SOCKET (WSAAPI *PFN_socket)(int, int, int);
typedef int (WSAAPI *PFN_closesocket)(SOCKET);
typedef int (WSAAPI *PFN_bind)(SOCKET, const struct sockaddr *, int);
typedef int (WSAAPI *PFN_sendto)(SOCKET, const char *, int, int, const struct sockaddr *, int);
typedef int (WSAAPI *PFN_recvfrom)(SOCKET, char *, int, int, struct sockaddr *, int *);
typedef int (WSAAPI *PFN_ioctlsocket)(SOCKET, long, u_long *);
typedef int (WSAAPI *PFN_WSAIoctl)(SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
typedef int (WSAAPI *PFN_setsockopt)(SOCKET, int, int, const char *, int);
typedef INT (WSAAPI *PFN_getaddrinfo)(PCSTR, PCSTR, const ADDRINFOA *, PADDRINFOA *);
typedef VOID (WSAAPI *PFN_freeaddrinfo)(PADDRINFOA);

typedef struct DSU_WinsockAPI
{
    SDL_SharedObject *dll;
    bool initialized;
    PFN_WSAStartup WSAStartup;
    PFN_WSACleanup WSACleanup;
    PFN_WSAGetLastError WSAGetLastError;
    PFN_WSAPoll WSAPoll;
    PFN_socket socket;
    PFN_closesocket closesocket;
    PFN_bind bind;
    PFN_sendto sendto;
    PFN_recvfrom recvfrom;
    PFN_ioctlsocket ioctlsocket;
    PFN_WSAIoctl WSAIoctl;
    PFN_setsockopt setsockopt;
    PFN_getaddrinfo getaddrinfo;
    PFN_freeaddrinfo freeaddrinfo;
} DSU_WinsockAPI;
#endif

typedef struct DSU_ControllerSlot
{
    bool connected;
    SDL_GUID guid;
    char name[64];

    Uint8 slot_id;
    Uint8 mac[6];
    Uint8 battery;
    Uint8 model;
    Uint8 connection;

    Uint16 buttons;
    Sint16 axes[6]; /* LX, LY, RX, RY, L2, R2 */
    Uint8 hat;

    bool has_gyro;
    bool has_accel;
    float gyro[3];  /* Pitch, Yaw, Roll in rad/s */
    float accel[3]; /* X, Y, Z in m/s^2 */
    Uint64 motion_timestamp_us;

    bool has_touchpad;
    bool touch1_active;
    bool touch2_active;
    Uint16 touch1_x;
    Uint16 touch1_y;
    Uint16 touch2_x;
    Uint16 touch2_y;

    Uint64 last_packet_time;
    Uint32 packet_number;
} DSU_ControllerSlot;

struct DSU_Context;

typedef struct DSU_ServerConnection
{
    dsu_socket_t sock;
    SDL_Thread *receiver_thread;
    SDL_AtomicInt running;

    char server_address[256];
    Uint16 server_port;
    struct sockaddr_in server_addr;
    bool server_is_loopback;
    Uint32 client_id;

    DSU_ControllerSlot slots[DSU_MAX_SLOTS];
    Uint64 last_keepalive_time;

    struct DSU_Context *parent;
    int server_index;
} DSU_ServerConnection;

typedef struct DSU_Context
{
    DSU_ServerConnection servers[DSU_MAX_SERVERS];
    int server_count;
    Uint16 client_port;
    SDL_Mutex *slots_mutex;
#ifdef SDL_DSU_USE_WINSOCK
    DSU_WinsockAPI ws;
#endif
} DSU_Context;

struct SDL_JoystickDeviceData
{
    int server_index;
    Uint8 slot_id;
};

struct joystick_hwdata
{
    int server_index;
    Uint8 slot_id;
    bool has_touchpad;
    bool has_gyro;
    bool has_accel;
    bool sensors_enabled;
    bool has_sent_initial;
    Uint8 last_battery;
    Uint64 last_motion_timestamp_us;
};

static DSU_Context *s_dsu_ctx = NULL;
static void DSU_JoystickQuit(void);

static bool DSU_InitSockets(DSU_Context *ctx)
{
#ifdef SDL_DSU_USE_WINSOCK
    WSADATA wsa_data;
    ctx->ws.dll = SDL_LoadObject("ws2_32.dll");
    if (!ctx->ws.dll) {
        return false;
    }

#define DSU_LOAD_WS(fn)                                                \
    do {                                                               \
        ctx->ws.fn = (PFN_##fn)SDL_LoadFunction(ctx->ws.dll, #fn);     \
        if (!ctx->ws.fn) {                                             \
            SDL_UnloadObject(ctx->ws.dll);                             \
            ctx->ws.dll = NULL;                                        \
            return false;                                              \
        }                                                              \
    } while (0)

    DSU_LOAD_WS(WSAStartup);
    DSU_LOAD_WS(WSACleanup);
    DSU_LOAD_WS(WSAGetLastError);
    DSU_LOAD_WS(WSAPoll);
    DSU_LOAD_WS(socket);
    DSU_LOAD_WS(closesocket);
    DSU_LOAD_WS(bind);
    DSU_LOAD_WS(sendto);
    DSU_LOAD_WS(recvfrom);
    DSU_LOAD_WS(ioctlsocket);
    DSU_LOAD_WS(setsockopt);
    DSU_LOAD_WS(getaddrinfo);
    DSU_LOAD_WS(freeaddrinfo);
#undef DSU_LOAD_WS
    /* Optional: silence ICMP Port Unreachable -> WSAECONNRESET on UDP sockets */
    ctx->ws.WSAIoctl = (PFN_WSAIoctl)SDL_LoadFunction(ctx->ws.dll, "WSAIoctl");

    if (ctx->ws.WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        SDL_UnloadObject(ctx->ws.dll);
        ctx->ws.dll = NULL;
        return false;
    }
    ctx->ws.initialized = true;
    return true;
#else
    (void)ctx;
    return true;
#endif
}

static void DSU_CleanupSockets(DSU_Context *ctx)
{
#ifdef SDL_DSU_USE_WINSOCK
    if (ctx->ws.initialized && ctx->ws.WSACleanup) {
        ctx->ws.WSACleanup();
        ctx->ws.initialized = false;
    }
    if (ctx->ws.dll) {
        SDL_UnloadObject(ctx->ws.dll);
        ctx->ws.dll = NULL;
    }
#else
    (void)ctx;
#endif
}

static void DSU_CloseSocket(DSU_Context *ctx, dsu_socket_t sock)
{
    if (sock == DSU_INVALID_SOCKET) {
        return;
    }
#ifdef SDL_DSU_USE_WINSOCK
    if (ctx && ctx->ws.closesocket) {
        ctx->ws.closesocket(sock);
    }
#else
    (void)ctx;
    close(sock);
#endif
}

static bool DSU_ResolveServerAddress(DSU_Context *ctx, const char *host, Uint16 port, struct sockaddr_in *out_addr)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char port_str[16];
    int rc;

    if (!host || !*host || port == 0) {
        return false;
    }

    SDL_zero(hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;

    (void)SDL_snprintf(port_str, sizeof(port_str), "%u", (unsigned int)port);

#ifdef SDL_DSU_USE_WINSOCK
    rc = ctx->ws.getaddrinfo(host, port_str, &hints, &res);
#else
    (void)ctx;
    rc = getaddrinfo(host, port_str, &hints, &res);
#endif
    if (rc != 0 || !res || res->ai_addrlen < sizeof(struct sockaddr_in)) {
        if (res) {
#ifdef SDL_DSU_USE_WINSOCK
            ctx->ws.freeaddrinfo(res);
#else
            freeaddrinfo(res);
#endif
        }
        return false;
    }

    SDL_memcpy(out_addr, res->ai_addr, sizeof(struct sockaddr_in));

#ifdef SDL_DSU_USE_WINSOCK
    ctx->ws.freeaddrinfo(res);
#else
    freeaddrinfo(res);
#endif

    return true;
}

static dsu_socket_t DSU_CreateSocket(DSU_Context *ctx, Uint16 client_port, bool bind_loopback)
{
    dsu_socket_t sock;
    struct sockaddr_in addr;

#ifdef SDL_DSU_USE_WINSOCK
    u_long mode = 1;
    sock = ctx->ws.socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == DSU_INVALID_SOCKET) {
        return DSU_INVALID_SOCKET;
    }
    if (ctx->ws.ioctlsocket(sock, FIONBIO, &mode) != 0) {
        DSU_CloseSocket(ctx, sock);
        return DSU_INVALID_SOCKET;
    }
    if (ctx->ws.WSAIoctl) {
        BOOL new_behavior = FALSE;
        DWORD bytes_returned = 0;
        (void)ctx->ws.WSAIoctl(sock, SIO_UDP_CONNRESET,
                               &new_behavior, (DWORD)sizeof(new_behavior),
                               NULL, 0, &bytes_returned, NULL, NULL);
    }
#else
    int flags;
    int sock_type = SOCK_DGRAM;
#ifdef SOCK_CLOEXEC
    sock_type |= SOCK_CLOEXEC;
#endif
    sock = socket(AF_INET, sock_type, IPPROTO_UDP);
    if (sock == DSU_INVALID_SOCKET) {
        return DSU_INVALID_SOCKET;
    }
#ifndef SOCK_CLOEXEC
    flags = fcntl(sock, F_GETFD, 0);
    if (flags != -1) {
        (void)fcntl(sock, F_SETFD, flags | FD_CLOEXEC);
    }
#endif
    flags = fcntl(sock, F_GETFL, 0);
    if (flags == -1 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) < 0) {
        DSU_CloseSocket(ctx, sock);
        return DSU_INVALID_SOCKET;
    }
#endif

    if (client_port != 0 || bind_loopback) {
        if (client_port != 0) {
            int reuse = 1;
#ifdef SDL_DSU_USE_WINSOCK
            (void)ctx->ws.setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse, (int)sizeof(reuse));
#else
            (void)setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, (socklen_t)sizeof(reuse));
#endif
        }

        SDL_zero(addr);
        addr.sin_family = AF_INET;
        addr.sin_port = SDL_Swap16BE(client_port);
        addr.sin_addr.s_addr = bind_loopback ? SDL_Swap32BE(0x7F000001u) : 0u;

#ifdef SDL_DSU_USE_WINSOCK
        if (ctx->ws.bind(sock, (const struct sockaddr *)&addr, (int)sizeof(addr)) != 0) {
#else
        if (bind(sock, (const struct sockaddr *)&addr, (socklen_t)sizeof(addr)) != 0) {
#endif
            DSU_CloseSocket(ctx, sock);
            return DSU_INVALID_SOCKET;
        }
    }

    return sock;
}

static bool DSU_SendRawPacket(DSU_Context *ctx, dsu_socket_t sock, const struct sockaddr_in *dest,
                              Uint32 client_id, Uint32 msg_type, Uint8 *packet, size_t total_size)
{
    Uint32 crc;
#ifdef SDL_DSU_USE_WINSOCK
    int sent;
#else
    ssize_t sent;
#endif

    if (!ctx || sock == DSU_INVALID_SOCKET || total_size < DSU_HEADER_SIZE || total_size > 0xFFFFu) {
        return false;
    }

    SDL_memcpy(packet, DSU_MAGIC_CLIENT, 4);
    DSU_WriteU16LE(packet + 4, DSU_PROTOCOL_VERSION);
    DSU_WriteU16LE(packet + 6, (Uint16)(total_size - DSU_COMMON_HEADER_SIZE));
    DSU_WriteU32LE(packet + 8, 0u);
    DSU_WriteU32LE(packet + 12, client_id);
    DSU_WriteU32LE(packet + 16, msg_type);

    crc = SDL_crc32(0, packet, total_size);
    DSU_WriteU32LE(packet + 8, crc);

#ifdef SDL_DSU_USE_WINSOCK
    sent = ctx->ws.sendto(sock, (const char *)packet, (int)total_size, 0,
                          (const struct sockaddr *)dest, (int)sizeof(*dest));
#else
    sent = sendto(sock, packet, total_size, 0,
                  (const struct sockaddr *)dest, (socklen_t)sizeof(*dest));
#endif
    return (sent >= 0 && (size_t)sent == total_size);
}

static void DSU_RequestPortsInfo(DSU_ServerConnection *conn)
{
    Uint8 packet[DSU_PORTS_INFO_REQ_SIZE];
    SDL_zeroa(packet);
    DSU_WriteU32LE(packet + DSU_HEADER_SIZE, DSU_MAX_SLOTS);
    packet[DSU_HEADER_SIZE + 4] = 0;
    packet[DSU_HEADER_SIZE + 5] = 1;
    packet[DSU_HEADER_SIZE + 6] = 2;
    packet[DSU_HEADER_SIZE + 7] = 3;
    (void)DSU_SendRawPacket(conn->parent, conn->sock, &conn->server_addr,
                            conn->client_id, DSU_MSG_PORTS_INFO, packet, sizeof(packet));
}

static void DSU_RequestControllerData(DSU_ServerConnection *conn, Uint8 slot_id)
{
    Uint8 packet[DSU_DATA_REQ_SIZE];
    SDL_zeroa(packet);
    packet[DSU_HEADER_SIZE + 0] = 1; /* Register by slot */
    packet[DSU_HEADER_SIZE + 1] = slot_id;
    (void)DSU_SendRawPacket(conn->parent, conn->sock, &conn->server_addr,
                            conn->client_id, DSU_MSG_DATA, packet, sizeof(packet));
}

static void DSU_ProcessControllerData(DSU_ServerConnection *conn, const Uint8 *buf, size_t len)
{
    DSU_Context *ctx = conn->parent;
    DSU_ControllerSlot *slot;
    Uint8 slot_id;
    Uint8 slot_state;
    Uint8 model;
    Uint8 conn_type;
    Uint8 battery;
    Uint8 btn1, btn2, btn_ps, btn_touch;
    Uint64 motion_ts_us;
    bool is_connected_state;
    bool state_changed = false;
    bool should_subscribe = false;

    if (!ctx || !ctx->slots_mutex || len < DSU_DATA_PACKET_SIZE) {
        return;
    }

    slot_id = buf[20];
    if (slot_id >= DSU_MAX_SLOTS) {
        return;
    }

    slot_state = buf[21];
    model = buf[22];
    conn_type = buf[23];
    battery = buf[30];
    /* Cemuhook DATA packet byte 31 is explicit is_connected flag (0 = inactive) */
    is_connected_state = (slot_state == DSU_STATE_CONNECTED && buf[31] != 0);

    SDL_LockMutex(ctx->slots_mutex);
    slot = &conn->slots[slot_id];

    if (!is_connected_state) {
        if (slot->connected) {
            SDL_zerop(slot);
            state_changed = true;
        }
        SDL_UnlockMutex(ctx->slots_mutex);
        if (state_changed) {
            SDL_RequestJoystickDeviceUpdate(true);
            SDL_WakeJoystickUpdateThread();
        }
        return;
    }

    if (!slot->connected) {
        SDL_zerop(slot);
        slot->connected = true;
        slot->slot_id = slot_id;
        (void)SDL_snprintf(slot->name, sizeof(slot->name), "DSU Controller %d/%u", conn->server_index, (unsigned int)slot_id);
        slot->guid = SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_VIRTUAL, 0, 0, 0,
                                            NULL, slot->name, 'd',
                                            (Uint8)(((conn->server_index & 0x0F) << 4) | (slot_id & 0x0F)));
        state_changed = true;
        should_subscribe = true;
    }

    SDL_memcpy(slot->mac, buf + 24, 6);
    slot->battery = battery;
    slot->model = model;
    slot->connection = conn_type;
    slot->packet_number = DSU_ReadU32LE(buf + 32);

    btn1 = buf[36];
    btn2 = buf[37];
    btn_ps = buf[38];
    btn_touch = buf[39];

    slot->buttons = 0;
    if (btn2 & DSU_BUTTON_CROSS) slot->buttons |= (1u << 0);
    if (btn2 & DSU_BUTTON_CIRCLE) slot->buttons |= (1u << 1);
    if (btn2 & DSU_BUTTON_SQUARE) slot->buttons |= (1u << 2);
    if (btn2 & DSU_BUTTON_TRIANGLE) slot->buttons |= (1u << 3);
    if (btn2 & DSU_BUTTON_L1) slot->buttons |= (1u << 4);
    if (btn2 & DSU_BUTTON_R1) slot->buttons |= (1u << 5);
    if (btn1 & DSU_BUTTON_SHARE) slot->buttons |= (1u << 6);
    if (btn1 & DSU_BUTTON_OPTIONS) slot->buttons |= (1u << 7);
    if (btn1 & DSU_BUTTON_L3) slot->buttons |= (1u << 8);
    if (btn1 & DSU_BUTTON_R3) slot->buttons |= (1u << 9);
    if (btn_ps) slot->buttons |= (1u << 10);
    if (btn_touch) slot->buttons |= (1u << 11);

    slot->axes[0] = DSU_ScaleStickX(buf[40]);
    slot->axes[1] = DSU_ScaleStickY(buf[41]);
    slot->axes[2] = DSU_ScaleStickX(buf[42]);
    slot->axes[3] = DSU_ScaleStickY(buf[43]);
    {
        /* Support both analog triggers (DualShock/DualSense) and digital-only triggers (Switch Pro/Joy-Con) */
        Uint8 analog_l2 = buf[55];
        Uint8 analog_r2 = buf[54];
        if (analog_l2 == 0 && (btn2 & DSU_BUTTON_L2)) {
            analog_l2 = 255;
        }
        if (analog_r2 == 0 && (btn2 & DSU_BUTTON_R2)) {
            analog_r2 = 255;
        }
        slot->axes[4] = DSU_ScaleTrigger(analog_l2);
        slot->axes[5] = DSU_ScaleTrigger(analog_r2);
    }

    slot->hat = SDL_HAT_CENTERED;
    if (btn1 & DSU_BUTTON_DPAD_UP) slot->hat |= SDL_HAT_UP;
    if (btn1 & DSU_BUTTON_DPAD_DOWN) slot->hat |= SDL_HAT_DOWN;
    if (btn1 & DSU_BUTTON_DPAD_LEFT) slot->hat |= SDL_HAT_LEFT;
    if (btn1 & DSU_BUTTON_DPAD_RIGHT) slot->hat |= SDL_HAT_RIGHT;

    slot->has_touchpad = true;
    slot->touch1_active = (buf[56] != 0);
    slot->touch1_x = DSU_ReadU16LE(buf + 58);
    slot->touch1_y = DSU_ReadU16LE(buf + 60);
    slot->touch2_active = (buf[62] != 0);
    slot->touch2_x = DSU_ReadU16LE(buf + 64);
    slot->touch2_y = DSU_ReadU16LE(buf + 66);

    motion_ts_us = DSU_ReadU64LE(buf + 68);
    if (model == DSU_MODEL_FULL_GYRO) {
        slot->has_gyro = true;
        slot->has_accel = true;
    } else if (model == DSU_MODEL_PARTIAL_GYRO) {
        slot->has_gyro = true;
    }
    if (motion_ts_us != 0) {
        slot->has_gyro = true;
        slot->has_accel = true;
        slot->motion_timestamp_us = motion_ts_us;
        slot->accel[0] = DSU_ReadFloatLE(buf + 76) * SDL_STANDARD_GRAVITY;
        slot->accel[1] = DSU_ReadFloatLE(buf + 80) * SDL_STANDARD_GRAVITY;
        slot->accel[2] = DSU_ReadFloatLE(buf + 84) * SDL_STANDARD_GRAVITY;
        slot->gyro[0] = DSU_ReadFloatLE(buf + 88) * (SDL_PI_F / 180.0f);
        slot->gyro[1] = DSU_ReadFloatLE(buf + 92) * (SDL_PI_F / 180.0f);
        slot->gyro[2] = DSU_ReadFloatLE(buf + 96) * (SDL_PI_F / 180.0f);
    }

    slot->last_packet_time = SDL_GetTicks();

    SDL_UnlockMutex(ctx->slots_mutex);

    if (should_subscribe) {
        DSU_RequestControllerData(conn, slot_id);
    }
    if (state_changed) {
        SDL_RequestJoystickDeviceUpdate(true);
        SDL_WakeJoystickUpdateThread();
    }
}

static void DSU_CheckKeepaliveAndTimeouts(DSU_ServerConnection *conn)
{
    DSU_Context *ctx = conn->parent;
    Uint64 now = SDL_GetTicks();
    bool need_resub[DSU_MAX_SLOTS];
    bool disconnected_any = false;
    bool do_keepalive = false;
    int i;

    SDL_zeroa(need_resub);

    if ((now - conn->last_keepalive_time) >= DSU_KEEPALIVE_INTERVAL_MS) {
        conn->last_keepalive_time = now;
        do_keepalive = true;
    }

    SDL_LockMutex(ctx->slots_mutex);
    for (i = 0; i < DSU_MAX_SLOTS; ++i) {
        DSU_ControllerSlot *slot = &conn->slots[i];
        if (slot->connected) {
            if ((now - slot->last_packet_time) >= DSU_SLOT_TIMEOUT_MS) {
                SDL_zerop(slot);
                disconnected_any = true;
            } else if (do_keepalive) {
                need_resub[i] = true;
            }
        }
    }
    SDL_UnlockMutex(ctx->slots_mutex);

    if (do_keepalive) {
        DSU_RequestPortsInfo(conn);
        for (i = 0; i < DSU_MAX_SLOTS; ++i) {
            if (need_resub[i]) {
                DSU_RequestControllerData(conn, (Uint8)i);
            }
        }
    }

    if (disconnected_any) {
        SDL_RequestJoystickDeviceUpdate(true);
        SDL_WakeJoystickUpdateThread();
    }
}

static int SDLCALL DSU_ReceiverThread(void *data)
{
    DSU_ServerConnection *conn = (DSU_ServerConnection *)data;
    DSU_Context *ctx = conn->parent;
    Uint8 buffer[512];

    while (SDL_GetAtomicInt(&conn->running) != 0) {
        int poll_rc;
#ifdef SDL_DSU_USE_WINSOCK
        WSAPOLLFD pfd;
        pfd.fd = conn->sock;
        pfd.events = POLLRDNORM;
        pfd.revents = 0;
        poll_rc = ctx->ws.WSAPoll(&pfd, 1, DSU_POLL_TIMEOUT_MS);
#else
        struct pollfd pfd;
        pfd.fd = conn->sock;
        pfd.events = POLLIN;
        pfd.revents = 0;
        poll_rc = poll(&pfd, 1, DSU_POLL_TIMEOUT_MS);
#endif

        if (poll_rc < 0) {
#ifdef SDL_DSU_USE_WINSOCK
            int err = ctx->ws.WSAGetLastError();
            if (err == WSAENOTSOCK || err == WSAEBADF) {
                break;
            }
            if (err != WSAEINTR) {
                SDL_Delay(DSU_POLL_TIMEOUT_MS);
            }
#else
            if (errno == EBADF) {
                break;
            }
            if (errno != EINTR) {
                SDL_Delay(DSU_POLL_TIMEOUT_MS);
            }
#endif
            continue;
        }

        if (poll_rc > 0) {
            if (pfd.revents & POLLNVAL) {
                break;
            }
#ifdef SDL_DSU_USE_WINSOCK
            if (!(pfd.revents & POLLRDNORM)) {
                if (pfd.revents & (POLLERR | POLLHUP)) {
                    SDL_Delay(DSU_POLL_TIMEOUT_MS);
                }
                DSU_CheckKeepaliveAndTimeouts(conn);
                continue;
            }
#else
            if (!(pfd.revents & POLLIN)) {
                if (pfd.revents & (POLLERR | POLLHUP)) {
                    SDL_Delay(DSU_POLL_TIMEOUT_MS);
                }
                DSU_CheckKeepaliveAndTimeouts(conn);
                continue;
            }
#endif
            /* Drain a bounded batch of ready datagrams so floods cannot starve keepalives or SDL_Quit() */
            for (int pkt_idx = 0; pkt_idx < DSU_MAX_PACKETS_PER_POLL && SDL_GetAtomicInt(&conn->running) != 0; ++pkt_idx) {
                struct sockaddr_in sender;
                int received;
#ifdef SDL_DSU_USE_WINSOCK
                int sender_len = (int)sizeof(sender);
                received = ctx->ws.recvfrom(conn->sock, (char *)buffer, (int)sizeof(buffer), 0,
                                            (struct sockaddr *)&sender, &sender_len);
                if (received < 0 && ctx->ws.WSAGetLastError() == WSAECONNRESET) {
                    continue;
                }
#else
                socklen_t sender_len = (socklen_t)sizeof(sender);
                received = (int)recvfrom(conn->sock, buffer, sizeof(buffer), 0,
                                         (struct sockaddr *)&sender, &sender_len);
#endif
                if (received <= 0) {
                    break;
                }

                /* Strictly validate sender IP and port against configured server */
                if ((size_t)sender_len < sizeof(struct sockaddr_in) ||
                    sender.sin_family != AF_INET ||
                    sender.sin_addr.s_addr != conn->server_addr.sin_addr.s_addr ||
                    sender.sin_port != conn->server_addr.sin_port) {
                    continue;
                }

                /* Validate Cemuhook header, protocol version, framing length, and CRC32 */
                if (received < DSU_HEADER_SIZE) {
                    continue;
                }
                if (SDL_memcmp(buffer, DSU_MAGIC_SERVER, 4) != 0) {
                    continue;
                }
                if (DSU_ReadU16LE(buffer + 4) != DSU_PROTOCOL_VERSION) {
                    continue;
                }
                {
                    Uint16 body_len = DSU_ReadU16LE(buffer + 6);
                    Uint32 received_crc;
                    Uint32 computed_crc;
                    Uint32 msg_type;

                    if ((size_t)body_len + DSU_COMMON_HEADER_SIZE != (size_t)received) {
                        continue;
                    }

                    received_crc = DSU_ReadU32LE(buffer + 8);
                    DSU_WriteU32LE(buffer + 8, 0u);
                    computed_crc = SDL_crc32(0, buffer, (size_t)received);
                    if (received_crc != computed_crc) {
                        continue;
                    }

                    msg_type = DSU_ReadU32LE(buffer + 16);
                    if (msg_type == DSU_MSG_PORTS_INFO) {
                        if (received >= DSU_PORTS_INFO_RESP_MIN) {
                            Uint8 slot_id = buffer[20];
                            Uint8 slot_state = buffer[21];
                            if (slot_id < DSU_MAX_SLOTS) {
                                if (slot_state == DSU_STATE_CONNECTED) {
                                    DSU_RequestControllerData(conn, slot_id);
                                } else {
                                    bool was_connected = false;
                                    SDL_LockMutex(ctx->slots_mutex);
                                    if (conn->slots[slot_id].connected) {
                                        SDL_zerop(&conn->slots[slot_id]);
                                        was_connected = true;
                                    }
                                    SDL_UnlockMutex(ctx->slots_mutex);
                                    if (was_connected) {
                                        SDL_RequestJoystickDeviceUpdate(true);
                                        SDL_WakeJoystickUpdateThread();
                                    }
                                }
                            }
                        }
                    } else if (msg_type == DSU_MSG_DATA) {
                        if (received >= DSU_DATA_PACKET_SIZE) {
                            DSU_ProcessControllerData(conn, buffer, (size_t)received);
                        }
                    }
                }
            }
        }

        DSU_CheckKeepaliveAndTimeouts(conn);
    }

    return 0;
}

static bool DSU_ParsePort(const char *str, Uint16 *out_port, bool allow_zero)
{
    char *endptr = NULL;
    long val;
    if (!str || !*str) {
        return false;
    }
    if (str[0] < '0' || str[0] > '9') {
        return false;
    }
    val = SDL_strtol(str, &endptr, 10);
    if (!endptr || *endptr != '\0') {
        return false;
    }
    if ((allow_zero && val == 0) || (val >= 1 && val <= 65535)) {
        *out_port = (Uint16)val;
        return true;
    }
    return false;
}

static bool DSU_ParseServerEntry(const char *entry, Uint16 default_port, char *host_out, size_t host_size, Uint16 *port_out)
{
    const char *start = entry;
    const char *end;
    const char *colon;
    size_t host_len;

    while (*start == ' ' || *start == '\t') {
        start++;
    }
    end = start + SDL_strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) {
        end--;
    }
    if (start >= end) {
        return false;
    }

    *port_out = default_port;
    colon = SDL_strchr(start, ':');
    if (colon && colon < end) {
        char port_buf[16];
        size_t port_len = (size_t)(end - (colon + 1));
        host_len = (size_t)(colon - start);
        if (host_len == 0 || port_len == 0 || port_len >= sizeof(port_buf)) {
            return false;
        }
        SDL_memcpy(port_buf, colon + 1, port_len);
        port_buf[port_len] = '\0';
        if (!DSU_ParsePort(port_buf, port_out, false)) {
            return false;
        }
    } else {
        host_len = (size_t)(end - start);
    }

    if (host_len == 0 || host_len >= host_size) {
        return false;
    }
    SDL_memcpy(host_out, start, host_len);
    host_out[host_len] = '\0';
    return true;
}

static bool DSU_JoystickInit(void)
{
    DSU_Context *ctx;
    Uint16 default_server_port = DSU_SERVER_PORT_DEFAULT;
    Uint16 client_port = DSU_CLIENT_PORT_DEFAULT;
    const char *servers_hint;
    const char *server_port_hint;
    const char *client_port_hint;
    char server_list[1024];
    char *token;
    char *saveptr = NULL;
    int s;

    /* Strictly opt-in: zero DLL loads, sockets, or threads unless enabled */
    if (!SDL_GetHintBoolean(SDL_HINT_JOYSTICK_DSU, false)) {
        return true;
    }

    ctx = (DSU_Context *)SDL_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return false;
    }

    for (s = 0; s < DSU_MAX_SERVERS; ++s) {
        ctx->servers[s].sock = DSU_INVALID_SOCKET;
    }

    server_port_hint = SDL_GetHint(SDL_HINT_DSU_SERVER_PORT);
    if (server_port_hint && *server_port_hint) {
        (void)DSU_ParsePort(server_port_hint, &default_server_port, false);
    }

    client_port_hint = SDL_GetHint(SDL_HINT_DSU_CLIENT_PORT);
    if (client_port_hint && *client_port_hint) {
        (void)DSU_ParsePort(client_port_hint, &client_port, true);
    }
    ctx->client_port = client_port;

    if (!DSU_InitSockets(ctx)) {
        SDL_free(ctx);
        return true; /* Non-fatal: keep other joystick drivers operational */
    }

    ctx->slots_mutex = SDL_CreateMutex();
    if (!ctx->slots_mutex) {
        DSU_CleanupSockets(ctx);
        SDL_free(ctx);
        return false;
    }

    servers_hint = SDL_GetHint(SDL_HINT_DSU_SERVER);
    if (!servers_hint || !*servers_hint) {
        (void)SDL_strlcpy(server_list, DSU_SERVER_ADDRESS_DEFAULT, sizeof(server_list));
    } else {
        (void)SDL_strlcpy(server_list, servers_hint, sizeof(server_list));
    }

    token = SDL_strtok_r(server_list, ",", &saveptr);
    while (token && ctx->server_count < DSU_MAX_SERVERS) {
        DSU_ServerConnection *conn = &ctx->servers[ctx->server_count];
        Uint16 bind_port = 0;
        Uint32 host_ipv4;

        if (ctx->client_port != 0) {
            Uint32 candidate = (Uint32)ctx->client_port + (Uint32)ctx->server_count;
            if (candidate > 65535u) {
                token = SDL_strtok_r(NULL, ",", &saveptr);
                continue;
            }
            bind_port = (Uint16)candidate;
        }

        conn->parent = ctx;
        conn->server_index = ctx->server_count;
        if (DSU_ParseServerEntry(token, default_server_port,
                                 conn->server_address, sizeof(conn->server_address),
                                 &conn->server_port) &&
            DSU_ResolveServerAddress(ctx, conn->server_address, conn->server_port, &conn->server_addr)) {
            host_ipv4 = SDL_Swap32BE(conn->server_addr.sin_addr.s_addr);
            conn->server_is_loopback = ((host_ipv4 & 0xFF000000u) == 0x7F000000u);

            conn->sock = DSU_CreateSocket(ctx, bind_port, conn->server_is_loopback);
            if (conn->sock != DSU_INVALID_SOCKET) {
                conn->client_id = (Uint32)(SDL_GetTicksNS() ^ ((Uint64)(conn->server_index + 1) * 0x9E3779B9u));
                if (conn->client_id == 0) {
                    conn->client_id = (Uint32)(conn->server_index + 1);
                }
                conn->last_keepalive_time = SDL_GetTicks();
                ctx->server_count++;
            }
        }

        token = SDL_strtok_r(NULL, ",", &saveptr);
    }

    if (ctx->server_count == 0) {
        SDL_DestroyMutex(ctx->slots_mutex);
        DSU_CleanupSockets(ctx);
        SDL_free(ctx);
        return true;
    }

    /* Publish context before starting receiver threads so early hotplug notifications never see NULL s_dsu_ctx */
    s_dsu_ctx = ctx;

    {
        int started = 0;
        for (s = 0; s < ctx->server_count; ++s) {
            DSU_ServerConnection *conn = &ctx->servers[s];
            char thread_name[32];
            SDL_SetAtomicInt(&conn->running, 1);
            (void)SDL_snprintf(thread_name, sizeof(thread_name), "SDL_DSU_%d", conn->server_index);
            conn->receiver_thread = SDL_CreateThread(DSU_ReceiverThread, thread_name, conn);
            if (conn->receiver_thread) {
                DSU_RequestPortsInfo(conn);
                started++;
            } else {
                SDL_SetAtomicInt(&conn->running, 0);
                DSU_CloseSocket(ctx, conn->sock);
                conn->sock = DSU_INVALID_SOCKET;
            }
        }
        if (started == 0) {
            DSU_JoystickQuit();
        }
    }

    return true;
}

static SDL_JoystickDevice *DSU_JoystickQueryDevices(void)
{
    DSU_Context *ctx = s_dsu_ctx;
    SDL_JoystickDevice *devices = NULL;
    int s, i;

    if (!ctx || !ctx->slots_mutex) {
        return NULL;
    }

    SDL_LockMutex(ctx->slots_mutex);
    for (s = ctx->server_count - 1; s >= 0; --s) {
        for (i = DSU_MAX_SLOTS - 1; i >= 0; --i) {
            DSU_ControllerSlot *slot = &ctx->servers[s].slots[i];
            if (slot->connected) {
                SDL_JoystickDevice *device = SDL_CreateJoystickDevice(&SDL_DSU_JoystickDriver, sizeof(SDL_JoystickDeviceData));
                if (device) {
                    SDL_JoystickDeviceData *data = (SDL_JoystickDeviceData *)(device + 1);
                    data->server_index = s;
                    data->slot_id = (Uint8)i;
                    device->internal = data;
                    device->unique_id = data;
                    device->unique_id_len = sizeof(*data);

                    device->name = SDL_strdup(slot->name);
                    if (!device->name || SDL_asprintf(&device->path, "dsu://%d/%d", s, i) < 0) {
                        SDL_DestroyJoystickDevice(device);
                        continue;
                    }
                    device->guid = slot->guid;
                    device->player_index = (s * DSU_MAX_SLOTS) + i;

                    device->next = devices;
                    devices = device;
                }
            }
        }
    }
    SDL_UnlockMutex(ctx->slots_mutex);

    return devices;
}

static bool DSU_JoystickGetGamepadMapping(SDL_JoystickDevice *device, SDL_GamepadMapping *out)
{
    (void)device;

    out->a.kind = EMappingKind_Button;
    out->a.target = 0;
    out->b.kind = EMappingKind_Button;
    out->b.target = 1;
    out->x.kind = EMappingKind_Button;
    out->x.target = 2;
    out->y.kind = EMappingKind_Button;
    out->y.target = 3;
    out->leftshoulder.kind = EMappingKind_Button;
    out->leftshoulder.target = 4;
    out->rightshoulder.kind = EMappingKind_Button;
    out->rightshoulder.target = 5;
    out->back.kind = EMappingKind_Button;
    out->back.target = 6;
    out->start.kind = EMappingKind_Button;
    out->start.target = 7;
    out->leftstick.kind = EMappingKind_Button;
    out->leftstick.target = 8;
    out->rightstick.kind = EMappingKind_Button;
    out->rightstick.target = 9;
    out->guide.kind = EMappingKind_Button;
    out->guide.target = 10;
    out->touchpad.kind = EMappingKind_Button;
    out->touchpad.target = 11;

    out->dpup.kind = EMappingKind_Hat;
    out->dpup.target = SDL_HAT_UP;
    out->dpdown.kind = EMappingKind_Hat;
    out->dpdown.target = SDL_HAT_DOWN;
    out->dpleft.kind = EMappingKind_Hat;
    out->dpleft.target = SDL_HAT_LEFT;
    out->dpright.kind = EMappingKind_Hat;
    out->dpright.target = SDL_HAT_RIGHT;

    out->leftx.kind = EMappingKind_Axis;
    out->leftx.target = 0;
    out->lefty.kind = EMappingKind_Axis;
    out->lefty.target = 1;
    out->rightx.kind = EMappingKind_Axis;
    out->rightx.target = 2;
    out->righty.kind = EMappingKind_Axis;
    out->righty.target = 3;
    out->lefttrigger.kind = EMappingKind_Axis;
    out->lefttrigger.target = 4;
    out->righttrigger.kind = EMappingKind_Axis;
    out->righttrigger.target = 5;

    return true;
}

static bool DSU_JoystickOpen(SDL_Joystick *joystick, SDL_JoystickDevice *device)
{
    DSU_Context *ctx = s_dsu_ctx;
    const SDL_JoystickDeviceData *data = device ? device->internal : NULL;
    struct joystick_hwdata *hwdata;
    bool has_touchpad = false;
    bool has_gyro = false;
    bool has_accel = false;
    Uint8 conn_type = DSU_CONN_NONE;
    bool connected = false;

    if (!ctx || !ctx->slots_mutex || !data ||
        data->server_index < 0 || data->server_index >= ctx->server_count ||
        data->slot_id >= DSU_MAX_SLOTS) {
        return SDL_SetError("DSU device is no longer available");
    }

    SDL_LockMutex(ctx->slots_mutex);
    {
        DSU_ControllerSlot *slot = &ctx->servers[data->server_index].slots[data->slot_id];
        connected = slot->connected;
        if (connected) {
            has_touchpad = slot->has_touchpad;
            has_gyro = slot->has_gyro || (slot->model == DSU_MODEL_FULL_GYRO) || (slot->model == DSU_MODEL_PARTIAL_GYRO);
            has_accel = slot->has_accel || (slot->model == DSU_MODEL_FULL_GYRO);
            conn_type = slot->connection;
        }
    }
    SDL_UnlockMutex(ctx->slots_mutex);

    if (!connected) {
        return SDL_SetError("DSU controller is disconnected");
    }

    hwdata = (struct joystick_hwdata *)SDL_calloc(1, sizeof(*hwdata));
    if (!hwdata) {
        return false;
    }

    hwdata->server_index = data->server_index;
    hwdata->slot_id = data->slot_id;
    hwdata->has_touchpad = has_touchpad;
    hwdata->has_gyro = has_gyro;
    hwdata->has_accel = has_accel;
    hwdata->last_battery = 0xFFu;

    joystick->hwdata = hwdata;
    joystick->nbuttons = 12;
    joystick->naxes = 6;
    joystick->nhats = 1;

    if (conn_type == DSU_CONN_USB) {
        joystick->connection_state = SDL_JOYSTICK_CONNECTION_WIRED;
    } else if (conn_type == DSU_CONN_BLUETOOTH) {
        joystick->connection_state = SDL_JOYSTICK_CONNECTION_WIRELESS;
    } else {
        joystick->connection_state = SDL_JOYSTICK_CONNECTION_UNKNOWN;
    }

    if (has_touchpad) {
        SDL_PrivateJoystickAddTouchpad(joystick, 2);
    }
    if (has_gyro) {
        SDL_PrivateJoystickAddSensor(joystick, SDL_SENSOR_GYRO, 250.0f);
    }
    if (has_accel) {
        SDL_PrivateJoystickAddSensor(joystick, SDL_SENSOR_ACCEL, 250.0f);
    }

    SDL_SetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, true);

    return true;
}

static bool DSU_JoystickRumble(SDL_Joystick *joystick, Uint16 low_frequency_rumble, Uint16 high_frequency_rumble)
{
    DSU_Context *ctx = s_dsu_ctx;
    struct joystick_hwdata *hwdata = joystick ? joystick->hwdata : NULL;
    DSU_ServerConnection *conn;
    struct sockaddr_in dest;
    dsu_socket_t sock;
    Uint32 client_id;
    Uint8 slot_id;
    bool connected;
    Uint8 packet[DSU_RUMBLE_PACKET_SIZE];

    if (!ctx || !ctx->slots_mutex || !hwdata ||
        hwdata->server_index < 0 || hwdata->server_index >= ctx->server_count ||
        hwdata->slot_id >= DSU_MAX_SLOTS) {
        return SDL_SetError("DSU controller not available");
    }

    SDL_LockMutex(ctx->slots_mutex);
    conn = &ctx->servers[hwdata->server_index];
    connected = conn->slots[hwdata->slot_id].connected;
    dest = conn->server_addr;
    sock = conn->sock;
    client_id = conn->client_id;
    slot_id = hwdata->slot_id;
    SDL_UnlockMutex(ctx->slots_mutex);

    if (!connected || sock == DSU_INVALID_SOCKET) {
        return SDL_SetError("DSU controller is disconnected");
    }

    SDL_zeroa(packet);
    packet[DSU_HEADER_SIZE + 0] = slot_id;
    packet[DSU_HEADER_SIZE + 1] = (Uint8)(low_frequency_rumble >> 8);
    packet[DSU_HEADER_SIZE + 2] = (Uint8)(high_frequency_rumble >> 8);

    if (!DSU_SendRawPacket(ctx, sock, &dest, client_id, DSU_MSG_RUMBLE, packet, sizeof(packet))) {
        return SDL_SetError("Failed to send DSU rumble packet");
    }
    return true;
}

static bool DSU_JoystickSetSensorsEnabled(SDL_Joystick *joystick, bool enabled)
{
    struct joystick_hwdata *hwdata = joystick ? joystick->hwdata : NULL;
    if (!hwdata || !(hwdata->has_gyro || hwdata->has_accel)) {
        return SDL_Unsupported();
    }
    hwdata->sensors_enabled = enabled;
    return true;
}

static void DSU_SendBatteryState(SDL_Joystick *joystick, Uint8 battery)
{
    switch (battery) {
    case DSU_BATTERY_DYING:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_ON_BATTERY, 10);
        break;
    case DSU_BATTERY_LOW:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_ON_BATTERY, 25);
        break;
    case DSU_BATTERY_MEDIUM:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_ON_BATTERY, 55);
        break;
    case DSU_BATTERY_HIGH:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_ON_BATTERY, 85);
        break;
    case DSU_BATTERY_FULL:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_ON_BATTERY, 100);
        break;
    case DSU_BATTERY_CHARGING:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_CHARGING, -1);
        break;
    case DSU_BATTERY_CHARGED:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_CHARGING, 100);
        break;
    default:
        SDL_SendJoystickPowerInfo(joystick, SDL_POWERSTATE_UNKNOWN, -1);
        break;
    }
}

static void DSU_JoystickUpdate(SDL_Joystick *joystick)
{
    DSU_Context *ctx = s_dsu_ctx;
    struct joystick_hwdata *hwdata = joystick ? joystick->hwdata : NULL;
    DSU_ControllerSlot snap;
    Uint64 timestamp;
    int i;

    if (!ctx || !ctx->slots_mutex || !hwdata ||
        hwdata->server_index < 0 || hwdata->server_index >= ctx->server_count ||
        hwdata->slot_id >= DSU_MAX_SLOTS) {
        return;
    }

    /* Snapshot slot state under mutex, then unlock before calling SDL_SendJoystick* */
    SDL_LockMutex(ctx->slots_mutex);
    snap = ctx->servers[hwdata->server_index].slots[hwdata->slot_id];
    SDL_UnlockMutex(ctx->slots_mutex);

    if (!snap.connected) {
        return;
    }

    timestamp = SDL_GetTicksNS();

    for (i = 0; i < joystick->nbuttons && i < 12; ++i) {
        bool pressed = ((snap.buttons & (1u << i)) != 0);
        SDL_SendJoystickButton(timestamp, joystick, (Uint8)i, pressed);
    }

    for (i = 0; i < joystick->naxes && i < 6; ++i) {
        SDL_SendJoystickAxis(timestamp, joystick, (Uint8)i, snap.axes[i]);
    }

    SDL_SendJoystickHat(timestamp, joystick, 0, snap.hat);

    if (hwdata->has_touchpad && joystick->ntouchpads > 0) {
        float x1 = SDL_clamp((float)snap.touch1_x / DSU_TOUCHPAD_WIDTH, 0.0f, 1.0f);
        float y1 = SDL_clamp((float)snap.touch1_y / DSU_TOUCHPAD_HEIGHT, 0.0f, 1.0f);
        float x2 = SDL_clamp((float)snap.touch2_x / DSU_TOUCHPAD_WIDTH, 0.0f, 1.0f);
        float y2 = SDL_clamp((float)snap.touch2_y / DSU_TOUCHPAD_HEIGHT, 0.0f, 1.0f);

        SDL_SendJoystickTouchpad(timestamp, joystick, 0, 0, snap.touch1_active,
                                 x1, y1, snap.touch1_active ? 1.0f : 0.0f);
        SDL_SendJoystickTouchpad(timestamp, joystick, 0, 1, snap.touch2_active,
                                 x2, y2, snap.touch2_active ? 1.0f : 0.0f);
    }

    if (!hwdata->has_sent_initial || hwdata->last_battery != snap.battery) {
        DSU_SendBatteryState(joystick, snap.battery);
        hwdata->last_battery = snap.battery;
        hwdata->has_sent_initial = true;
    }

    if (hwdata->sensors_enabled && snap.motion_timestamp_us != 0 &&
        snap.motion_timestamp_us != hwdata->last_motion_timestamp_us) {
        Uint64 sensor_ts_ns = SDL_US_TO_NS(snap.motion_timestamp_us);
        if (hwdata->has_gyro && snap.has_gyro) {
            SDL_SendJoystickSensor(timestamp, joystick, SDL_SENSOR_GYRO, sensor_ts_ns, snap.gyro, 3);
        }
        if (hwdata->has_accel && snap.has_accel) {
            SDL_SendJoystickSensor(timestamp, joystick, SDL_SENSOR_ACCEL, sensor_ts_ns, snap.accel, 3);
        }
        hwdata->last_motion_timestamp_us = snap.motion_timestamp_us;
    }
}

static void DSU_JoystickClose(SDL_Joystick *joystick)
{
    if (joystick && joystick->hwdata) {
        SDL_free(joystick->hwdata);
        joystick->hwdata = NULL;
    }
}

static void DSU_JoystickQuit(void)
{
    DSU_Context *ctx = s_dsu_ctx;
    int s;

    if (!ctx) {
        return;
    }

    s_dsu_ctx = NULL;

    /* Signal all receiver threads to stop */
    for (s = 0; s < ctx->server_count; ++s) {
        SDL_SetAtomicInt(&ctx->servers[s].running, 0);
    }

    /* Join receiver threads BEFORE closing sockets (prevents fd-close races) */
    for (s = 0; s < ctx->server_count; ++s) {
        if (ctx->servers[s].receiver_thread) {
            SDL_WaitThread(ctx->servers[s].receiver_thread, NULL);
            ctx->servers[s].receiver_thread = NULL;
        }
    }

    /* Now close sockets cleanly */
    for (s = 0; s < ctx->server_count; ++s) {
        if (ctx->servers[s].sock != DSU_INVALID_SOCKET) {
            DSU_CloseSocket(ctx, ctx->servers[s].sock);
            ctx->servers[s].sock = DSU_INVALID_SOCKET;
        }
    }

    DSU_CleanupSockets(ctx);

    if (ctx->slots_mutex) {
        SDL_DestroyMutex(ctx->slots_mutex);
        ctx->slots_mutex = NULL;
    }

    SDL_free(ctx);
}

SDL_JoystickDriver SDL_DSU_JoystickDriver = {
    DSU_JoystickInit,
    NULL, /* InitUpdates */
    NULL, /* QuitUpdates */
    DSU_JoystickQueryDevices,
    NULL, /* DetectDevices */
    NULL, /* PrepareDevice */
    NULL, /* UpdateSteamVirtualGamepadSlot */
    DSU_JoystickGetGamepadMapping,
    DSU_JoystickOpen,
    DSU_JoystickRumble,
    NULL, /* RumbleTriggers */
    NULL, /* SetLED */
    NULL, /* SendEffect */
    DSU_JoystickSetSensorsEnabled,
    NULL, /* SetPlayerIndex */
    DSU_JoystickUpdate,
    DSU_JoystickClose,
    DSU_JoystickQuit
};

#endif /* SDL_JOYSTICK_DSU */
