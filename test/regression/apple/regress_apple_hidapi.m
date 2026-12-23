/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The HID code for iOS, which talks to Steam Controllers with Bluetooth LE, on a fake CoreBluetooth */
#include "SDL_internal.h"

/* The library has these functions of the host */
#define PLATFORM_hid_close                    IOS_hid_close
#define PLATFORM_hid_enumerate                IOS_hid_enumerate
#define PLATFORM_hid_error                    IOS_hid_error
#define PLATFORM_hid_exit                     IOS_hid_exit
#define PLATFORM_hid_free_enumeration         IOS_hid_free_enumeration
#define PLATFORM_hid_get_device_info          IOS_hid_get_device_info
#define PLATFORM_hid_get_feature_report       IOS_hid_get_feature_report
#define PLATFORM_hid_get_indexed_string       IOS_hid_get_indexed_string
#define PLATFORM_hid_get_input_report         IOS_hid_get_input_report
#define PLATFORM_hid_get_manufacturer_string  IOS_hid_get_manufacturer_string
#define PLATFORM_hid_get_product_string       IOS_hid_get_product_string
#define PLATFORM_hid_get_report_descriptor    IOS_hid_get_report_descriptor
#define PLATFORM_hid_get_serial_number_string IOS_hid_get_serial_number_string
#define PLATFORM_hid_init                     IOS_hid_init
#define PLATFORM_hid_open                     IOS_hid_open
#define PLATFORM_hid_open_path                IOS_hid_open_path
#define PLATFORM_hid_read                     IOS_hid_read
#define PLATFORM_hid_read_timeout             IOS_hid_read_timeout
#define PLATFORM_hid_send_feature_report      IOS_hid_send_feature_report
#define PLATFORM_hid_set_nonblocking          IOS_hid_set_nonblocking
#define PLATFORM_hid_write                    IOS_hid_write

/* The compiler needs exceptions for @synchronized. This test has only one thread. */
#define synchronized(object) autoreleasepool

#define SDL_PLATFORM_IOS 1
#include "hidapi/ios/hid.m"
#undef SDL_PLATFORM_IOS

#include "regression.h"

#include "fake_bluetooth.h"

#define GUARD_BYTE 0xA5

/* The first Steam Controller */
#define REPORT_ID     0x03
#define REPORT_LENGTH 19

/* The second one */
#define TRITON_REPORT_ID     0x45
#define TRITON_REPORT_LENGTH 45

static CBPeripheral *steam_controller;
static CBPeripheral *triton;

/* The data of a report is first, first + 1, first + 2 and so on */
static void SendReport(CBPeripheral *peripheral, Uint8 first, size_t length)
{
    Uint8 data[128];
    size_t i;

    REQUIRE(length <= sizeof(data));
    for (i = 0; i < length; ++i) {
        data[i] = (Uint8)(first + i);
    }
    FakeBluetooth_Notify(peripheral, (peripheral == triton) ? VALVE_INPUT_CHAR_0x1303_0x45 : VALVE_INPUT_CHAR_0x1106, data, length);
}

static void RemoveReports(hid_device *dev)
{
    Uint8 data[64];

    while (hid_read(dev, data, sizeof(data)) > 0) {
    }
}

static hid_device *OpenController(int product_id)
{
    struct hid_device_info *devices, *info;
    hid_device *dev = NULL;

    if (!triton) {
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1");
        steam_controller = FakeBluetooth_AddPeripheral(@"SteamController", VALVE_SERVICE, @[ VALVE_INPUT_CHAR_0x1106, VALVE_REPORT_CHAR ]);
        triton = FakeBluetooth_AddPeripheral(@"Steam Ctrl", VALVE_SERVICE, @[ VALVE_INPUT_CHAR_0x1303_0x45, VALVE_REPORT_CHAR ]);
        REQUIRE(hid_init() == 0);
        FakeBluetooth_PowerOn();

        /* A controller is ready when it has sent something */
        REQUIRE(hid_enumerate(0, 0) == NULL);
        SendReport(steam_controller, 0, REPORT_LENGTH);
        SendReport(triton, 0, TRITON_REPORT_LENGTH);
    }

    devices = hid_enumerate(0, 0);
    for (info = devices; info; info = info->next) {
        if (info->product_id == product_id) {
            dev = hid_open_path(info->path);
        }
    }
    hid_free_enumeration(devices);
    REQUIRE(dev != NULL);
    RemoveReports(dev);
    return dev;
}

