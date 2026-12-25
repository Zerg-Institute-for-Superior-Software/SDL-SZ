/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The haptic functions with the evdev backend, which gets fake device nodes and a fake udev */
#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include "core/linux/SDL_evdev.h"
#include "core/linux/SDL_evdev_capabilities.h"
#include "core/linux/SDL_udev.h"

#define MAX_DEVICES 2
#define FIRST_FD    1000

typedef struct FakeDevice
{
    const char *path; /* NULL if there is none */
    const char *name;
    int first_button;
    const char *sysfs_ev; /* NULL to simulate missing sysfs entry */
    struct ff_effect effect; /* The last one that was uploaded */
    int num_effects;
    struct input_event event; /* The last one that was written */
    int num_open;
    int total_opens;
} FakeDevice;

#define FIRST_SYSFS_FD 2000

static FakeDevice devices[MAX_DEVICES];
static size_t sysfs_read_offset[MAX_DEVICES];

static int total_open_calls;
static int total_stat_calls;

static int FakeOpen(const char *path)
{
    int i;

    ++total_open_calls;
    for (i = 0; i < MAX_DEVICES; ++i) {
        if (devices[i].path && strcmp(devices[i].path, path) == 0) {
            ++devices[i].num_open;
            ++devices[i].total_opens;
            return FIRST_FD + i;
        }
        if (devices[i].sysfs_ev) {
            char expected[128];
            snprintf(expected, sizeof(expected), "/sys/dev/char/13:%u/device/capabilities/ev", (unsigned int)(i + 1));
            if (strcmp(expected, path) == 0) {
                sysfs_read_offset[i] = 0;
                return FIRST_SYSFS_FD + i;
            }
        }
    }
    errno = ENOENT;
    return -1;
}

static int FakeClose(int fd)
{
    if (fd >= FIRST_SYSFS_FD && fd < FIRST_SYSFS_FD + MAX_DEVICES) {
        return 0;
    }
    --devices[fd - FIRST_FD].num_open;
    return 0;
}

static ssize_t FakeRead(int fd, void *buf, size_t count)
{
    if (fd >= FIRST_SYSFS_FD && fd < FIRST_SYSFS_FD + MAX_DEVICES) {
        const char *str = devices[fd - FIRST_SYSFS_FD].sysfs_ev;
        const size_t len = str ? strlen(str) : 0;
        const size_t off = sysfs_read_offset[fd - FIRST_SYSFS_FD];
        if (!str || off >= len) {
            return 0;
        }
        const size_t n = SDL_min(count, len - off);
        memcpy(buf, str + off, n);
        sysfs_read_offset[fd - FIRST_SYSFS_FD] += n;
        return (ssize_t)n;
    }
    errno = EBADF;
    return -1;
}

static int FakeStatPath(const char *path, struct stat *sb)
{
    int i;
    ++total_stat_calls;
    for (i = 0; i < MAX_DEVICES; ++i) {
        if (devices[i].path && strcmp(devices[i].path, path) == 0) {
            memset(sb, 0, sizeof(*sb));
            sb->st_mode = S_IFCHR | 0660;
            sb->st_rdev = makedev(13, (unsigned int)(i + 1));
            return 0;
        }
    }
    errno = ENOENT;
    return -1;
}

static int FakeStat(int fd, struct stat *sb)
{
    memset(sb, 0, sizeof(*sb));
    sb->st_mode = S_IFCHR | 0660;
    sb->st_rdev = makedev(13, (unsigned int)(fd - FIRST_FD + 1));
    return 0;
}

static void SetBit(void *bits, size_t size, int bit)
{
    unsigned long *longs = (unsigned long *)bits;
    const size_t bits_per_long = 8 * sizeof(*longs);

    if (bit / 8 < (int)size) {
        longs[bit / bits_per_long] |= 1ul << (bit % bits_per_long);
    }
}

