/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The joystick functions with the Linux backend, which gets fake evdev and joydev nodes */
#include "SDL_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/joystick.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef HAVE_INOTIFY
#include <sys/inotify.h>
#endif

#include "core/linux/SDL_evdev.h"
#include "core/linux/SDL_evdev_capabilities.h"
#include "core/linux/SDL_udev.h"

#ifndef input_event_sec
#define input_event_sec  time.tv_sec
#define input_event_usec time.tv_usec
#endif

#define MAX_DEVICES 2
#define FIRST_FD    1000

typedef struct FakeDevice
{
    const char *path; /* NULL if there is none */
    const char *name;
    const char *uniq;
    const char *driver; /* NULL if udev doesn't know the device */
    int device_class; /* 0 for a joydev node */
    Uint16 vendor;
    Uint16 product;

    /* Which inputs there are, and their state */
    bool has_key[KEY_CNT];
    bool key_down[KEY_CNT];
    bool has_abs[ABS_CNT];
    struct input_absinfo abs[ABS_CNT];
    bool has_ball;

    /* The same for a joydev node */
    int num_buttons;
    Uint16 button_map[KEY_MAX - BTN_MISC + 1];
    int num_axes;
    Uint8 axis_map[ABS_CNT];

    /* What can be read */
    Uint8 queue[4096];
    size_t queue_size;
    bool unplugged;

    bool fail_open_input;
    int num_open;
} FakeDevice;

static FakeDevice fake_devices[MAX_DEVICES];
static int num_foreign_closes;

static int FakeOpen(const char *path)
{
    int i;

    for (i = 0; i < MAX_DEVICES; ++i) {
        if (fake_devices[i].path && strcmp(fake_devices[i].path, path) == 0) {
            ++fake_devices[i].num_open;
            return FIRST_FD + i;
        }
    }
    errno = ENOENT;
    return -1;
}

static int FakeOpenInput(const char *path)
{
    int i;

    for (i = 0; i < MAX_DEVICES; ++i) {
        if (fake_devices[i].fail_open_input && strcmp(fake_devices[i].path, path) == 0) {
            errno = EMFILE;
            return -1;
        }
    }
    return FakeOpen(path);
}

static int FakeClose(int fd)
{
    if (fd < FIRST_FD || fd >= FIRST_FD + MAX_DEVICES) {
        ++num_foreign_closes;
        return 0;
    }
    --fake_devices[fd - FIRST_FD].num_open;
    return 0;
}

static int FakeStat(int fd, struct stat *sb)
{
    memset(sb, 0, sizeof(*sb));
    sb->st_mode = S_IFCHR | 0660;
    sb->st_rdev = (dev_t)(fd - FIRST_FD + 1);
    return 0;
}

static int FakeStatPath(const char *path, struct stat *sb)
{
    int i;

    for (i = 0; i < MAX_DEVICES; ++i) {
        if (fake_devices[i].path && strcmp(fake_devices[i].path, path) == 0) {
            return FakeStat(FIRST_FD + i, sb);
        }
    }
    errno = ENOENT;
    return -1;
}

static ssize_t FakeRead(int fd, void *buf, size_t size)
{
    FakeDevice *device = &fake_devices[fd - FIRST_FD];

    if (device->queue_size == 0) {
        errno = device->unplugged ? ENODEV : EAGAIN;
        return -1;
    }
    size = SDL_min(size, device->queue_size);
    memcpy(buf, device->queue, size);
    device->queue_size -= size;
    memmove(device->queue, device->queue + size, device->queue_size);
    return (ssize_t)size;
}

/* Copies no more than what fits, the kernel doesn't terminate a string that is too long either */
static int CopyOut(void *data, size_t size, const void *src, size_t src_size)
{
    size = SDL_min(size, src_size);
    memcpy(data, src, size);
    return (int)size;
}

static int CopyOutBits(void *data, size_t size, const bool *bits, int num_bits)
{
    unsigned long longs[KEY_CNT / BITS_PER_LONG + 1];
    int i;

    memset(longs, 0, sizeof(longs));
    for (i = 0; i < num_bits; ++i) {
        if (bits[i]) {
            longs[i / BITS_PER_LONG] |= 1ul << (i % BITS_PER_LONG);
        }
    }
    return CopyOut(data, size, longs, (num_bits + BITS_PER_LONG - 1) / BITS_PER_LONG * sizeof(*longs));
}

static int FakeIoctl(int fd, unsigned long request, ...)
{
    FakeDevice *device = &fake_devices[fd - FIRST_FD];
    const size_t size = _IOC_SIZE(request);
    bool rel[REL_CNT];
    va_list ap;
    void *data;

    va_start(ap, request);
    data = va_arg(ap, void *);
    va_end(ap);

    if (device->device_class == 0) {
        if (request == JSIOCGNAME(size)) {
            return CopyOut(data, size, device->name, strlen(device->name) + 1);
        } else if (request == JSIOCGBUTTONS) {
            *(Uint8 *)data = (Uint8)device->num_buttons;
            return 0;
        } else if (request == JSIOCGAXES) {
            *(Uint8 *)data = (Uint8)device->num_axes;
            return 0;
        } else if (request == JSIOCGBTNMAP) {
            return CopyOut(data, size, device->button_map, sizeof(device->button_map));
        } else if (request == JSIOCGAXMAP) {
            return CopyOut(data, size, device->axis_map, sizeof(device->axis_map));
        }
    } else {
        if (request == EVIOCGID) {
            struct input_id *id = (struct input_id *)data;
            id->bustype = BUS_USB;
            id->vendor = device->vendor;
            id->product = device->product;
            id->version = 0x0100;
            return 0;
        } else if (request == EVIOCGNAME(size)) {
            return CopyOut(data, size, device->name, strlen(device->name) + 1);
        } else if (request == EVIOCGUNIQ(size)) {
            if (!device->uniq) {
                errno = ENOENT;
                return -1;
            }
            return CopyOut(data, size, device->uniq, strlen(device->uniq) + 1);
        } else if (request == EVIOCGBIT(EV_KEY, size)) {
            return CopyOutBits(data, size, device->has_key, KEY_CNT);
        } else if (request == EVIOCGBIT(EV_ABS, size)) {
            return CopyOutBits(data, size, device->has_abs, ABS_CNT);
        } else if (request == EVIOCGBIT(EV_REL, size)) {
            memset(rel, 0, sizeof(rel));
            rel[REL_X] = rel[REL_Y] = device->has_ball;
            return CopyOutBits(data, size, rel, REL_CNT);
        } else if (request == EVIOCGBIT(EV_FF, size)) {
            memset(data, 0, size);
            return (int)size;
        } else if (request == EVIOCGKEY(size)) {
            return CopyOutBits(data, size, device->key_down, KEY_CNT);
        } else if (request >= EVIOCGABS(0) && request <= EVIOCGABS(ABS_MAX)) {
            *(struct input_absinfo *)data = device->abs[request - EVIOCGABS(0)];
            return 0;
        }
    }
    errno = EINVAL;
    return -1;
}

