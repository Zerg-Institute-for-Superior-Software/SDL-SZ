/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the evdev code with a fake kernel: this file replaces the system calls that the code uses. */

#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <linux/keyboard.h>

#include "core/linux/SDL_udev.h"

#include "regression.h"

/* The touchscreen */

#define DEVICE_PATH "/dev/input/event-test"
#define QUEUE_SIZE  64 /* the kernel uses this size for devices with small packets */
#define NUM_SLOTS   5
#define MAX_POS     1000

typedef struct FakeTouchscreen
{
    int fd;
    char name[256];

    struct
    {
        int id; /* -1 if there is no contact */
        int x, y;
    } slots[NUM_SLOTS];
    int slot; /* the one that the last event was for */

    /* A device without the multitouch protocol uses these instead of the slots */
    bool single_touch;
    bool pressed;
    int x, y;

    /* A ring buffer. Only complete packets can be read. */
    struct input_event queue[QUEUE_SIZE];
    int head, tail, packet_head;
    int overflows;
} FakeTouchscreen;

static FakeTouchscreen screen = { .name = "Fake touchscreen" };

static void QueueEvent(int type, int code, int value)
{
    struct input_event event;
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    SDL_zero(event);
    event.input_event_sec = now.tv_sec;
    event.input_event_usec = now.tv_nsec / 1000;
    event.type = (Uint16)type;
    event.code = (Uint16)code;
    event.value = value;

    screen.queue[screen.head] = event;
    screen.head = (screen.head + 1) % QUEUE_SIZE;
    if (screen.head == screen.tail) {
        /* The kernel drops everything but the newest event */
        screen.tail = (screen.head + QUEUE_SIZE - 2) % QUEUE_SIZE;
        event.type = EV_SYN;
        event.code = SYN_DROPPED;
        event.value = 0;
        screen.queue[screen.tail] = event;
        screen.packet_head = screen.tail;
        ++screen.overflows;
    }
    if (type == EV_SYN && code == SYN_REPORT) {
        screen.packet_head = screen.head;
    }
}

static void EndPacket(void)
{
    QueueEvent(EV_SYN, SYN_REPORT, 0);
}

static void QueueSlotEvent(int slot, int code, int value)
{
    if (screen.slot != slot) {
        screen.slot = slot;
        QueueEvent(EV_ABS, ABS_MT_SLOT, slot);
    }
    QueueEvent(EV_ABS, code, value);
}

static void MoveContact(int slot, int x, int y)
{
    if (screen.slots[slot].x != x) {
        screen.slots[slot].x = x;
        QueueSlotEvent(slot, ABS_MT_POSITION_X, x);
    }
    if (screen.slots[slot].y != y) {
        screen.slots[slot].y = y;
        QueueSlotEvent(slot, ABS_MT_POSITION_Y, y);
    }
}

static void AddContact(int slot, int id, int x, int y)
{
    screen.slots[slot].id = id;
    QueueSlotEvent(slot, ABS_MT_TRACKING_ID, id);
    MoveContact(slot, x, y);
}

static void RemoveContact(int slot)
{
    screen.slots[slot].id = -1;
    QueueSlotEvent(slot, ABS_MT_TRACKING_ID, -1);
}

static void DragOnScreen(int x, int y)
{
    if (screen.x != x) {
        screen.x = x;
        QueueEvent(EV_ABS, ABS_X, x);
    }
    if (screen.y != y) {
        screen.y = y;
        QueueEvent(EV_ABS, ABS_Y, y);
    }
}

static void PressScreen(int x, int y)
{
    screen.pressed = true;
    QueueEvent(EV_KEY, BTN_TOUCH, 1);
    DragOnScreen(x, y);
}

static void ReleaseScreen(void)
{
    screen.pressed = false;
    QueueEvent(EV_KEY, BTN_TOUCH, 0);
}

/* The virtual terminal, which has the keymap */

static struct
{
    bool available;
    int fd;
    int mode;
    unsigned short keymap[KEY_CNT];

    /* The table that loadkeys gets from the keymap */
    struct
    {
        unsigned int diacr, base, result;
    } accents[4];
    unsigned int num_accents;
    bool no_unicode_accents; /* KDGKBDIACRUC doesn't exist */
} console;

/* The system calls */

static int Fail(int error)
{
    errno = error;
    return -1;
}

static int FakeOpen(const char *path)
{
    if (SDL_strcmp(path, DEVICE_PATH) == 0) {
        screen.fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        return screen.fd;
    } else if (SDL_strcmp(path, "/dev/tty") == 0 && console.available) {
        console.fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        return console.fd;
    }
    return Fail(ENOENT);
}

static ssize_t FakeRead(int fd, void *data, size_t size)
{
    struct input_event *events = (struct input_event *)data;
    size_t count = 0;

    REQUIRE(fd == screen.fd);
    while (screen.tail != screen.packet_head && (count + 1) * sizeof(*events) <= size) {
        events[count++] = screen.queue[screen.tail];
        screen.tail = (screen.tail + 1) % QUEUE_SIZE;
    }
    return count ? (ssize_t)(count * sizeof(*events)) : Fail(EAGAIN);
}

