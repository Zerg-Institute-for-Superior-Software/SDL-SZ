/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The HIDAPI functions with the hidraw backend, which gets fake device nodes and a fake udev */
#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <libudev.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <locale.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/linux/SDL_udev.h"

#define MAX_DEVICES       2
#define FIRST_FD          1000
#define FIRST_UEVENT_FD   2000
#define FIRST_REPORT_FD   3000

typedef struct FakeDevice
{
    const char *syspath; /* NULL if there is none */
    const char *node;
    const char *uevent;
    const Uint8 *descriptor;
    size_t descriptor_size;
    const char *usb_product; /* NULL if it isn't a USB device */

    Uint8 feature_report_id;
    Uint8 feature_report[64];
    int feature_report_size;

    int num_open;
} FakeDevice;

static FakeDevice fake_devices[MAX_DEVICES];

/* The opaque objects of libudev */
struct udev
{
    int unused;
};

struct udev_device
{
    FakeDevice *device;
};

struct udev_list_entry
{
    const char *name;
    const char *value;
    struct udev_list_entry *next;
};

static struct udev fake_udev;
static struct udev_device hidraw_nodes[MAX_DEVICES];
static struct udev_device hid_parents[MAX_DEVICES];
static struct udev_device usb_parents[MAX_DEVICES];
static struct udev_list_entry device_entries[MAX_DEVICES];

static struct udev *FakeUdevNew(void)
{
    return &fake_udev;
}

static struct udev *FakeUdevUnref(struct udev *udev)
{
    return NULL;
}

static struct udev_enumerate *FakeEnumerateNew(struct udev *udev)
{
    return (struct udev_enumerate *)&fake_udev;
}

static struct udev_enumerate *FakeEnumerateUnref(struct udev_enumerate *enumerate)
{
    return NULL;
}

static int FakeEnumerateAddMatchSubsystem(struct udev_enumerate *enumerate, const char *subsystem)
{
    return 0;
}

static int FakeEnumerateScanDevices(struct udev_enumerate *enumerate)
{
    return 0;
}

static struct udev_list_entry *FakeEnumerateGetListEntry(struct udev_enumerate *enumerate)
{
    struct udev_list_entry *first = NULL;
    int i;

    for (i = MAX_DEVICES - 1; i >= 0; --i) {
        if (fake_devices[i].syspath) {
            device_entries[i].name = fake_devices[i].syspath;
            device_entries[i].next = first;
            first = &device_entries[i];
        }
    }
    return first;
}

static const char *FakeListEntryGetName(struct udev_list_entry *entry)
{
    return entry->name;
}

static const char *FakeListEntryGetValue(struct udev_list_entry *entry)
{
    return entry->value;
}

static struct udev_list_entry *FakeListEntryGetNext(struct udev_list_entry *entry)
{
    return entry->next;
}

static struct udev_device *GetNode(int i)
{
    hidraw_nodes[i].device = &fake_devices[i];
    return &hidraw_nodes[i];
}

static struct udev_device *FakeDeviceNewFromSyspath(struct udev *udev, const char *syspath)
{
    int i;

    for (i = 0; i < MAX_DEVICES; ++i) {
        if (fake_devices[i].syspath && strcmp(fake_devices[i].syspath, syspath) == 0) {
            return GetNode(i);
        }
    }
    return NULL;
}

static struct udev_device *FakeDeviceNewFromDevnum(struct udev *udev, char type, dev_t devnum)
{
    return GetNode((int)devnum - 1);
}

static struct udev_device *FakeDeviceUnref(struct udev_device *device)
{
    return NULL;
}

static struct udev_device *FakeDeviceGetParent(struct udev_device *device, const char *subsystem, const char *devtype)
{
    const int i = (int)(device->device - fake_devices);

