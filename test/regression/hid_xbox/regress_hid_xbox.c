/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Xbox drivers with the packets of a fake controller, see fakehid.h */
#include "SDL_internal.h"

/* The GIP driver is included to give it a clock that only the test moves */
static Uint64 fake_ticks = 1000;
static int main_thread_ticks; /* The time that only the main thread sees, as if it had passed since a packet was sent */

static Uint64 GetFakeTicks(void)
{
    return fake_ticks + (SDL_IsMainThread() ? main_thread_ticks : 0);
}

/* The allocation of the GIP driver that fails, 1 is the next one and 0 is none */
static int failing_allocation;

static bool AllocationFails(void)
{
    return failing_allocation > 0 && --failing_allocation == 0;
}

static void *DriverMalloc(size_t size)
{
    return AllocationFails() ? NULL : SDL_malloc(size);
}

static void *DriverCalloc(size_t count, size_t size)
{
    return AllocationFails() ? NULL : SDL_calloc(count, size);
}

#undef SDL_GetTicks
#define SDL_GetTicks GetFakeTicks
#pragma push_macro("SDL_malloc")
#pragma push_macro("SDL_calloc")
#undef SDL_malloc
#undef SDL_calloc
#define SDL_malloc DriverMalloc
#define SDL_calloc DriverCalloc
#include "joystick/hidapi/SDL_hidapi_gip.c"
#pragma pop_macro("SDL_malloc")
#pragma pop_macro("SDL_calloc")

#include "fakehid.h"
#include "regression.h"

#define SYSTEM GIP_FLAG_SYSTEM

static SDL_JoystickID FindJoystick(void)
{
    SDL_JoystickID result = 0;
    int i, count = 0;
    SDL_JoystickID *joysticks = SDL_GetJoysticks(&count);

    for (i = 0; i < count; ++i) {
        const char *path = SDL_GetJoystickPathForID(joysticks[i]);
        if (path && SDL_strcmp(path, FAKEHID_PATH) == 0) {
            result = joysticks[i];
            break;
        }
    }
    SDL_free(joysticks);
    return result;
}

static int PutLength(Uint8 *bytes, Uint64 length)
{
    int size = 0;

    while (length >= 0x80) {
        bytes[size++] = (Uint8)(0x80 | (length & 0x7f));
        length >>= 7;
    }
    bytes[size++] = (Uint8)length;
    return size;
}

/* The number of zeros that SendGIPPacket() adds after the data */
static int packet_padding;

/* Sends a GIP packet, with an offset (or for the first fragment the total length) if it's a fragment.
 * The length may be wrong, size is what the packet really carries. */
static void SendGIPPacket(Uint8 type, unsigned int flags, Uint64 length, Uint64 offset, const void *data, int size)
{
    Uint8 packet[64] = { type, (Uint8)flags, 1 };
    int header = 3;

    header += PutLength(&packet[header], length);
    if (flags & GIP_FLAG_FRAGMENT) {
        header += PutLength(&packet[header], offset);
    }
    REQUIRE(header + size + packet_padding <= (int)sizeof(packet));
    if (size > 0) {
        SDL_memcpy(&packet[header], data, size);
    }
    FakeHid_QueuePacket(packet, header + size + packet_padding);
}

/* Sends a GIP message in one packet, with any encoding of its length */
static void SendGIPWithLength(Uint8 type, const Uint8 *length, int length_size, const Uint8 *data, int size)
{
    Uint8 packet[64] = { type, 0, 1 };

    REQUIRE(3 + length_size + size <= (int)sizeof(packet));
    SDL_memcpy(&packet[3], length, length_size);
    SDL_memcpy(&packet[3 + length_size], data, size);
    FakeHid_QueuePacket(packet, 3 + length_size + size);
    SDL_UpdateJoysticks();
}

/* Sends a complete GIP message, the way a controller does it */
static void SendGIP(Uint8 type, unsigned int flags, const Uint8 *data, int size)
{
    const int max_size = 50;
    int offset;

    if (size <= max_size) {
        SendGIPPacket(type, flags, size, 0, data, size);
    } else {
        flags |= GIP_FLAG_FRAGMENT;
        SendGIPPacket(type, flags | GIP_FLAG_INIT_FRAG, max_size, size, data, max_size);
        for (offset = max_size; offset < size; offset += max_size) {
            const int part = SDL_min(size - offset, max_size);
            SendGIPPacket(type, flags, part, offset, &data[offset], part);
        }
        SendGIPPacket(type, flags, 0, size, NULL, 0);
    }
    SDL_UpdateJoysticks();
}

typedef struct GIPController
{
    Uint16 vendor_id;
    Uint16 product_id;
    Uint8 firmware_major;
    Uint8 firmware_minor;
    const char *type;
    const GUID *interfaces[4];
    const char *second_type;
    Uint32 motor_flags; /* The flags of a message for the motors, if there is one */
} GIPController;

static void SendGIPHello(const GIPController *controller)
{
    Uint8 hello[28] = { 0 };

    hello[8] = (Uint8)controller->vendor_id;
    hello[9] = (Uint8)(controller->vendor_id >> 8);
    hello[10] = (Uint8)controller->product_id;
    hello[11] = (Uint8)(controller->product_id >> 8);
    hello[12] = controller->firmware_major;
    hello[14] = controller->firmware_minor;
    hello[22] = 1; /* RF protocol 1.0 */
    hello[24] = 1; /* Security protocol 1.0 */
    hello[26] = 1; /* GIP 1.0 */
    SendGIP(GIP_CMD_HELLO_DEVICE, SYSTEM, hello, sizeof(hello));
}

static void SendGIPMetadata(const GIPController *controller)
{
    static const Uint8 in_messages[] = {
        GIP_CMD_PROTO_CONTROL, GIP_CMD_HELLO_DEVICE, GIP_CMD_STATUS_DEVICE, GIP_CMD_METADATA,
        GIP_CMD_GUIDE_BUTTON, GIP_CMD_HID_REPORT, GIP_CMD_EXTENDED
    };
    const char *types[2] = { controller->type, controller->second_type };
    const int num_types = controller->second_type ? 2 : 1;
    Uint8 metadata[512] = { 0 };
    Uint8 *device = &metadata[16];
    int length = 16;
    int i;

    device[6] = (Uint8)length;
    device[length++] = sizeof(in_messages);
    SDL_memcpy(&device[length], in_messages, sizeof(in_messages));
    length += sizeof(in_messages);

    device[10] = (Uint8)length;
    device[length++] = (Uint8)num_types;
    for (i = 0; i < num_types; ++i) {
        const int type_length = (int)SDL_strlen(types[i]);
        device[length++] = (Uint8)type_length;
        device[length++] = (Uint8)(type_length >> 8);
        SDL_memcpy(&device[length], types[i], type_length);
        length += type_length;
    }

    device[12] = (Uint8)length;
    device[13] = (Uint8)(length >> 8);
    for (i = 0; i < SDL_arraysize(controller->interfaces) && controller->interfaces[i]; ++i) {
        SDL_memcpy(&device[length + 1 + i * 16], controller->interfaces[i], 16);
    }
    device[length++] = (Uint8)i;
    length += i * 16;
    device[0] = (Uint8)length;
    device[1] = (Uint8)(length >> 8);

    metadata[0] = 16; /* The size of this header */
    metadata[2] = 1;  /* Version 1.0 */
    length += 16;
    if (controller->motor_flags) {
        Uint8 *message = &metadata[length + 1];
        metadata[length] = 1;
        message[0] = 15;
        message[2] = GIP_CMD_DIRECT_MOTOR;
        message[3] = 9;
        message[7] = (Uint8)controller->motor_flags;
        message[8] = (Uint8)(controller->motor_flags >> 8);
        message[9] = (Uint8)(controller->motor_flags >> 16);
        message[10] = (Uint8)(controller->motor_flags >> 24);
        length += 15;
    }
    length += 1; /* The number of vendor messages */
    metadata[14] = (Uint8)length;
    metadata[15] = (Uint8)(length >> 8);
    SendGIP(GIP_CMD_METADATA, SYSTEM, metadata, length);
}