/* Reads the report that starts with this byte into a buffer of this size, and checks that no other memory is written */
static void CheckRead(hid_device *dev, Uint8 id, Uint8 first, int size, int expected)
{
    Uint8 data[128];
    int i;

    SDL_memset(data, GUARD_BYTE, sizeof(data));
    CHECK_INT(hid_read(dev, data, size), expected);
    for (i = 0; i < (int)sizeof(data); ++i) {
        const Uint8 value = (i >= expected) ? GUARD_BYTE : ((i == 0) ? id : (Uint8)(first + i - 1));
        if (data[i] != value) {
            printf("size %d: byte %d is 0x%.2x, expected 0x%.2x\n", size, i, data[i], value);
            CHECK(!"wrong data");
            break;
        }
    }
}

/* A buffer that is too small gets the start of the report */
static void read_into_small_buffer(void)
{
    hid_device *dev = OpenController(TRITON_BLE_PID);
    int size;

    for (size = 0; size <= TRITON_REPORT_LENGTH + 5; ++size) {
        const int expected = SDL_min(size, TRITON_REPORT_LENGTH + 1);

        SendReport(triton, 10, TRITON_REPORT_LENGTH);
        SendReport(triton, 100, TRITON_REPORT_LENGTH);
        CheckRead(dev, TRITON_REPORT_ID, 10, size, expected);
        if (size > 0) {
            /* The rest of it is gone */
            CheckRead(dev, TRITON_REPORT_ID, 100, 64, TRITON_REPORT_LENGTH + 1);
            CheckRead(dev, TRITON_REPORT_ID, 0, 64, 0);
        }
        RemoveReports(dev);
    }
    hid_close(dev);

    dev = OpenController(D0G_BLE2_PID);
    SendReport(steam_controller, 10, REPORT_LENGTH);
    CheckRead(dev, REPORT_ID, 10, REPORT_LENGTH, REPORT_LENGTH);
    SendReport(steam_controller, 10, REPORT_LENGTH);
    CheckRead(dev, REPORT_ID, 10, 64, REPORT_LENGTH + 1);
    hid_close(dev);
}

typedef int (*GetString)(hid_device *dev, wchar_t *string, size_t maxlen);

/* Gets the string with all sizes of the buffer. It is cut off if it doesn't fit, but always has an end. */
static void CheckString(hid_device *dev, GetString get_string, const wchar_t *expected)
{
    const size_t length = SDL_wcslen(expected);
    size_t maxlen;

    for (maxlen = 0; maxlen <= length + 5; ++maxlen) {
        const wchar_t guard = 0xA5;
        wchar_t string[64];
        size_t i;

        for (i = 0; i < SDL_arraysize(string); ++i) {
            string[i] = guard;
        }
        CHECK_INT(get_string(dev, string, maxlen), (maxlen > 0) ? 0 : -1);
        if (maxlen > 0) {
            const size_t copied = SDL_min(maxlen - 1, length);
            CHECK(SDL_wcsncmp(string, expected, copied) == 0);
            CHECK_INT(string[copied], 0);
        }
        for (i = maxlen; i < SDL_arraysize(string); ++i) {
            if (string[i] != guard) {
                printf("'%ls', maxlen %u: character %u was overwritten\n", expected, (unsigned int)maxlen, (unsigned int)i);
                CHECK(!"write behind the buffer");
                break;
            }
        }
    }
}