    if (strcmp(subsystem, "hid") == 0) {
        hid_parents[i].device = device->device;
        return &hid_parents[i];
    } else if (device->device->usb_product && devtype && strcmp(devtype, "usb_device") == 0) {
        usb_parents[i].device = device->device;
        return &usb_parents[i];
    }
    return NULL;
}

static const char *FakeDeviceGetSyspath(struct udev_device *device)
{
    return device->device->syspath;
}

static const char *FakeDeviceGetDevnode(struct udev_device *device)
{
    return device->device->node;
}

static const char *FakeDeviceGetSysattrValue(struct udev_device *device, const char *name)
{
    const int i = (int)(device->device - fake_devices);

    if (device == &hid_parents[i] && strcmp(name, "uevent") == 0) {
        return device->device->uevent;
    } else if (device == &usb_parents[i] && strcmp(name, "product") == 0) {
        return device->device->usb_product;
    }
    /* A device doesn't have to tell its manufacturer */
    return NULL;
}

static struct udev_monitor *FakeMonitorNewFromNetlink(struct udev *udev, const char *name)
{
    return NULL;
}

static struct udev_hwdb *FakeHwdbNew(struct udev *udev)
{
    return (struct udev_hwdb *)&fake_udev;
}

static struct udev_hwdb *FakeHwdbUnref(struct udev_hwdb *hwdb)
{
    return NULL;
}

static struct udev_list_entry *FakeHwdbGetPropertiesListEntry(struct udev_hwdb *hwdb, const char *modalias, unsigned int flags)
{
    static struct udev_list_entry sony = { "ID_VENDOR_FROM_DATABASE", "Sony Corp.", NULL };
    static struct udev_list_entry nintendo = { "ID_VENDOR_FROM_DATABASE", "Nintendo Co., Ltd", NULL };
    static struct udev_list_entry other = { "ID_OTHER", "1", &nintendo };

    if (strcmp(modalias, "usb:v054C*") == 0) {
        return &sony;
    } else if (strcmp(modalias, "usb:v057E*") == 0) {
        return &other;
    }
    return NULL;
}

static const SDL_UDEV_Symbols *FakeGetUdevSyms(void)
{
    static SDL_UDEV_Symbols syms;

    syms.udev_new = FakeUdevNew;
    syms.udev_unref = FakeUdevUnref;
    syms.udev_enumerate_new = FakeEnumerateNew;
    syms.udev_enumerate_unref = FakeEnumerateUnref;
    syms.udev_enumerate_add_match_subsystem = FakeEnumerateAddMatchSubsystem;
    syms.udev_enumerate_scan_devices = FakeEnumerateScanDevices;
    syms.udev_enumerate_get_list_entry = FakeEnumerateGetListEntry;
    syms.udev_list_entry_get_name = FakeListEntryGetName;
    syms.udev_list_entry_get_value = FakeListEntryGetValue;
    syms.udev_list_entry_get_next = FakeListEntryGetNext;
    syms.udev_device_new_from_syspath = FakeDeviceNewFromSyspath;
    syms.udev_device_new_from_devnum = FakeDeviceNewFromDevnum;
    syms.udev_device_unref = FakeDeviceUnref;
    syms.udev_device_get_parent_with_subsystem_devtype = FakeDeviceGetParent;
    syms.udev_device_get_syspath = FakeDeviceGetSyspath;
    syms.udev_device_get_devnode = FakeDeviceGetDevnode;
    syms.udev_device_get_sysattr_value = FakeDeviceGetSysattrValue;
    syms.udev_monitor_new_from_netlink = FakeMonitorNewFromNetlink;
    syms.udev_hwdb_new = FakeHwdbNew;
    syms.udev_hwdb_unref = FakeHwdbUnref;
    syms.udev_hwdb_get_properties_list_entry = FakeHwdbGetPropertiesListEntry;
    return &syms;
}