static int FakeIoctl(int fd, unsigned long request, ...)
{
    FakeDevice *device = &devices[fd - FIRST_FD];
    const size_t size = _IOC_SIZE(request);
    va_list ap;
    void *data;

    if (request == EVIOCRMFF) {
        return 0;
    }

    va_start(ap, request);
    data = va_arg(ap, void *);
    va_end(ap);

    if (request == EVIOCGEFFECTS) {
        *(int *)data = 16;
        return 0;
    } else if (request == EVIOCSFF) {
        struct ff_effect *effect = (struct ff_effect *)data;
        if (effect->id == -1) {
            effect->id = (Sint16)device->num_effects++;
        }
        device->effect = *effect;
        return 0;
    } else if (request == EVIOCGBIT(EV_FF, size)) {
        memset(data, 0, size);
        SetBit(data, size, FF_CONSTANT);
        SetBit(data, size, FF_SINE);
        SetBit(data, size, FF_GAIN);
        return (int)size;
    } else if (request == EVIOCGBIT(EV_KEY, size)) {
        memset(data, 0, size);
        SetBit(data, size, device->first_button);
        return (int)size;
    } else if (request == EVIOCGNAME(size)) {
        /* The kernel copies as much as fits, perhaps without the terminator */
        const size_t length = SDL_min(strlen(device->name) + 1, size);
        memcpy(data, device->name, length);
        return (int)length;
    }
    errno = EINVAL;
    return -1;
}

static bool FakeWriteEvent(int fd, const struct input_event *event)
{
    devices[fd - FIRST_FD].event = *event;
    return true;
}

#undef open
#undef close
#undef read
#undef stat
#undef fstat
#undef ioctl
#define open(path, flags, mode)         FakeOpen(path)
#define close(fd)                       FakeClose(fd)
#define read(fd, buf, count)            FakeRead(fd, buf, count)
#define stat(path, sb)                  FakeStatPath(path, sb)
#define fstat(fd, sb)                   FakeStat(fd, sb)
#define ioctl                           FakeIoctl
#define SDL_EVDEV_WriteEvent(fd, event) FakeWriteEvent(fd, event)

#ifdef SDL_USE_LIBUDEV
static SDL_UDEV_Callback udev_callback;
static bool fake_udev_enabled = true;

static bool FakeUdevInit(void)
{
    return fake_udev_enabled;
}

static void FakeUdevQuit(void)
{
}

static bool FakeUdevAddCallback(SDL_UDEV_Callback callback)
{
    udev_callback = callback;
    return true;
}

static void FakeUdevDelCallback(SDL_UDEV_Callback callback)
{
    udev_callback = NULL;
}

static void FakeUdevScan(void)
{
    int i;
    if (!udev_callback) {
        return;
    }
    for (i = 0; i < MAX_DEVICES; ++i) {
        if (devices[i].path) {
            const int dev_class = (devices[i].first_button == BTN_MOUSE) ? SDL_UDEV_DEVICE_MOUSE : SDL_UDEV_DEVICE_JOYSTICK;
            udev_callback(SDL_UDEV_DEVICEADDED, dev_class, devices[i].path);
        }
    }
}

#define SDL_UDEV_Init        FakeUdevInit
#define SDL_UDEV_Quit        FakeUdevQuit
#define SDL_UDEV_Scan        FakeUdevScan
#define SDL_UDEV_AddCallback FakeUdevAddCallback
#define SDL_UDEV_DelCallback FakeUdevDelCallback
#endif /* SDL_USE_LIBUDEV */

#include "haptic/linux/SDL_syshaptic.c"

#undef open
#undef close
#undef read
#undef stat
#undef fstat
#undef ioctl

#include "objecttable.h"
#include "regression.h"
#include "../../testautomation_memory.h"

static SDL_HapticID haptics[MAX_DEVICES + 1];

static void PlugDevice(int i, const char *name, int first_button)
{
    static const char *paths[MAX_DEVICES] = { "/dev/input/event3", "/dev/input/event5" };

    devices[i].path = paths[i];
    devices[i].name = name;
    devices[i].first_button = first_button;
}

static void PlugWheel(int i)
{
    PlugDevice(i, "Wheel", BTN_JOYSTICK);
}

static void PlugMouse(int i)
{
    PlugDevice(i, "Mouse", BTN_MOUSE);
}

