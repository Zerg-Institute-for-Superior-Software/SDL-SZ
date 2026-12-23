/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The joystick driver of the BSDs, with one fake HID device. It takes the place of the Linux driver.
 *
 * With TEST_OPENBSD, this tests the code for OpenBSD, which also supports D-pads that are not hat switches.
 */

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

#ifdef TEST_OPENBSD
#define DEVICE_PATH "/dev/ujoy/0"
#else
#define DEVICE_PATH "/dev/uhid0"
#endif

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
    if (SDL_strcmp(path, DEVICE_PATH) != 0) {
        errno = ENOENT;
        return -1;
    }
    return dup(device_pipe[0]);
}

static int FakeStat(const char *path, struct stat *sb)
{
    if (SDL_strcmp(path, DEVICE_PATH) != 0) {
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

#ifdef TEST_OPENBSD
#define SDL_PLATFORM_OPENBSD 1
#define OpenBSD              202510 /* From <sys/param.h> */
#endif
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

/* The range of an axis can be as large as 32 bits, and is mapped to -32768 to 32767 */
static void axis_ranges(void)
{
    static const Sint32 ranges[][2] = {
        { 0, 255 },
        { -127, 127 },
        { 0, 1023 },
        { 0, 65535 },
        { -32768, 32767 },
        { 0, 262143 },
        { 1000000, 2000000000 },
        { SDL_MIN_SINT32, SDL_MAX_SINT32 }
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(ranges); ++i) {
        const Sint32 minimum = ranges[i][0];
        const Sint32 maximum = ranges[i][1];
        SDL_Joystick *joystick;

        printf("range %d to %d\n", (int)minimum, (int)maximum);
        add_item(HUP_GENERIC_DESKTOP, HUG_X, minimum, maximum);
        joystick = open_joystick();
        for (j = 0; j <= 8; ++j) {
            const Sint32 value = (Sint32)(minimum + ((double)maximum - minimum) * j / 8);
            const double expected = 65535.0 * ((double)value - minimum) / ((double)maximum - minimum) - 32768.0;
            Sint16 axis;

            send_report(&value);
            axis = SDL_GetJoystickAxis(joystick, 0);
            if (SDL_fabs(axis - expected) > 1.0) {
                printf("position %d: axis is %d, expected %g\n", (int)value, axis, expected);
                CHECK(!"wrong axis value");
            }
        }
        close_joystick(joystick);
    }
}

/* The axis stays at the end if the device goes past it, and doesn't jump to the other end */
static void axis_past_range(void)
{
    static const struct
    {
        Sint32 minimum;
        Sint32 maximum;
        Sint32 below;
        Sint32 above;
    } tests[] = {
        { -127, 127, -128, 128 },
        { 1, 255, 0, 256 },
        { 16, 1000, 0, 1023 },
        { 0, 1, SDL_MIN_SINT32, SDL_MAX_SINT32 }
    };
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Joystick *joystick;

        printf("range %d to %d\n", (int)tests[i].minimum, (int)tests[i].maximum);
        add_item(HUP_GENERIC_DESKTOP, HUG_X, tests[i].minimum, tests[i].maximum);
        joystick = open_joystick();
        send_report(&tests[i].maximum);
        CHECK_INT(SDL_GetJoystickAxis(joystick, 0), 32767);
        send_report(&tests[i].below);
        CHECK_INT(SDL_GetJoystickAxis(joystick, 0), -32768);
        send_report(&tests[i].above);
        CHECK_INT(SDL_GetJoystickAxis(joystick, 0), 32767);
        send_report(&tests[i].minimum);
        CHECK_INT(SDL_GetJoystickAxis(joystick, 0), -32768);
        close_joystick(joystick);
    }
}

/* The lowest value is up, and the next ones go around clockwise. All values outside of the range are the center. */
static void hat_switch(void)
{
    static const Uint8 directions[] = {
        SDL_HAT_UP, SDL_HAT_RIGHTUP, SDL_HAT_RIGHT, SDL_HAT_RIGHTDOWN,
        SDL_HAT_DOWN, SDL_HAT_LEFTDOWN, SDL_HAT_LEFT, SDL_HAT_LEFTUP
    };
    Sint32 minimum;
    Sint32 value;

    for (minimum = 0; minimum <= 1; ++minimum) {
        const Sint32 maximum = minimum + (Sint32)SDL_arraysize(directions) - 1;
        SDL_Joystick *joystick;

        printf("range %d to %d\n", (int)minimum, (int)maximum);
        add_item(HUP_GENERIC_DESKTOP, HUG_X, 0, 255);
        add_item(HUP_GENERIC_DESKTOP, HUG_HAT_SWITCH, minimum, maximum);
        add_item(HUP_GENERIC_DESKTOP, HUG_Y, 0, 255);
        joystick = open_joystick();
        CHECK_INT(SDL_GetNumJoystickHats(joystick), 1);
        for (value = minimum; value <= maximum; ++value) {
            send_report((const Sint32[]){ 128, value, 128 });
            CHECK_INT(SDL_GetJoystickHat(joystick, 0), directions[value - minimum]);
        }
        for (value = 0; value <= 15; ++value) {
            if (value < minimum || value > maximum) {
                send_report((const Sint32[]){ 128, minimum, 128 });
                CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_UP);
                send_report((const Sint32[]){ 128, value, 128 });
                CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
            }
        }
        close_joystick(joystick);
    }
}