static int FakeOpen(const char *path)
{
    int i;

    for (i = 0; i < MAX_DEVICES; ++i) {
        FakeDevice *device = &fake_devices[i];
        size_t length;

        if (!device->syspath) {
            continue;
        }
        if (strcmp(path, device->node) == 0) {
            ++device->num_open;
            return FIRST_FD + i;
        }
        length = strlen(device->syspath);
        if (strncmp(path, device->syspath, length) == 0) {
            if (strcmp(path + length, "/device/uevent") == 0) {
                return FIRST_UEVENT_FD + i;
            } else if (strcmp(path + length, "/device/report_descriptor") == 0) {
                return FIRST_REPORT_FD + i;
            }
        }
    }
    errno = ENOENT;
    return -1;
}

static int FakeClose(int fd)
{
    if (fd < FIRST_UEVENT_FD) {
        --fake_devices[fd - FIRST_FD].num_open;
    }
    return 0;
}

static int FakeStat(int fd, struct stat *sb)
{
    memset(sb, 0, sizeof(*sb));
    sb->st_mode = S_IFCHR | 0660;
    sb->st_rdev = (dev_t)(fd - FIRST_FD + 1);
    return 0;
}

static ssize_t FakeRead(int fd, void *buf, size_t size)
{
    const void *data;

    if (fd >= FIRST_REPORT_FD) {
        const FakeDevice *device = &fake_devices[fd - FIRST_REPORT_FD];
        data = device->descriptor;
        size = SDL_min(size, device->descriptor_size);
    } else if (fd >= FIRST_UEVENT_FD) {
        const FakeDevice *device = &fake_devices[fd - FIRST_UEVENT_FD];
        data = device->uevent;
        size = SDL_min(size, strlen(device->uevent));
    } else {
        errno = EAGAIN;
        return -1;
    }
    memcpy(buf, data, size);
    return (ssize_t)size;
}

static int FakeIoctl(int fd, unsigned long request, ...)
{
    const FakeDevice *device = &fake_devices[fd - FIRST_FD];
    const int size = _IOC_SIZE(request);
    va_list ap;
    void *data;

    va_start(ap, request);
    data = va_arg(ap, void *);
    va_end(ap);

    if (request == HIDIOCGRDESCSIZE) {
        *(int *)data = (int)device->descriptor_size;
        return 0;
    } else if (request == HIDIOCGFEATURE(size) && size >= 2 && *(Uint8 *)data == device->feature_report_id) {
        /* The kernel cuts off what doesn't fit */
        const int count = SDL_min(size, device->feature_report_size);
        memcpy(data, device->feature_report, count);
        return count;
    }
    errno = EINVAL;
    return -1;
}

#undef open
#undef close
#undef fstat
#undef read
#undef ioctl
#define open(path, flags)          FakeOpen(path)
#define close(fd)                  FakeClose(fd)
#define fstat(fd, sb)              FakeStat(fd, sb)
#define read(fd, buf, size)        FakeRead(fd, buf, size)
#define ioctl                      FakeIoctl
#define SDL_UDEV_GetUdevSyms       FakeGetUdevSyms
#define SDL_UDEV_ReleaseUdevSyms() /* They are static */
#undef HAVE_LIBUSB /* It has functions with the same names, see regress_hidapi_libusb.c */

#include "hidapi/SDL_hidapi.c"

#undef open
#undef close
#undef fstat
#undef read
#undef ioctl

#include "objecttable.h"
#include "regression.h"

/* A gamepad, a keyboard and a device with both of them */
static const Uint8 gamepad_descriptor[] = { 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0xC0 };
static const Uint8 keyboard_descriptor[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0 };
static const Uint8 combined_descriptor[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0, 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0xC0,
                                             0x05, 0x01, 0x09, 0x04, 0xA1, 0x01, 0xC0 };