/* The number of GIP messages of this type that SDL has sent since the last call, with this first byte if it isn't -1 */
static int CountGIPWrites(Uint8 type, int first_byte)
{
    FakeHidWrite write;
    int count = 0;

    while (FakeHid_NextWrite(&write)) {
        if (write.data[0] == type && (write.data[1] & SYSTEM) && (first_byte < 0 || write.data[4] == first_byte)) {
            ++count;
        }
    }
    return count;
}

static void InitJoysticks(void)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_JOYSTICK));
}

static SDL_Joystick *OpenGIPController(const GIPController *controller)
{
    SDL_Joystick *joystick;

    FakeHid_Plug(controller->vendor_id, controller->product_id, 0xff, 71, 208);
    InitJoysticks();

    SendGIPHello(controller);
    REQUIRE(CountGIPWrites(GIP_CMD_METADATA, -1) == 1);
    SendGIPMetadata(controller);

    joystick = SDL_OpenJoystick(FindJoystick());
    REQUIRE(joystick != NULL);
    return joystick;
}

static const GIPController xbox_one_s = {
    0x045e, 0x02ea, 1, 0, "Windows.Xbox.Input.Gamepad", { &GUID_IController, &GUID_IGamepad }
};

/* Sends a serial number in two fragments and checks that it arrives */
static void CheckGIPSerial(SDL_Joystick *joystick, const char *serial)
{
    const int length = (int)SDL_strlen(serial);
    const unsigned int flags = SYSTEM | GIP_FLAG_FRAGMENT;
    Uint8 message[34] = { GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK };

    REQUIRE(length > 6 && length <= 32);
    SDL_memcpy(&message[2], serial, length);
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, length + 2, message, 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, length - 6, 8, &message[8], length - 6);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, length + 2, NULL, 0);
    SDL_UpdateJoysticks();

    CHECK(SDL_GetJoystickSerial(joystick) != NULL);
    if (SDL_GetJoystickSerial(joystick)) {
        CHECK(SDL_strcmp(SDL_GetJoystickSerial(joystick), serial) == 0);
    }
}

static void gip_rejected_first_fragment(void)
{
    static const Uint8 data[4] = { GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK, 'X', 'X' };
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);
    unsigned int flags = SYSTEM | GIP_FLAG_FRAGMENT;

    /* The first fragment claims more than the packet carries, so there is no message to continue */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 32, 32, data, 4);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 4, 0, data, 4);
    SDL_UpdateJoysticks();

    /* The same while an earlier message is incomplete */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 4, 32, data, 4);
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 4, MAX_MESSAGE_LENGTH + 1, data, 4);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 4, 4, data, 4);
    SDL_UpdateJoysticks();

    /* Message type 0 is valid too */
    flags = GIP_FLAG_FRAGMENT;
    SendGIPPacket(GIP_CMD_DEVICE_CAPABILITIES, flags | GIP_FLAG_INIT_FRAG, 32, 32, data, 4);
    SendGIPPacket(GIP_CMD_DEVICE_CAPABILITIES, flags, 4, 0, data, 4);
    SDL_UpdateJoysticks();

    CheckGIPSerial(joystick, "0123456789ABCD");
}

static void gip_huge_length(void)
{
    static const Uint8 data[4] = { GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK, 'X', 'X' };
    static const Uint8 south_down[14] = { 0x10 };
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);
    const unsigned int flags = SYSTEM | GIP_FLAG_FRAGMENT;

    /* The end of this fragment wraps around to 3 */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 4, 16, data, 4);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, SDL_MAX_UINT64, 4, data, 1);
    SDL_UpdateJoysticks();
    CheckGIPSerial(joystick, "0123456789ABCD");

    /* The same for a message in one packet */
    SendGIPPacket(GIP_LL_INPUT_REPORT, 0, SDL_MAX_UINT64, 0, south_down, sizeof(south_down));
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SendGIP(GIP_LL_INPUT_REPORT, 0, south_down, sizeof(south_down));
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
}

static void gip_truncated_fragment(void)
{
    static const Uint8 message[16] = {
        GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK,
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N'
    };
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);
    const unsigned int flags = SYSTEM | GIP_FLAG_FRAGMENT;
    const char *serial;

    FakeHid_SetFiller('#');

    /* The second fragment claims 8 bytes and has 2, so the controller has to send it again */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, 16, message, 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 8, 8, &message[8], 2);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 8, 8, &message[8], 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, 16, NULL, 0);
    SDL_UpdateJoysticks();
    serial = SDL_GetJoystickSerial(joystick);
    CHECK(serial != NULL && SDL_strcmp(serial, "ABCDEFGHIJKLMN") == 0);

    /* Bytes after the fragment are not a problem */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, 14, message, 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 6, 8, &message[8], 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, 14, NULL, 0);
    SDL_UpdateJoysticks();
    serial = SDL_GetJoystickSerial(joystick);
    CHECK(serial != NULL && SDL_strcmp(serial, "ABCDEFGHIJKL") == 0);
}

static SDL_AtomicInt num_blocks;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = malloc(size);
    if (mem) {
        SDL_AddAtomicInt(&num_blocks, 1);
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = calloc(nmemb, size);
    if (mem) {
        SDL_AddAtomicInt(&num_blocks, 1);
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *old, size_t size)
{
    void *mem = realloc(old, size);
    if (mem && !old) {
        SDL_AddAtomicInt(&num_blocks, 1);
    }
    return mem;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_blocks, -1);
        free(mem);
    }
}

/* The contents of new memory are undefined, this makes them visible */
static void *SDLCALL FillingMalloc(size_t size)
{
    void *mem = malloc(size);
    if (mem) {
        memset(mem, 0x35, size);
    }
    return mem;
}

static void gip_unfinished_messages(void)
{
    static const Uint8 data[16] = { 0 };
    const unsigned int flags = GIP_FLAG_FRAGMENT;
    SDL_Joystick *joystick;
    int i, before = 0;

    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
    joystick = OpenGIPController(&xbox_one_s);

    for (i = 0; i < 4; ++i) {
        /* The rest of the message doesn't come within a second */
        SendGIPPacket(GIP_CMD_EXTENDED, SYSTEM | flags | GIP_FLAG_INIT_FRAG, 4, 16, data, 4);
        SDL_UpdateJoysticks();
        fake_ticks += 1001;
        SDL_UpdateJoysticks();
        if (i == 0) {
            before = SDL_GetAtomicInt(&num_blocks);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_blocks), before);
    }

    /* A new message replaces the unfinished one, also if it has the type 0 */
    for (i = 0; i < 4; ++i) {
        SendGIPPacket(GIP_CMD_DEVICE_CAPABILITIES, flags | GIP_FLAG_INIT_FRAG, 4, 16, data, 4);
    }
    SendGIPPacket(GIP_CMD_DEVICE_CAPABILITIES, flags, 12, 4, &data[4], 12);
    SendGIPPacket(GIP_CMD_DEVICE_CAPABILITIES, flags, 0, 16, NULL, 0);
    SDL_UpdateJoysticks();
    CHECK_INT(SDL_GetAtomicInt(&num_blocks), before);

    CheckGIPSerial(joystick, "0123456789ABCD");
}

