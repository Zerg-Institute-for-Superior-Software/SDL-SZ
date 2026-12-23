/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The keyboard on the console of OpenBSD, with one fake keyboard */

#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <dev/wscons/wsconsio.h>

#include "../../testautomation_memory.h"
#include "../regression.h"
#include "allocations.h"

#define KEYCODE_A         30
#define KEYCODE_B         48
#define KEYCODE_SHIFT     42
#define KEYCODE_CAPS_LOCK 58

static struct
{
    int events[2]; /* A pipe with the events that weren't read yet */
    int num_open;
    int leds;
    int num_ioctls;
    int failing_ioctl; /* 1 for the first one, and so on */
} keyboard;

static int FakeOpen(const char *path)
{
    if (SDL_strcmp(path, "/dev/wskbd0") != 0) {
        errno = ENXIO;
        return -1;
    }
    REQUIRE(pipe(keyboard.events) == 0);
    REQUIRE(fcntl(keyboard.events[0], F_SETFL, O_NONBLOCK) == 0);
    ++keyboard.num_open;
    return keyboard.events[0];
}

static int FakeClose(int fd)
{
    CHECK_INT(fd, keyboard.events[0]);
    --keyboard.num_open;
    close(keyboard.events[1]);
    return close(fd);
}

static int FakeIoctl(int fd, unsigned long request, void *arg)
{
    struct wscons_keymap *map;

    CHECK_INT(fd, keyboard.events[0]);
    if (++keyboard.num_ioctls == keyboard.failing_ioctl) {
        errno = EIO;
        return -1;
    }
    switch (request) {
    case WSKBDIO_GETMAP:
        map = ((struct wskbd_map_data *)arg)->map;
        map[KEYCODE_A].group1[0] = KS_a;
        map[KEYCODE_A].group1[1] = KS_A;
        map[KEYCODE_B].group1[0] = KS_b;
        map[KEYCODE_B].group1[1] = 'B';
        map[KEYCODE_SHIFT].group1[0] = KS_Shift_L;
        map[KEYCODE_SHIFT].group1[1] = KS_Shift_L;
        map[KEYCODE_CAPS_LOCK].group1[0] = KS_Caps_Lock;
        map[KEYCODE_CAPS_LOCK].group1[1] = KS_Caps_Lock;
        return 0;
    case WSKBDIO_GETLEDS:
        *(int *)arg = keyboard.leds;
        return 0;
    case WSKBDIO_SETLEDS:
        keyboard.leds = *(const int *)arg;
        return 0;
    case WSKBDIO_GETENCODING:
        *(kbd_t *)arg = 0;
        return 0;
    case WSKBDIO_GTYPE:
        *(u_int *)arg = WSKBD_TYPE_PC_AT;
        return 0;
    default:
        errno = ENOTTY;
        return -1;
    }
}

#undef open
#undef close
#undef ioctl
#define open(path, flags)       FakeOpen(path)
#define close(fd)               FakeClose(fd)
#define ioctl(fd, request, arg) FakeIoctl(fd, request, arg)

#include "../../../src/core/openbsd/SDL_wscons_kbd.c"

#undef open
#undef close
#undef ioctl

/* There is no mouse */
SDL_WSCONS_mouse_input_data *SDL_WSCONS_Init_Mouse(void)
{
    return NULL;
}

void updateMouse(SDL_WSCONS_mouse_input_data *input)
{
}

void SDL_WSCONS_Quit_Mouse(SDL_WSCONS_mouse_input_data *input)
{
}

static void start(void)
{
    SDL_Window *window;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("test", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetKeyboardFocus(window));
    REQUIRE(SDL_StartTextInput(window));
    SDL_WSCONS_Init();
    CHECK_INT(keyboard.num_open, 1);
}

static void stop(void)
{
    SDL_WSCONS_Quit();
    CHECK_INT(keyboard.num_open, 0);
    SDL_Quit();
}

/* Sends events, all at once, and compares the names of the keys and the text that SDL makes of them */
static void check_events(const struct wscons_event *events, int num_events, const char *expected)
{
    const ssize_t size = num_events * (ssize_t)sizeof(*events);
    char result[256];
    SDL_Event event;

    REQUIRE(write(keyboard.events[1], events, size) == size);
    SDL_WSCONS_PumpEvents();

    result[0] = '\0';
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_TEXT_INPUT) == 1) {
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
            SDL_strlcat(result, event.key.down ? "+" : "-", sizeof(result));
            SDL_strlcat(result, SDL_GetScancodeName(event.key.scancode), sizeof(result));
            SDL_strlcat(result, " ", sizeof(result));
        } else if (event.type == SDL_EVENT_TEXT_INPUT) {
            SDL_strlcat(result, "'", sizeof(result));
            SDL_strlcat(result, event.text.text, sizeof(result));
            SDL_strlcat(result, "' ", sizeof(result));
        }
    }
    if (SDL_strcmp(result, expected) != 0) {
        printf("events:   %s\nexpected: %s\n", result, expected);
        CHECK(!"wrong events");
    }
}