static int UpdateHaptics(void)
{
    int count = 0;
    SDL_HapticID *list = SDL_GetHaptics(&count);

    REQUIRE(list != NULL && count <= MAX_DEVICES);
    SDL_memcpy(haptics, list, (count + 1) * sizeof(*list));
    SDL_free(list);
    return count;
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int num_allocations;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = original_malloc(size);
    if (mem) {
        ++num_allocations;
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = original_calloc(nmemb, size);
    if (mem) {
        ++num_allocations;
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    void *new_mem = original_realloc(mem, size);
    if (new_mem && !mem) {
        ++num_allocations;
    }
    return new_mem;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        --num_allocations;
    }
    original_free(mem);
}

static void close_one_of_two_devices(void)
{
    SDL_Haptic *first, *second;
    int i, expected_allocations = 0;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));

    PlugWheel(0);
    PlugWheel(1);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 2);

    first = SDL_OpenHaptic(haptics[0]);
    REQUIRE(first != NULL);
    for (i = 0; i < 4; ++i) {
        second = SDL_OpenHaptic(haptics[1]);
        REQUIRE(second != NULL);
        SDL_CloseHaptic(second);

        /* The first time may leave something that SDL keeps */
        if (i == 0) {
            expected_allocations = num_allocations;
        }
    }
    CHECK_INT(num_allocations, expected_allocations);

    CHECK(SDL_GetHapticFromID(haptics[0]) == first);
    CHECK(SDL_GetHapticFromID(haptics[1]) == NULL);
    CHECK(SDL_OpenHaptic(haptics[0]) == first);
    CHECK_INT(devices[0].num_open, 1);
    CHECK_INT(devices[1].num_open, 0);

    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
    CHECK_INT(devices[0].num_open, 0);
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
}

#ifdef SDL_USE_LIBUDEV
typedef struct UdevEvent
{
    SDL_UDEV_deviceevent type;
    int udev_class;
    const char *path;
} UdevEvent;

static int SDLCALL UdevEventThread(void *userdata)
{
    const UdevEvent *event = (const UdevEvent *)userdata;

    udev_callback(event->type, event->udev_class, event->path);
    return 0;
}

/* The event arrives while another thread uses the devices, they must not change until it's done */
static void SendUdevEvent(SDL_UDEV_deviceevent type, int udev_class, const char *path)
{
    const int count = UpdateHaptics();
    UdevEvent event;
    SDL_Thread *thread;

    event.type = type;
    event.udev_class = udev_class;
    event.path = path;

    SDL_LockJoysticks();
    thread = SDL_CreateThread(UdevEventThread, "UdevEvent", &event);
    REQUIRE(thread != NULL);
    SDL_Delay(50);
    CHECK_INT(UpdateHaptics(), count);
    SDL_UnlockJoysticks();
    SDL_WaitThread(thread, NULL);
}
#endif

static void unplug_device(void)
{
#ifdef SDL_USE_LIBUDEV
    SDL_HapticID first_id, second_id;
    const char *path;

    PlugWheel(0);
    PlugWheel(1);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(udev_callback != NULL);
    REQUIRE(UpdateHaptics() == 2);
    first_id = haptics[0];
    second_id = haptics[1];

    /* udev doesn't know the class of a device that is gone */
    path = devices[0].path;
    devices[0].path = NULL;
    SendUdevEvent(SDL_UDEV_DEVICEREMOVED, 0, path);
    REQUIRE(UpdateHaptics() == 1);
    CHECK_INT(haptics[0], second_id);
    CHECK(SDL_OpenHaptic(first_id) == NULL);

    /* It comes back with the same path, first as something else */
    PlugWheel(0);
    SendUdevEvent(SDL_UDEV_DEVICEADDED, SDL_UDEV_DEVICE_KEYBOARD, path);
    CHECK_INT(UpdateHaptics(), 1);
    SendUdevEvent(SDL_UDEV_DEVICEADDED, SDL_UDEV_DEVICE_JOYSTICK, path);
    REQUIRE(UpdateHaptics() == 2);
    CHECK_INT(haptics[0], second_id);
    CHECK(haptics[1] != first_id && haptics[1] != second_id);
    CHECK(SDL_OpenHaptic(haptics[1]) != NULL);

    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
    CHECK(udev_callback == NULL);
#else
    SKIP("SDL was built without libudev");
#endif
}