static int FakeGuessDeviceClass(int fd)
{
    return fake_devices[fd - FIRST_FD].device_class;
}

static int NotAvailable(void)
{
    errno = ENOENT;
    return -1;
}

static int FakeScandir(const char *path, struct dirent ***entries, int (*filter)(const struct dirent *entry), int (*compare)(const struct dirent **a, const struct dirent **b))
{
    return NotAvailable();
}

#ifdef SDL_USE_LIBUDEV
static bool FakeGetProductInfo(const char *path, struct input_id *id, int *device_class, char **driver)
{
    int i;

    for (i = 0; i < MAX_DEVICES; ++i) {
        const FakeDevice *device = &fake_devices[i];

        if (device->driver && strcmp(device->path, path) == 0) {
            id->vendor = device->vendor;
            id->product = device->product;
            *device_class = device->device_class;
            if (driver) {
                *driver = SDL_strdup(device->driver);
            }
            return true;
        }
    }
    return false;
}
#endif

#undef open
#undef close
#undef fstat
#undef stat
#undef read
#undef ioctl
#undef scandir
#undef inotify_init
#undef inotify_init1
#define open(path, flags, mode)              FakeOpen(path)
#define close(fd)                            FakeClose(fd)
#define fstat(fd, sb)                        FakeStat(fd, sb)
#define stat(path, sb)                       FakeStatPath(path, sb)
#define read(fd, buf, size)                  FakeRead(fd, buf, size)
#define ioctl                                FakeIoctl
#define scandir                              FakeScandir
#define inotify_init()                       NotAvailable()
#define inotify_init1(flags)                 NotAvailable()
#define SDL_EVDEV_OpenInput(path, mode)      FakeOpenInput(path)
#define SDL_EVDEV_GuessDeviceClassFromFD(fd) FakeGuessDeviceClass(fd)

#ifdef SDL_USE_LIBUDEV
#define SDL_UDEV_Init()                           false
#define SDL_UDEV_Quit()
#define SDL_UDEV_GetProductInfo                   FakeGetProductInfo
#define SDL_UDEV_GetProductSerial(path)           NULL
#define SDL_UDEV_GetJoystickType(path, type, sig) false
#endif

#include "joystick/linux/SDL_sysjoystick.c"

#ifdef SDL_USE_LIBUDEV
#undef SDL_UDEV_GetJoystickType
#endif

#undef open
#undef close
#undef fstat
#undef stat
#undef read
#undef ioctl
#undef scandir
#undef inotify_init
#undef inotify_init1

#include "objecttable.h"
#include "regression.h"
#include "../../testautomation_memory.h"

static SDL_JoystickID joystick_id;

static FakeDevice *PlugDevice(int i, int device_class, const char *name)
{
    static const char *paths[MAX_DEVICES] = { "/dev/input/event901", "/dev/input/event902" };
    FakeDevice *device = &fake_devices[i];

    memset(device, 0, sizeof(*device));
    device->path = paths[i];
    device->name = name;
    device->device_class = device_class;
    device->vendor = 0x1209;
    device->product = 0x0001;
    return device;
}

static void AddAxis(FakeDevice *device, int code, int minimum, int maximum, int value)
{
    device->has_abs[code] = true;
    device->abs[code].minimum = minimum;
    device->abs[code].maximum = maximum;
    device->abs[code].value = value;
}

static FakeDevice *PlugGamepad(void)
{
    FakeDevice *device = PlugDevice(0, SDL_UDEV_DEVICE_JOYSTICK, "Pad");
    int i;

    for (i = BTN_GAMEPAD; i <= BTN_THUMBR; ++i) {
        device->has_key[i] = true;
    }
    AddAxis(device, ABS_X, -32768, 32767, 0);
    AddAxis(device, ABS_Y, -32768, 32767, 0);
    AddAxis(device, ABS_HAT0X, -1, 1, 0);
    AddAxis(device, ABS_HAT0Y, -1, 1, 0);
    return device;
}

static FakeDevice *PlugClassicJoystick(void)
{
    FakeDevice *device = PlugDevice(0, 0, "Classic stick");

    device->num_buttons = 2;
    device->button_map[0] = BTN_TRIGGER;
    device->button_map[1] = BTN_THUMB;
    device->num_axes = 4;
    device->axis_map[0] = ABS_X;
    device->axis_map[1] = ABS_Y;
    device->axis_map[2] = ABS_HAT0X;
    device->axis_map[3] = ABS_HAT0Y;
    return device;
}

static void InitJoysticks(void)
{
    SDL_JoystickID *joysticks;
    int count = 0;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_DEVICE, "/dev/input/event901:/dev/input/event902");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_GAMEPAD));

    joysticks = SDL_GetJoysticks(&count);
    REQUIRE(joysticks != NULL && count == 1);
    joystick_id = joysticks[0];
    SDL_free(joysticks);
}

