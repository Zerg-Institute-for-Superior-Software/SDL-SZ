/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* HIDAPI for NetBSD, with a fake device uhidev0 that has the interfaces uhid0 and uhid1, and a keyboard uhidev1 */

#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wchar.h>

#include <dev/usb/usb.h>
#include <sys/drvctlio.h>
#include <sys/ioctl.h>

#include "../regression.h"

#define FD_DRVCTL 1000
#define FD_UHID   1001 /* and the next one */
#define NUM_UHID  2

static struct
{
    int num_open[1 + NUM_UHID]; /* For each of the descriptors above */
    int unavailable;            /* This descriptor can't be opened */
    bool unplugged;
    const char *product;        /* NULL for the default */
} system_state;

static int FakeOpen(const char *path)
{
    int fd;

    if (strcmp(path, DRVCTLDEV) == 0) {
        fd = FD_DRVCTL;
    } else if (strcmp(path, "/dev/uhid0") == 0) {
        fd = FD_UHID;
    } else if (strcmp(path, "/dev/uhid1") == 0) {
        fd = FD_UHID + 1;
    } else {
        errno = ENOENT;
        return -1;
    }
    if (fd == system_state.unavailable) {
        errno = EBUSY;
        return -1;
    }
    ++system_state.num_open[fd - FD_DRVCTL];
    return fd;
}

static int FakeClose(int fd)
{
    REQUIRE(fd >= FD_DRVCTL && fd < FD_UHID + NUM_UHID);
    REQUIRE(system_state.num_open[fd - FD_DRVCTL] > 0);
    --system_state.num_open[fd - FD_DRVCTL];
    return 0;
}

static int FakeIoctl(int fd, unsigned long request, void *arg)
{
    REQUIRE(fd >= FD_DRVCTL && fd < FD_UHID + NUM_UHID);
    REQUIRE(system_state.num_open[fd - FD_DRVCTL] > 0);
    if (fd == FD_DRVCTL && request == DRVLISTDEV) {
        struct devlistargs *list = (struct devlistargs *)arg;
        if (strcmp(list->l_devname, "uhidev0") == 0) {
            REQUIRE(list->l_children >= NUM_UHID);
            strcpy(list->l_childname[0], "uhid0");
            strcpy(list->l_childname[1], "uhid1");
            list->l_children = NUM_UHID;
        } else if (strcmp(list->l_devname, "uhidev1") == 0) {
            strcpy(list->l_childname[0], "ukbd0");
            list->l_children = 1;
        } else if (strncmp(list->l_devname, "uhidev", 6) == 0) {
            errno = ENXIO;
            return -1;
        } else {
            list->l_children = 0;
        }
        return 0;
    } else if (system_state.unplugged) {
        errno = EIO;
        return -1;
    } else if (fd >= FD_UHID && request == USB_GET_REPORT_ID) {
        *(int *)arg = fd - FD_UHID + 1;
        return 0;
    } else if (fd >= FD_UHID && request == USB_GET_STRING_DESC) {
        /* The supported languages, a string, and an empty string, all in UTF-16 */
        static const usb_string_descriptor_t descriptors[] = {
            { 4, 3, { { 0x09, 0x04 } } },
            { 8, 3, { { 'P', 0 }, { 'a', 0 }, { 'd', 0 } } },
            { 2, 3, { { 0, 0 } } },
        };
        struct usb_string_desc *desc = (struct usb_string_desc *)arg;
        if (desc->usd_string_index >= SDL_arraysize(descriptors)) {
            errno = EINVAL;
            return -1;
        }
        desc->usd_desc = descriptors[desc->usd_string_index];
        return 0;
    } else if (fd >= FD_UHID && request == USB_GET_DEVICEINFO) {
        struct usb_device_info *info = (struct usb_device_info *)arg;
        memset(info, 0, sizeof(*info));
        strcpy(info->udi_vendor, "ACME");
        SDL_strlcpy(info->udi_product, system_state.product ? system_state.product : "Gamepad", sizeof(info->udi_product));
        strcpy(info->udi_serial, "1234");
        return 0;
    }
    errno = ENOTTY;
    return -1;
}

