/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The code that translates key codes to text on the console of FreeBSD, with a fake console */

#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/consio.h>
#include <sys/ioctl.h>
#include <sys/kbio.h>
#include <termios.h>
#include <unistd.h>

#include "../../testautomation_memory.h"
#include "../regression.h"
#include "allocations.h"

/* The key codes of <dev/evdev/input-event-codes.h> are the same as on Linux */
#include <linux/input-event-codes.h>

#define CONSOLE_FD 1000

static struct
{
    int num_open;
    int keyboard_index;
    int lock_state;
    int mode;
    bool is_terminal;     /* A terminal without a keyboard, like the ones of ssh */
    keymap_t *key_map;    /* NULL if there is none */
    accentmap_t *accents; /* The same */
} console;

static int FakeOpen(const char *path)
{
    if (SDL_strcmp(path, "/dev/tty") != 0) {
        errno = ENOENT;
        return -1;
    }
    ++console.num_open;
    return CONSOLE_FD;
}

static int FakeClose(int fd)
{
    if (fd != CONSOLE_FD) {
        errno = EBADF;
        return -1;
    }
    --console.num_open;
    return 0;
}

/* The argument is a number, or a pointer to an object of this size (or a huge one, if the compiler doesn't know the size) */
static int FakeIoctl(int fd, unsigned long request, uintptr_t arg, size_t object_size)
{
    if (fd != CONSOLE_FD) {
        errno = EBADF;
        return -1;
    }
    if (_IOC_DIR(request) != _IOC_NONE && object_size < _IOC_SIZE(request)) {
        printf("ioctl %c %d copies %d bytes, but there is only space for %d\n",
               (int)_IOC_TYPE(request), (int)_IOC_NR(request), (int)_IOC_SIZE(request), (int)object_size);
        CHECK(!"the kernel writes behind the end");
    }
    if (_IOC_DIR(request) != _IOC_NONE && !arg) {
        errno = EFAULT;
        return -1;
    }
    switch (request) {
    case KDGKBINFO:
        SDL_zerop((keyboard_info_t *)arg);
        ((keyboard_info_t *)arg)->kb_index = console.keyboard_index;
        return 0;
    case CONS_SETKBD:
        CHECK_INT(arg, console.keyboard_index);
        return 0;
    case KDGKBMODE:
        if (console.is_terminal) {
            break;
        }
        *(int *)arg = console.mode;
        return 0;
    case KDSKBMODE:
        console.mode = (int)arg;
        return 0;
    case KDGKBSTATE:
        *(int *)arg = console.lock_state;
        return 0;
    case KDSKBSTATE:
        console.lock_state = (int)arg;
        return 0;
    case GIO_KEYMAP:
        if (console.key_map) {
            *(keymap_t *)arg = *console.key_map;
            return 0;
        }
        break;
    case GIO_DEADKEYMAP:
        if (console.accents) {
            *(accentmap_t *)arg = *console.accents;
            return 0;
        }
        break;
    case CONS_MOUSECTL:
    case VT_SETMODE:
        return 0;
    default:
        break;
    }
    errno = ENOTTY;
    return -1;
}

static void cfmakesane(struct termios *t)
{
}

#undef open
#undef close
#undef ioctl
#define open(path, flags)       FakeOpen(path)
#define close(fd)               FakeClose(fd)
#define ioctl(fd, request, arg) FakeIoctl(fd, request, (uintptr_t)(arg), __builtin_object_size((void *)(uintptr_t)(arg), 0))

/* These take the place of the functions for the console of Linux */
#undef SDL_INPUT_FBSDKBIO
#define SDL_INPUT_FBSDKBIO 1

#include "../../../src/core/freebsd/SDL_evdev_kbd_freebsd.c"

#undef open
#undef close
#undef ioctl

static SDL_EVDEV_keyboard_state *start(void)
{
    SDL_EVDEV_keyboard_state *keyboard;
    SDL_Window *window;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("test", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetKeyboardFocus(window));
    REQUIRE(SDL_StartTextInput(window));

    console.mode = K_CODE;
    keyboard = SDL_EVDEV_kbd_init();
    REQUIRE(keyboard != NULL);
    CHECK_INT(console.num_open, 1);
    CHECK_INT(console.mode, K_XLATE);
    return keyboard;
}

static void stop(SDL_EVDEV_keyboard_state *keyboard)
{
    SDL_EVDEV_kbd_quit(keyboard);
    CHECK_INT(console.num_open, 0);
    CHECK_INT(console.mode, K_CODE);
    SDL_Quit();
}

/* Checks the text that a key inserts */
static void check_key(SDL_EVDEV_keyboard_state *keyboard, int keycode, const char *expected)
{
    char text[64];
    SDL_Event event;

    text[0] = '\0';
    SDL_FlushEvent(SDL_EVENT_TEXT_INPUT);
    SDL_EVDEV_kbd_keycode(keyboard, keycode, 1);
    SDL_EVDEV_kbd_keycode(keyboard, keycode, 0);
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_INPUT, SDL_EVENT_TEXT_INPUT) == 1) {
        SDL_strlcat(text, event.text.text, sizeof(text));
    }
    if (SDL_strcmp(text, expected) != 0) {
        printf("key %d: text is '%s', expected '%s'\n", keycode, text, expected);
        CHECK(!"wrong text");
    }
}