static void QuitJoysticks(void)
{
    int i;

    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    for (i = 0; i < MAX_DEVICES; ++i) {
        CHECK_INT(fake_devices[i].num_open, 0);
    }
    CHECK_INT(num_foreign_closes, 0);
}

static SDL_Joystick *OpenJoystick(void)
{
    SDL_Joystick *joystick;

    InitJoysticks();
    joystick = SDL_OpenJoystick(joystick_id);
    REQUIRE(joystick != NULL);
    SDL_UpdateJoysticks();
    return joystick;
}

static void CloseJoystick(SDL_Joystick *joystick)
{
    SDL_CloseJoystick(joystick);
    QuitJoysticks();
}

static void QueueData(FakeDevice *device, const void *data, size_t size)
{
    REQUIRE(device->queue_size + size <= sizeof(device->queue));
    memcpy(device->queue + device->queue_size, data, size);
    device->queue_size += size;
}

static void QueueEvent(FakeDevice *device, int type, int code, int value)
{
    struct input_event event;
    struct timespec now;

    REQUIRE(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    memset(&event, 0, sizeof(event));
    event.input_event_sec = now.tv_sec;
    event.input_event_usec = now.tv_nsec / 1000;
    event.type = (Uint16)type;
    event.code = (Uint16)code;
    event.value = value;
    QueueData(device, &event, sizeof(event));
}

static void QueueClassicEvent(FakeDevice *device, int type, int number, int value)
{
    struct js_event event;

    memset(&event, 0, sizeof(event));
    event.type = (Uint8)type;
    event.number = (Uint8)number;
    event.value = (Sint16)value;
    QueueData(device, &event, sizeof(event));
}

static void SendEvent(FakeDevice *device, int type, int code, int value)
{
    QueueEvent(device, type, code, value);
    QueueEvent(device, EV_SYN, SYN_REPORT, 0);
    SDL_UpdateJoysticks();
}

/* The index of the only button that is pressed, or -1 */
static int PressedButton(SDL_Joystick *joystick)
{
    int i, pressed = -1;

    for (i = 0; i < SDL_GetNumJoystickButtons(joystick); ++i) {
        if (SDL_GetJoystickButton(joystick, i)) {
            CHECK_INT(pressed, -1);
            pressed = i;
        }
    }
    return pressed;
}

static void mapping_check_without_device(void)
{
    FakeDevice *device = PlugGamepad();
    SDL_Joystick *joystick;

    device->fail_open_input = true;
    InitJoysticks();
    CHECK(!SDL_IsGamepad(joystick_id));
    CHECK(SDL_OpenJoystick(joystick_id) == NULL);
    CHECK_INT(device->num_open, 0);
    CHECK_INT(num_foreign_closes, 0);

    device->fail_open_input = false;
    joystick = SDL_OpenJoystick(joystick_id);
    CHECK(joystick != NULL);
    CloseJoystick(joystick);
}

static void mapping_check_out_of_memory(void)
{
    FakeDevice *device = PlugGamepad();
    SDL_GamepadMapping mapping;
    bool result = false;
    bool failed = true;
    int i;

    InitJoysticks();
    for (i = 0; failed; ++i) {
        /* The result of the check is kept */
        SDL_free(SDL_joylist->mapping);
        SDL_joylist->mapping = NULL;
        SDL_joylist->checked_mapping = false;

        SDL_zero(mapping);
        FailAllocation(i);
        result = SDL_PrivateJoystickGetAutoGamepadMapping(joystick_id, &mapping);
        failed = RestoreAllocations();
        CHECK_INT(device->num_open, 0);
        CHECK_INT(num_foreign_closes, 0);
    }
    CHECK(i > 3);
    CHECK(result);
    CHECK_INT(mapping.a.kind, EMappingKind_Button);
    QuitJoysticks();
}

static void *CheckMapping(void)
{
    static SDL_GamepadMapping mapping;

    SDL_free(SDL_joylist->mapping);
    SDL_joylist->mapping = NULL;
    SDL_joylist->checked_mapping = false;
    return SDL_PrivateJoystickGetAutoGamepadMapping(joystick_id, &mapping) ? &mapping : NULL;
}

/* This opens the device with a temporary joystick, see ../objects */
static void mapping_check_with_full_object_table(void)
{
    FakeDevice *device = PlugGamepad();

    InitJoysticks();

    FillObjectTable(0);
    CheckCreateFails(CheckMapping);
    CHECK_INT(device->num_open, 0);
    CHECK(!SDL_joylist->checked_mapping);
    EmptyObjectTable();

    CHECK(CheckMapping() != NULL);
    CHECK(SDL_joylist->checked_mapping);
    QuitJoysticks();
}

static void last_button_and_axis(void)
{
    FakeDevice *device = PlugDevice(0, SDL_UDEV_DEVICE_JOYSTICK, "Button box");
    SDL_Joystick *joystick;
    int i;

    /* The codes that the kernel uses for 80 buttons */
    for (i = 0; i < 16; ++i) {
        device->has_key[BTN_JOYSTICK + i] = true;
    }
    for (i = BTN_TRIGGER_HAPPY; i <= KEY_MAX; ++i) {
        device->has_key[i] = true;
    }
    AddAxis(device, ABS_X, -32768, 32767, 0);
    AddAxis(device, ABS_MAX, -32768, 32767, 0);

    joystick = OpenJoystick();
    CHECK_INT(SDL_GetNumJoystickButtons(joystick), 80);
    CHECK_INT(SDL_GetNumJoystickAxes(joystick), 2);

    SendEvent(device, EV_KEY, KEY_MAX - 1, 1);
    CHECK_INT(PressedButton(joystick), 78);
    SendEvent(device, EV_KEY, KEY_MAX - 1, 0);
    SendEvent(device, EV_KEY, KEY_MAX, 1);
    CHECK_INT(PressedButton(joystick), 79);
    SendEvent(device, EV_KEY, KEY_MAX, 0);
    CHECK_INT(PressedButton(joystick), -1);

    SendEvent(device, EV_ABS, ABS_MAX, 20000);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 0), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 1), 20000);

    /* The state is read again after events were lost */
    device->key_down[KEY_MAX] = true;
    device->abs[ABS_MAX].value = -20000;
    SendEvent(device, EV_SYN, SYN_DROPPED, 0);
    CHECK_INT(PressedButton(joystick), 79);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 1), -20000);
    CloseJoystick(joystick);
}