static void open_mouse(void)
{
    SDL_Haptic *haptic;

    PlugMouse(0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 1);

    CHECK(SDL_IsMouseHaptic());
    haptic = SDL_OpenHapticFromMouse();
    REQUIRE(haptic != NULL);
    CHECK_INT(SDL_GetHapticID(haptic), haptics[0]);
    CHECK(SDL_strcmp(SDL_GetHapticName(haptic), "Mouse") == 0);
    CHECK(SDL_OpenHapticFromMouse() == haptic);

    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
}

static void find_mouse(void)
{
    SDL_Haptic *haptic;

    PlugWheel(0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 1);
    CHECK(!SDL_IsMouseHaptic());
    CHECK(SDL_OpenHapticFromMouse() == NULL);
    CHECK_INT(devices[0].num_open, 0);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);

    PlugMouse(1);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 2);
    CHECK(SDL_IsMouseHaptic());
    haptic = SDL_OpenHapticFromMouse();
    REQUIRE(haptic != NULL);
    CHECK_INT(SDL_GetHapticID(haptic), haptics[1]);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
}

static void find_mouse_with_lost_device(void)
{
    PlugWheel(0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 1);

    /* The wheel is still in the list, but can't be opened anymore */
    devices[0].path = NULL;
    CHECK(!SDL_IsMouseHaptic());
    CHECK(SDL_OpenHapticFromMouse() == NULL);

    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
}

static void InitConstant(SDL_HapticEffect *effect, SDL_HapticDirectionType type, Sint32 direction)
{
    SDL_zerop(effect);
    effect->constant.type = SDL_HAPTIC_CONSTANT;
    effect->constant.direction.type = type;
    effect->constant.direction.dir[0] = direction;
    effect->constant.length = 1000;
    effect->constant.level = 0x4000;
}

static void spherical_direction(void)
{
    /* The angle from the east and the direction for the kernel, which begins in the north */
    static const struct
    {
        Sint32 angle;
        Uint16 direction;
    } directions[] = {
        { 0, 0x4000 },
        { 9000, 0x8000 },
        { 18000, 0xC000 },
        { 27000, 0 },
        { 36000, 0x4000 },
        { -4500, 0x2000 },
        { -9000, 0 },
        { -13500, 0xE000 },
        { -18000, 0xC000 },
        { -27000, 0x8000 },
        { -36000, 0x4000 },
        { -3600000 - 18000, 0xC000 },
        { 2147472000, 0x4000 },
        { -2147472000, 0x4000 },
    };
    SDL_Haptic *haptic;
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    int i;

    PlugWheel(0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 1);
    haptic = SDL_OpenHaptic(haptics[0]);
    REQUIRE(haptic != NULL);

    InitConstant(&effect, SDL_HAPTIC_SPHERICAL, 0);
    id = SDL_CreateHapticEffect(haptic, &effect);
    REQUIRE(id >= 0);
    for (i = 0; i < SDL_arraysize(directions); ++i) {
        InitConstant(&effect, SDL_HAPTIC_SPHERICAL, directions[i].angle);
        CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
        CHECK_INT(devices[0].effect.direction, directions[i].direction);
    }

    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
}

static void CheckInvalidEffect(SDL_Haptic *haptic, SDL_HapticEffectID id)
{
    SDL_HapticEffect effect;

    InitConstant(&effect, SDL_HAPTIC_STEERING_AXIS, 0);
    SDL_zero(devices[0].effect);
    SDL_zero(devices[0].event);
    CHECK(!SDL_UpdateHapticEffect(haptic, id, &effect));
    CHECK(!SDL_RunHapticEffect(haptic, id, 1));
    CHECK(!SDL_StopHapticEffect(haptic, id));
    SDL_ClearError();
    CHECK(!SDL_GetHapticEffectStatus(haptic, id));
    CHECK(SDL_strcmp(SDL_GetError(), "Haptic: Invalid effect identifier.") == 0);
    SDL_DestroyHapticEffect(haptic, id);
    CHECK_INT(devices[0].effect.type, 0);
    CHECK_INT(devices[0].event.type, 0);
}