#undef open
#undef close
#undef ioctl
#undef strlcpy
#undef strlcat
#define open(path, flags)       FakeOpen(path)
#define close(fd)               FakeClose(fd)
#define ioctl(fd, request, arg) FakeIoctl(fd, request, arg)
#define strlcpy                 SDL_strlcpy /* These are not in every libc on Linux */
#define strlcat                 SDL_strlcat

#define HIDAPI_USING_SDL_RUNTIME /* Like SDL_hidapi.c */
#include "../../../src/hidapi/netbsd/hid.c"

#undef open
#undef close
#undef ioctl

typedef int (*StringGetter)(hid_device *dev, wchar_t *string, size_t maxlen);

static const struct
{
    const char *name;
    StringGetter get;
    const wchar_t *expected;
} strings[] = {
    { "manufacturer", hid_get_manufacturer_string, L"ACME" },
    { "product", hid_get_product_string, L"Gamepad" },
    { "serial number", hid_get_serial_number_string, L"1234" },
};

/* The device can be gone before a string is read for the first time */
static void strings_of_unplugged_device(void)
{
    wchar_t string[32];
    int i, j;

    for (i = 0; i < SDL_arraysize(strings); ++i) {
        hid_device *device;

        printf("%s\n", strings[i].name);
        fflush(stdout);
        system_state.unplugged = false;
        device = hid_open_path("uhidev0");
        REQUIRE(device != NULL);
        system_state.unplugged = true;
        CHECK_INT(strings[i].get(device, string, SDL_arraysize(string)), -1);
        hid_close(device);

        /* If the information was read before, all of the strings are known */
        system_state.unplugged = false;
        device = hid_open_path("uhidev0");
        REQUIRE(device != NULL);
        CHECK_INT(strings[i].get(device, string, SDL_arraysize(string)), 0);
        CHECK(wcscmp(string, strings[i].expected) == 0);
        system_state.unplugged = true;
        for (j = 0; j < SDL_arraysize(strings); ++j) {
            CHECK_INT(strings[j].get(device, string, SDL_arraysize(string)), 0);
            CHECK(wcscmp(string, strings[j].expected) == 0);
        }
        hid_close(device);
    }
    hid_exit();
}

static void check_open_descriptors(int num_drvctl, int num_uhid)
{
    int i;

    CHECK_INT(system_state.num_open[0], num_drvctl);
    for (i = 0; i < NUM_UHID; ++i) {
        CHECK_INT(system_state.num_open[1 + i], num_uhid);
    }
}

/* An open device only keeps its own interfaces open. FakeClose() checks that nothing is closed twice. */
static void descriptor_leak(void)
{
    hid_device *device;
    int i;

    for (i = 0; i < 3; ++i) {
        device = hid_open_path("uhidev0");
        REQUIRE(device != NULL);
        check_open_descriptors(0, 1);
        hid_close(device);
        check_open_descriptors(0, 0);
    }

    CHECK(hid_open_path("uaudio0") == NULL);
    check_open_descriptors(0, 0);

    for (i = 0; i < 1 + NUM_UHID; ++i) {
        system_state.unavailable = FD_DRVCTL + i;
        CHECK(hid_open_path("uhidev0") == NULL);
        check_open_descriptors(0, 0);
    }
    system_state.unavailable = 0;

    system_state.unplugged = true;
    CHECK(hid_open_path("uhidev0") == NULL);
    check_open_descriptors(0, 0);
    hid_exit();
}