static void last_button_and_axis_classic(void)
{
    FakeDevice *device = PlugClassicJoystick();
    SDL_Joystick *joystick;

    device->button_map[2] = KEY_MAX;
    device->num_buttons = 3;
    device->axis_map[4] = ABS_MAX;
    device->num_axes = 5;

    joystick = OpenJoystick();
    CHECK_INT(SDL_GetNumJoystickButtons(joystick), 3);
    CHECK_INT(SDL_GetNumJoystickAxes(joystick), 3);

    QueueClassicEvent(device, JS_EVENT_BUTTON, 2, 1);
    SDL_UpdateJoysticks();
    CHECK_INT(PressedButton(joystick), 2);

    QueueClassicEvent(device, JS_EVENT_AXIS, 0, 0);
    QueueClassicEvent(device, JS_EVENT_AXIS, 4, 0);
    QueueClassicEvent(device, JS_EVENT_AXIS, 4, 20000);
    SDL_UpdateJoysticks();
    CHECK_INT(SDL_GetJoystickAxis(joystick, 0), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 2), 20000);
    CloseJoystick(joystick);
}

/* Reports a time of the sensors, which is a 32-bit counter of microseconds, and returns the time that SDL makes of it */
static Uint64 SendSensorTime(FakeDevice *sensors, Uint32 time)
{
    Uint64 result = 0;
    SDL_Event event;

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    QueueEvent(sensors, EV_MSC, MSC_TIMESTAMP, (int)time);
    SendEvent(sensors, EV_ABS, ABS_X, 100);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE) {
            result = event.gsensor.sensor_timestamp;
        }
    }
    CHECK(result != 0);
    return result;
}

static void sensor_timestamp_wrap(void)
{
    static const Uint32 times[] = {
        1000, 5000, 0x7fffff00, 0x7fffffff, 0x80000000, 0x80000100, 0xffffff00, 0xffffffff, 0, 0x100, 0x7fffff00, 0x80000100
    };
    FakeDevice *gamepad = PlugGamepad();
    FakeDevice *sensors = PlugDevice(1, SDL_UDEV_DEVICE_ACCELEROMETER, "Pad motion sensors");
    SDL_Joystick *joystick;
    Uint64 expected = 0;
    Uint32 last_time = 0;
    int i;

    gamepad->uniq = sensors->uniq = "00:11:22:33:44:55";
    for (i = ABS_X; i <= ABS_RZ; ++i) {
        AddAxis(sensors, i, -32768, 32767, 0);
        sensors->abs[i].resolution = 8192;
    }

    joystick = OpenJoystick();
    REQUIRE(SDL_SetJoystickSensorEnabled(joystick, SDL_SENSOR_ACCEL, true));
    for (i = 0; i < SDL_arraysize(times); ++i) {
        expected += (Uint32)(times[i] - last_time);
        last_time = times[i];
        CHECK_INT(SendSensorTime(sensors, times[i]), SDL_US_TO_NS(expected));
    }
    CloseJoystick(joystick);
}

/* Opens the gamepad and checks which sensors it has, and the values of those for the raw values 100 to 600 */
static void CheckSensors(bool has_accelerometer, bool has_gyro)
{
    static const SDL_SensorType types[2] = { SDL_SENSOR_ACCEL, SDL_SENSOR_GYRO };
    const bool expected[2] = { has_accelerometer, has_gyro };
    FakeDevice *sensors = &fake_devices[1];
    SDL_Gamepad *gamepad;
    int i, j;

    InitJoysticks();
    gamepad = SDL_OpenGamepad(joystick_id);
    REQUIRE(gamepad != NULL);
    for (i = 0; i < 2; ++i) {
        CHECK_INT(SDL_GamepadHasSensor(gamepad, types[i]), expected[i]);
        CHECK_INT(SDL_SetGamepadSensorEnabled(gamepad, types[i], true), expected[i]);
    }
    for (i = 0; i < 6; ++i) {
        QueueEvent(sensors, EV_ABS, ABS_X + i, 100 * (i + 1));
    }
    SendEvent(sensors, EV_MSC, MSC_TIMESTAMP, 1000);
    for (i = 0; i < 2; ++i) {
        const float unit = (types[i] == SDL_SENSOR_ACCEL) ? SDL_STANDARD_GRAVITY : (SDL_PI_F / 180.0f);
        float data[3] = { 0.0f, 0.0f, 0.0f };

        CHECK_INT(SDL_GetGamepadSensorData(gamepad, types[i], data, 3), expected[i]);
        for (j = 0; j < 3; ++j) {
            CHECK(!SDL_isinff(data[j]) && !SDL_isnanf(data[j]));
            if (expected[i]) {
                const float value = 100.0f * (i * 3 + j + 1) / sensors->abs[ABS_X + i * 3 + j].resolution * unit;
                CHECK(SDL_fabsf(data[j] - value) < 0.0001f);
            }
        }
    }
    SDL_CloseGamepad(gamepad);
    QuitJoysticks();
}