static FakeDevice *PlugDevice(int i, const char *uevent, const Uint8 *descriptor, size_t descriptor_size)
{
    static const char *syspaths[MAX_DEVICES] = { "/sys/class/hidraw/hidraw901", "/sys/class/hidraw/hidraw902" };
    static const char *nodes[MAX_DEVICES] = { "/dev/hidraw901", "/dev/hidraw902" };
    FakeDevice *device = &fake_devices[i];

    memset(device, 0, sizeof(*device));
    device->syspath = syspaths[i];
    device->node = nodes[i];
    device->uevent = uevent;
    device->descriptor = descriptor;
    device->descriptor_size = descriptor_size;
    return device;
}

static void InitHIDAPI(void)
{
    REQUIRE(SDL_hid_init() == 0);
}

static void QuitHIDAPI(void)
{
    int i;

    CHECK_INT(SDL_hid_exit(), 0);
    for (i = 0; i < MAX_DEVICES; ++i) {
        CHECK_INT(fake_devices[i].num_open, 0);
    }
    SDL_Quit();
}

static SDL_hid_device *OpenDevice(FakeDevice *device)
{
    SDL_hid_device *dev;

    InitHIDAPI();
    dev = SDL_hid_open_path(device->node);
    REQUIRE(dev != NULL);
    return dev;
}

static void CloseDevice(SDL_hid_device *dev)
{
    CHECK_INT(SDL_hid_close(dev), 0);
    QuitHIDAPI();
}

/* Lets the device answer with a number of copies of the report ID and then the data, and checks what SDL makes of it */
static void CheckFeatureReport(SDL_hid_device *dev, FakeDevice *device, int copies, int data_size, int buffer_size)
{
    const Uint8 report_id = 3;
    const int expected = 1 + SDL_min(data_size, buffer_size - 1);
    Uint8 buffer[80];
    int i, result;

    device->feature_report_id = report_id;
    memset(device->feature_report, report_id, sizeof(device->feature_report));
    for (i = 0; i < data_size; ++i) {
        device->feature_report[copies + i] = (Uint8)(0x40 + i);
    }
    device->feature_report_size = copies + data_size;

    memset(buffer, 0xEE, sizeof(buffer));
    buffer[0] = report_id;
    result = SDL_hid_get_feature_report(dev, buffer, buffer_size);
    if (result != expected) {
        printf("%d copies, %d bytes of data, buffer for %d bytes\n", copies, data_size, buffer_size);
        CHECK_INT(result, expected);
    }
    CHECK_INT(buffer[0], report_id);
    for (i = 1; i < expected; ++i) {
        CHECK_INT(buffer[i], 0x40 + i - 1);
    }
    for (i = buffer_size; i < (int)sizeof(buffer); ++i) {
        CHECK_INT(buffer[i], 0xEE);
    }
}

static void ble_feature_report(void)
{
    /* The Steam Controller, connected with Bluetooth */
    FakeDevice *device = PlugDevice(0, "HID_ID=0005:000028DE:00001106\nHID_NAME=Steam Controller\nHID_UNIQ=c0:ff:ee:00:00:01\n", gamepad_descriptor, sizeof(gamepad_descriptor));
    SDL_hid_device *dev = OpenDevice(device);
    int copies;

    for (copies = 0; copies <= 2; ++copies) {
        CheckFeatureReport(dev, device, copies, 19, 20);
        CheckFeatureReport(dev, device, copies, 19, 21);
        CheckFeatureReport(dev, device, copies, 19, 64);
        CheckFeatureReport(dev, device, copies, 19, 10);
        CheckFeatureReport(dev, device, copies, 19, 2);
        CheckFeatureReport(dev, device, copies, 10, 64);
        CheckFeatureReport(dev, device, copies, 1, 20);
    }
    CloseDevice(dev);
}

static void usb_feature_report(void)
{
    FakeDevice *device = PlugDevice(0, "HID_ID=0003:000028DE:00001102\nHID_NAME=Steam Controller\nHID_UNIQ=\n", gamepad_descriptor, sizeof(gamepad_descriptor));
    SDL_hid_device *dev = OpenDevice(device);

    CheckFeatureReport(dev, device, 1, 19, 20);
    CheckFeatureReport(dev, device, 1, 19, 64);
    CheckFeatureReport(dev, device, 1, 19, 10);
    CloseDevice(dev);
}