/* The strings of the kernel are UTF-8. This doesn't depend on the locale, which is "C" here. */
static void non_ascii_strings(void)
{
    static const struct
    {
        const char *product;
        const wchar_t expected[16];
    } tests[] = {
        { "Gamepad", L"Gamepad" },
        { "", L"" },
        { "Man\xC3\xA9ga\xE2\x84\xA2", { 'M', 'a', 'n', 0xE9, 'g', 'a', 0x2122 } },
        { "\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0 \xF0\x9F\x8E\xAE", { 0x30B2, 0x30FC, 0x30E0, ' ', 0x1F3AE } },
        { "A\xFF" "B", { 'A', 0xFFFD, 'B' } }, /* Not UTF-8 */
    };
    wchar_t string[32];
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        hid_device *device;

        printf("%s\n", tests[i].product);
        system_state.product = tests[i].product;
        device = hid_open_path("uhidev0");
        REQUIRE(device != NULL);
        CHECK_INT(hid_get_product_string(device, string, SDL_arraysize(string)), 0);
        CHECK(wcscmp(string, tests[i].expected) == 0);
        CHECK_INT(hid_get_product_string(device, string, 2), 0);
        CHECK(string[0] == tests[i].expected[0]);
        CHECK(string[1] == 0);
        hid_close(device);
    }
    hid_exit();
}

/* The buffer can have a length of 0 */
static void indexed_strings(void)
{
    wchar_t buffer[8];
    hid_device *device;
    int i;

    device = hid_open_path("uhidev0");
    REQUIRE(device != NULL);

    CHECK_INT(hid_get_indexed_string(device, 1, buffer, SDL_arraysize(buffer)), 0);
    CHECK(wcscmp(buffer, L"Pad") == 0);
    CHECK_INT(hid_get_indexed_string(device, 2, buffer, SDL_arraysize(buffer)), 0);
    CHECK(wcscmp(buffer, L"") == 0);
    CHECK_INT(hid_get_indexed_string(device, 3, buffer, SDL_arraysize(buffer)), -1);

    for (i = 1; i < 3; ++i) {
        wmemset(buffer, L'x', SDL_arraysize(buffer));
        CHECK_INT(hid_get_indexed_string(device, i, &buffer[4], 0), -1);
        CHECK(wmemcmp(buffer, L"xxxxxxxx", SDL_arraysize(buffer)) == 0);
    }
    fflush(stdout);
    CHECK_INT(hid_get_indexed_string(device, 1, NULL, 0), -1);
    hid_close(device);
    hid_exit();
}

/* The device can be gone when it is opened, and SDL_hid_enumerate() leaves out devices that have no uhid */
static void open_missing_device(void)
{
    static const char *paths[] = { "uhidev1", "uhidev2" };
    hid_device *device;
    int i;

    for (i = 0; i < SDL_arraysize(paths); ++i) {
        printf("%s\n", paths[i]);
        device = hid_open_path(paths[i]);
        CHECK(device == NULL);
        hid_close(device);
        check_open_descriptors(0, 0);
    }

    device = hid_open_path("uhidev0");
    CHECK(device != NULL);
    hid_close(device);
    check_open_descriptors(0, 0);
    hid_exit();
}

/* SDL_GetError() has the reason for a failure */
static void error_messages(void)
{
    wchar_t string[32];
    hid_device *device;

    SDL_ClearError();
    CHECK(hid_open_path("uaudio0") == NULL);
    CHECK(SDL_strcmp(SDL_GetError(), "") != 0);

    SDL_ClearError();
    system_state.unavailable = FD_UHID + 1;
    CHECK(hid_open_path("uhidev0") == NULL);
    CHECK(SDL_strstr(SDL_GetError(), strerror(EBUSY)) != NULL);
    system_state.unavailable = 0;

    device = hid_open_path("uhidev0");
    REQUIRE(device != NULL);
    SDL_ClearError();
    CHECK_INT(hid_get_product_string(device, string, 0), -1);
    CHECK(SDL_strcmp(SDL_GetError(), "") != 0);
    SDL_ClearError();
    system_state.unplugged = true;
    CHECK_INT(hid_get_product_string(device, string, SDL_arraysize(string)), -1);
    CHECK(SDL_strstr(SDL_GetError(), strerror(EIO)) != NULL);
    hid_close(device);
    hid_exit();
}

static const RegressionCase cases[] = {
    { "strings_of_unplugged_device", strings_of_unplugged_device },
    { "descriptor_leak", descriptor_leak },
    { "non_ascii_strings", non_ascii_strings },
    { "indexed_strings", indexed_strings },
    { "open_missing_device", open_missing_device },
    { "error_messages", error_messages },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