static void use_destroyed_effect(void)
{
    SDL_Haptic *haptic;
    SDL_HapticEffect effect;
    SDL_HapticEffectID id, other_id;

    PlugWheel(0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 1);
    haptic = SDL_OpenHaptic(haptics[0]);
    REQUIRE(haptic != NULL);

    CheckInvalidEffect(haptic, 0);
    CheckInvalidEffect(haptic, SDL_GetMaxHapticEffects(haptic) - 1);
    CheckInvalidEffect(haptic, SDL_GetMaxHapticEffects(haptic));
    CheckInvalidEffect(haptic, -1);

    InitConstant(&effect, SDL_HAPTIC_STEERING_AXIS, 0);
    id = SDL_CreateHapticEffect(haptic, &effect);
    REQUIRE(id >= 0);
    other_id = SDL_CreateHapticEffect(haptic, &effect);
    REQUIRE(other_id >= 0 && other_id != id);
    SDL_DestroyHapticEffect(haptic, id);
    CheckInvalidEffect(haptic, id);
    CHECK(SDL_RunHapticEffect(haptic, other_id, 1));
    CHECK_INT(devices[0].event.value, 1);

    /* Its place is free for another one */
    effect.periodic.type = SDL_HAPTIC_SINE;
    CHECK_INT(SDL_CreateHapticEffect(haptic, &effect), id);
    CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
    CHECK(SDL_RunHapticEffect(haptic, id, 3));
    CHECK_INT(devices[0].event.value, 3);
    CHECK(SDL_StopHapticEffect(haptic, id));
    CHECK_INT(devices[0].event.value, 0);

    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
}

/* Without memory for one of its parts, a device is either not opened or can be used like any other */
static void open_out_of_memory(void)
{
#ifdef SDL_JOYSTICK_LINUX
    static struct joystick_hwdata hwdata;
    static SDL_Joystick joystick;
    int from_joystick, i;

    PlugWheel(0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 1);

    /* The joystick of the same device */
    hwdata.fd = FIRST_FD;
    hwdata.fname = (char *)devices[0].path;
    joystick.driver = &SDL_LINUX_JoystickDriver;
    joystick.hwdata = &hwdata;
    joystick.instance_id = SDL_GetNextObjectID();
    REQUIRE(SDL_SetObjectValid(&joystick, SDL_OBJECT_TYPE_JOYSTICK, true));

    for (from_joystick = 0; from_joystick < 2; ++from_joystick) {
        bool failed = true;

        for (i = 0; failed; ++i) {
            SDL_Haptic *haptic;

            FailAllocation(i);
            haptic = from_joystick ? SDL_OpenHapticFromJoystick(&joystick) : SDL_OpenHaptic(haptics[0]);
            failed = RestoreAllocations();
            printf("allocation %d: %s\n", i, haptic ? "opened" : "not opened");
            fflush(stdout);
            CHECK(haptic || failed);
            if (haptic) {
                CHECK(SDL_OpenHapticFromJoystick(&joystick) == haptic);
                CHECK(SDL_OpenHaptic(haptics[0]) == haptic);
                CHECK_INT(devices[0].num_open, 1);
                SDL_CloseHaptic(haptic);
                SDL_CloseHaptic(haptic);
                SDL_CloseHaptic(haptic);
            }
            CHECK_INT(devices[0].num_open, 0);
        }
        CHECK(i > 3); /* there were allocations that could fail */
    }

    SDL_SetObjectValid(&joystick, SDL_OBJECT_TYPE_JOYSTICK, false);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
#else
    SKIP("without the Linux joystick driver");
#endif
}

static void *OpenFirstHaptic(void)
{
    return SDL_OpenHaptic(haptics[0]);
}