static void gip_share_button_in_long_report(void)
{
    static const GIPController controller = {
        0x045e, 0x02ea, 1, 0, "Windows.Xbox.Input.Gamepad",
        { &GUID_IController, &GUID_IGamepad, &GUID_IConsoleFunctionMap_InputReport }
    };
    /* The driver keeps 64 bytes of the last report. At this offset from them is a byte with the
     * value 1 in its data, which looks as if the button had been down already. */
    const int offset = (int)(offsetof(GIP_Attachment, features) - offsetof(GIP_Attachment, last_input)) +
                       ((SDL_BYTEORDER == SDL_BIG_ENDIAN) ? 3 : 0);
    const int share = 11; /* After the buttons of an Xbox One controller */
    SDL_Joystick *joystick = OpenGIPController(&controller);
    Uint8 report[256] = { 0 };

    REQUIRE(SDL_GetNumJoystickButtons(joystick) == share + 1);

    /* The button is 18 bytes before the end of the report */
    report[26] = 1;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, 44);
    CHECK(SDL_GetJoystickButton(joystick, share));
    report[26] = 0;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, 44);
    CHECK(!SDL_GetJoystickButton(joystick, share));

    REQUIRE(offset >= 64 && offset + 18 <= (int)sizeof(report));
    report[offset] = 1;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, offset + 18);
    CHECK(SDL_GetJoystickButton(joystick, share));
    report[offset] = 0;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, offset + 18);
    CHECK(!SDL_GetJoystickButton(joystick, share));
}

static void gip_guitar_effects_selector(void)
{
    static const GIPController controller = {
        0x0e6f, 0x0170, 1, 0, "PDP.Xbox.Guitar.Jaguar", { &GUID_IController, &GUID_PDP_Guitar }
    };
    static const Sint16 positions[] = { -26880, -13568, -1792, 11008, 24576 };
    SDL_Joystick *joystick = OpenGIPController(&controller);
    Uint8 report[10] = { 0 };
    int i;

    for (i = 0; i < SDL_arraysize(positions); ++i) {
        report[4] = (Uint8)(i << 4);
        SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), positions[i]);
    }

    /* There are no more positions, the axis keeps its value */
    for (; i < 16; ++i) {
        report[4] = (Uint8)(i << 4);
        SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 24576);
    }
}

/* The byte layouts are described in SDL_hidapi_xboxone.c */
static void gip_elite_paddle_held(void)
{
    static const GIPController controller = {
        0x045e, 0x02e3, 1, 0, "Windows.Xbox.Input.Gamepad", { &GUID_IController, &GUID_IGamepad, &GUID_IEliteButtons }
    };
    const int paddle = 11; /* After the buttons of an Xbox One controller */
    SDL_Joystick *joystick = OpenGIPController(&controller);
    Uint8 report[29] = { 0 };

    REQUIRE(SDL_GetNumJoystickButtons(joystick) == paddle + 4);

    report[28] = 0x12;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(SDL_GetJoystickButton(joystick, paddle));
    report[6] = 100; /* Moves a stick */
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(SDL_GetJoystickButton(joystick, paddle));
    CHECK(!SDL_GetJoystickButton(joystick, paddle + 1));

    report[28] = 0x10;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(!SDL_GetJoystickButton(joystick, paddle));

    /* The other profile doesn't report paddles */
    report[28] = 0x12;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(SDL_GetJoystickButton(joystick, paddle));
    report[28] = 0x02;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(!SDL_GetJoystickButton(joystick, paddle));
}

static void gip_elite2_raw_paddle_held(void)
{
    /* This firmware has the paddles in a separate report */
    static const GIPController controller = {
        0x045e, 0x0b00, 5, 11, "Windows.Xbox.Input.Gamepad", { &GUID_IController, &GUID_IGamepad, &GUID_IEliteButtons }
    };
    const int paddle = 11;
    SDL_Joystick *joystick = OpenGIPController(&controller);
    Uint8 raw[17] = { 0 };
    Uint8 report[46] = { 0 };

    raw[14] = 0x01;
    SendGIP(GIP_CMD_RAW_REPORT, 0, raw, sizeof(raw));
    CHECK(SDL_GetJoystickButton(joystick, paddle));
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(SDL_GetJoystickButton(joystick, paddle));

    raw[14] = 0;
    SendGIP(GIP_CMD_RAW_REPORT, 0, raw, sizeof(raw));
    CHECK(!SDL_GetJoystickButton(joystick, paddle));
}

static void gip_elite_buttons_without_paddles(void)
{
    /* It lists the interface for paddles, but SDL doesn't know where they are in its reports */
    static const GIPController controller = {
        0x0e6f, 0x02a4, 1, 0, "Windows.Xbox.Input.Gamepad", { &GUID_IController, &GUID_IGamepad, &GUID_IEliteButtons }
    };
    SDL_Joystick *joystick = OpenGIPController(&controller);
    Uint8 report[29] = { 0xf0 };
    int i;

    for (i = 0; i < 2; ++i) {
        SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_EAST));
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_WEST));
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_NORTH));
    }
}

static void gip_short_input_report(void)
{
    /* Triggers in the middle and at a quarter, then the sticks: 10000, 20000, -10000, -20000 */
    static const Uint8 full[14] = { 0, 0, 0x00, 0x02, 0x00, 0x01, 0x10, 0x27, 0x20, 0x4e, 0xf0, 0xd8, 0xe0, 0xb1 };
    static const Uint8 cut_off[13] = { 0x10, 0x40, 0x00, 0x01, 0x00, 0x02 };
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);
    int i;

    FakeHid_SetFiller(0x7f);
    SendGIP(GIP_LL_INPUT_REPORT, 0, full, sizeof(full));
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), -16384);

    for (i = 0; i < 3; ++i) {
        if (i == 0) {
            SendGIP(GIP_LL_INPUT_REPORT, 0, cut_off, 6);
        } else if (i == 1) {
            /* In fragments, the message is in a buffer of its own size */
            SendGIPPacket(GIP_LL_INPUT_REPORT, GIP_FLAG_FRAGMENT | GIP_FLAG_INIT_FRAG, 6, 6, cut_off, 6);
            SendGIPPacket(GIP_LL_INPUT_REPORT, GIP_FLAG_FRAGMENT, 0, 6, NULL, 0);
            SDL_UpdateJoysticks();
        } else {
            /* Only the last byte of the sticks is missing */
            SendGIP(GIP_LL_INPUT_REPORT, 0, cut_off, 13);
        }
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_LEFT_STICK));
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER), -16384);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0);

        /* The Y axes of the sticks point the other way */
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 10000);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY), -20001);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), -10000);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 19999);
    }
}

static void gip_short_guide_message(void)
{
    static const Uint8 guide_down[2] = { 1, 0x5b };
    static const Uint8 guide_up[2] = { 0, 0x5b };
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);

    /* The second byte is the key */
    FakeHid_SetFiller(0x5b);
    SendGIP(GIP_CMD_GUIDE_BUTTON, SYSTEM, guide_down, 1);
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE));

    SendGIP(GIP_CMD_GUIDE_BUTTON, SYSTEM, guide_down, 2);
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE));
    SendGIP(GIP_CMD_GUIDE_BUTTON, SYSTEM, guide_up, 2);
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE));
}

static void gip_short_elite2_report(void)
{
    static const GIPController controller = {
        0x045e, 0x0b00, 5, 21, "Windows.Xbox.Input.Gamepad", { &GUID_IController, &GUID_IGamepad, &GUID_IEliteButtons }
    };
    const int paddle = 11;
    SDL_Joystick *joystick = OpenGIPController(&controller);
    Uint8 report[47] = { 0 };

    report[14] = 0x01;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(SDL_GetJoystickButton(joystick, paddle));

    /* The byte with the profile is missing, and the next one looks like a profile without paddles */
    FakeHid_SetFiller(1);
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, 20);
    CHECK(SDL_GetJoystickButton(joystick, paddle));

    report[20] = 1;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(!SDL_GetJoystickButton(joystick, paddle));
}

typedef struct GIPRequests
{
    int metadata; /* Requests for the metadata */
    int resets;
} GIPRequests;

/* Moves the clock and returns what SDL has sent to one attachment since the last call. 0 is the controller itself. */
static GIPRequests RunGIP(int milliseconds, int attachment)
{
    GIPRequests requests = { 0, 0 };
    FakeHidWrite write;

    for (; milliseconds > 0; milliseconds -= 50) {
        fake_ticks += 50;
        SDL_UpdateJoysticks();
    }
    while (FakeHid_NextWrite(&write)) {
        if ((write.data[1] & (SYSTEM | GIP_FLAG_ATTACHMENT_MASK)) == (SYSTEM | (unsigned int)attachment)) {
            if (write.data[0] == GIP_CMD_METADATA) {
                ++requests.metadata;
            } else if (write.data[0] == GIP_CMD_SET_DEVICE_STATE && write.data[4] == GIP_STATE_RESET) {
                ++requests.resets;
            }
        }
    }
    return requests;
}