static void GetAxis(int axis, struct input_absinfo *info)
{
    /* The kernel returns zeros for an axis that the device doesn't have */
    SDL_zerop(info);
    switch (axis) {
    case ABS_X:
        info->maximum = MAX_POS;
        info->value = screen.x;
        break;
    case ABS_Y:
        info->maximum = MAX_POS;
        info->value = screen.y;
        break;
    case ABS_MT_POSITION_X:
    case ABS_MT_POSITION_Y:
        info->maximum = screen.single_touch ? 0 : MAX_POS;
        break;
    case ABS_MT_SLOT:
        info->maximum = screen.single_touch ? 0 : (NUM_SLOTS - 1);
        info->value = screen.slot;
        break;
    default:
        break;
    }
}

static int GetSlots(Sint32 *data, size_t size)
{
    const int count = SDL_min((int)(size / sizeof(*data)) - 1, NUM_SLOTS);
    int i;

    if (screen.single_touch) {
        return Fail(EINVAL);
    }
    for (i = 0; i < count; ++i) {
        switch (data[0]) {
        case ABS_MT_TRACKING_ID:
            data[1 + i] = screen.slots[i].id;
            break;
        case ABS_MT_POSITION_X:
            data[1 + i] = screen.slots[i].x;
            break;
        case ABS_MT_POSITION_Y:
            data[1 + i] = screen.slots[i].y;
            break;
        default:
            data[1 + i] = 0;
            break;
        }
    }
    return 0;
}

/* The kernel also removes key events from the queue, but SDL only asks when it is empty. */
static int GetKeys(Uint8 *keys, size_t size)
{
    REQUIRE(screen.head == screen.tail);
    SDL_memset(keys, 0, size);
    if (screen.pressed) {
        unsigned long bits[BTN_TOUCH / (8 * sizeof(unsigned long)) + 1] = { 0 };
        REQUIRE(sizeof(bits) <= size);
        bits[BTN_TOUCH / (8 * sizeof(bits[0]))] = 1ul << (BTN_TOUCH % (8 * sizeof(bits[0])));
        SDL_memcpy(keys, bits, sizeof(bits));
    }
    return 0;
}

/* The kernel returns -1 for a character that isn't in the 8-bit character set of the console, which is Latin-1 here. */
static unsigned char To8Bit(unsigned int ch)
{
    return (unsigned char)((ch <= 0xFF) ? ch : -1);
}

static int ConsoleIoctl(unsigned long request, void *arg)
{
    unsigned int i;

    if (request == KDGKBTYPE) {
        *(char *)arg = KB_101;
        return 0;
    } else if (request == KDGKBMODE) {
        *(int *)arg = console.mode;
        return 0;
    } else if (request == KDSKBMODE) {
        console.mode = (int)(uintptr_t)arg;
        return 0;
    } else if (request == KDGKBENT) {
        struct kbentry *entry = (struct kbentry *)arg;
        entry->kb_value = console.keymap[entry->kb_index];
        if (KTYP(entry->kb_value ^ 0xF000) < 0xF0 && console.mode != K_UNICODE) {
            entry->kb_value = K_HOLE;
        }
        return 0;
    } else if (request == KDGKBDIACR && console.num_accents > 0) {
        struct kbdiacrs *table = (struct kbdiacrs *)arg;
        table->kb_cnt = console.num_accents;
        for (i = 0; i < console.num_accents; ++i) {
            table->kbdiacr[i].diacr = To8Bit(console.accents[i].diacr);
            table->kbdiacr[i].base = To8Bit(console.accents[i].base);
            table->kbdiacr[i].result = To8Bit(console.accents[i].result);
        }
        return 0;
#ifdef KDGKBDIACRUC
    } else if (request == KDGKBDIACRUC && console.num_accents > 0 && !console.no_unicode_accents) {
        struct kbdiacrsuc *table = (struct kbdiacrsuc *)arg;
        table->kb_cnt = console.num_accents;
        for (i = 0; i < console.num_accents; ++i) {
            table->kbdiacruc[i].diacr = console.accents[i].diacr;
            table->kbdiacruc[i].base = console.accents[i].base;
            table->kbdiacruc[i].result = console.accents[i].result;
        }
        return 0;
#endif
    }
    return Fail(EINVAL);
}