/* A resolution of 0 means that it isn't known what the values stand for */
static void sensor_without_resolution(void)
{
    FakeDevice *gamepad = PlugGamepad();
    FakeDevice *sensors = PlugDevice(1, SDL_UDEV_DEVICE_ACCELEROMETER, "Pad motion sensors");
    int i;

    gamepad->uniq = sensors->uniq = "00:11:22:33:44:55";
    for (i = ABS_X; i <= ABS_RZ; ++i) {
        AddAxis(sensors, i, -32768, 32767, 0);
        sensors->abs[i].resolution = (i < ABS_RX) ? 8192 : 1024;
    }
    CheckSensors(true, true);

    sensors->abs[ABS_Z].resolution = 0;
    CheckSensors(false, true);

    sensors->abs[ABS_RX].resolution = 0;
    CheckSensors(false, false);

    sensors->abs[ABS_Z].resolution = 8192;
    CheckSensors(true, false);
}

/* The kernel cuts off a name that doesn't fit, without a terminator */
static void CheckLongName(FakeDevice *device)
{
    char name[300];
    SDL_Joystick *joystick;

    SDL_memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    device->name = name;

    joystick = OpenJoystick();
    CHECK_INT(SDL_strlen(SDL_GetJoystickName(joystick)), 127);
    CHECK(SDL_strncmp(SDL_GetJoystickName(joystick), name, 127) == 0);
    CloseJoystick(joystick);

    name[127] = '\0';
    joystick = OpenJoystick();
    CHECK(SDL_strcmp(SDL_GetJoystickName(joystick), name) == 0);
    CloseJoystick(joystick);

    device->name = "Short name";
    joystick = OpenJoystick();
    CHECK(SDL_strcmp(SDL_GetJoystickName(joystick), device->name) == 0);
    CloseJoystick(joystick);
}

static void long_name(void)
{
    CheckLongName(PlugGamepad());
}

static void long_name_classic(void)
{
    CheckLongName(PlugClassicJoystick());
}

static void long_steam_name(void)
{
    FakeDevice *device = PlugGamepad();
    char name[300];

    /* The name is searched for the number of the virtual gamepad */
    device->vendor = USB_VENDOR_VALVE;
    device->product = USB_PRODUCT_STEAM_VIRTUAL_GAMEPAD;
    SDL_setenv_unsafe("SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD", "1", 1);
    SDL_memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    device->name = name;
    InitJoysticks();
    CHECK_INT(SDL_joylist->steam_virtual_gamepad_slot, -1);
    QuitJoysticks();

    device->name = "Microsoft X-Box 360 pad 2";
    InitJoysticks();
    CHECK_INT(SDL_joylist->steam_virtual_gamepad_slot, 2);
    QuitJoysticks();
}

/* The position that SDL reports for a value of the first axis */
static int AxisPosition(SDL_Joystick *joystick, FakeDevice *device, int value)
{
    SendEvent(device, EV_ABS, ABS_X, value);
    return SDL_GetJoystickAxis(joystick, 0);
}

static SDL_Joystick *OpenAxis(FakeDevice *device, int minimum, int maximum, int flat)
{
    SDL_Joystick *joystick;

    /* It starts at the minimum. SDL reports it only after a movement. */
    AddAxis(device, ABS_X, minimum, maximum, minimum);
    device->abs[ABS_X].flat = flat;
    joystick = OpenJoystick();
    AxisPosition(joystick, device, maximum);
    return joystick;
}

static void axis_range(void)
{
    static const struct
    {
        int minimum;
        int maximum;
    } ranges[] = {
        { SDL_MIN_SINT32, SDL_MAX_SINT32 },
        { -SDL_MAX_SINT32, SDL_MAX_SINT32 },
        { -0x60000000, 0x60000000 },
        { -0x40000000, 0x3fffffff },
        { 0, SDL_MAX_SINT32 },
        { SDL_MAX_SINT32 - 256, SDL_MAX_SINT32 },
        { SDL_MIN_SINT32, SDL_MIN_SINT32 + 256 },
        { 0, 1023 },
        { -32768, 32767 }
    };
    FakeDevice *device = PlugGamepad();
    int i;

    for (i = 0; i < SDL_arraysize(ranges); ++i) {
        const int minimum = ranges[i].minimum;
        const int maximum = ranges[i].maximum;
        const Sint64 range = (Sint64)maximum - minimum;
        SDL_Joystick *joystick = OpenAxis(device, minimum, maximum, 0);

        CHECK_INT(AxisPosition(joystick, device, minimum), -32768);
        CHECK(SDL_abs(AxisPosition(joystick, device, (int)(minimum + range / 4)) + 16384) <= 64);
        CHECK(SDL_abs(AxisPosition(joystick, device, (int)(minimum + range / 2))) <= 128);
        CHECK(SDL_abs(AxisPosition(joystick, device, (int)(minimum + range / 4 * 3)) - 16384) <= 256);
        CHECK_INT(AxisPosition(joystick, device, maximum), 32767);
        CloseJoystick(joystick);
    }
}

static void axis_value_out_of_range(void)
{
    FakeDevice *device = PlugGamepad();
    SDL_Joystick *joystick = OpenAxis(device, 0, 1, 0);

    CHECK_INT(AxisPosition(joystick, device, 0), -32768);
    CHECK_INT(AxisPosition(joystick, device, 100000), 32767);
    CHECK_INT(AxisPosition(joystick, device, -100000), -32768);
    CHECK_INT(AxisPosition(joystick, device, SDL_MAX_SINT32), 32767);
    CHECK_INT(AxisPosition(joystick, device, SDL_MIN_SINT32), -32768);
    CloseJoystick(joystick);
}