static void CheckGIPInput(void)
{
    static const Uint8 south_down[14] = { 0x10 };
    SDL_Joystick *joystick = SDL_OpenJoystick(FindJoystick());

    CHECK(joystick != NULL);
    if (joystick) {
        SendGIP(GIP_LL_INPUT_REPORT, 0, south_down, sizeof(south_down));
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        SDL_CloseJoystick(joystick);
    }
}

static void PlugGIPWithoutMetadata(const GIPController *controller)
{
    GIPRequests requests;

    FakeHid_Plug(controller->vendor_id, controller->product_id, 0xff, 71, 208);
    InitJoysticks();
    SendGIPHello(controller);

    /* It doesn't answer the request nor the repetitions */
    requests = RunGIP(1950, 0);
    CHECK_INT(requests.metadata, 4);
    CHECK_INT(requests.resets, 0);
    requests = RunGIP(1000, 0);
    CHECK_INT(requests.metadata, 0);
    CHECK_INT(requests.resets, 1);
    CHECK_INT(FindJoystick(), 0);
}

static void gip_metadata_after_reset(void)
{
    GIPRequests requests;

    PlugGIPWithoutMetadata(&xbox_one_s);

    SendGIPHello(&xbox_one_s);
    requests = RunGIP(0, 0);
    CHECK_INT(requests.metadata, 1);
    SendGIPMetadata(&xbox_one_s);
    requests = RunGIP(10000, 0);
    CHECK_INT(requests.metadata, 0);
    CHECK_INT(requests.resets, 0);
    CheckGIPInput();
}

static void gip_no_metadata_after_reset(void)
{
    GIPRequests requests;

    PlugGIPWithoutMetadata(&xbox_one_s);

    /* SDL uses its defaults for a gamepad now */
    SendGIPHello(&xbox_one_s);
    requests = RunGIP(10000, 0);
    CHECK_INT(requests.metadata, 4);
    CHECK_INT(requests.resets, 0);
    CheckGIPInput();
}

static void gip_late_metadata(void)
{
    static const GIPController guitar = {
        0x0e6f, 0x0170, 1, 0, "PDP.Xbox.Guitar.Jaguar", { &GUID_IController, &GUID_PDP_Guitar }
    };
    static const Uint8 status[4] = { 0x80 };
    GIPRequests requests;
    SDL_Joystick *joystick;

    PlugGIPWithoutMetadata(&guitar);

    /* It answers after the reset without saying hello again. The defaults must not replace this. */
    SendGIPMetadata(&guitar);
    requests = RunGIP(10000, 0);
    CHECK_INT(requests.metadata, 0);
    CHECK_INT(requests.resets, 0);
    joystick = SDL_OpenJoystick(FindJoystick());
    REQUIRE(joystick != NULL);
    CHECK_INT(SDL_GetJoystickType(joystick), SDL_JOYSTICK_TYPE_GUITAR);
    SDL_CloseJoystick(joystick);

    /* Accessories work too */
    SendGIP(GIP_CMD_STATUS_DEVICE, SYSTEM | 1, status, sizeof(status));
    requests = RunGIP(0, 1);
    CHECK_INT(requests.metadata, 1);
}

static void gip_metadata_without_hello(void)
{
    /* SDL knows that this one never says hello */
    static const GIPController rock_candy = {
        0x0e6f, 0x0246, 1, 0, "Windows.Xbox.Input.Gamepad", { &GUID_IController, &GUID_IGamepad }
    };
    GIPRequests requests;

    FakeHid_Plug(rock_candy.vendor_id, rock_candy.product_id, 0xff, 71, 208);
    InitJoysticks();

    requests = RunGIP(1950, 0);
    CHECK_INT(requests.metadata, 4);
    CHECK_INT(requests.resets, 0);
    requests = RunGIP(100, 0);
    CHECK_INT(requests.metadata, 1);
    CHECK_INT(requests.resets, 1);
    CHECK_INT(FindJoystick(), 0);

    SendGIPMetadata(&rock_candy);
    requests = RunGIP(10000, 0);
    CHECK_INT(requests.metadata, 0);
    CHECK_INT(requests.resets, 0);
    CheckGIPInput();
}

static void gip_no_hello_after_reset(void)
{
    GIPRequests requests;

    FakeHid_Plug(xbox_one_s.vendor_id, xbox_one_s.product_id, 0xff, 71, 208);
    InitJoysticks();

    requests = RunGIP(1950, 0);
    CHECK_INT(requests.resets, 0);
    requests = RunGIP(1000, 0);
    CHECK_INT(requests.resets, 1);
    CHECK_INT(FindJoystick(), 0);

    requests = RunGIP(10000, 0);
    CHECK_INT(requests.metadata, 0);
    CHECK_INT(requests.resets, 0);
    CheckGIPInput();
}

static void gip_accessory_without_metadata(void)
{
    static const Uint8 status[4] = { 0x80 };
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);
    GIPRequests requests;
    int count = 0, new_count = 0;

    SDL_free(SDL_GetJoysticks(&count));

    SendGIP(GIP_CMD_STATUS_DEVICE, SYSTEM | 1, status, sizeof(status));
    requests = RunGIP(10000, 1);
    CHECK_INT(requests.metadata, 4);
    CHECK_INT(requests.resets, 1);

    SendGIP(GIP_CMD_STATUS_DEVICE, SYSTEM | 1, status, sizeof(status));
    requests = RunGIP(10000, 1);
    CHECK_INT(requests.metadata, 4);
    CHECK_INT(requests.resets, 0);

    /* The controller itself has no part in this */
    SendGIP(GIP_CMD_STATUS_DEVICE, SYSTEM | 1, status, sizeof(status));
    requests = RunGIP(10000, 0);
    CHECK_INT(requests.metadata, 0);
    CHECK_INT(requests.resets, 0);
    SDL_free(SDL_GetJoysticks(&new_count));
    CHECK_INT(new_count, count);
    CheckGIPInput();
    SDL_CloseJoystick(joystick);
}

/* Sends the report of a chatpad with up to two keys and appends what comes out: +key, -key and 'text' */
static void SendChatpad(Uint8 modifiers, SDL_Scancode key1, SDL_Scancode key2, char *typed, size_t size)
{
    const Uint8 report[8] = { modifiers, 0, (Uint8)key1, (Uint8)key2 };
    SDL_Event event;

    SendGIP(GIP_CMD_HID_REPORT, SYSTEM | 2, report, sizeof(report));
    while (SDL_PollEvent(&event)) {
        if ((event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) || event.type == SDL_EVENT_KEY_UP) {
            SDL_strlcat(typed, event.key.down ? "+" : "-", size);
            SDL_strlcat(typed, SDL_GetScancodeName(event.key.scancode), size);
        } else if (event.type == SDL_EVENT_TEXT_INPUT) {
            SDL_strlcat(typed, "'", size);
            SDL_strlcat(typed, event.text.text, size);
            SDL_strlcat(typed, "'", size);
        }
    }
}

static int CountPressedKeys(void)
{
    int i, num_keys = 0, count = 0;
    const bool *state = SDL_GetKeyboardState(&num_keys);

    for (i = 0; i < num_keys; ++i) {
        count += state[i];
    }
    return count;
}