static int FakeIoctl(int fd, unsigned long request, void *arg)
{
    const int number = _IOC_NR(request);
    const size_t size = _IOC_SIZE(request);

    if (fd < 0) {
        return Fail(EBADF);
    } else if (console.available && fd == console.fd) {
        return ConsoleIoctl(request, arg);
    }
    REQUIRE(fd == screen.fd);
    REQUIRE(_IOC_TYPE(request) == 'E');

    if (request == EVIOCSCLOCKID) {
        return 0;
    } else if (number == _IOC_NR(EVIOCGNAME(0))) {
        /* The kernel doesn't terminate a name that is too long */
        const size_t length = SDL_min(SDL_strlen(screen.name) + 1, size);
        SDL_memcpy(arg, screen.name, length);
        return (int)length;
    } else if (number == _IOC_NR(EVIOCGBIT(EV_REL, 0))) {
        SDL_memset(arg, 0, size);
        return 0;
    } else if (number >= _IOC_NR(EVIOCGABS(0)) && number <= _IOC_NR(EVIOCGABS(ABS_MAX))) {
        GetAxis(number - _IOC_NR(EVIOCGABS(0)), (struct input_absinfo *)arg);
        return 0;
    } else if (number == _IOC_NR(EVIOCGMTSLOTS(0))) {
        return GetSlots((Sint32 *)arg, size);
    } else if (number == _IOC_NR(EVIOCGKEY(0))) {
        return GetKeys((Uint8 *)arg, size);
    }
    return Fail(EINVAL);
}

/* Find the device with the hint */
#define SDL_UDEV_Init() false

#undef open
#undef read
#undef ioctl
#define open(path, flags)         FakeOpen(path)
#define read(fd, data, size)      FakeRead(fd, data, size)
#define ioctl(fd, request, arg)   FakeIoctl(fd, request, (void *)(uintptr_t)(arg))

#include "core/linux/SDL_evdev.c"
#include "core/linux/SDL_evdev_kbd.c"

#undef open
#undef read
#undef ioctl

/* Helpers */