static void axis_range_with_deadzone(void)
{
    static const struct
    {
        int minimum;
        int maximum;
        int flat;
    } ranges[] = {
        { SDL_MIN_SINT32, SDL_MAX_SINT32, 0x10000000 },
        { -0x60000000, 0x60000000, 0x0c000000 },
        { -0x20000000, 0x1fffffff, 0x04000000 },
        { 0, SDL_MAX_SINT32, 0x08000000 },
        { SDL_MAX_SINT32 - 4096, SDL_MAX_SINT32, 256 },
        { 0, 4096, 256 },
        { -32768, 32767, 4096 }
    };
    FakeDevice *device = PlugGamepad();
    int i;

    SDL_SetHint(SDL_HINT_JOYSTICK_LINUX_DEADZONES, "1");
    for (i = 0; i < SDL_arraysize(ranges); ++i) {
        const int minimum = ranges[i].minimum;
        const int maximum = ranges[i].maximum;
        const int flat = ranges[i].flat;
        const Sint64 range = (Sint64)maximum - minimum;
        const int center = (int)(minimum + range / 2);
        SDL_Joystick *joystick = OpenAxis(device, minimum, maximum, flat);

        /* A 16th of the range on both sides of the center is ignored, and a 16th at both ends too */
        CHECK_INT(AxisPosition(joystick, device, minimum), -32768);
        CHECK_INT(AxisPosition(joystick, device, center), 0);
        CHECK_INT(AxisPosition(joystick, device, center - flat + 1), 0);
        CHECK_INT(AxisPosition(joystick, device, center + flat - 1), 0);
        CHECK_INT(AxisPosition(joystick, device, maximum), 32767);
        CHECK(SDL_abs(AxisPosition(joystick, device, (int)(center + range * 7 / 32)) - 13653) <= 32);
        CHECK(SDL_abs(AxisPosition(joystick, device, (int)(center - range * 7 / 32)) + 13653) <= 32);

        /* A device can send any value */
        CHECK_INT(AxisPosition(joystick, device, SDL_MAX_SINT32), 32767);
        CHECK_INT(AxisPosition(joystick, device, SDL_MIN_SINT32), -32768);
        CloseJoystick(joystick);
    }
}

/* The ignored parts are the whole range, so there is nothing between the center and both ends */
static void axis_with_only_deadzone(void)
{
    FakeDevice *device = PlugGamepad();
    SDL_Joystick *joystick;

    SDL_SetHint(SDL_HINT_JOYSTICK_LINUX_DEADZONES, "1");
    joystick = OpenAxis(device, 0, 1024, 256);
    CHECK_INT(AxisPosition(joystick, device, 0), -32768);
    CHECK_INT(AxisPosition(joystick, device, 512), 0);
    CHECK_INT(AxisPosition(joystick, device, 1024), 32767);
    CloseJoystick(joystick);
}

static void axis_with_large_deadzone(void)
{
    /* The range is 65536, so the ignored parts meet at 16384. The first one is a bit smaller and nearly as steep. */
    static const int flats[] = { 16380, 16385, 17000, 20000, 30000, 32767 };
    FakeDevice *device = PlugGamepad();
    SDL_Joystick *joystick;
    int i;

    SDL_SetHint(SDL_HINT_JOYSTICK_LINUX_DEADZONES, "1");
    for (i = 0; i < SDL_arraysize(flats); ++i) {
        const int flat = flats[i];

        joystick = OpenAxis(device, -32768, 32768, flat);
        CHECK_INT(AxisPosition(joystick, device, -32768), -32768);
        CHECK_INT(AxisPosition(joystick, device, -flat), 0);
        CHECK_INT(AxisPosition(joystick, device, -1), 0);
        CHECK_INT(AxisPosition(joystick, device, 0), 0);
        CHECK_INT(AxisPosition(joystick, device, flat), 0);
        CHECK_INT(AxisPosition(joystick, device, 32768), 32767);
        CHECK(AxisPosition(joystick, device, -flat - 1) < 0);
        CHECK(AxisPosition(joystick, device, flat + 1) > 0);
        CloseJoystick(joystick);
    }

    /* The end of the range isn't outside of the dead zone any more */
    for (i = 32768; i <= 65536; i += 16384) {
        joystick = OpenAxis(device, -32768, 32768, i);
        CHECK_INT(AxisPosition(joystick, device, -32768), 0);
        CHECK_INT(AxisPosition(joystick, device, 0), 0);
        CHECK_INT(AxisPosition(joystick, device, 32768), 0);
        CloseJoystick(joystick);
    }

    /* The minimum is always the negative side, also if it's the larger value */
    joystick = OpenAxis(device, 1000, -1000, 100);
    CHECK(AxisPosition(joystick, device, 1000) < 0);
    CHECK_INT(AxisPosition(joystick, device, 0), 0);
    CHECK(AxisPosition(joystick, device, -1000) > 0);
    CloseJoystick(joystick);
}

static void classic_initial_state(void)
{
    FakeDevice *device = PlugClassicJoystick();
    SDL_Joystick *joystick;

    /* joydev starts with events that tell the current state */
    QueueClassicEvent(device, JS_EVENT_BUTTON | JS_EVENT_INIT, 0, 0);
    QueueClassicEvent(device, JS_EVENT_BUTTON | JS_EVENT_INIT, 1, 1);
    QueueClassicEvent(device, JS_EVENT_AXIS | JS_EVENT_INIT, 0, -1000);
    QueueClassicEvent(device, JS_EVENT_AXIS | JS_EVENT_INIT, 1, 32767);
    QueueClassicEvent(device, JS_EVENT_AXIS | JS_EVENT_INIT, 2, -32767);
    QueueClassicEvent(device, JS_EVENT_AXIS | JS_EVENT_INIT, 3, 0);
    joystick = OpenJoystick();
    CHECK(!SDL_GetJoystickButton(joystick, 0));
    CHECK(SDL_GetJoystickButton(joystick, 1));
    CHECK_INT(SDL_GetJoystickAxis(joystick, 0), -1000);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 1), 32767);
    CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_LEFT);

    QueueClassicEvent(device, JS_EVENT_BUTTON, 0, 1);
    QueueClassicEvent(device, JS_EVENT_BUTTON, 1, 0);
    QueueClassicEvent(device, JS_EVENT_AXIS, 0, 20000);
    QueueClassicEvent(device, JS_EVENT_AXIS, 2, 0);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickButton(joystick, 0));
    CHECK(!SDL_GetJoystickButton(joystick, 1));
    CHECK_INT(SDL_GetJoystickAxis(joystick, 0), 20000);
    CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
    CloseJoystick(joystick);
}