#ifdef TEST_OPENBSD
/* Every direction has its own item, and all of them together are one hat */
static void dpad(void)
{
    SDL_Joystick *joystick;
    int i;

    add_item(HUP_GENERIC_DESKTOP, HUG_X, 0, 255);
    add_item(HUP_GENERIC_DESKTOP, HUG_DPAD_UP, 0, 1);
    add_item(HUP_GENERIC_DESKTOP, HUG_DPAD_DOWN, 0, 1);
    add_item(HUP_GENERIC_DESKTOP, HUG_DPAD_RIGHT, 0, 1);
    add_item(HUP_GENERIC_DESKTOP, HUG_DPAD_LEFT, 0, 1);
    add_item(HUP_GENERIC_DESKTOP, HUG_Y, 0, 255);
    joystick = open_joystick();
    CHECK_INT(SDL_GetNumJoystickHats(joystick), 1);
    SDL_FlushEvent(SDL_EVENT_JOYSTICK_HAT_MOTION);
    for (i = 1; i < 16; ++i) {
        const Sint32 report[] = {
            128, (i & SDL_HAT_UP) != 0, (i & SDL_HAT_DOWN) != 0, (i & SDL_HAT_RIGHT) != 0, (i & SDL_HAT_LEFT) != 0, 128
        };
        SDL_Event events[8];
        int num_events;

        /* The hat moves to its new position at once */
        send_report(report);
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), i);
        num_events = SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_JOYSTICK_HAT_MOTION, SDL_EVENT_JOYSTICK_HAT_MOTION);
        CHECK_INT(num_events, 1);
        CHECK_INT(events[0].jhat.value, i);

        /* It doesn't move if the next report is the same */
        send_report(report);
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), i);
        num_events = SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_JOYSTICK_HAT_MOTION, SDL_EVENT_JOYSTICK_HAT_MOTION);
        CHECK_INT(num_events, 0);
    }
    send_report((const Sint32[]){ 128, 0, 0, 0, 0, 128 });
    CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
    close_joystick(joystick);
}
#endif

static const RegressionCase cases[] = {
    { "axis_without_range", axis_without_range },
    { "axis_ranges", axis_ranges },
    { "axis_past_range", axis_past_range },
    { "hat_switch", hat_switch },
#ifdef TEST_OPENBSD
    { "dpad", dpad },
#endif
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