static void info_of_filtered_device(void)
{
    FakeDevice *device = PlugDevice(0, "HID_ID=0005:0000046D:0000B342\nHID_NAME=Keyboard\nHID_UNIQ=k1\n", keyboard_descriptor, sizeof(keyboard_descriptor));
    SDL_hid_device *dev;
    SDL_hid_device_info *info;
    wchar_t string[32];

    /* It isn't enumerated because it isn't a controller */
    dev = OpenDevice(device);
    CHECK(SDL_hid_enumerate(0, 0) == NULL);
    CHECK(SDL_hid_enumerate(0x046D, 0xB342) == NULL);

    info = SDL_hid_get_device_info(dev);
    REQUIRE(info != NULL);
    CHECK(SDL_strcmp(info->path, device->node) == 0);
    CHECK_INT(info->vendor_id, 0x046D);
    CHECK_INT(info->product_id, 0xB342);
    CHECK_INT(info->usage, 6);
    CHECK_INT(SDL_hid_get_product_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"Keyboard") == 0);
    CHECK_INT(SDL_hid_get_serial_number_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"k1") == 0);
    CloseDevice(dev);
}

/* The filter still works for each of the usages of a device */
static void enumerate_filtered_usages(void)
{
    SDL_hid_device_info *devs;

    PlugDevice(0, "HID_ID=0005:0000046D:0000B342\nHID_NAME=Keyboard\nHID_UNIQ=k1\n", keyboard_descriptor, sizeof(keyboard_descriptor));
    PlugDevice(1, "HID_ID=0005:0000046D:0000C216\nHID_NAME=Both\nHID_UNIQ=b1\n", combined_descriptor, sizeof(combined_descriptor));
    InitHIDAPI();

    devs = SDL_hid_enumerate(0, 0);
    REQUIRE(devs != NULL && devs->next != NULL);
    CHECK_INT(devs->product_id, 0xC216);
    CHECK_INT(devs->usage, 5);
    CHECK_INT(devs->next->product_id, 0xC216);
    CHECK_INT(devs->next->usage, 4);
    CHECK(devs->next->next == NULL);
    SDL_hid_free_enumeration(devs);

    SDL_SetHint(SDL_HINT_HIDAPI_IGNORE_DEVICES, "0x046d/0xc216");
    CHECK(SDL_hid_enumerate(0, 0) == NULL);
    SDL_ResetHint(SDL_HINT_HIDAPI_IGNORE_DEVICES);

    SDL_SetHint(SDL_HINT_HIDAPI_ENUMERATE_ONLY_CONTROLLERS, "0");
    devs = SDL_hid_enumerate(0x046D, 0xB342);
    REQUIRE(devs != NULL);
    CHECK_INT(devs->usage, 6);
    CHECK(devs->next == NULL);
    SDL_hid_free_enumeration(devs);
    QuitHIDAPI();
}

static void device_info_strings(void)
{
    FakeDevice *device = PlugDevice(0, "HID_ID=0005:0000054C:000009CC\nHID_NAME=Wireless Controller\nHID_UNIQ=1c:1c:1c:00:00:01\n", gamepad_descriptor, sizeof(gamepad_descriptor));
    SDL_hid_device *dev = OpenDevice(device);
    SDL_hid_device_info *info = SDL_hid_get_device_info(dev);
    const char *path;
    const wchar_t *manufacturer, *product, *serial;
    int i;

    REQUIRE(info != NULL);
    path = info->path;
    manufacturer = info->manufacturer_string;
    product = info->product_string;
    serial = info->serial_number;
    CHECK(SDL_strcmp(path, device->node) == 0);
    CHECK(SDL_wcscmp(product, L"Wireless Controller") == 0);
    CHECK(SDL_wcscmp(serial, L"1c:1c:1c:00:00:01") == 0);

    /* The strings are valid until the device is closed, so they can't be replaced by new ones */
    for (i = 0; i < 3; ++i) {
        CHECK(SDL_hid_get_device_info(dev) == info);
        CHECK(info->path == path);
        CHECK(info->manufacturer_string == manufacturer);
        CHECK(info->product_string == product);
        CHECK(info->serial_number == serial);
    }
    CloseDevice(dev);
}