static void Start(int device_class)
{
    char devices[64];
    int i;

    for (i = 0; i < NUM_SLOTS; ++i) {
        screen.slots[i].id = -1;
    }
    SDL_snprintf(devices, sizeof(devices), "%d:%s", device_class, DEVICE_PATH);
    SDL_SetHintWithPriority(SDL_HINT_EVDEV_DEVICES, devices, SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "evdev", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

/* SDL's name for a contact, because 0 isn't a valid finger */
#define FINGER(id) ((id) + 1)

/* The number of finger events in the wrong half of the screen, for tests that have a slot in each one */
static int wrong_positions;

/* Compares the fingers that were pressed and lifted since the last call, for example "down 11, up 11, ". */
static bool CheckTouches(const char *expected)
{
    char touches[1024] = "";
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        const char *action;
        if (event.type >= SDL_EVENT_FINGER_DOWN && event.type <= SDL_EVENT_FINGER_CANCELED &&
            (event.tfinger.x < 0.5f) != (event.tfinger.fingerID == (SDL_FingerID)FINGER(screen.slots[0].id))) {
            ++wrong_positions;
        }
        switch (event.type) {
        case SDL_EVENT_FINGER_DOWN:
            action = "down";
            break;
        case SDL_EVENT_FINGER_UP:
            action = "up";
            break;
        case SDL_EVENT_FINGER_CANCELED:
            action = "canceled";
            break;
        default:
            continue;
        }
        SDL_snprintf(touches + SDL_strlen(touches), sizeof(touches) - SDL_strlen(touches), "%s %d, ", action, (int)event.tfinger.fingerID);
    }
    if (SDL_strcmp(touches, expected) != 0) {
        printf("touches are \"%s\", expected \"%s\"\n", touches, expected);
        CHECK(!"the touches are wrong");
        return false;
    }
    return true;
}

static SDL_Finger **GetFingers(int *count)
{
    SDL_TouchID *devices = SDL_GetTouchDevices(count);
    SDL_Finger **fingers;

    REQUIRE(devices != NULL && *count == 1);
    fingers = SDL_GetTouchFingers(devices[0], count);
    REQUIRE(fingers != NULL);
    SDL_free(devices);
    return fingers;
}

/* SDL has to know the same contacts as the device when all events are handled. */
static bool HasRightFingers(void)
{
    int count;
    SDL_Finger **fingers = GetFingers(&count);
    int expected = 0;
    int found = 0;
    int i, j;

    for (i = 0; i < NUM_SLOTS; ++i) {
        if (screen.slots[i].id >= 0) {
            ++expected;
            for (j = 0; j < count; ++j) {
                if (fingers[j]->id == (SDL_FingerID)FINGER(screen.slots[i].id) &&
                    SDL_lroundf(fingers[j]->x * MAX_POS) == screen.slots[i].x &&
                    SDL_lroundf(fingers[j]->y * MAX_POS) == screen.slots[i].y) {
                    ++found;
                }
            }
        }
    }
    SDL_free(fingers);
    return count == expected && found == expected;
}

static SDL_FingerID GetOnlyFinger(float *x, float *y)
{
    int count;
    SDL_Finger **fingers = GetFingers(&count);
    SDL_FingerID id;

    REQUIRE(count == 1);
    id = fingers[0]->id;
    *x = fingers[0]->x;
    *y = fingers[0]->y;
    SDL_free(fingers);
    return id;
}

/* The tests */

static void lift_during_overflow(void)
{
    int i;

    Start(SDL_UDEV_DEVICE_TOUCHSCREEN);
    AddContact(0, 10, 100, 100);
    EndPacket();
    CheckTouches("down 11, ");
    CHECK(HasRightFingers());

    for (i = 1; i <= QUEUE_SIZE / 2; ++i) {
        MoveContact(0, 100 + i, 100 + i);
        EndPacket();
    }
    REQUIRE(screen.overflows == 1);
    CheckTouches("");
    CHECK(HasRightFingers());

    for (i = 1; i <= QUEUE_SIZE / 2; ++i) {
        MoveContact(0, 200 + i, 200 + i);
        EndPacket();
    }
    RemoveContact(0);
    EndPacket();
    REQUIRE(screen.overflows == 2);
    CheckTouches("up 11, ");
    CHECK(HasRightFingers());

    AddContact(0, 11, 500, 500);
    EndPacket();
    CheckTouches("down 12, ");
    CHECK(HasRightFingers());
    RemoveContact(0);
    EndPacket();
    CheckTouches("up 12, ");
    CHECK(HasRightFingers());
    SDL_Quit();
}

/* Checks that this is the start of the name of the device */
static void CheckName(const char *name, size_t length)
{
    REQUIRE(name != NULL);
    CHECK_INT(SDL_strlen(name), length);
    CHECK(SDL_strncmp(name, screen.name, length) == 0);
}

static void long_device_name(void)
{
    int i;

    for (i = 0; i < (int)sizeof(screen.name) - 1; ++i) {
        screen.name[i] = (char)('a' + i % 26);
    }
    Start(SDL_UDEV_DEVICE_KEYBOARD | SDL_UDEV_DEVICE_MOUSE | SDL_UDEV_DEVICE_TOUCHSCREEN);
    CheckName(SDL_GetKeyboardNameForID((SDL_KeyboardID)screen.fd), 127);
    CheckName(SDL_GetMouseNameForID((SDL_MouseID)screen.fd), 127);
    CheckName(SDL_GetTouchDeviceName((SDL_TouchID)screen.fd), 63);
    SDL_Quit();

    SDL_strlcpy(screen.name, "Short name", sizeof(screen.name));
    Start(SDL_UDEV_DEVICE_KEYBOARD | SDL_UDEV_DEVICE_MOUSE | SDL_UDEV_DEVICE_TOUCHSCREEN);
    CheckName(SDL_GetKeyboardNameForID((SDL_KeyboardID)screen.fd), 10);
    CheckName(SDL_GetMouseNameForID((SDL_MouseID)screen.fd), 10);
    CheckName(SDL_GetTouchDeviceName((SDL_TouchID)screen.fd), 10);
    SDL_Quit();
}

/* A slot can get a new contact without being empty in between */
static void replace_contact(void)
{
    Start(SDL_UDEV_DEVICE_TOUCHSCREEN);
    AddContact(1, 10, 100, 100);
    EndPacket();
    CheckTouches("down 11, ");

    AddContact(1, 11, 200, 200);
    EndPacket();
    CheckTouches("up 11, down 12, ");
    CHECK(HasRightFingers());

    /* The same in two steps, which are in the same packet */
    RemoveContact(1);
    AddContact(1, 12, 300, 300);
    EndPacket();
    CheckTouches("up 12, down 13, ");
    CHECK(HasRightFingers());

    MoveContact(1, 400, 400);
    EndPacket();
    CheckTouches("");
    CHECK(HasRightFingers());

    RemoveContact(1);
    EndPacket();
    CheckTouches("up 13, ");
    CHECK(HasRightFingers());

    /* A contact that is gone at the end of its first packet */
    AddContact(1, 13, 500, 500);
    RemoveContact(1);
    EndPacket();
    CheckTouches("");
    CHECK(HasRightFingers());
    SDL_Quit();
}

static void replace_contact_during_overflow(void)
{
    int i;

    Start(SDL_UDEV_DEVICE_TOUCHSCREEN);
    AddContact(0, 10, 100, 100);
    AddContact(1, 11, 900, 900);
    EndPacket();
    CheckTouches("down 11, down 12, ");

    RemoveContact(0);
    EndPacket();
    AddContact(0, 12, 200, 200);
    EndPacket();
    for (i = 1; i <= QUEUE_SIZE / 2; ++i) {
        MoveContact(0, 200 + i, 200 + i);
        EndPacket();
    }
    REQUIRE(screen.overflows == 1);
    CheckTouches("up 11, down 13, ");
    CHECK(HasRightFingers());

    RemoveContact(0);
    RemoveContact(1);
    EndPacket();
    CheckTouches("up 13, up 12, ");
    CHECK(HasRightFingers());
    SDL_Quit();
}

static void single_touch(void)
{
    char expected[32];
    int count;
    int i;

    screen.single_touch = true;
    Start(SDL_UDEV_DEVICE_TOUCHSCREEN);
    for (i = 0; i < 2; ++i) {
        SDL_Event event;
        SDL_FingerID finger;
        float x, y;

        PressScreen(100, 200);
        EndPacket();
        SDL_PumpEvents();
        finger = GetOnlyFinger(&x, &y);
        CHECK(finger != 0);
        CHECK_INT(SDL_lroundf(x * MAX_POS), 100);
        CHECK_INT(SDL_lroundf(y * MAX_POS), 200);
        SDL_snprintf(expected, sizeof(expected), "down %d, ", (int)finger);
        CheckTouches(expected);

        DragOnScreen(500, 200);
        EndPacket();
        DragOnScreen(500, 700);
        EndPacket();
        SDL_PumpEvents();
        count = 0;
        while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FINGER_MOTION, SDL_EVENT_FINGER_MOTION) == 1) {
            CHECK_INT(event.tfinger.fingerID, finger);
            CHECK_INT(SDL_lroundf(event.tfinger.x * MAX_POS), 500);
            CHECK_INT(SDL_lroundf(event.tfinger.y * MAX_POS), (count == 0) ? 200 : 700);
            ++count;
        }
        CHECK_INT(count, 2);

        ReleaseScreen();
        EndPacket();
        SDL_snprintf(expected, sizeof(expected), "up %d, ", (int)finger);
        CheckTouches(expected);

        /* The panel may send more positions, but nothing touches it */
        DragOnScreen(510, 710);
        EndPacket();
        CheckTouches("");
        SDL_free(GetFingers(&count));
        CHECK_INT(count, 0);
    }
    SDL_Quit();
}