/* See ../objects */
static void full_object_table(void)
{
    SDL_Haptic *haptic;

    PlugWheel(0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    REQUIRE(UpdateHaptics() == 1);

    FillObjectTable(0);
    CheckCreateFails(OpenFirstHaptic);
    CHECK_INT(devices[0].num_open, 0);
    CHECK(SDL_GetHapticFromID(haptics[0]) == NULL);
    EmptyObjectTable();

    haptic = OpenFirstHaptic();
    CHECK(haptic != NULL);
    CHECK_INT(SDL_GetHapticID(haptic), haptics[0]);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
    CHECK_INT(devices[0].num_open, 0);
}

/* The driver has a buffer of 128 characters */
static void long_name(void)
{
    static const int lengths[] = { 5, 126, 127, 128, 199, 10 };
    char name[200];
    int i;

    for (i = 0; i < SDL_arraysize(lengths); ++i) {
        const int expected = SDL_min(lengths[i], 127);
        const char *result;
        SDL_Haptic *haptic;

        SDL_memset(name, 'a' + i, sizeof(name));
        name[lengths[i]] = '\0';
        PlugDevice(0, name, BTN_JOYSTICK);
        REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
        REQUIRE(UpdateHaptics() == 1);

        result = SDL_GetHapticNameForID(haptics[0]);
        REQUIRE(result != NULL);
        CHECK_INT(SDL_strlen(result), expected);
        CHECK(SDL_strncmp(result, name, expected) == 0);

        haptic = SDL_OpenHaptic(haptics[0]);
        REQUIRE(haptic != NULL);
        result = SDL_GetHapticName(haptic);
        REQUIRE(result != NULL);
        CHECK_INT(SDL_strlen(result), expected);
        CHECK(SDL_strncmp(result, name, expected) == 0);

        SDL_QuitSubSystem(SDL_INIT_HAPTIC);
    }
}

/* Non-FF devices advertised via sysfs capabilities/ev must be skipped without opening /dev/input/event*.
 * Devices with EV_FF (single- or multi-word bitmap) or missing/malformed sysfs entries fall back to probing. */
static void skip_non_ff_devices(void)
{
    /* Device 0 lacks EV_FF (bit 21 = 0x200000); Device 1 has EV_FF in multi-word bitmap */
    PlugWheel(0);
    devices[0].sysfs_ev = "1b\n";
    devices[0].total_opens = 0;

    PlugWheel(1);
    devices[1].sysfs_ev = "1 20001b\n";
    devices[1].total_opens = 0;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    CHECK_INT(UpdateHaptics(), 1);
    CHECK_INT(devices[0].total_opens, 0);
    CHECK(devices[1].total_opens > 0);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);

    /* Malformed sysfs capability string must fall back safely to probing */
    devices[0].sysfs_ev = "not-hex\n";
    devices[0].total_opens = 0;
    devices[1].sysfs_ev = NULL;
    devices[1].total_opens = 0;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    CHECK_INT(UpdateHaptics(), 2);
    CHECK(devices[0].total_opens > 0);
    CHECK(devices[1].total_opens > 0);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
}

/* When libudev is active, SDL_SYS_HapticInit must not redundantly probe /dev/input/event0..31.
 * When libudev is unavailable, it must cleanly fall back to probing /dev/input/event*. */
static void udev_skips_redundant_event_probe(void)
{
#ifdef SDL_USE_LIBUDEV
    /* With 0 devices plugged and udev active, zero /dev/input/event* probes should occur */
    fake_udev_enabled = true;
    total_open_calls = 0;
    total_stat_calls = 0;
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    CHECK_INT(UpdateHaptics(), 0);
    CHECK_INT(total_open_calls, 0);
    CHECK_INT(total_stat_calls, 0);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);

    /* With udev unavailable, fallback loop discovers plugged devices */
    fake_udev_enabled = false;
    PlugWheel(0);
    total_open_calls = 0;
    REQUIRE(SDL_InitSubSystem(SDL_INIT_HAPTIC));
    CHECK_INT(UpdateHaptics(), 1);
    CHECK(total_open_calls >= MAX_HAPTICS);
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
    fake_udev_enabled = true;
#endif
}

static const RegressionCase cases[] = {
    { "close_one_of_two_devices", close_one_of_two_devices },
    { "unplug_device", unplug_device },
    { "open_mouse", open_mouse },
    { "find_mouse", find_mouse },
    { "find_mouse_with_lost_device", find_mouse_with_lost_device },
    { "spherical_direction", spherical_direction },
    { "use_destroyed_effect", use_destroyed_effect },
    { "open_out_of_memory", open_out_of_memory },
    { "full_object_table", full_object_table },
    { "long_name", long_name },
    { "skip_non_ff_devices", skip_non_ff_devices },
    { "udev_skips_redundant_event_probe", udev_skips_redundant_event_probe },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