static void CheckProductString(const char *uevent, const wchar_t *expected)
{
    FakeDevice *device = PlugDevice(0, uevent, gamepad_descriptor, sizeof(gamepad_descriptor));
    SDL_hid_device_info *devs;

    devs = SDL_hid_enumerate(0, 0);
    REQUIRE(devs != NULL);
    CHECK(SDL_wcscmp(devs->product_string, expected) == 0);
    SDL_hid_free_enumeration(devs);

    device->usb_product = SDL_strstr(uevent, "HID_NAME=") + 9;
    devs = SDL_hid_enumerate(0, 0);
    REQUIRE(devs != NULL);
    CHECK(SDL_wcscmp(devs->product_string, expected) == 0);
    SDL_hid_free_enumeration(devs);
}

static void non_ascii_strings(void)
{
    static const char *locales[] = { "C", "C.UTF-8" };
    int i;

    InitHIDAPI();
    for (i = 0; i < SDL_arraysize(locales); ++i) {
        if (!setlocale(LC_ALL, locales[i])) {
            continue;
        }
        CheckProductString("HID_ID=0003:0000054C:000009CC\nHID_UNIQ=\nHID_NAME=Pad", L"Pad");
        CheckProductString("HID_ID=0003:0000054C:000009CC\nHID_UNIQ=\nHID_NAME=", L"");
        CheckProductString("HID_ID=0003:0000054C:000009CC\nHID_UNIQ=\nHID_NAME=Man\xC3\xA8tte \xE7\x84\xA1\xE7\xB7\x9A \xF0\x9F\x8E\xAE!", L"Man\x00E8" L"tte \x7121\x7DDA \x1F3AE!");
        CheckProductString("HID_ID=0003:0000054C:000009CC\nHID_UNIQ=\nHID_NAME=Bad \xFF name", L"Bad \xFFFD name");
    }
    QuitHIDAPI();
}

static void CheckManufacturer(const SDL_hid_device_info *dev, const wchar_t *expected)
{
    REQUIRE(dev != NULL);
    if (expected) {
        CHECK(dev->manufacturer_string != NULL && SDL_wcscmp(dev->manufacturer_string, expected) == 0);
    } else {
        CHECK(dev->manufacturer_string == NULL);
    }
}

static void manufacturer_from_database(void)
{
    SDL_hid_device_info *devs;

    PlugDevice(0, "HID_ID=0003:0000054C:000009CC\nHID_NAME=Pad\nHID_UNIQ=\n", gamepad_descriptor, sizeof(gamepad_descriptor))->usb_product = "Pad";
    PlugDevice(1, "HID_ID=0003:0000057E:00002009\nHID_NAME=Pro Controller\nHID_UNIQ=\n", gamepad_descriptor, sizeof(gamepad_descriptor))->usb_product = "Pro Controller";
    InitHIDAPI();

    devs = SDL_hid_enumerate(0, 0);
    CheckManufacturer(devs, L"Sony Corp.");
    CheckManufacturer(devs->next, L"Nintendo Co., Ltd");
    CHECK(devs->next->next == NULL);
    SDL_hid_free_enumeration(devs);

    devs = SDL_hid_enumerate(0x057E, 0);
    CheckManufacturer(devs, L"Nintendo Co., Ltd");
    SDL_hid_free_enumeration(devs);

    PlugDevice(1, "HID_ID=0003:00001209:00000001\nHID_NAME=Unknown\nHID_UNIQ=\n", gamepad_descriptor, sizeof(gamepad_descriptor))->usb_product = "Unknown";
    devs = SDL_hid_enumerate(0x1209, 0);
    CheckManufacturer(devs, NULL);
    SDL_hid_free_enumeration(devs);
    QuitHIDAPI();
}