static void small_string_buffers(void)
{
    hid_device *dev = OpenController(TRITON_BLE_PID);

    CheckString(dev, hid_get_manufacturer_string, L"Valve Corporation");
    CheckString(dev, hid_get_product_string, L"Steam Controller");
    CheckString(dev, hid_get_serial_number_string, L"12345");
    hid_close(dev);
}

/* Only complete reports get to the app */
static void short_notification(void)
{
    static const size_t lengths[] = { TRITON_REPORT_LENGTH - 1, 12, 1, 0 };
    hid_device *dev = OpenController(TRITON_BLE_PID);
    size_t i;

    for (i = 0; i < SDL_arraysize(lengths); ++i) {
        printf("%u bytes\n", (unsigned int)lengths[i]);
        fflush(stdout);
        SendReport(triton, 10, lengths[i]);
        CheckRead(dev, TRITON_REPORT_ID, 10, 64, 0);
        SendReport(triton, 100, TRITON_REPORT_LENGTH);
        CheckRead(dev, TRITON_REPORT_ID, 100, 64, TRITON_REPORT_LENGTH + 1);
        CheckRead(dev, TRITON_REPORT_ID, 0, 64, 0);
    }

    /* The end of a longer one is ignored */
    SendReport(triton, 10, TRITON_REPORT_LENGTH + 15);
    CheckRead(dev, TRITON_REPORT_ID, 10, 64, TRITON_REPORT_LENGTH + 1);
    CheckRead(dev, TRITON_REPORT_ID, 0, 64, 0);
    hid_close(dev);

    dev = OpenController(D0G_BLE2_PID);
    SendReport(steam_controller, 10, REPORT_LENGTH - 1);
    CheckRead(dev, REPORT_ID, 10, 64, 0);
    SendReport(steam_controller, 100, REPORT_LENGTH);
    CheckRead(dev, REPORT_ID, 100, 64, REPORT_LENGTH + 1);
    hid_close(dev);
}

/* The controller gets the report without its ID, and nothing that is behind it */
static void CheckFeatureReport(hid_device *dev, size_t length)
{
    Uint8 data[128];
    size_t i;

    for (i = 0; i < sizeof(data); ++i) {
        data[i] = (i < length) ? (Uint8)(i + 1) : GUARD_BYTE;
    }
    fake_bluetooth_written_value = nil;
    CHECK_INT(hid_send_feature_report(dev, data, length), length);
    REQUIRE(fake_bluetooth_written_value != nil);
    CHECK([fake_bluetooth_written_uuid isEqualToString:VALVE_REPORT_CHAR]);
    CHECK_INT(fake_bluetooth_written_value.length, length - 1);
    CHECK(length == 1 || SDL_memcmp(fake_bluetooth_written_value.bytes, data + 1, length - 1) == 0);
}

static void feature_report_length(void)
{
    hid_device *dev = OpenController(D0G_BLE2_PID);
    Uint8 unused = 0;

    CheckFeatureReport(dev, 20); /* the size that SDL's driver uses */
    CheckFeatureReport(dev, 5);
    CheckFeatureReport(dev, 1);

    /* The ID is missing */
    fake_bluetooth_written_value = nil;
    CHECK_INT(hid_send_feature_report(dev, &unused, 0), -1);
    CHECK(fake_bluetooth_written_value == nil);
    hid_close(dev);

    dev = OpenController(TRITON_BLE_PID);
    CheckFeatureReport(dev, 64); /* the size that SDL's driver uses */
    CheckFeatureReport(dev, 65);
    hid_close(dev);
}

static const RegressionCase cases[] = {
    { "read_into_small_buffer", read_into_small_buffer },
    { "small_string_buffers", small_string_buffers },
    { "short_notification", short_notification },
    { "feature_report_length", feature_report_length },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