static void gip_chatpad_rollover(void)
{
    const bool *state = SDL_GetKeyboardState(NULL);
    SDL_Joystick *joystick;
    SDL_Window *window;
    char typed[256] = "";

#ifndef SDL_VIDEO_DRIVER_DUMMY
    SKIP("SDL was built without the dummy video driver");
#endif
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("chatpad", 64, 64, 0);
    REQUIRE(window != NULL);
    SDL_SetKeyboardFocus(window);
    REQUIRE(SDL_StartTextInput(window));
    joystick = OpenGIPController(&xbox_one_s);

    /* One key after the other, the text comes with the release */
    SendChatpad(0, SDL_SCANCODE_A, 0, typed, sizeof(typed));
    CHECK(state[SDL_SCANCODE_A]);
    SendChatpad(0, 0, 0, typed, sizeof(typed));
    SendChatpad(0, SDL_SCANCODE_B, 0, typed, sizeof(typed));
    SendChatpad(0, 0, 0, typed, sizeof(typed));
    CHECK(SDL_strcmp(typed, "+A-A'a'+B-B'b'") == 0);
    CHECK_INT(CountPressedKeys(), 0);

    /* The second key goes down before the first is up */
    typed[0] = '\0';
    SendChatpad(0, SDL_SCANCODE_A, 0, typed, sizeof(typed));
    SendChatpad(0, SDL_SCANCODE_A, SDL_SCANCODE_B, typed, sizeof(typed));
    SendChatpad(0, SDL_SCANCODE_B, 0, typed, sizeof(typed));
    CHECK(!state[SDL_SCANCODE_A]);
    CHECK(state[SDL_SCANCODE_B]);
    SendChatpad(0, 0, 0, typed, sizeof(typed));
    CHECK(SDL_strcmp(typed, "+A-A'a'+B-B'b'") == 0);
    CHECK_INT(CountPressedKeys(), 0);

    /* The text belongs to the modifiers of its own key */
    typed[0] = '\0';
    SendChatpad(0x02, SDL_SCANCODE_A, 0, typed, sizeof(typed));
    SendChatpad(0, SDL_SCANCODE_B, 0, typed, sizeof(typed));
    SendChatpad(0, 0, 0, typed, sizeof(typed));
    CHECK(SDL_strstr(typed, "'A'") != NULL);
    CHECK(SDL_strstr(typed, "'b'") != NULL);
    CHECK_INT(CountPressedKeys(), 0);

    /* The chatpad types special characters as Alt codes, this is 0241 */
    typed[0] = '\0';
    SendChatpad(0x04, SDL_SCANCODE_KP_0, 0, typed, sizeof(typed));
    SendChatpad(0x04, SDL_SCANCODE_KP_2, 0, typed, sizeof(typed));
    SendChatpad(0x04, SDL_SCANCODE_KP_4, 0, typed, sizeof(typed));
    SendChatpad(0x04, SDL_SCANCODE_KP_1, 0, typed, sizeof(typed));
    SendChatpad(0, 0, 0, typed, sizeof(typed));
    CHECK(SDL_strstr(typed, "'\xc3\xb1'") != NULL);
    CHECK_INT(CountPressedKeys(), 0);

    SDL_CloseJoystick(joystick);
    SDL_DestroyWindow(window);
}

static void gip_overlong_length(void)
{
    static const Uint8 south_down[32] = { 0x10 };
    /* The last byte is the 65th bit of the number */
    static const Uint8 length_65_bits[] = { 0x8e, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x02 };
    /* The last byte would mean 32 if its shift by 133 bits wrapped around */
    static const Uint8 length_134_bits[] = {
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01
    };
    /* 14 with more zeros than necessary */
    static const Uint8 length_padded[] = { 0x8e, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00 };
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);

    SendGIPWithLength(GIP_LL_INPUT_REPORT, length_65_bits, sizeof(length_65_bits), south_down, 14);
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SendGIPWithLength(GIP_LL_INPUT_REPORT, length_134_bits, sizeof(length_134_bits), south_down, 32);
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SendGIPWithLength(GIP_LL_INPUT_REPORT, length_padded, sizeof(length_padded), south_down, 14);
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
}

static void gip_retries_per_message(void)
{
    Uint8 message[16] = {
        GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK,
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'a'
    };
    char serial[15] = "0123456789ABCa";
    SDL_Joystick *joystick = OpenGIPController(&xbox_one_s);
    const unsigned int flags = SYSTEM | GIP_FLAG_FRAGMENT;
    int i, attempt;

    for (i = 0; i < 12; ++i) {
        message[15] = (Uint8)('a' + i);
        serial[13] = (char)('a' + i);
        SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, 16, message, 8);
        for (attempt = 0; attempt < 2; ++attempt) {
            /* This claims 8 bytes and has 2, so the controller has to send it again */
            SendGIPPacket(GIP_CMD_EXTENDED, flags, 8, 8, &message[8], 2);
        }
        SendGIPPacket(GIP_CMD_EXTENDED, flags, 8, 8, &message[8], 8);
        SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, 16, NULL, 0);
        SDL_UpdateJoysticks();
        CHECK(SDL_GetJoystickSerial(joystick) && SDL_strcmp(SDL_GetJoystickSerial(joystick), serial) == 0);
    }

    /* SDL gives up on a message that fails all the time */
    message[15] = 'z';
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, 16, message, 8);
    for (attempt = 0; attempt < 9; ++attempt) {
        SendGIPPacket(GIP_CMD_EXTENDED, flags, 8, 8, &message[8], 2);
    }
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 8, 8, &message[8], 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, 16, NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickSerial(joystick) && SDL_strcmp(SDL_GetJoystickSerial(joystick), serial) == 0);
}

static void gip_early_end_marker(void)
{
    /* The A button, triggers in the middle and at a quarter, then the sticks: 10000, 20000, -10000, -20000 */
    static const Uint8 report[14] = { 0x10, 0, 0x00, 0x02, 0x00, 0x01, 0x10, 0x27, 0x20, 0x4e, 0xf0, 0xd8, 0xe0, 0xb1 };
    const unsigned int flags = GIP_FLAG_FRAGMENT;
    SDL_Joystick *joystick;
    FakeHidWrite write;

    REQUIRE(SDL_SetMemoryFunctions(FillingMalloc, calloc, realloc, free));
    joystick = OpenGIPController(&xbox_one_s);
    while (FakeHid_NextWrite(&write)) {
    }

    /* 8 bytes are missing when the controller says that this was everything */
    SendGIPPacket(GIP_LL_INPUT_REPORT, flags | GIP_FLAG_INIT_FRAG, 6, 14, report, 6);
    SendGIPPacket(GIP_LL_INPUT_REPORT, flags, 0, 6, NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 0);

    /* SDL says that it has 6 bytes and expects 8 more */
    CHECK(FakeHid_NextWrite(&write));
    CHECK_INT(write.data[0], GIP_CMD_PROTO_CONTROL);
    CHECK_INT(write.data[4], GIP_CONTROL_CODE_ACK);
    CHECK_INT(write.data[7], 6);
    CHECK_INT(write.data[11], 8);

    SendGIPPacket(GIP_LL_INPUT_REPORT, flags, 8, 6, &report[6], 8);
    SendGIPPacket(GIP_LL_INPUT_REPORT, flags, 0, 14, NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 10000);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 19999);
}

static void gip_padded_packets(void)
{
    static const GIPController controller = {
        0x045e, 0x02ea, 1, 0, "Windows.Xbox.Input.Gamepad",
        { &GUID_IController, &GUID_IGamepad, &GUID_IConsoleFunctionMap_InputReport }
    };
    const int share = 11; /* After the buttons of an Xbox One controller */
    SDL_Joystick *joystick;
    Uint8 report[44] = { 0 };

    /* All packets are longer than their messages */
    packet_padding = 4;
    joystick = OpenGIPController(&controller);
    REQUIRE(SDL_GetNumJoystickButtons(joystick) == share + 1);

    /* The button is 18 bytes before the end of the report */
    report[30] = 1;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(!SDL_GetJoystickButton(joystick, share));
    report[26] = 1;
    report[30] = 0;
    SendGIP(GIP_LL_INPUT_REPORT, 0, report, sizeof(report));
    CHECK(SDL_GetJoystickButton(joystick, share));
}

