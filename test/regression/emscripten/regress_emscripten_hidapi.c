/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Host-compiled C white-box tests for Emscripten WebHID HIDAPI backend (#84 / PR #207). */

#include <stdarg.h>
#include <string.h>
#include <wchar.h>

#include "SDL_internal.h"
#include "../regression.h"

#include "../../../src/hidapi/emscripten/hid.c"

typedef struct FakeDevice {
    int id;
    int vendor_id;
    int product_id;
    const wchar_t *product_name;
    int usage_page;
    int usage;
    int input_reports;
    int opened;
} FakeDevice;

static int g_webhid_supported = 1;
static int g_init_asm_calls = 0;
static int g_exit_asm_calls = 0;
static FakeDevice g_devices[4];
static int g_device_count = 0;

static FakeDevice *FindFakeDevice(int id)
{
    for (int i = 0; i < g_device_count; ++i) {
        if (g_devices[i].id == id) {
            return &g_devices[i];
        }
    }
    return NULL;
}

int fake_em_asm(const char *code, ...)
{
    va_list ap;
    va_start(ap, code);
    int result = 0;

    if (strstr(code, "!('hid' in navigator)")) {
        g_init_asm_calls++;
        result = g_webhid_supported;
    } else if (strstr(code, "wh.initialized = false")) {
        g_exit_asm_calls++;
    } else if (strstr(code, "return wh.order.length")) {
        result = g_device_count;
    } else if (strstr(code, "wh.order[$0]")) {
        int idx = va_arg(ap, int);
        result = (idx >= 0 && idx < g_device_count) ? g_devices[idx].id : -1;
    } else if (strstr(code, "wh.devices[$0].device) ? 1 : 0")) {
        int id = va_arg(ap, int);
        result = (FindFakeDevice(id) != NULL) ? 1 : 0;
    } else if (strstr(code, "device['vendorId']")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        result = d ? d->vendor_id : 0;
    } else if (strstr(code, "device['productId']")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        result = d ? d->product_id : 0;
    } else if (strstr(code, "stringToUTF32")) {
        int id = va_arg(ap, int);
        wchar_t *out = va_arg(ap, wchar_t *);
        int max_bytes = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        if (d && d->product_name && out && max_bytes >= (int)sizeof(wchar_t)) {
            size_t max_chars = (size_t)max_bytes / sizeof(wchar_t);
            wcsncpy(out, d->product_name, max_chars - 1);
            out[max_chars - 1] = L'\0';
        }
    } else if (strstr(code, "cols[0]['usagePage']")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        result = d ? d->usage_page : 0;
    } else if (strstr(code, "cols[0]['usage']")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        result = d ? d->usage : 0;
    } else if (strstr(code, "cols[0]['inputReports']")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        result = d ? d->input_reports : 0;
    } else if (strstr(code, "entry.inputListener = function")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        if (d) {
            d->opened = 1;
            result = 1;
        }
    } else if (strstr(code, "entry.featureReports = Object.create")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        if (d) {
            d->opened = 0;
        }
    } else if (strstr(code, "device['sendReport']")) {
        int id = va_arg(ap, int);
        (void)va_arg(ap, int);
        (void)va_arg(ap, const unsigned char *);
        size_t payload_len = va_arg(ap, size_t);
        FakeDevice *d = FindFakeDevice(id);
        result = (d && d->opened) ? (int)(payload_len + 1) : -1;
    } else if (strstr(code, "entry.queue.shift()")) {
        int id = va_arg(ap, int);
        FakeDevice *d = FindFakeDevice(id);
        result = (d && d->opened) ? 0 : -1;
    }

    va_end(ap);
    return result;
}

static void ResetState(void)
{
    hid_exit();
    g_webhid_supported = 1;
    g_init_asm_calls = 0;
    g_exit_asm_calls = 0;
    g_device_count = 0;
    memset(g_devices, 0, sizeof(g_devices));
}

static void init_and_enumerate_filter(void)
{
    struct hid_device_info *devs;

    ResetState();
    g_webhid_supported = 0;
    CHECK(hid_init() == -1);
    /* Second call must hit cached initialized=1 state without re-running JS init */
    CHECK(hid_init() == -1);
    CHECK(g_init_asm_calls == 1);
    CHECK(hid_enumerate(0, 0) == NULL);

    ResetState();
    g_devices[0] = (FakeDevice){ 1, 0x054C, 0x0CE6, L"DualSense", 0x01, 0x05, 3, 0 };
    g_devices[1] = (FakeDevice){ 2, 0x057E, 0x2009, L"Switch Pro", 0x01, 0x05, 6, 0 };
    g_device_count = 2;

    CHECK(hid_init() == 0);
    CHECK(hid_init() == 0);
    CHECK(g_init_asm_calls == 1);

    devs = hid_enumerate(0, 0);
    REQUIRE(devs != NULL);
    REQUIRE(devs->next != NULL);
    CHECK(devs->vendor_id == 0x054C);
    CHECK(devs->bus_type == HID_API_BUS_USB);
    CHECK(devs->next->vendor_id == 0x057E);
    CHECK(devs->next->bus_type == HID_API_BUS_BLUETOOTH);
    hid_free_enumeration(devs);

    /* Filter by VID/PID must exclude non-matching devices without leaking them */
    devs = hid_enumerate(0x057E, 0x2009);
    REQUIRE(devs != NULL);
    CHECK(devs->vendor_id == 0x057E);
    CHECK(devs->product_id == 0x2009);
    CHECK(devs->next == NULL);
    hid_free_enumeration(devs);

    CHECK(hid_enumerate(0x1234, 0x5678) == NULL);

    CHECK(hid_exit() == 0);
    CHECK(g_exit_asm_calls == 1);
}

static void open_null_serial_and_invalid_paths(void)
{
    hid_device *dev;
    wchar_t buf[64];
    unsigned char report[4] = { 0x01, 0x02, 0x03, 0x04 };

    ResetState();
    g_devices[0] = (FakeDevice){ 7, 0x054C, 0x0CE6, L"Pad Seven", 0x01, 0x05, 2, 0 };
    g_device_count = 1;

    CHECK(hid_init() == 0);

    /* Upstream bug: passing non-NULL serial_number crashed wcscmp(serial, NULL) */
    CHECK(hid_open(0x054C, 0x0CE6, L"SERIAL123") == NULL);

    /* Invalid / malformed paths must be rejected safely */
    CHECK(hid_open_path(NULL) == NULL);
    CHECK(hid_open_path("") == NULL);
    CHECK(hid_open_path("hid0") == NULL);
    CHECK(hid_open_path("hid-1") == NULL);
    CHECK(hid_open_path("hid7extra") == NULL);
    CHECK(hid_open_path("hid999") == NULL);

    /* Valid open by VID/PID with NULL serial */
    dev = hid_open(0x054C, 0x0CE6, NULL);
    REQUIRE(dev != NULL);
    CHECK(g_devices[0].opened == 1);
    REQUIRE(hid_get_device_info(dev) != NULL);
    CHECK(hid_get_device_info(dev)->vendor_id == 0x054C);

    CHECK(hid_get_product_string(dev, buf, SDL_arraysize(buf)) == 0);
    CHECK(wcscmp(buf, L"Pad Seven") == 0);
    CHECK(hid_get_manufacturer_string(dev, buf, SDL_arraysize(buf)) == 0);
    CHECK(buf[0] == L'\0');
    CHECK(hid_get_serial_number_string(dev, buf, SDL_arraysize(buf)) == 0);
    CHECK(buf[0] == L'\0');

    CHECK(hid_write(dev, report, sizeof(report)) == (int)sizeof(report));
    CHECK(hid_write(dev, report, 0) == -1);
    CHECK(hid_write(NULL, report, sizeof(report)) == -1);
    CHECK(hid_read(dev, report, sizeof(report)) == 0);
    CHECK(hid_read_timeout(dev, NULL, sizeof(report), 0) == -1);

    hid_close(dev);
    CHECK(g_devices[0].opened == 0);
    hid_exit();
}

static const RegressionCase cases[] = {
    { "init_and_enumerate_filter", init_and_enumerate_filter },
    { "open_null_serial_and_invalid_paths", open_null_serial_and_invalid_paths },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
