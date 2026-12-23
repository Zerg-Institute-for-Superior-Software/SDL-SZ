/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* HIDAPI for NetBSD, with a fake device uhidev0 that has the interfaces uhid0 and uhid1 */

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
    } else if (fd >= FD_UHID && request == USB_GET_DEVICEINFO) {
        struct usb_device_info *info = (struct usb_device_info *)arg;
        memset(info, 0, sizeof(*info));
        strcpy(info->udi_vendor, "ACME");
        strcpy(info->udi_product, "Gamepad");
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

static const RegressionCase cases[] = {
    { "strings_of_unplugged_device", strings_of_unplugged_device },
    { "descriptor_leak", descriptor_leak },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