/* Makes SDL check whether the device is a gamepad while the joystick is open */
static SDL_Joystick *OpenAndCheckMapping(void)
{
    SDL_Joystick *joystick;
    char mapping[128], guid[33];

    /* The device isn't checked when it's connected if there is a mapping for it */
    InitJoysticks();
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(joystick_id), guid, sizeof(guid));
    SDL_snprintf(mapping, sizeof(mapping), "%s,Pad,a:b0,b:b1,", guid);
    QuitJoysticks();
    SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG, mapping);
    joystick = OpenJoystick();
    CHECK(!SDL_joylist->checked_mapping);

    SDL_ResetHint(SDL_HINT_GAMECONTROLLERCONFIG);
    CHECK(SDL_ReloadGamepadMappings());
    CHECK(SDL_IsGamepad(joystick_id));
    CHECK(SDL_joylist->checked_mapping);
    return joystick;
}

static void unplug_after_mapping_check(void)
{
    FakeDevice *device = PlugGamepad();
    SDL_Joystick *joystick = OpenAndCheckMapping();

    CHECK_INT(device->num_open, 1);
    SendEvent(device, EV_KEY, BTN_A, 1);
    CHECK(SDL_GetJoystickButton(joystick, 0));

    device->unplugged = true;
    SDL_UpdateJoysticks();
    CHECK(!SDL_JoystickConnected(joystick));
    CHECK(!SDL_HasJoystick());
    CloseJoystick(joystick);
}

static void close_after_mapping_check(void)
{
    FakeDevice *device = PlugGamepad();
    SDL_Joystick *joystick = OpenAndCheckMapping();

    /* The removal is reported by udev or inotify */
    MaybeRemoveDevice(device->path);
    SDL_UpdateJoysticks();
    CHECK(!SDL_JoystickConnected(joystick));
    CHECK(SDL_joylist == NULL);
    CloseJoystick(joystick);
}

/* Opens the joystick with one allocation less each time. If it opens anyway, its inputs must not crash. */
static void CheckOpenOutOfMemory(FakeDevice *device, void (*queue_events)(FakeDevice *device))
{
    bool failed = true;
    int i;

    InitJoysticks();
    for (i = 0; failed; ++i) {
        SDL_Joystick *joystick;

        FailAllocation(i);
        joystick = SDL_OpenJoystick(joystick_id);
        failed = RestoreAllocations();
        CHECK(joystick != NULL || failed);
        queue_events(device);
        SDL_UpdateJoysticks();
        device->queue_size = 0;
        SDL_CloseJoystick(joystick);
        CHECK_INT(device->num_open, 0);
    }
    QuitJoysticks();
}

static void QueueAllEvents(FakeDevice *device)
{
    QueueEvent(device, EV_KEY, BTN_A, 1);
    QueueEvent(device, EV_ABS, ABS_X, 20000);
    QueueEvent(device, EV_ABS, ABS_HAT0X, 1);
    QueueEvent(device, EV_REL, REL_X, 1);
    QueueEvent(device, EV_SYN, SYN_REPORT, 0);
}

static void open_out_of_memory(void)
{
    FakeDevice *device = PlugGamepad();

    device->has_ball = true;
    CheckOpenOutOfMemory(device, QueueAllEvents);
}

static void QueueAllClassicEvents(FakeDevice *device)
{
    QueueClassicEvent(device, JS_EVENT_BUTTON, 0, 1);
    QueueClassicEvent(device, JS_EVENT_AXIS, 0, 20000);
    QueueClassicEvent(device, JS_EVENT_AXIS, 2, 32767);
}

static void open_out_of_memory_classic(void)
{
    CheckOpenOutOfMemory(PlugClassicJoystick(), QueueAllClassicEvents);
}

#ifdef SDL_USE_LIBUDEV
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int num_allocations;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = original_malloc(size);
    num_allocations += (mem != NULL);
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = original_calloc(nmemb, size);
    num_allocations += (mem != NULL);
    return mem;
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    void *new_mem = original_realloc(mem, size);
    num_allocations += (mem == NULL && new_mem != NULL);
    return new_mem;
}

static void SDLCALL CountingFree(void *mem)
{
    num_allocations -= (mem != NULL);
    original_free(mem);
}
#endif

/* Connects a device with one allocation less each time */
static void add_device_out_of_memory(void)
{
#ifdef SDL_USE_LIBUDEV
    FakeDevice *device;
    bool failed = true;
    int i, num_not_added = 0;

    PlugGamepad();
    InitJoysticks();
    device = PlugDevice(1, SDL_UDEV_DEVICE_JOYSTICK, "Second pad");
    device->driver = "xpad";
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);
    for (i = 0; failed; ++i) {
        const int previous = num_allocations;

        FailAllocation(i);
        MaybeAddDevice(device->path);
        failed = RestoreAllocations();
        CHECK_INT(device->num_open, 0);
        if (SDL_joylist->next) {
            CHECK(failed || SDL_strcmp(SDL_joylist->next->driver, "xpad") == 0);
            MaybeRemoveDevice(device->path);
            SDL_UpdateJoysticks();
        } else {
            CHECK(failed);
            CHECK_INT(num_allocations, previous);
            ++num_not_added;
        }
        REQUIRE(SDL_joylist != NULL && SDL_joylist->next == NULL);
    }
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    CHECK(num_not_added >= 3);
    QuitJoysticks();
#else
    SKIP("SDL is built without libudev");
#endif
}

