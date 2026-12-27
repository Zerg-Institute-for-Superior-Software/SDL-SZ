/*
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
     be misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "SDL_internal.h"
#include "regression.h"

#include "joystick/dsu/SDL_dsuprotocol.h"

// Cygwin supplies POSIX sockets, whose fd_set and select conflict with Winsock.
#if defined(SDL_PLATFORM_WINDOWS) && !defined(__CYGWIN__)
#define SDL_DSU_USE_WINSOCK 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET test_socket_t;
#define TEST_INVALID_SOCKET INVALID_SOCKET
#define test_closesocket(s) closesocket(s)
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
typedef int test_socket_t;
#define TEST_INVALID_SOCKET (-1)
#define test_closesocket(s) close(s)
#endif

static Uint16 read_u16_le(const Uint8 *p)
{
    return (Uint16)(((Uint16)p[0]) | ((Uint16)p[1] << 8));
}

static Uint32 read_u32_le(const Uint8 *p)
{
    return ((Uint32)p[0]) |
           ((Uint32)p[1] << 8) |
           ((Uint32)p[2] << 16) |
           ((Uint32)p[3] << 24);
}

static void write_u16_le(Uint8 *p, Uint16 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
}

static void write_u32_le(Uint8 *p, Uint32 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
    p[2] = (Uint8)((v >> 16) & 0xFFu);
    p[3] = (Uint8)((v >> 24) & 0xFFu);
}

static void write_u64_le(Uint8 *p, Uint64 v)
{
    write_u32_le(p, (Uint32)(v & 0xFFFFFFFFu));
    write_u32_le(p + 4, (Uint32)((v >> 32) & 0xFFFFFFFFu));
}

static void write_f32_le(Uint8 *p, float v)
{
    Uint32 bits = 0;
    SDL_memcpy(&bits, &v, sizeof(bits));
    write_u32_le(p, bits);
}

static test_socket_t bind_loopback_udp(Uint16 *out_port)
{
    test_socket_t sock;
    struct sockaddr_in addr;
#ifdef SDL_DSU_USE_WINSOCK
    int addr_len = (int)sizeof(addr);
#else
    socklen_t addr_len = (socklen_t)sizeof(addr);
#endif

    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(sock != TEST_INVALID_SOCKET);

    SDL_zero(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = 0;
    addr.sin_addr.s_addr = SDL_Swap32BE(0x7F000001u);

    CHECK(bind(sock, (const struct sockaddr *)&addr, addr_len) == 0);
    CHECK(getsockname(sock, (struct sockaddr *)&addr, &addr_len) == 0);
    *out_port = SDL_Swap16BE(addr.sin_port);
    CHECK(*out_port != 0);
    return sock;
}

static int recv_udp_timeout(test_socket_t sock, Uint8 *buf, int buf_len,
                            struct sockaddr_in *from, int timeout_ms)
{
    int rc;
#ifdef SDL_DSU_USE_WINSOCK
    WSAPOLLFD pfd;
    int from_len = (int)sizeof(*from);
    pfd.fd = sock;
    pfd.events = POLLRDNORM;
    pfd.revents = 0;
    rc = WSAPoll(&pfd, 1, timeout_ms);
    if (rc <= 0) {
        return rc;
    }
    return recvfrom(sock, (char *)buf, buf_len, 0, (struct sockaddr *)from, &from_len);
#else
    struct pollfd pfd;
    socklen_t from_len = (socklen_t)sizeof(*from);
    pfd.fd = sock;
    pfd.events = POLLIN;
    pfd.revents = 0;
    rc = poll(&pfd, 1, timeout_ms);
    if (rc <= 0) {
        return rc;
    }
    return (int)recvfrom(sock, buf, (size_t)buf_len, 0, (struct sockaddr *)from, &from_len);
#endif
}

static void sign_server_packet(Uint8 *buf, size_t total_len, Uint16 version, Uint16 header_len, Uint32 msg_type)
{
    Uint32 crc;
    SDL_memcpy(buf, DSU_MAGIC_SERVER, 4);
    write_u16_le(buf + 4, version);
    write_u16_le(buf + 6, header_len);
    write_u32_le(buf + 8, 0u);
    write_u32_le(buf + 12, 0x12345678u);
    write_u32_le(buf + 16, msg_type);
    crc = SDL_crc32(0, buf, total_len);
    write_u32_le(buf + 8, crc);
}

static void send_udp(test_socket_t sock, const struct sockaddr_in *dest, const Uint8 *buf, size_t len)
{
#ifdef SDL_DSU_USE_WINSOCK
    int sent = sendto(sock, (const char *)buf, (int)len, 0,
                      (const struct sockaddr *)dest, (int)sizeof(*dest));
#else
    ssize_t sent = sendto(sock, buf, len, 0,
                          (const struct sockaddr *)dest, (socklen_t)sizeof(*dest));
#endif
    CHECK(sent >= 0 && (size_t)sent == len);
}

static void build_data_packet(Uint8 out[DSU_DATA_PACKET_SIZE],
                              Uint8 slot,
                              Uint8 state,
                              Uint32 pkt_num,
                              Uint8 btn1,
                              Uint8 btn2,
                              Uint8 btn_ps,
                              Uint8 btn_touch,
                              Uint64 motion_ts_us)
{
    SDL_memset(out, 0, DSU_DATA_PACKET_SIZE);
    out[20] = slot;
    out[21] = state;
    out[22] = DSU_MODEL_FULL_GYRO;
    out[23] = DSU_CONN_BLUETOOTH;
    out[24] = 0xAA; out[25] = 0xBB; out[26] = 0xCC;
    out[27] = 0xDD; out[28] = 0xEE; out[29] = 0xFF;
    out[30] = DSU_BATTERY_HIGH;
    out[31] = (state == DSU_STATE_CONNECTED) ? 1 : 0;
    write_u32_le(out + 32, pkt_num);
    out[36] = btn1;
    out[37] = btn2;
    out[38] = btn_ps;
    out[39] = btn_touch;
    /* Extreme boundary stick & trigger values */
    out[40] = 0;   /* LX = -32768 */
    out[41] = 255; /* LY = -32768 (full up) */
    out[42] = 255; /* RX = +32767 */
    out[43] = 0;   /* RY = +32767 (full down) */
    out[54] = 0;   /* R2 = -32768 */
    out[55] = 255; /* L2 = +32767 */
    /* Touchpad */
    out[56] = 1;   /* touch1 active */
    out[57] = 1;   /* touch1 id */
    write_u16_le(out + 58, 960);
    write_u16_le(out + 60, 471);
    out[62] = 0;   /* touch2 inactive */
    /* Motion */
    write_u64_le(out + 68, motion_ts_us);
    write_f32_le(out + 76, 0.0f);
    write_f32_le(out + 80, 1.0f);
    write_f32_le(out + 84, 0.0f);
    write_f32_le(out + 88, 180.0f);
    write_f32_le(out + 92, -90.0f);
    write_f32_le(out + 96, 45.0f);

    sign_server_packet(out, DSU_DATA_PACKET_SIZE, DSU_PROTOCOL_VERSION,
                       DSU_DATA_PACKET_SIZE - DSU_COMMON_HEADER_SIZE, DSU_MSG_DATA);
}