/* The contacts are in the left and in the right half. The packets are of different sizes, and some don't name the slot. */
static void MoveContacts(int packets)
{
    int i;

    for (i = 1; i <= packets; ++i) {
        const int slot = (i / 3) % 2;
        const int offset = i % 50;
        MoveContact(slot, slot * 800 + 100 + offset, (i % 4 == 0) ? (100 + offset) : screen.slots[slot].y);
        EndPacket();
    }
}

/* The queue may overflow at any event, so let it happen at all of them. */
static void sync_after_overflow(void)
{
    char expected[32];
    int id = 10;
    int packets;
    int i;

    Start(SDL_UDEV_DEVICE_TOUCHSCREEN | SDL_UDEV_DEVICE_KEYBOARD);
    for (packets = 1; packets <= 3 * QUEUE_SIZE; ++packets) {
        const int first = id++;
        const int second = id++;
        AddContact(0, first, 100, 100);
        AddContact(1, second, 900, 100);
        EndPacket();
        SDL_snprintf(expected, sizeof(expected), "down %d, down %d, ", FINGER(first), FINGER(second));
        if (!CheckTouches(expected)) {
            return;
        }

        MoveContacts(packets);
        if (!CheckTouches("") || !HasRightFingers()) {
            CHECK(!"contacts that move are wrong");
            return;
        }

        MoveContacts(packets);
        RemoveContact(1);
        EndPacket();
        MoveContact(0, 160, 160);
        EndPacket();
        SDL_snprintf(expected, sizeof(expected), "up %d, ", FINGER(second));
        if (!CheckTouches(expected) || !HasRightFingers()) {
            CHECK(!"the contact that is left is wrong");
            return;
        }

        RemoveContact(0);
        EndPacket();
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    }
    REQUIRE(screen.overflows > QUEUE_SIZE);
    CHECK_INT(wrong_positions, 0);

    /* The events of keys are still used, because nothing asks for their state */
    QueueEvent(EV_KEY, KEY_A, 1);
    EndPacket();
    SDL_PumpEvents();
    CHECK(SDL_GetKeyboardState(NULL)[SDL_SCANCODE_A]);
    i = screen.overflows;
    AddContact(0, id, 100, 100);
    EndPacket();
    MoveContacts(QUEUE_SIZE);
    QueueEvent(EV_KEY, KEY_A, 0);
    EndPacket();
    REQUIRE(screen.overflows > i);
    SDL_PumpEvents();
    CHECK(!SDL_GetKeyboardState(NULL)[SDL_SCANCODE_A]);
    CHECK(HasRightFingers());
    SDL_Quit();
}

static void sync_single_touch_after_overflow(void)
{
    int packets;
    int i;

    screen.single_touch = true;
    Start(SDL_UDEV_DEVICE_TOUCHSCREEN);
    for (packets = 1; packets <= 3 * QUEUE_SIZE; ++packets) {
        SDL_FingerID finger;
        float x, y;
        int count;

        PressScreen(100, 100);
        EndPacket();
        SDL_PumpEvents();
        finger = GetOnlyFinger(&x, &y);

        for (i = 1; i <= packets; ++i) {
            DragOnScreen(100 + i, (i % 4 == 0) ? (100 + i) : screen.y);
            EndPacket();
        }
        SDL_PumpEvents();
        CHECK(GetOnlyFinger(&x, &y) == finger);
        CHECK_INT(SDL_lroundf(x * MAX_POS), screen.x);
        CHECK_INT(SDL_lroundf(y * MAX_POS), screen.y);

        for (i = 1; i <= packets; ++i) {
            DragOnScreen(400 + i, screen.y);
            EndPacket();
        }
        ReleaseScreen();
        EndPacket();
        SDL_PumpEvents();
        SDL_free(GetFingers(&count));
        if (count != 0) {
            CHECK(!"the finger was not lifted");
            return;
        }
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    }
    REQUIRE(screen.overflows > QUEUE_SIZE);
    SDL_Quit();
}