static void usb_descriptor_subtype_parser(void)
{
#ifdef SDL_USE_LIBUDEV
    Uint8 jtype = 0;
    Uint8 sig = 0;

    /* Valid xpad descriptor on interface 0 alt 0, subtype 0x06 (guitar) */
    const Uint8 xpad_desc[] = {
        9, 0x04, 0, 0, 2, 0xFF, 0x5D, 0x01, 0,
        17, 0x21, 0x00, 0x01, 0x06, 0x25, 0x81, 0x14, 0x00, 0x00, 0x00, 0x00, 0x13, 0x02, 0x08, 0x00, 0x00
    };
    CHECK(SDL_UDEV_ParseUSBJoystickDescriptor(xpad_desc, sizeof(xpad_desc), 0, 0, true, false, &jtype, &sig));
    CHECK_INT(jtype, 0x06);
    CHECK_INT(sig, 'k');

    /* High-bit subtype (>= 0x80) must not sign-extend */
    const Uint8 xpad_highbit[] = {
        9, 0x04, 0, 0, 2, 0xFF, 0x5D, 0x01, 0,
        9, 0x21, 0x00, 0x01, 0xF5, 0x00, 0x00, 0x00, 0x00
    };
    jtype = 0;
    sig = 0;
    CHECK(SDL_UDEV_ParseUSBJoystickDescriptor(xpad_highbit, sizeof(xpad_highbit), 0, 0, true, false, &jtype, &sig));
    CHECK_INT(jtype, 0xF5);
    CHECK_INT(sig, 'k');

    /* Santroller 2: non-matching 0xFF descriptor before real "SANT" descriptor must not desync parser */
    const Uint8 sant_desc[] = {
        9, 0x04, 1, 0, 1, 0x03, 0x00, 0x00, 0,
        6, 0xFF, 'N', 'O', 'P', 'E',
        9, 0xFF, 'S', 'A', 'N', 'T', 0x01, 0x0A, 0x00
    };
    jtype = 0;
    sig = 0;
    CHECK(SDL_UDEV_ParseUSBJoystickDescriptor(sant_desc, sizeof(sant_desc), 1, 0, false, true, &jtype, &sig));
    CHECK_INT(jtype, 0x0A);
    CHECK_INT(sig, 's');

    /* Cross-interface isolation: interface 0 has no vendor desc; interface 1 has SANT -> querying iface 0 must fail */
    const Uint8 multi_iface[] = {
        9, 0x04, 0, 0, 1, 0x03, 0x00, 0x00, 0,
        9, 0x04, 1, 0, 1, 0x03, 0x00, 0x00, 0,
        9, 0xFF, 'S', 'A', 'N', 'T', 0x01, 0x04, 0x00
    };
    CHECK(!SDL_UDEV_ParseUSBJoystickDescriptor(multi_iface, sizeof(multi_iface), 0, 0, false, true, &jtype, &sig));
    CHECK(SDL_UDEV_ParseUSBJoystickDescriptor(multi_iface, sizeof(multi_iface), 1, 0, false, true, &jtype, &sig));
    CHECK_INT(jtype, 0x04);
    CHECK_INT(sig, 's');

    /* Malformed bLength == 0 and bLength == 1 must terminate immediately without infinite loop */
    const Uint8 zero_len[] = { 0, 0x04, 0, 0, 0, 0, 0, 0, 0 };
    const Uint8 one_len[] = { 1, 0x21, 0, 0, 0, 0 };
    CHECK(!SDL_UDEV_ParseUSBJoystickDescriptor(zero_len, sizeof(zero_len), 0, 0, true, true, &jtype, &sig));
    CHECK(!SDL_UDEV_ParseUSBJoystickDescriptor(one_len, sizeof(one_len), 0, 0, true, true, &jtype, &sig));

    /* Truncated vendor descriptors (shorter than declared bLength or shorter than subtype offset) must fail cleanly */
    const Uint8 trunc_xpad[] = {
        9, 0x04, 0, 0, 2, 0xFF, 0x5D, 0x01, 0,
        4, 0x21, 0x00, 0x01
    };
    const Uint8 overlen_sant[] = {
        9, 0x04, 0, 0, 1, 0x03, 0x00, 0x00, 0,
        20, 0xFF, 'S', 'A', 'N', 'T', 0x01, 0x02
    };
    CHECK(!SDL_UDEV_ParseUSBJoystickDescriptor(trunc_xpad, sizeof(trunc_xpad), 0, 0, true, false, &jtype, &sig));
    CHECK(!SDL_UDEV_ParseUSBJoystickDescriptor(overlen_sant, sizeof(overlen_sant), 0, 0, false, true, &jtype, &sig));
#else
    SKIP("SDL is built without libudev");
#endif
}

static const RegressionCase cases[] = {
    { "mapping_check_without_device", mapping_check_without_device },
    { "mapping_check_out_of_memory", mapping_check_out_of_memory },
    { "mapping_check_with_full_object_table", mapping_check_with_full_object_table },
    { "last_button_and_axis", last_button_and_axis },
    { "last_button_and_axis_classic", last_button_and_axis_classic },
    { "sensor_timestamp_wrap", sensor_timestamp_wrap },
    { "sensor_without_resolution", sensor_without_resolution },
    { "long_name", long_name },
    { "long_name_classic", long_name_classic },
    { "long_steam_name", long_steam_name },
    { "axis_range", axis_range },
    { "axis_value_out_of_range", axis_value_out_of_range },
    { "axis_range_with_deadzone", axis_range_with_deadzone },
    { "axis_with_only_deadzone", axis_with_only_deadzone },
    { "axis_with_large_deadzone", axis_with_large_deadzone },
    { "classic_initial_state", classic_initial_state },
    { "unplug_after_mapping_check", unplug_after_mapping_check },
    { "close_after_mapping_check", close_after_mapping_check },
    { "open_out_of_memory", open_out_of_memory },
    { "open_out_of_memory_classic", open_out_of_memory_classic },
    { "add_device_out_of_memory", add_device_out_of_memory },
    { "usb_descriptor_subtype_parser", usb_descriptor_subtype_parser },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