/* This event releases all keys. The keys that follow in the same batch are not lost. */
static void all_keys_up(void)
{
    static const struct wscons_event press[] = {
        { WSCONS_EVENT_KEY_DOWN, KEYCODE_SHIFT },
        { WSCONS_EVENT_KEY_DOWN, KEYCODE_A },
    };
    static const struct wscons_event release[] = {
        { WSCONS_EVENT_ALL_KEYS_UP, 0 },
        { WSCONS_EVENT_KEY_DOWN, KEYCODE_B },
        { WSCONS_EVENT_KEY_UP, KEYCODE_B },
    };
    static const struct wscons_event caps_lock[] = {
        { WSCONS_EVENT_KEY_DOWN, KEYCODE_CAPS_LOCK },
        { WSCONS_EVENT_ALL_KEYS_UP, 0 },
    };
    static const struct wscons_event nothing[] = {
        { WSCONS_EVENT_ALL_KEYS_UP, 0 },
    };

    start();
    check_events(press, SDL_arraysize(press), "+Left Shift +A 'A' ");
    check_events(release, SDL_arraysize(release), "-A -Left Shift +B 'b' -B ");
    check_events(press, SDL_arraysize(press), "+Left Shift +A 'A' ");
    check_events(nothing, SDL_arraysize(nothing), "-A -Left Shift ");
    CHECK_INT(keyboard.leds, 0);
    check_events(caps_lock, SDL_arraysize(caps_lock), "+CapsLock -CapsLock ");
    CHECK_INT(keyboard.leds, LED_CAP);
    check_events(caps_lock, SDL_arraysize(caps_lock), "+CapsLock -CapsLock ");
    CHECK_INT(keyboard.leds, 0);
    check_events(nothing, SDL_arraysize(nothing), "");
    stop();
}

static int count_keyboards(void)
{
    int count = -1;

    SDL_free(SDL_GetKeyboards(&count));
    return count;
}

static void leaks(void)
{
    int allocations = 0;
    int i;

    CountAllocations();
    for (i = 0; i < 3; ++i) {
        start();
        CHECK_INT(count_keyboards(), 1);
        stop();
        if (i == 0) {
            allocations = SDL_GetAtomicInt(&num_allocations); /* SDL_Quit() keeps some memory */
        }
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
}

/* If the keyboard can't be used, nothing is left of it */
static void failed_setup(void)
{
    int num_ioctls;
    int num_failed;
    int allocations;
    bool failed;

    CountAllocations();
    start();
    num_ioctls = keyboard.num_ioctls;
    CHECK(num_ioctls > 0);
    SDL_WSCONS_Quit();
    CHECK_INT(keyboard.num_open, 0);
    SDL_Quit();

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CHECK_INT(count_keyboards(), 0);
    allocations = SDL_GetAtomicInt(&num_allocations);
    for (keyboard.failing_ioctl = 1; keyboard.failing_ioctl <= num_ioctls; ++keyboard.failing_ioctl) {
        printf("ioctl %d fails\n", keyboard.failing_ioctl);
        keyboard.num_ioctls = 0;
        SDL_WSCONS_Init();
        CHECK_INT(keyboard.num_ioctls, keyboard.failing_ioctl);
        CHECK_INT(keyboard.num_open, 0);
        CHECK_INT(count_keyboards(), 0);
        SDL_WSCONS_Quit();
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    }

    for (num_failed = 0; num_failed < 2; ++num_failed) {
        printf("allocation %d fails\n", num_failed);
        keyboard.num_ioctls = 0;
        FailAllocation(num_failed);
        SDL_WSCONS_Init();
        failed = RestoreAllocations();
        SDL_ClearError();
        CHECK(failed);
        CHECK_INT(keyboard.num_ioctls, 0);
        CHECK_INT(keyboard.num_open, 0);
        CHECK_INT(count_keyboards(), 0);
        SDL_WSCONS_Quit();
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "all_keys_up", all_keys_up },
    { "leaks", leaks },
    { "failed_setup", failed_setup },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