/* The state of the lock keys, which the console stores as an int, applies from the start */
static void lock_state(void)
{
    SDL_EVDEV_keyboard_state *keyboard;

    keyboard = start();
    check_key(keyboard, KEY_A, "a");
    check_key(keyboard, KEY_1, "1");
    stop(keyboard);

    console.lock_state = CLKED;
    keyboard = start();
    check_key(keyboard, KEY_A, "A");
    check_key(keyboard, KEY_1, "1");
    stop(keyboard);
}

/* The key codes from 96 on are 7 higher than the index in the key map */
#define LAST_KEY_IN_MAP (ALTGR_OFFSET - 1 + 7)

static void set_key(int index, u_int value)
{
    static keymap_t key_map;
    int state;

    for (state = 0; state < NUM_STATES; ++state) {
        key_map.key[index].map[state] = value;
    }
    console.key_map = &key_map;
}

/* Makes a key map with some keys of a German keyboard, which needs AltGr for @ and other characters */
static void use_german_keys(void)
{
    int i;

    set_key(KEY_Q, 'q');
    set_key(KEY_Q + ALTGR_OFFSET, '@');
    set_key(KEY_RIGHTALT - 7, SPCLKEY | ASH);
    set_key(KEY_RIGHTALT - 7 + ALTGR_OFFSET, SPCLKEY | ASH);
    set_key(ALTGR_OFFSET - 1, '<');
    set_key(NUM_KEYS - 1, '|');
    for (i = 0; i < ALTGR_OFFSET; ++i) {
        console.key_map->behind_the_end[i].map[0] = '!';
    }
}

/* Keys that are not in the map, like the ones for media, don't do anything while AltGr is held */
static void altgr_keys(void)
{
    SDL_EVDEV_keyboard_state *keyboard;
    int i;

    use_german_keys();
    keyboard = start();
    check_key(keyboard, KEY_Q, "q");
    check_key(keyboard, LAST_KEY_IN_MAP, "<");
    SDL_EVDEV_kbd_keycode(keyboard, KEY_RIGHTALT, 1);
    check_key(keyboard, KEY_Q, "@");
    check_key(keyboard, LAST_KEY_IN_MAP, "|");
    for (i = LAST_KEY_IN_MAP + 1; i < NUM_KEYS; ++i) {
        check_key(keyboard, i, "");
    }
    check_key(keyboard, KEY_Q, "@");
    SDL_EVDEV_kbd_keycode(keyboard, KEY_RIGHTALT, 0);
    check_key(keyboard, KEY_Q, "q");
    stop(keyboard);
}

/* Without AltGr, they don't do what other keys do with AltGr either */
static void high_keys(void)
{
    SDL_EVDEV_keyboard_state *keyboard;
    int i;

    use_german_keys();
    keyboard = start();
    for (i = LAST_KEY_IN_MAP + 1; i < NUM_KEYS; ++i) {
        check_key(keyboard, i, "");
    }
    check_key(keyboard, KEY_Q, "q");
    stop(keyboard);
}

/* The maps come from the console, or are the ones that SDL has if the console doesn't have any */
static void leaks(void)
{
    static keymap_t key_map;
    static accentmap_t accents;
    int i;

    CountAllocations();
    REQUIRE(SDL_Init(0));
    for (i = 0; i < 4; ++i) {
        SDL_EVDEV_keyboard_state *keyboard;
        int allocations;

        console.key_map = (i & 1) ? &key_map : NULL;
        console.accents = (i & 2) ? &accents : NULL;
        printf("%s key map, %s accents\n", console.key_map ? "its own" : "no", console.accents ? "its own" : "no");

        allocations = SDL_GetAtomicInt(&num_allocations);
        keyboard = SDL_EVDEV_kbd_init();
        REQUIRE(keyboard != NULL);
        CHECK(SDL_GetAtomicInt(&num_allocations) > allocations);
        SDL_EVDEV_kbd_quit(keyboard);
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
        CHECK_INT(console.num_open, 0);
    }
    SDL_Quit();
}

/* If the setup fails, there is no text, but SDL still works */
static void out_of_memory(void)
{
    int i;

    CountAllocations();
    REQUIRE(SDL_Init(0));
    for (i = 0; i < 2; ++i) {
        bool failed = true;
        int num_failed;

        console.is_terminal = (i == 1);
        for (num_failed = 0; failed; ++num_failed) {
            const int allocations = SDL_GetAtomicInt(&num_allocations);
            SDL_EVDEV_keyboard_state *keyboard;

            printf("%s, allocation %d fails\n", console.is_terminal ? "terminal" : "console", num_failed);
            fflush(stdout);
            FailAllocation(num_failed);
            keyboard = SDL_EVDEV_kbd_init();
            failed = RestoreAllocations();
            SDL_ClearError();
            CHECK(failed || keyboard);

            SDL_EVDEV_kbd_keycode(keyboard, KEY_A, 1);
            SDL_EVDEV_kbd_keycode(keyboard, KEY_A, 0);
            kbd_cleanup(); /* This is called if the program crashes */
            SDL_EVDEV_kbd_quit(keyboard);
            CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
            CHECK_INT(console.num_open, 0);
        }
        CHECK(num_failed > 1);
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "lock_state", lock_state },
    { "altgr_keys", altgr_keys },
    { "high_keys", high_keys },
    { "leaks", leaks },
    { "out_of_memory", out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