static void gip_long_type_name(void)
{
    char long_name[301];
    GIPController controller = {
        0x0e6f, 0x0170, 1, 0, NULL, { &GUID_IController, &GUID_PDP_Guitar }
    };
    SDL_Joystick *joystick;

    /* The name that SDL knows comes after one with a length of more than a byte */
    SDL_memset(long_name, 'x', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    controller.type = long_name;
    controller.second_type = "PDP.Xbox.Guitar.Jaguar";

    joystick = OpenGIPController(&controller);
    CHECK_INT(SDL_GetJoystickType(joystick), SDL_JOYSTICK_TYPE_GUITAR);
}

static void gip_high_bits(void)
{
    /* The message for the motors has a reserved flag in the highest bit */
    static const GIPController controller = {
        0x045e, 0x02ea, 1, 0, "Windows.Xbox.Input.Gamepad", { &GUID_IController, &GUID_IGamepad },
        NULL, 0x80000000 | GIP_MESSAGE_FLAG_DOWNSTREAM
    };
    static const Uint8 south_down[14] = { 0x10 };
    /* One event, its tag and its address have the highest bit */
    static const Uint8 status[15] = { 0x80, 3, 0, 0, 1, GIP_EVENT_FAULT, 0, 1, 2, 3, 0x84, 5, 6, 7, 0x88 };
    static const Uint8 audio[4] = { 0 };
    SDL_Joystick *joystick = OpenGIPController(&controller);

    CHECK(SDL_GetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, false));

    SendGIP(GIP_CMD_STATUS_DEVICE, SYSTEM, status, sizeof(status));
    SendGIP(GIP_AUDIO_DATA, SYSTEM, audio, sizeof(audio));
    SendGIP(GIP_LL_INPUT_REPORT, 0, south_down, sizeof(south_down));
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
}

/* Opens a controller with the older driver for the same protocol */
static SDL_Joystick *OpenXboxOneController(Uint16 product_id)
{
    SDL_Joystick *joystick;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_GIP, "0");
    FakeHid_Plug(0x045e, product_id, 0xff, 71, 208);
    InitJoysticks();

    joystick = SDL_OpenJoystick(FindJoystick());
    REQUIRE(joystick != NULL);
    return joystick;
}

static void xboxone_cut_off_header(void)
{
    /* The last byte of these headers says that the number goes on */
    static const Uint8 cut_off_chunk[] = { GIP_CMD_EXTENDED, SYSTEM | GIP_FLAG_FRAGMENT, 1, 0, 0xff };
    static const Uint8 cut_off_input[] = { GIP_LL_INPUT_REPORT, 0, 1, 0xff };
    static const Uint8 serial[200] = {
        GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK,
        0x30, 0x39, 0x37, 0x31, 0x32, 0x33, 0x33, 0x32, 0x33, 0x35, 0x34, 0x30, 0x33, 0x36
    };
    static const Uint8 input[32] = { 0x20 };
    SDL_Joystick *joystick = OpenXboxOneController(0x02ea);
    const unsigned int flags = SYSTEM | GIP_FLAG_FRAGMENT;
    int offset;

    FakeHid_SetFiller(0x10);
    FakeHid_QueuePacket(cut_off_input, sizeof(cut_off_input));
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));

    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, sizeof(serial), serial, 8);
    FakeHid_QueuePacket(cut_off_chunk, sizeof(cut_off_chunk));
    for (offset = 8; offset < (int)sizeof(serial); offset += 48) {
        SendGIPPacket(GIP_CMD_EXTENDED, flags, 48, offset, &serial[offset], 48);
    }
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, sizeof(serial), NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickSerial(joystick) != NULL);
    if (SDL_GetJoystickSerial(joystick)) {
        CHECK(SDL_strcmp(SDL_GetJoystickSerial(joystick), "3039373132333332333534303336") == 0);
    }

    /* A cut off payload is normal on macOS */
    SendGIPPacket(GIP_LL_INPUT_REPORT, 0, sizeof(input), 0, input, 14);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_EAST));
}

static void xboxone_short_packets(void)
{
    /* Triggers in the middle and at a quarter, then the sticks: 10000, 20000, -10000, -20000 */
    static const Uint8 full[32] = { 0, 0, 0x00, 0x02, 0x00, 0x01, 0x10, 0x27, 0x20, 0x4e, 0xf0, 0xd8, 0xe0, 0xb1 };
    static const Uint8 south_down[2] = { 0x10, 0 };
    /* One byte less than the sticks, the triggers and the serial number need */
    static const Uint8 no_sticks[13] = { 0x10, 0, 0x00, 0x02, 0x00, 0x01 };
    static const Uint8 no_triggers[5] = { 0x10, 0, 0x00, 0x03, 0x00 };
    static const Uint8 serial[15] = { GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK, 1, 2, 3, 4, 5, 6, 7, 8 };
    const int share = 11; /* After the buttons of an Xbox One controller */
    SDL_Joystick *joystick = OpenXboxOneController(0x0b12);

    REQUIRE(SDL_GetNumJoystickButtons(joystick) == share + 1);

    SendGIP(GIP_LL_INPUT_REPORT, 0, full, sizeof(full));
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0);

    /* Bits and bytes that would do something if they were part of the packets */
    FakeHid_SetFiller(0x01);
    SendGIP(GIP_LL_INPUT_REPORT, 0, full, 14);
    CHECK(!SDL_GetJoystickButton(joystick, share));
    SendGIP(GIP_LL_INPUT_REPORT, 0, south_down, 1);
    CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
    SendGIP(GIP_LL_INPUT_REPORT, 0, south_down, 2);
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SendGIP(GIP_LL_INPUT_REPORT, 0, no_sticks, sizeof(no_sticks));
    SendGIP(GIP_LL_INPUT_REPORT, 0, no_triggers, sizeof(no_triggers));
    SendGIP(GIP_CMD_GUIDE_BUTTON, SYSTEM, NULL, 0);
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE));
    SendGIP(GIP_CMD_EXTENDED, SYSTEM, serial, sizeof(serial));
    CHECK(SDL_GetJoystickSerial(joystick) == NULL);

    /* The Y axes of the sticks point the other way */
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), -16384);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 10000);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY), -20001);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), -10000);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 19999);
}

static void xboxone_early_chunk_end(void)
{
    static const Uint8 serial[16] = {
        GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK,
        0x30, 0x39, 0x37, 0x31, 0x32, 0x33, 0x33, 0x32, 0x33, 0x35, 0x34, 0x30, 0x33, 0x36
    };
    const unsigned int flags = SYSTEM | GIP_FLAG_FRAGMENT;
    SDL_Joystick *joystick;

    REQUIRE(SDL_SetMemoryFunctions(FillingMalloc, calloc, realloc, free));
    joystick = OpenXboxOneController(0x02ea);

    /* The end of the message is missing */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, sizeof(serial), serial, 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, sizeof(serial), NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickSerial(joystick) == NULL);

    /* A part in the middle is missing */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, sizeof(serial), serial, 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 4, 12, &serial[12], 4);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, sizeof(serial), NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickSerial(joystick) == NULL);

    /* The first part comes twice, but nothing else */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 8, sizeof(serial), serial, 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 8, 0, serial, 8);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, sizeof(serial), NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickSerial(joystick) == NULL);

    /* The controller sends the second part twice */
    SendGIPPacket(GIP_CMD_EXTENDED, flags | GIP_FLAG_INIT_FRAG, 6, sizeof(serial), serial, 6);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 4, 6, &serial[6], 4);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 4, 6, &serial[6], 4);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 6, 10, &serial[10], 6);
    SendGIPPacket(GIP_CMD_EXTENDED, flags, 0, sizeof(serial), NULL, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickSerial(joystick) != NULL);
    if (SDL_GetJoystickSerial(joystick)) {
        CHECK(SDL_strcmp(SDL_GetJoystickSerial(joystick), "3039373132333332333534303336") == 0);
    }
}