#if defined(SDL_INPUT_LINUXKD) && defined(K_DGREEK)
/* Types two keys that have these symbols in the keymap of the console */
static void CheckText(int first, int second, const char *expected)
{
    char text[32] = "";
    SDL_Event event;

    console.keymap[KEY_Q] = (unsigned short)first;
    console.keymap[KEY_W] = (unsigned short)second;
    QueueEvent(EV_KEY, KEY_Q, 1);
    EndPacket();
    QueueEvent(EV_KEY, KEY_Q, 0);
    EndPacket();
    QueueEvent(EV_KEY, KEY_W, 1);
    EndPacket();
    QueueEvent(EV_KEY, KEY_W, 0);
    EndPacket();
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_TEXT_INPUT) {
            SDL_strlcat(text, event.text.text, sizeof(text));
        }
    }
    if (SDL_strcmp(text, expected) != 0) {
        printf("symbols 0x%x and 0x%x are \"%s\", expected \"%s\"\n", (unsigned int)first, (unsigned int)second, text, expected);
        CHECK(!"the text is wrong");
    }
}

static void StartConsole(void)
{
    SDL_Window *window;

    console.available = true;
    Start(SDL_UDEV_DEVICE_KEYBOARD);
    window = SDL_CreateWindow("test", 64, 64, 0);
    REQUIRE(window != NULL);
    SDL_SetKeyboardFocus(window);
    REQUIRE(SDL_StartTextInput(window));
}

static void SetAccent(int i, unsigned int diacr, unsigned int base, unsigned int result)
{
    console.accents[i].diacr = diacr;
    console.accents[i].base = base;
    console.accents[i].result = result;
}

/* The keymap can combine a dead key and a letter to any character */
static void accented_letters(void)
{
#ifdef KDGKBDIACRUC
    StartConsole();
    SetAccent(0, '\'', 'c', 0x107);
    SetAccent(1, 'c', 's', 0x161);
    SetAccent(2, '\'', 'e', 0xE9);
    SetAccent(3, '^', 'x', 0x1E8D);
    console.num_accents = 4;

    CheckText(K_DACUTE, K(KT_LATIN, 'c'), "\xC4\x87");
    CheckText(K_DCARON, K(KT_LATIN, 's'), "\xC5\xA1");
    CheckText(K_DACUTE, K(KT_LATIN, 'e'), "\xC3\xA9");
    CheckText(K_DCIRCM, K(KT_LATIN, 'x'), "\xE1\xBA\x8D");
    CheckText(K_DACUTE, K(KT_LATIN, 's'), "'s");
    CheckText(K_DACUTE, K(KT_LATIN, ' '), "'");

    /* An old kernel only has the other table */
    console.no_unicode_accents = true;
    CheckText(K_DACUTE, K(KT_LATIN, 'e'), "\xC3\xA9");
    CheckText(K_DACUTE, K(KT_LATIN, 'a'), "'a");
    SDL_Quit();
#else
    SKIP("the headers of the kernel don't have this table");
#endif
}

/* The symbol of a key that types this character, if it is above U+00FF. The kernel returns the symbols like this. */
#define UNICODE_KEY(ch) ((ch) ^ 0xF000)

static void accented_unicode_letters(void)
{
#ifdef KDGKBDIACRUC
    /* The kernel hides these symbols if the keyboard is muted */
    SDL_SetHint(SDL_HINT_MUTE_CONSOLE_KEYBOARD, "0");
    StartConsole();
    SetAccent(0, '\'', 0x3B1, 0x3AC);
    SetAccent(1, '\'', 'e', 0xE9);
    console.num_accents = 2;

    CheckText(UNICODE_KEY(0x3B1), UNICODE_KEY(0x436), "\xCE\xB1\xD0\xB6");
    CheckText(K_DACUTE, UNICODE_KEY(0x3B1), "\xCE\xAC");
    CheckText(K_DACUTE, UNICODE_KEY(0x436), "'\xD0\xB6"); /* they can't be combined */
    CheckText(K(KT_LATIN, 'e'), K(KT_LATIN, 'e'), "ee");
    CheckText(K_DACUTE, K(KT_LATIN, 'e'), "\xC3\xA9");
    SDL_Quit();
#else
    SKIP("the headers of the kernel don't have this table");
#endif
}