static SDL_JoystickID find_dsu_joystick(void)
{
    int count = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&count);
    SDL_JoystickID found = 0;
    int i;
    if (ids) {
        for (i = 0; i < count; ++i) {
            const char *path = SDL_GetJoystickPathForID(ids[i]);
            if (path && SDL_strncmp(path, "dsu://", 6) == 0) {
                found = ids[i];
                break;
            }
        }
        SDL_free(ids);
    }
    return found;
}

static void disabled_by_default(void)
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    CHECK(SDL_Init(SDL_INIT_JOYSTICK));
    SDL_UpdateJoysticks();
    CHECK(find_dsu_joystick() == 0);
    SDL_Quit();

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_JOYSTICK_DSU, "0");
    CHECK(SDL_Init(SDL_INIT_JOYSTICK));
    SDL_UpdateJoysticks();
    CHECK(find_dsu_joystick() == 0);
    SDL_Quit();
}

static void handshake_input_and_spoof_rejection(void)
{
#ifdef SDL_DSU_USE_WINSOCK
    WSADATA wsa_data;
    CHECK(WSAStartup(MAKEWORD(2, 2), &wsa_data) == 0);
#endif
    Uint16 server_port = 0;
    Uint16 spoof_port = 0;
    test_socket_t server_sock = bind_loopback_udp(&server_port);
    test_socket_t spoof_sock = bind_loopback_udp(&spoof_port);
    char port_str[16];
    Uint8 rx[512];
    struct sockaddr_in client_addr;
    int n;
    Uint8 ports_resp[32];
    Uint8 pkt[DSU_DATA_PACKET_SIZE];
    SDL_JoystickID dsu_id = 0;
    SDL_Gamepad *gp;
    SDL_Joystick *js;
    Uint64 deadline;
    bool got_gyro = false;
    bool got_accel = false;
    bool got_removed = false;

    CHECK(server_port != spoof_port);
    (void)SDL_snprintf(port_str, sizeof(port_str), "%u", (unsigned int)server_port);

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_JOYSTICK_DSU, "1");
    SDL_SetHint(SDL_HINT_DSU_SERVER, "127.0.0.1");
    SDL_SetHint(SDL_HINT_DSU_SERVER_PORT, port_str);
    SDL_SetHint(SDL_HINT_DSU_CLIENT_PORT, "0");

    CHECK(SDL_Init(SDL_INIT_GAMEPAD));

    /* 1. Receive and validate Cemuhook PORTS_INFO request from SDL client */
    SDL_zero(client_addr);
    n = recv_udp_timeout(server_sock, rx, (int)sizeof(rx), &client_addr, 2000);
    CHECK(n == DSU_PORTS_INFO_REQ_SIZE);
    CHECK(SDL_Swap32BE(client_addr.sin_addr.s_addr) == 0x7F000001u);
    CHECK(SDL_memcmp(rx, DSU_MAGIC_CLIENT, 4) == 0);
    CHECK(read_u16_le(rx + 4) == DSU_PROTOCOL_VERSION);
    CHECK(read_u16_le(rx + 6) == DSU_PORTS_INFO_REQ_SIZE - DSU_COMMON_HEADER_SIZE);
    {
        Uint32 got_crc = read_u32_le(rx + 8);
        write_u32_le(rx + 8, 0u);
        CHECK(got_crc == SDL_crc32(0, rx, (size_t)n));
    }
    CHECK(read_u32_le(rx + 16) == DSU_MSG_PORTS_INFO);
    CHECK(read_u32_le(rx + 20) == DSU_MAX_SLOTS);
    CHECK(rx[24] == 0 && rx[25] == 1 && rx[26] == 2 && rx[27] == 3);

    /* 2. Reply with PORTS_INFO claiming slot 0 is connected, expect DATA subscription */
    SDL_zeroa(ports_resp);
    ports_resp[20] = 0;
    ports_resp[21] = DSU_STATE_CONNECTED;
    ports_resp[22] = DSU_MODEL_FULL_GYRO;
    ports_resp[23] = DSU_CONN_BLUETOOTH;
    ports_resp[30] = DSU_BATTERY_HIGH;
    sign_server_packet(ports_resp, sizeof(ports_resp), DSU_PROTOCOL_VERSION,
                       (Uint16)(sizeof(ports_resp) - DSU_COMMON_HEADER_SIZE), DSU_MSG_PORTS_INFO);
    send_udp(server_sock, &client_addr, ports_resp, sizeof(ports_resp));

    {
        struct sockaddr_in sub_from;
        /* Slow initialization can leave a periodic PORTS_INFO request ahead of the subscription. */
        deadline = SDL_GetTicks() + 2000;
        do {
            const Uint64 now = SDL_GetTicks();
            REQUIRE(now < deadline);
            n = recv_udp_timeout(server_sock, rx, (int)sizeof(rx), &sub_from, (int)(deadline - now));
        } while (n == DSU_PORTS_INFO_REQ_SIZE && read_u32_le(rx + 16) == DSU_MSG_PORTS_INFO);
        REQUIRE(n == DSU_DATA_REQ_SIZE);
        CHECK(read_u32_le(rx + 16) == DSU_MSG_DATA);
        CHECK(rx[20] == 1 && rx[21] == 0);
    }

    /* 3. Negative tests: corrupted CRC, wrong version, mismatched framing length, spoofed sender */
    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 1, 0, DSU_BUTTON_CROSS, 0, 0, 1000000ULL);
    pkt[99] ^= 0xFFu; /* break CRC */
    send_udp(server_sock, &client_addr, pkt, sizeof(pkt));

    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 2, 0, DSU_BUTTON_CROSS, 0, 0, 1000000ULL);
    sign_server_packet(pkt, sizeof(pkt), 999, DSU_DATA_PACKET_SIZE - DSU_COMMON_HEADER_SIZE, DSU_MSG_DATA);
    send_udp(server_sock, &client_addr, pkt, sizeof(pkt));

    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 3, 0, DSU_BUTTON_CROSS, 0, 0, 1000000ULL);
    sign_server_packet(pkt, sizeof(pkt), DSU_PROTOCOL_VERSION, 64, DSU_MSG_DATA);
    send_udp(server_sock, &client_addr, pkt, sizeof(pkt));

    /* Valid packet from spoofed port must be rejected */
    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 4, 0, DSU_BUTTON_CROSS, 0, 0, 1000000ULL);
    send_udp(spoof_sock, &client_addr, pkt, sizeof(pkt));

    SDL_Delay(60);
    SDL_UpdateJoysticks();
    CHECK(find_dsu_joystick() == 0);

    /* 4. Send valid DATA packet #1 from legitimate server */
    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 10,
                      DSU_BUTTON_OPTIONS | DSU_BUTTON_DPAD_UP | DSU_BUTTON_DPAD_RIGHT,
                      DSU_BUTTON_CROSS | DSU_BUTTON_L1,
                      1, 1, 1000000ULL);
    send_udp(server_sock, &client_addr, pkt, sizeof(pkt));

    deadline = SDL_GetTicks() + 2000;
    while (SDL_GetTicks() < deadline) {
        SDL_UpdateJoysticks();
        dsu_id = find_dsu_joystick();
        if (dsu_id != 0) {
            break;
        }
        SDL_Delay(10);
    }
    CHECK(dsu_id != 0);
    CHECK(SDL_IsGamepad(dsu_id));

    gp = SDL_OpenGamepad(dsu_id);
    CHECK(gp != NULL);
    js = SDL_GetGamepadJoystick(gp);
    CHECK(js != NULL);
    CHECK(SDL_GetGamepadConnectionState(gp) == SDL_JOYSTICK_CONNECTION_WIRELESS);
    CHECK(SDL_GamepadHasSensor(gp, SDL_SENSOR_GYRO));
    CHECK(SDL_GamepadHasSensor(gp, SDL_SENSOR_ACCEL));
    CHECK(SDL_SetGamepadSensorEnabled(gp, SDL_SENSOR_GYRO, true));
    CHECK(SDL_SetGamepadSensorEnabled(gp, SDL_SENSOR_ACCEL, true));

    SDL_UpdateJoysticks();

    /* Verify buttons, hat, extreme sticks/triggers, touchpad, battery */
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(!SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_EAST));
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER));
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_START));
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_GUIDE));
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_TOUCHPAD));
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_UP));
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_RIGHT));
    CHECK(!SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_DOWN));

    CHECK(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX) == SDL_JOYSTICK_AXIS_MIN);
    CHECK(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTY) == SDL_JOYSTICK_AXIS_MIN);
    CHECK(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHTX) == SDL_JOYSTICK_AXIS_MAX);
    CHECK(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHTY) == SDL_JOYSTICK_AXIS_MAX);
    CHECK(SDL_GetJoystickAxis(js, 4) == SDL_JOYSTICK_AXIS_MAX);
    CHECK(SDL_GetJoystickAxis(js, 5) == SDL_JOYSTICK_AXIS_MIN);
    CHECK(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) == SDL_JOYSTICK_AXIS_MAX);
    CHECK(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == 0);

    {
        bool down0 = false, down1 = true;
        float x0 = 0.0f, y0 = 0.0f, p0 = 0.0f;
        float x1 = 0.0f, y1 = 0.0f, p1 = 0.0f;
        CHECK(SDL_GetNumGamepadTouchpads(gp) == 1);
        CHECK(SDL_GetNumGamepadTouchpadFingers(gp, 0) == 2);
        CHECK(SDL_GetGamepadTouchpadFinger(gp, 0, 0, &down0, &x0, &y0, &p0));
        CHECK(SDL_GetGamepadTouchpadFinger(gp, 0, 1, &down1, &x1, &y1, &p1));
        CHECK(down0 && !down1);
        CHECK(SDL_fabsf(x0 - 0.5f) < 0.01f);
        CHECK(SDL_fabsf(y0 - 0.5f) < 0.01f);
        CHECK(p0 == 1.0f);
    }

    {
        int percent = -1;
        SDL_PowerState ps = SDL_GetGamepadPowerInfo(gp, &percent);
        CHECK(ps == SDL_POWERSTATE_ON_BATTERY);
        CHECK(percent == 85);
    }

    /* 5. Drain old events, send Packet #2 with new motion timestamp, verify spoof cannot clear buttons */
    {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
        }
    }

    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 11,
                      DSU_BUTTON_OPTIONS | DSU_BUTTON_DPAD_UP | DSU_BUTTON_DPAD_RIGHT,
                      DSU_BUTTON_CROSS | DSU_BUTTON_L1,
                      1, 1, 2000000ULL);
    send_udp(server_sock, &client_addr, pkt, sizeof(pkt));

    /* Spoofed packet trying to clear all buttons and disconnect slot */
    build_data_packet(pkt, 0, DSU_STATE_DISCONNECTED, 12, 0, 0, 0, 0, 3000000ULL);
    send_udp(spoof_sock, &client_addr, pkt, sizeof(pkt));

    deadline = SDL_GetTicks() + 1000;
    while (SDL_GetTicks() < deadline && !(got_gyro && got_accel)) {
        SDL_Event ev;
        SDL_UpdateJoysticks();
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE && ev.gsensor.which == dsu_id) {
                if (ev.gsensor.sensor == SDL_SENSOR_GYRO) {
                    CHECK(ev.gsensor.sensor_timestamp == SDL_US_TO_NS(2000000ULL));
                    CHECK(SDL_fabsf(ev.gsensor.data[0] - SDL_PI_F) < 0.01f);
                    CHECK(SDL_fabsf(ev.gsensor.data[1] + (SDL_PI_F * 0.5f)) < 0.01f);
                    CHECK(SDL_fabsf(ev.gsensor.data[2] - (SDL_PI_F * 0.25f)) < 0.01f);
                    got_gyro = true;
                } else if (ev.gsensor.sensor == SDL_SENSOR_ACCEL) {
                    CHECK(ev.gsensor.sensor_timestamp == SDL_US_TO_NS(2000000ULL));
                    CHECK(SDL_fabsf(ev.gsensor.data[1] - SDL_STANDARD_GRAVITY) < 0.01f);
                    got_accel = true;
                }
            }
        }
        SDL_Delay(5);
    }
    CHECK(got_gyro);
    CHECK(got_accel);
    CHECK(SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_SOUTH));

    /* 6. Rumble round-trip */
    CHECK(SDL_RumbleGamepad(gp, 0xAB00, 0xCD00, 1000));
    {
        struct sockaddr_in rumble_from;
        Uint64 rumble_deadline = SDL_GetTicks() + 2000;
        bool got_rumble = false;
        while (SDL_GetTicks() < rumble_deadline) {
            n = recv_udp_timeout(server_sock, rx, (int)sizeof(rx), &rumble_from, 100);
            if (n == DSU_RUMBLE_PACKET_SIZE && read_u32_le(rx + 16) == DSU_MSG_RUMBLE) {
                Uint32 got_crc = read_u32_le(rx + 8);
                CHECK(SDL_memcmp(rx, DSU_MAGIC_CLIENT, 4) == 0);
                CHECK(read_u16_le(rx + 4) == DSU_PROTOCOL_VERSION);
                CHECK(read_u16_le(rx + 6) == DSU_RUMBLE_PACKET_SIZE - DSU_COMMON_HEADER_SIZE);
                write_u32_le(rx + 8, 0u);
                CHECK(got_crc == SDL_crc32(0, rx, (size_t)n));
                CHECK(rx[20] == 0);
                CHECK(rx[21] == 0xAB);
                CHECK(rx[22] == 0xCD);
                got_rumble = true;
                break;
            }
        }
        CHECK(got_rumble);
    }

    /* 7. Clean disconnect from legitimate server */
    build_data_packet(pkt, 0, DSU_STATE_DISCONNECTED, 13, 0, 0, 0, 0, 4000000ULL);
    send_udp(server_sock, &client_addr, pkt, sizeof(pkt));

    deadline = SDL_GetTicks() + 2000;
    while (SDL_GetTicks() < deadline && !got_removed) {
        SDL_Event ev;
        SDL_UpdateJoysticks();
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_JOYSTICK_REMOVED && ev.jdevice.which == dsu_id) {
                got_removed = true;
            }
        }
        SDL_Delay(10);
    }
    CHECK(got_removed);

    SDL_CloseGamepad(gp);
    SDL_Quit();

    test_closesocket(spoof_sock);
    test_closesocket(server_sock);