static void manufacturer_for_all_usages(void)
{
    SDL_hid_device_info *devs;

    PlugDevice(0, "HID_ID=0003:0000054C:000009CC\nHID_NAME=Pad\nHID_UNIQ=\n", combined_descriptor, sizeof(combined_descriptor))->usb_product = "Pad";
    SDL_SetHint(SDL_HINT_HIDAPI_ENUMERATE_ONLY_CONTROLLERS, "0");
    InitHIDAPI();

    devs = SDL_hid_enumerate(0, 0);
    CheckManufacturer(devs, L"Sony Corp.");
    CheckManufacturer(devs->next, L"Sony Corp.");
    CheckManufacturer(devs->next->next, L"Sony Corp.");
    CHECK(devs->next->next->next == NULL);
    SDL_hid_free_enumeration(devs);
    QuitHIDAPI();
}

static SDL_calloc_func original_calloc;
static int num_failed;

/* There is no memory for the SDL_hid_device, but the backend has allocated its own data by then */
static void *SDLCALL FailingCalloc(size_t nmemb, size_t size)
{
    if (size == sizeof(struct SDL_hid_device)) {
        ++num_failed;
        return NULL;
    }
    return original_calloc(nmemb, size);
}

static void open_out_of_memory(void)
{
    FakeDevice *device = PlugDevice(0, "HID_ID=0005:0000054C:000009CC\nHID_NAME=Pad\nHID_UNIQ=p1\n", gamepad_descriptor, sizeof(gamepad_descriptor));
    SDL_malloc_func original_malloc;
    SDL_realloc_func original_realloc;
    SDL_free_func original_free;

    InitHIDAPI();
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(original_malloc, FailingCalloc, original_realloc, original_free);
    CHECK(SDL_hid_open_path(device->node) == NULL);
    CHECK(SDL_GetError()[0] != '\0');
    CHECK_INT(num_failed, 1);
    CHECK_INT(device->num_open, 0);
    CHECK(SDL_hid_open(0x054C, 0x09CC, NULL) == NULL);
    CHECK(SDL_GetError()[0] != '\0');
    CHECK_INT(num_failed, 2);
    CHECK_INT(device->num_open, 0);
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    QuitHIDAPI();
}

static void *OpenFirstDevice(void)
{
    return SDL_hid_open_path(fake_devices[0].node);
}

/* See ../objects */
static void full_object_table(void)
{
    PlugDevice(0, "HID_ID=0005:0000054C:000009CC\nHID_NAME=Pad\nHID_UNIQ=p1\n", gamepad_descriptor, sizeof(gamepad_descriptor));
    InitHIDAPI();

    FillObjectTable(0);
    CheckCreateFails(OpenFirstDevice);
    CHECK_INT(fake_devices[0].num_open, 0);
    EmptyObjectTable();

    CloseDevice(OpenFirstDevice());
}

static const RegressionCase cases[] = {
    { "ble_feature_report", ble_feature_report },
    { "usb_feature_report", usb_feature_report },
    { "info_of_filtered_device", info_of_filtered_device },
    { "enumerate_filtered_usages", enumerate_filtered_usages },
    { "device_info_strings", device_info_strings },
    { "non_ascii_strings", non_ascii_strings },
    { "manufacturer_from_database", manufacturer_from_database },
    { "manufacturer_for_all_usages", manufacturer_for_all_usages },
    { "open_out_of_memory", open_out_of_memory },
    { "full_object_table", full_object_table },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
