/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The joystick driver of the BSDs, with one fake HID device. It takes the place of the Linux driver. */

#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>

#include <usbhid.h>

#include "../../../src/joystick/SDL_joystick_c.h"
#include "../../../src/joystick/SDL_sysjoystick.h"

#define MAX_ITEMS 8

/* Every item of the input report is a 32-bit number */
struct report_desc
{
    hid_item_t items[MAX_ITEMS];
    int num_items;
};

struct hid_data
{
    report_desc_t desc;
    int next_item;
};

static struct report_desc fake_device;
static int device_pipe[2]; /* Has the reports that the driver didn't read yet */

report_desc_t hid_get_report_desc(int file)
{
    return &fake_device;
}

void hid_dispose_report_desc(report_desc_t d)
{
}

hid_data_t hid_start_parse(report_desc_t d, int kindset, int id)
{
    hid_data_t s = (hid_data_t)calloc(1, sizeof(*s));
    if (s) {
        s->desc = d;
    }
    return s;
}

void hid_end_parse(hid_data_t s)
{
    free(s);
}

int hid_get_item(hid_data_t s, hid_item_t *h)
{
    if (s->next_item >= s->desc->num_items) {
        return 0;
    }
    *h = s->desc->items[s->next_item++];
    return 1;
}

int hid_report_size(report_desc_t d, hid_kind_t k, int id)
{
    return d->num_items * (int)sizeof(Sint32);
}

int32_t hid_get_data(const void *p, const hid_item_t *h)
{
    return ((const Sint32 *)p)[h->pos / h->report_size];
}

void hid_init(const char *file)
{
}

static int FakeOpen(const char *path)
{
    if (SDL_strcmp(path, "/dev/uhid0") != 0) {
        errno = ENOENT;
        return -1;
    }
    return dup(device_pipe[0]);
}

static int FakeStat(const char *path, struct stat *sb)
{
    if (SDL_strcmp(path, "/dev/uhid0") != 0) {
        errno = ENOENT;
        return -1;
    }
    SDL_zerop(sb);
    sb->st_mode = S_IFCHR;
    sb->st_rdev = 1;
    return 0;
}

#define open(path, flags) FakeOpen(path)
#define stat(path, sb)    FakeStat(path, sb)

#define SDL_JOYSTICK_USBHID    1
#define SDL_BSD_JoystickDriver SDL_LINUX_JoystickDriver

#include "../../../src/joystick/bsd/SDL_bsdjoystick.c"

#undef open
#undef stat

#include "../regression.h"

static void add_item(int page, int usage, Sint32 logical_minimum, Sint32 logical_maximum)
{
    hid_item_t *item = &fake_device.items[fake_device.num_items];

    REQUIRE(fake_device.num_items < MAX_ITEMS);
    item->kind = hid_input;
    item->usage = (page << 16) | usage;
    item->logical_minimum = logical_minimum;
    item->logical_maximum = logical_maximum;
    item->report_size = 32;
    item->pos = (uint32_t)fake_device.num_items * item->report_size;
    ++fake_device.num_items;
}

static SDL_Joystick *open_joystick(void)
{
    SDL_JoystickID *joysticks;
    SDL_Joystick *joystick = NULL;
    int count = 0;

#ifndef SDL_JOYSTICK_LINUX
    SKIP("needs the Linux joystick driver, which is replaced");
#endif

    REQUIRE(pipe(device_pipe) == 0);
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    REQUIRE(SDL_Init(SDL_INIT_JOYSTICK));
    joysticks = SDL_GetJoysticks(&count);
    if (joysticks && count == 1) {
        joystick = SDL_OpenJoystick(joysticks[0]);
    }
    SDL_free(joysticks);
    REQUIRE(joystick != NULL);
    return joystick;
}

static void close_joystick(SDL_Joystick *joystick)
{
    SDL_CloseJoystick(joystick);
    SDL_Quit();
    close(device_pipe[0]);
    close(device_pipe[1]);
    SDL_zero(fake_device);
}

/* Sends a report with the values of all items */
static void send_report(const Sint32 *values)
{
    const size_t size = fake_device.num_items * sizeof(*values);

    REQUIRE(write(device_pipe[1], values, size) == (ssize_t)size);
    SDL_UpdateJoysticks();
}

/* Nothing is known about the position of an axis if the device says that it has no range. The other axis still works. */
static void axis_without_range(void)
{
    static const Sint32 ranges[][2] = { { 0, 0 }, { 5, 5 }, { 0, -1 } };
    int i;

    for (i = 0; i < SDL_arraysize(ranges); ++i) {
        SDL_Joystick *joystick;

        printf("range %d to %d\n", (int)ranges[i][0], (int)ranges[i][1]);
        add_item(HUP_GENERIC_DESKTOP, HUG_X, ranges[i][0], ranges[i][1]);
        add_item(HUP_GENERIC_DESKTOP, HUG_Y, 0, 255);
        joystick = open_joystick();
        CHECK_INT(SDL_GetNumJoystickAxes(joystick), 2);
        send_report((const Sint32[]){ 0, 0 });
        send_report((const Sint32[]){ 5, 255 });
        CHECK_INT(SDL_GetJoystickAxis(joystick, 0), 0);
        CHECK_INT(SDL_GetJoystickAxis(joystick, 1), 32767);
        close_joystick(joystick);
    }
}

static const RegressionCase cases[] = {
    { "axis_without_range", axis_without_range },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