static void dead_keys(void)
{
    /* The characters that the console uses for them */
    static const struct
    {
        int symbol;
        const char *accent;
    } keys[] = {
        { K_DGRAVE, "`" },
        { K_DACUTE, "'" },
        { K_DCIRCM, "^" },
        { K_DTILDE, "~" },
        { K_DDIERE, "\"" },
        { K_DCEDIL, "," },
        { K_DMACRON, "_" },
        { K_DBREVE, "U" },
        { K_DABDOT, "." },
        { K_DABRING, "*" },
        { K_DDBACUTE, "=" },
        { K_DCARON, "c" },
        { K_DOGONEK, "k" },
        { K_DIOTA, "i" },
        { K_DVOICED, "#" },
        { K_DSEMVOICED, "o" },
        { K_DBEDOT, "!" },
        { K_DHOOK, "?" },
        { K_DHORN, "+" },
        { K_DSTROKE, "-" },
        { K_DABCOMMA, ")" },
        { K_DABREVCOMMA, "(" },
        { K_DDBGRAVE, ":" },
        { K_DINVBREVE, "n" },
        { K_DBECOMMA, ";" },
        { K_DCURRENCY, "$" },
        { K_DGREEK, "@" }
    };
    int i;

    StartConsole();
    CheckText(K(KT_LATIN, 'd'), K(KT_LATIN, 'e'), "de");

    /* A space after a dead key gives the accent */
    for (i = 0; i < (int)SDL_arraysize(keys); ++i) {
        CheckText(keys[i].symbol, K(KT_LATIN, ' '), keys[i].accent);
    }

    /* These are in the table of combinations */
    CheckText(K_DACUTE, K(KT_LATIN, 'e'), "\xC3\xA9");
    CheckText(K_DSTROKE, K(KT_LATIN, 'd'), "\xC3\xB0");
    CheckText(K_DSTROKE, K(KT_LATIN, 'D'), "\xC3\x90");

    /* This one isn't */
    CheckText(K_DOGONEK, K(KT_LATIN, 'x'), "kx");

    /* A newer kernel could have more of them */
    CheckText(K(KT_DEAD, 0xFF), K(KT_LATIN, 'd'), "d");
    SDL_Quit();
}
#else
static void accented_letters(void)
{
    SKIP("the headers of the kernel don't have these keys");
}

static void accented_unicode_letters(void)
{
    SKIP("the headers of the kernel don't have these keys");
}

static void dead_keys(void)
{
    SKIP("the headers of the kernel don't have these keys");
}
#endif

/* If the kernel already cached coordinates for an idle slot before SDL opened the device,
   a new touch at those exact coordinates suppresses the duplicate ABS events. SDL must
   populate idle slot coordinates on open so the first touch doesn't jump to 0. */
static void initial_slot_coordinates(void)
{
    float x = 0.0f, y = 0.0f;

    /* Multitouch: kernel already has (400, 650) cached in idle slot 0 and (720, 280) in slot 1. */
    screen.slots[0].x = 400;
    screen.slots[0].y = 650;
    screen.slots[1].x = 720;
    screen.slots[1].y = 280;
    Start(SDL_UDEV_DEVICE_TOUCHSCREEN);

    /* Touch at the exact cached coordinates: MoveContact suppresses duplicate ABS_MT_POSITION_X/Y. */
    AddContact(0, 1, 400, 650);
    EndPacket();
    SDL_PumpEvents();
    CHECK(HasRightFingers());
    (void)GetOnlyFinger(&x, &y);
    CHECK_INT(SDL_lroundf(x * MAX_POS), 400);
    CHECK_INT(SDL_lroundf(y * MAX_POS), 650);

    /* Second finger on slot 1 with only X changed; Y stays cached at 280. */
    AddContact(1, 2, 750, 280);
    EndPacket();
    SDL_PumpEvents();
    CHECK(HasRightFingers());

    RemoveContact(0);
    RemoveContact(1);
    EndPacket();
    SDL_PumpEvents();
    SDL_Quit();

    /* Single-touch: kernel already has (300, 700) cached in ABS_X/ABS_Y. */
    screen.single_touch = true;
    screen.x = 300;
    screen.y = 700;
    Start(SDL_UDEV_DEVICE_TOUCHSCREEN);

    PressScreen(300, 700);
    EndPacket();
    SDL_PumpEvents();
    (void)GetOnlyFinger(&x, &y);
    CHECK_INT(SDL_lroundf(x * MAX_POS), 300);
    CHECK_INT(SDL_lroundf(y * MAX_POS), 700);
    ReleaseScreen();
    EndPacket();
    SDL_PumpEvents();
    SDL_Quit();
}