static void xboxone_serial_with_zeros(void)
{
    static const Uint8 serial[16] = {
        GIP_EXTCMD_GET_SERIAL_NUMBER, GIP_EXTENDED_STATUS_OK,
        0x30, 0x39, 0x07, 0x31, 0x00, 0x33, 0x33, 0x32, 0x33, 0x35, 0x34, 0x30, 0x33, 0x01
    };
    SDL_Joystick *joystick = OpenXboxOneController(0x02ea);

    SendGIP(GIP_CMD_EXTENDED, SYSTEM, serial, sizeof(serial));
    CHECK(SDL_GetJoystickSerial(joystick) != NULL);
    if (SDL_GetJoystickSerial(joystick)) {
        CHECK(SDL_strcmp(SDL_GetJoystickSerial(joystick), "3039073100333332333534303301") == 0);
    }
}

static void xboxone_short_bluetooth_reports(void)
{
    static const Uint8 guide_down[2] = { 0x02, 0x01 };
    static const Uint8 guide_up[2] = { 0x02, 0x00 };
    static const Uint8 battery[2] = { 0x04, 0x85 }; /* A battery with a medium charge */
    SDL_PowerState state;
    SDL_Joystick *joystick;
    int percent = -1;

    FakeHid_SetBusType(SDL_HID_API_BUS_BLUETOOTH);
    joystick = OpenXboxOneController(0x02fd);
    state = SDL_GetJoystickPowerInfo(joystick, NULL);

    /* What is in the buffer after the first byte doesn't belong to the report */
    FakeHid_SetFiller(0x85);
    FakeHid_QueuePacket(guide_down, 1);
    FakeHid_QueuePacket(battery, 1);
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE));
    CHECK_INT(SDL_GetJoystickPowerInfo(joystick, NULL), state);

    FakeHid_QueuePacket(guide_down, 2);
    FakeHid_QueuePacket(battery, 2);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE));
    CHECK_INT(SDL_GetJoystickPowerInfo(joystick, &percent), SDL_POWERSTATE_ON_BATTERY);
    CHECK_INT(percent, 40);
    FakeHid_QueuePacket(guide_up, 2);
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE));
}

/* The strength of the left trigger, right trigger, left and right motor in the last rumble packet, one byte for each */
static SDL_AtomicInt motors;
static SDL_AtomicInt write_time;

static void ReadMotors(const Uint8 *data, int size)
{
    SDL_Delay(SDL_GetAtomicInt(&write_time));
    if (data[0] == GIP_CMD_DIRECT_MOTOR && size == 13) {
        SDL_SetAtomicInt(&motors, (data[6] << 24) | (data[7] << 16) | (data[8] << 8) | data[9]);
    } else if (data[0] == 0x03 && size == 9) { /* The same over Bluetooth */
        SDL_SetAtomicInt(&motors, (data[2] << 24) | (data[3] << 16) | (data[4] << 8) | data[5]);
    }
}

static void WaitForMotors(int expected)
{
    int i;

    for (i = 0; i < 2000 && SDL_GetAtomicInt(&motors) != expected; ++i) {
        SDL_Delay(1);
        ++fake_ticks;
        SDL_UpdateJoysticks();
    }
    CHECK_INT(SDL_GetAtomicInt(&motors), expected);
}

static void StartRumble(SDL_Joystick *joystick)
{
    CHECK(SDL_RumbleJoystick(joystick, 0xffff, 0x8000, 0xffff));
    WaitForMotors(0x00006432);
    CHECK(SDL_RumbleJoystickTriggers(joystick, 0x8000, 0xffff, 0xffff));
    WaitForMotors(0x32646432);
}

static void CheckRumbleStopsOnClose(SDL_Joystick *joystick)
{
    int i;

    for (i = 0; i < 3; ++i) {
        StartRumble(joystick);

        if (i == 0) {
            /* The driver doesn't send all of these now, because the controller is busy for a moment after each */
            CHECK(SDL_RumbleJoystick(joystick, 0x4000, 0x4000, 0xffff));
            CHECK(SDL_RumbleJoystick(joystick, 0, 0, 0));
            CHECK(SDL_RumbleJoystickTriggers(joystick, 0, 0, 0));
        } else if (i == 1) {
            CHECK(SDL_RumbleJoystick(joystick, 0, 0, 0));
            CHECK(SDL_RumbleJoystickTriggers(joystick, 0, 0, 0));
            WaitForMotors(0);
        }

        /* Closing it stops everything that is still on. Nothing may start again when it's opened. */
        SDL_CloseJoystick(joystick);
        joystick = SDL_OpenJoystick(FindJoystick());
        REQUIRE(joystick != NULL);
        WaitForMotors(0);
    }

    /* Nothing is written after quitting */
    StartRumble(joystick);
    SDL_CloseJoystick(joystick);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    CHECK_INT(SDL_GetAtomicInt(&motors), 0);
}

static void xboxone_stop_rumble_on_close(void)
{
    FakeHid_SetWriteHook(ReadMotors);
    CheckRumbleStopsOnClose(OpenXboxOneController(0x02ea));
}

static void xboxone_stop_bluetooth_rumble_on_close(void)
{
    FakeHid_SetWriteHook(ReadMotors);
    FakeHid_SetBusType(SDL_HID_API_BUS_BLUETOOTH);
    CheckRumbleStopsOnClose(OpenXboxOneController(0x02fd));
}

static void gip_stop_rumble_on_close(void)
{
    GIPController controller = xbox_one_s;
    SDL_Joystick *joystick;

    controller.motor_flags = GIP_MESSAGE_FLAG_DOWNSTREAM;
    FakeHid_SetWriteHook(ReadMotors);
    CheckRumbleStopsOnClose(OpenGIPController(&controller));

    /* The controller is ready for the last packet at once, but the rumble thread still sleeps after the one before */
    joystick = OpenGIPController(&controller);
    StartRumble(joystick);
    SDL_SetAtomicInt(&write_time, 5);
    main_thread_ticks = 100;
    SDL_CloseJoystick(joystick);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    CHECK_INT(SDL_GetAtomicInt(&motors), 0);
    main_thread_ticks = 0;
    SDL_SetAtomicInt(&write_time, 0);
}

/* Opens the first of the four buzzers of an Xbox 360 Big Button receiver */
static SDL_Joystick *OpenBigButtonController(void)
{
    SDL_Joystick *joystick;

    FakeHid_Plug(0x045e, 0x02a0, 0xff, 93, 4);
    InitJoysticks();

    joystick = SDL_OpenJoystick(FindJoystick());
    REQUIRE(joystick != NULL);
    return joystick;
}

static void QueueBigButtonPacket(int controller, Uint8 buttons)
{
    const Uint8 packet[5] = { 0, 5, (Uint8)controller, 0, buttons };

    FakeHid_QueuePacket(packet, sizeof(packet));
}

static void bigbutton_wrong_controller(void)
{
    SDL_Joystick *joystick = OpenBigButtonController();
    const SDL_JoystickID id = SDL_GetJoystickID(joystick);
    /* The first two bytes have no meaning. The driver keeps them right after the IDs of its four
     * joysticks, so for a driver that doesn't check the number, controller 4 is this joystick too. */
    const Uint8 south_down[5] = { (Uint8)id, (Uint8)(id >> 8), 0, 0, 0x10 };
    bool down = false;
    int i;

    /* The driver releases buttons after 120 ms without a packet, so this may need
     * another try on a busy machine. */
    for (i = 0; i < 20 && !down; ++i) {
        FakeHid_QueuePacket(south_down, sizeof(south_down));
        QueueBigButtonPacket(4, 0x20);
        SDL_UpdateJoysticks();
        down = SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_EAST));

        QueueBigButtonPacket(200, 0x20);
        QueueBigButtonPacket(255, 0x20);
        SDL_UpdateJoysticks();
        CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_EAST));
    }
    CHECK(down);
}