#ifdef SDL_DSU_USE_WINSOCK
    WSACleanup();
#endif
}

typedef struct DSUFloodArgs
{
    test_socket_t sock;
    struct sockaddr_in dest;
    SDL_AtomicInt stop;
} DSUFloodArgs;

static int SDLCALL dsu_udp_flood_thread(void *userdata)
{
    DSUFloodArgs *args = (DSUFloodArgs *)userdata;
    Uint8 junk[DSU_HEADER_SIZE];
    SDL_memset(junk, 0x55, sizeof(junk));
    while (SDL_GetAtomicInt(&args->stop) == 0) {
#ifdef SDL_DSU_USE_WINSOCK
        (void)sendto(args->sock, (const char *)junk, (int)sizeof(junk), 0,
                     (const struct sockaddr *)&args->dest, (int)sizeof(args->dest));
#else
        (void)sendto(args->sock, junk, sizeof(junk), 0,
                     (const struct sockaddr *)&args->dest, (socklen_t)sizeof(args->dest));
#endif
    }
    return 0;
}

static void reconnect_digital_triggers_multiserver_and_flood(void)
{
#ifdef SDL_DSU_USE_WINSOCK
    WSADATA wsa_data;
    CHECK(WSAStartup(MAKEWORD(2, 2), &wsa_data) == 0);
#endif
    Uint16 server1_port = 0;
    Uint16 server2_port = 0;
    Uint16 unused_default_port = 0;
    test_socket_t server1_sock = bind_loopback_udp(&server1_port);
    test_socket_t server2_sock = bind_loopback_udp(&server2_port);
    test_socket_t unused_sock = bind_loopback_udp(&unused_default_port);
    char hint_servers[128];
    char def_port_str[16];
    Uint8 rx[512];
    struct sockaddr_in client1_addr;
    struct sockaddr_in client2_addr;
    Uint8 pkt[DSU_DATA_PACKET_SIZE];
    int n;

    /* 1. Malformed host:badport must NOT silently fall back to SDL_HINT_DSU_SERVER_PORT */
    (void)SDL_snprintf(def_port_str, sizeof(def_port_str), "%u", (unsigned int)unused_default_port);
    (void)SDL_snprintf(hint_servers, sizeof(hint_servers),
                       "127.0.0.1:notaport,127.0.0.1:%u,127.0.0.1:%u",
                       (unsigned int)server1_port, (unsigned int)server2_port);

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_JOYSTICK_DSU, "1");
    SDL_SetHint(SDL_HINT_DSU_SERVER, hint_servers);
    SDL_SetHint(SDL_HINT_DSU_SERVER_PORT, def_port_str);
    SDL_SetHint(SDL_HINT_DSU_CLIENT_PORT, "notaport");

    CHECK(SDL_Init(SDL_INIT_GAMEPAD));

    /* Both valid servers must receive PORTS_INFO; unused_default_port must NOT receive anything */
    SDL_zero(client1_addr);
    SDL_zero(client2_addr);
    n = recv_udp_timeout(server1_sock, rx, (int)sizeof(rx), &client1_addr, 2000);
    CHECK(n == DSU_PORTS_INFO_REQ_SIZE);
    n = recv_udp_timeout(server2_sock, rx, (int)sizeof(rx), &client2_addr, 2000);
    CHECK(n == DSU_PORTS_INFO_REQ_SIZE);
    {
        struct sockaddr_in dummy_from;
        n = recv_udp_timeout(unused_sock, rx, (int)sizeof(rx), &dummy_from, 100);
        CHECK(n <= 0);
    }

    /* 2. Connect slot 0 on server 1 as FULL_GYRO with digital L2/R2 fallback (analog bytes 0) */
    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 1, 0,
                      DSU_BUTTON_L2 | DSU_BUTTON_R2, 0, 0, 1000000ULL);
    pkt[54] = 0; /* analog R2 = 0 */
    pkt[55] = 0; /* analog L2 = 0 */
    sign_server_packet(pkt, sizeof(pkt), DSU_PROTOCOL_VERSION,
                       DSU_DATA_PACKET_SIZE - DSU_COMMON_HEADER_SIZE, DSU_MSG_DATA);
    send_udp(server1_sock, &client1_addr, pkt, sizeof(pkt));

    /* Also send packet on server 2 with state=CONNECTED but byte 31 (is_connected) == 0 -> must NOT connect */
    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 1, 0, 0, 0, 0, 0);
    pkt[31] = 0;
    sign_server_packet(pkt, sizeof(pkt), DSU_PROTOCOL_VERSION,
                       DSU_DATA_PACKET_SIZE - DSU_COMMON_HEADER_SIZE, DSU_MSG_DATA);
    send_udp(server2_sock, &client2_addr, pkt, sizeof(pkt));

    SDL_JoystickID id1 = 0;
    {
        Uint64 deadline = SDL_GetTicks() + 2000;
        while (SDL_GetTicks() < deadline) {
            SDL_UpdateJoysticks();
            id1 = find_dsu_joystick();
            if (id1 != 0) {
                break;
            }
            SDL_Delay(10);
        }
    }
    CHECK(id1 != 0);

    /* Ensure only 1 DSU joystick connected (server 2's is_connected==0 packet was ignored) */
    {
        int count = 0;
        int dsu_count = 0;
        SDL_JoystickID *ids = SDL_GetJoysticks(&count);
        for (int i = 0; ids && i < count; ++i) {
            const char *path = SDL_GetJoystickPathForID(ids[i]);
            if (path && SDL_strncmp(path, "dsu://", 6) == 0) {
                dsu_count++;
            }
        }
        SDL_free(ids);
        CHECK_INT(dsu_count, 1);
    }

    {
        SDL_Gamepad *gp = SDL_OpenGamepad(id1);
        REQUIRE(gp != NULL);
        SDL_UpdateJoysticks();
        CHECK(SDL_GamepadHasSensor(gp, SDL_SENSOR_GYRO));
        CHECK(SDL_GamepadHasSensor(gp, SDL_SENSOR_ACCEL));
        /* Digital L2/R2 bits must drive trigger axes when analog bytes are 0 */
        CHECK_INT(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER), SDL_JOYSTICK_AXIS_MAX);
        CHECK_INT(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), SDL_JOYSTICK_AXIS_MAX);
        SDL_CloseGamepad(gp);
    }

    /* 3. Disconnect slot 0 and reconnect as DSU_MODEL_NO_GYRO with motion_ts=0:
     *    must NOT inherit stale has_gyro / has_accel capabilities from previous controller! */
    build_data_packet(pkt, 0, DSU_STATE_DISCONNECTED, 2, 0, 0, 0, 0, 0);
    send_udp(server1_sock, &client1_addr, pkt, sizeof(pkt));
    {
        Uint64 deadline = SDL_GetTicks() + 2000;
        while (SDL_GetTicks() < deadline) {
            SDL_UpdateJoysticks();
            if (find_dsu_joystick() == 0) {
                break;
            }
            SDL_Delay(10);
        }
        CHECK(find_dsu_joystick() == 0);
    }

    build_data_packet(pkt, 0, DSU_STATE_CONNECTED, 3, 0, 0, 0, 0, 0);
    pkt[22] = DSU_MODEL_NO_GYRO;
    sign_server_packet(pkt, sizeof(pkt), DSU_PROTOCOL_VERSION,
                       DSU_DATA_PACKET_SIZE - DSU_COMMON_HEADER_SIZE, DSU_MSG_DATA);
    send_udp(server1_sock, &client1_addr, pkt, sizeof(pkt));

    {
        SDL_JoystickID id_nogyro = 0;
        Uint64 deadline = SDL_GetTicks() + 2000;
        while (SDL_GetTicks() < deadline) {
            SDL_UpdateJoysticks();
            id_nogyro = find_dsu_joystick();
            if (id_nogyro != 0) {
                break;
            }
            SDL_Delay(10);
        }
        REQUIRE(id_nogyro != 0);
        SDL_Gamepad *gp = SDL_OpenGamepad(id_nogyro);
        REQUIRE(gp != NULL);
        CHECK(!SDL_GamepadHasSensor(gp, SDL_SENSOR_GYRO));
        CHECK(!SDL_GamepadHasSensor(gp, SDL_SENSOR_ACCEL));
        SDL_CloseGamepad(gp);
    }

    /* 4. UDP flood during joystick shutdown must NOT hang DSU_ReceiverThread */
    {
        DSUFloodArgs flood;
        SDL_Thread *flooder;
        Uint64 freq = SDL_GetPerformanceFrequency();
        Uint64 t0, t1, elapsed_ms;
        flood.sock = server1_sock;
        flood.dest = client1_addr;
        SDL_SetAtomicInt(&flood.stop, 0);
        flooder = SDL_CreateThread(dsu_udp_flood_thread, "dsu_flood", &flood);
        REQUIRE(flooder != NULL);
        SDL_Delay(30);
        t0 = SDL_GetPerformanceCounter();
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK);
        t1 = SDL_GetPerformanceCounter();
        elapsed_ms = (freq > 0 && t1 >= t0) ? ((t1 - t0) * 1000ULL) / freq : 0;
        SDL_SetAtomicInt(&flood.stop, 1);
        SDL_WaitThread(flooder, NULL);
        SDL_Quit();
        CHECK(elapsed_ms < 1500);
    }

    test_closesocket(unused_sock);
    test_closesocket(server2_sock);
    test_closesocket(server1_sock);
#ifdef SDL_DSU_USE_WINSOCK
    WSACleanup();
#endif
}

static const RegressionCase cases[] = {
    { "disabled_by_default", disabled_by_default },
    { "handshake_input_and_spoof_rejection", handshake_input_and_spoof_rejection },
    { "reconnect_digital_triggers_multiserver_and_flood", reconnect_digital_triggers_multiserver_and_flood },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