static void touchpad_relative_and_scroll(void)
{
    unsigned long props[NBITS(INPUT_PROP_MAX)] = { 0 };
    unsigned long ev[NBITS(EV_MAX)] = { 0 };
    unsigned long absbits[NBITS(ABS_MAX)] = { 0 };
    unsigned long keybits[NBITS(KEY_MAX)] = { 0 };
    unsigned long relbits[NBITS(REL_MAX)] = { 0 };
    SDL_Window *window;
    SDL_Event event;
    int touch_count = 0;
    SDL_TouchID *touch_devices;
    int motion_count = 0;
    float total_xrel = 0.0f;
    float total_yrel = 0.0f;
    int finger_events = 0;
    int wheel_count = 0;
    float total_wheel_y = 0.0f;

    /* 1. Verify ELAN/I2C-style touchpad classification via INPUT_PROP_POINTER vs INPUT_PROP_DIRECT */
    ev[EV_ABS / BITS_PER_LONG] |= (1UL << (EV_ABS % BITS_PER_LONG));
    ev[EV_KEY / BITS_PER_LONG] |= (1UL << (EV_KEY % BITS_PER_LONG));
    absbits[ABS_X / BITS_PER_LONG] |= (1UL << (ABS_X % BITS_PER_LONG));
    absbits[ABS_Y / BITS_PER_LONG] |= (1UL << (ABS_Y % BITS_PER_LONG));
    keybits[BTN_TOUCH / BITS_PER_LONG] |= (1UL << (BTN_TOUCH % BITS_PER_LONG));

    props[INPUT_PROP_POINTER / BITS_PER_LONG] |= (1UL << (INPUT_PROP_POINTER % BITS_PER_LONG));
    {
        const int cls = SDL_EVDEV_GuessDeviceClass(BUS_I2C, 0x04f3, 0x3123, 1, props, ev, absbits, keybits, relbits);
        CHECK((cls & SDL_UDEV_DEVICE_TOUCHPAD) != 0);
        CHECK((cls & SDL_UDEV_DEVICE_TOUCHSCREEN) == 0);
    }

    SDL_zeroa(props);
    props[INPUT_PROP_DIRECT / BITS_PER_LONG] |= (1UL << (INPUT_PROP_DIRECT % BITS_PER_LONG));
    {
        const int cls = SDL_EVDEV_GuessDeviceClass(BUS_I2C, 0x04f3, 0x3124, 1, props, ev, absbits, keybits, relbits);
        CHECK((cls & SDL_UDEV_DEVICE_TOUCHSCREEN) != 0);
        CHECK((cls & SDL_UDEV_DEVICE_TOUCHPAD) == 0);
    }

    /* 2. Verify evdev touchpad emits relative mouse motion and two-finger scroll (libsdl-org/SDL#14361) */
    Start(SDL_UDEV_DEVICE_TOUCHPAD);
    window = SDL_CreateWindow("touchpad", 640, 480, 0);
    REQUIRE(window != NULL);
    SDL_SetMouseFocus(window);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    touch_devices = SDL_GetTouchDevices(&touch_count);
    CHECK_INT(touch_count, 0);
    SDL_free(touch_devices);

    /* Single finger touch-down should not jump cursor */
    AddContact(0, 1, 200, 200);
    EndPacket();
    SDL_PumpEvents();
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            ++motion_count;
        } else if (event.type >= SDL_EVENT_FINGER_DOWN && event.type <= SDL_EVENT_FINGER_CANCELED) {
            ++finger_events;
        }
    }
    CHECK_INT(motion_count, 0);
    CHECK_INT(finger_events, 0);

    /* Single finger slide emits relative motion */
    MoveContact(0, 300, 250);
    EndPacket();
    SDL_PumpEvents();
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            ++motion_count;
            total_xrel += event.motion.xrel;
            total_yrel += event.motion.yrel;
        } else if (event.type >= SDL_EVENT_FINGER_DOWN && event.type <= SDL_EVENT_FINGER_CANCELED) {
            ++finger_events;
        }
    }
    CHECK(motion_count >= 1);
    CHECK(total_xrel > 0.0f);
    CHECK(total_yrel > 0.0f);
    CHECK_INT(finger_events, 0);

    /* Adding a second finger switches to 2-finger mode without a pointer jump */
    motion_count = 0;
    AddContact(1, 2, 600, 600);
    EndPacket();
    SDL_PumpEvents();
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            ++motion_count;
        }
    }
    CHECK_INT(motion_count, 0);

    /* Two-finger upward swipe produces mouse wheel scroll */
    MoveContact(0, 300, 150);
    MoveContact(1, 600, 500);
    EndPacket();
    SDL_PumpEvents();
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_WHEEL) {
            ++wheel_count;
            total_wheel_y += event.wheel.y;
        } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
            ++motion_count;
        }
    }
    CHECK(wheel_count >= 1);
    CHECK(total_wheel_y > 0.0f);
    CHECK_INT(motion_count, 0);

    RemoveContact(0);
    RemoveContact(1);
    EndPacket();
    SDL_PumpEvents();

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "accented_letters", accented_letters },
    { "accented_unicode_letters", accented_unicode_letters },
    { "dead_keys", dead_keys },
    { "initial_slot_coordinates", initial_slot_coordinates },
    { "lift_during_overflow", lift_during_overflow },
    { "long_device_name", long_device_name },
    { "replace_contact", replace_contact },
    { "replace_contact_during_overflow", replace_contact_during_overflow },
    { "single_touch", single_touch },
    { "sync_after_overflow", sync_after_overflow },
    { "sync_single_touch_after_overflow", sync_single_touch_after_overflow },
    { "touchpad_relative_and_scroll", touchpad_relative_and_scroll },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