static void bigbutton_unopened_controller(void)
{
    SDL_Joystick *joystick = OpenBigButtonController();
    bool down = false;
    int i;

    /* As above, a try fails if it takes 120 ms */
    for (i = 0; i < 20 && !down; ++i) {
        /* The driver adds all four controllers, but the application has only opened the first one */
        QueueBigButtonPacket(0, 0x10);
        QueueBigButtonPacket(1, 0x20);
        SDL_UpdateJoysticks();
        down = SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_EAST));
    }
    CHECK(down);

    down = false;
    for (i = 0; i < 20 && !down; ++i) {
        /* The button stays down while nobody listens */
        QueueBigButtonPacket(0, 0x10);
        SDL_UpdateJoysticks();
        SDL_CloseJoystick(joystick);
        QueueBigButtonPacket(0, 0x10);
        SDL_UpdateJoysticks();

        joystick = SDL_OpenJoystick(FindJoystick());
        REQUIRE(joystick != NULL);
        QueueBigButtonPacket(0, 0x10);
        SDL_UpdateJoysticks();
        down = SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH);
    }
    CHECK(down);
}

static void xbox360_config_descriptor(void)
{
#ifdef HAVE_LIBUSB
    int i;

    FakeHid_Plug(0x045e, 0x028e, 0xff, 93, 1);
    InitJoysticks();

    for (i = 0; i < 3; ++i) {
        SDL_Joystick *joystick = SDL_OpenJoystick(FindJoystick());
        REQUIRE(joystick != NULL);
        CHECK_INT(SDL_GetJoystickType(joystick), SDL_JOYSTICK_TYPE_GUITAR);
        SDL_CloseJoystick(joystick);
        CHECK_INT(FakeLibUSB_CountConfigDescriptors(), 0);
    }
#else
    SKIP("SDL was built without libusb");
#endif
}

static void xbox360_without_interfaces(void)
{
#ifdef HAVE_LIBUSB
    SDL_Joystick *joystick;

    FakeHid_Plug(0x045e, 0x028e, 0xff, 93, 1);
    FakeLibUSB_SetNumInterfaces(0);
    InitJoysticks();

    /* What the driver would find in the array of interfaces doesn't belong to it */
    joystick = SDL_OpenJoystick(FindJoystick());
    REQUIRE(joystick != NULL);
    CHECK_INT(SDL_GetJoystickType(joystick), SDL_JOYSTICK_TYPE_GAMEPAD);
    CHECK_INT(FakeLibUSB_CountConfigDescriptors(), 0);
#else
    SKIP("SDL was built without libusb");
#endif
}

/* Each allocation of the driver fails once */
static void gip_no_memory(void)
{
    /* This has one of everything that needs memory */
    static const Uint8 metadata[] = {
        /* The header with the version 1.1 and the size */
        16, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 73, 0,
        /* The size of the device data and the positions in it */
        41, 0, 0, 0, 16, 0, 0, 0, 0, 0, 18, 0, 22, 0, 39, 0,
        /* Audio format, type, interface, HID descriptor */
        1, 2,
        1, 1, 0, 'A',
        1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
        1, 5,
        /* Vendor message */
        1, 15, 0, GIP_CMD_DIRECT_MOTOR, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
    };
    static const Uint8 status[4] = { 0x80 };
    Uint8 packet[64];
    int i;
    bool failed;

    SDL_COMPILE_TIME_ASSERT(metadata_size, sizeof(metadata) == 73);

    FakeHid_Plug(xbox_one_s.vendor_id, xbox_one_s.product_id, 0xff, 71, 208);
    for (i = 1; ; ++i) {
        failing_allocation = i;
        InitJoysticks();
        SendGIPHello(&xbox_one_s);
        SendGIP(GIP_CMD_METADATA, SYSTEM, metadata, sizeof(metadata));
        SendGIP(GIP_CMD_STATUS_DEVICE, SYSTEM | 1, status, sizeof(status));
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK);

        /* Without a driver nobody has read the packets */
        while (SDL_hid_read(NULL, packet, sizeof(packet)) > 0) {
        }

        failed = (failing_allocation == 0);
        failing_allocation = 0;
        if (!failed) {
            break;
        }
    }

    /* The controller, two attachments, a message in fragments, and six for the metadata */
    CHECK(i > 10);

    /* The controller works when there is memory again */
    CountGIPWrites(GIP_CMD_METADATA, -1);
    CheckGIPSerial(OpenGIPController(&xbox_one_s), "0123456789ABCD");
}

/* The SDL_calloc() that fails, 1 is the next one and 0 is none */
static int failing_calloc;

static void *SDLCALL FailingCalloc(size_t count, size_t size)
{
    return (failing_calloc > 0 && --failing_calloc == 0) ? NULL : calloc(count, size);
}

/* Each SDL_calloc() fails once while the older driver starts */
static void xboxone_no_memory(void)
{
    int i;
    bool failed;

    REQUIRE(SDL_SetMemoryFunctions(malloc, FailingCalloc, realloc, free));
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_GIP, "0");
    FakeHid_Plug(0x045e, 0x02ea, 0xff, 71, 208);
    InitJoysticks();

    for (i = 1; ; ++i) {
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        SDL_UpdateJoysticks();
        CHECK(FindJoystick() == 0);

        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
        failing_calloc = i;
        SDL_UpdateJoysticks();
        failed = (failing_calloc == 0);
        failing_calloc = 0;
        if (!failed) {
            break;
        }
    }

    /* The device and its driver */
    CHECK(i > 2);
    CHECK(FindJoystick() != 0);
}

static const RegressionCase cases[] = {
    { "gip_rejected_first_fragment", gip_rejected_first_fragment },
    { "gip_huge_length", gip_huge_length },
    { "gip_truncated_fragment", gip_truncated_fragment },
    { "gip_unfinished_messages", gip_unfinished_messages },
    { "xboxone_cut_off_header", xboxone_cut_off_header },
    { "bigbutton_wrong_controller", bigbutton_wrong_controller },
    { "bigbutton_unopened_controller", bigbutton_unopened_controller },
    { "gip_share_button_in_long_report", gip_share_button_in_long_report },
    { "gip_guitar_effects_selector", gip_guitar_effects_selector },
    { "gip_elite_paddle_held", gip_elite_paddle_held },
    { "gip_elite2_raw_paddle_held", gip_elite2_raw_paddle_held },
    { "gip_elite_buttons_without_paddles", gip_elite_buttons_without_paddles },
    { "gip_short_input_report", gip_short_input_report },
    { "gip_short_guide_message", gip_short_guide_message },
    { "gip_short_elite2_report", gip_short_elite2_report },
    { "xboxone_short_packets", xboxone_short_packets },
    { "gip_metadata_after_reset", gip_metadata_after_reset },
    { "gip_no_metadata_after_reset", gip_no_metadata_after_reset },
    { "gip_late_metadata", gip_late_metadata },
    { "gip_metadata_without_hello", gip_metadata_without_hello },
    { "gip_no_hello_after_reset", gip_no_hello_after_reset },
    { "gip_accessory_without_metadata", gip_accessory_without_metadata },
    { "xbox360_config_descriptor", xbox360_config_descriptor },
    { "xbox360_without_interfaces", xbox360_without_interfaces },
    { "gip_chatpad_rollover", gip_chatpad_rollover },
    { "gip_overlong_length", gip_overlong_length },
    { "gip_retries_per_message", gip_retries_per_message },
    { "gip_early_end_marker", gip_early_end_marker },
    { "gip_padded_packets", gip_padded_packets },
    { "gip_long_type_name", gip_long_type_name },
    { "xboxone_early_chunk_end", xboxone_early_chunk_end },
    { "xboxone_serial_with_zeros", xboxone_serial_with_zeros },
    { "xboxone_short_bluetooth_reports", xboxone_short_bluetooth_reports },
    { "gip_high_bits", gip_high_bits },
    { "gip_no_memory", gip_no_memory },
    { "xboxone_no_memory", xboxone_no_memory },
    { "xboxone_stop_rumble_on_close", xboxone_stop_rumble_on_close },
    { "xboxone_stop_bluetooth_rumble_on_close", xboxone_stop_bluetooth_rumble_on_close },
    { "gip_stop_rumble_on_close", gip_stop_rumble_on_close },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);

    SDL_Quit();
    return result;
}
