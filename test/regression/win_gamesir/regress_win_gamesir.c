/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The HIDAPI driver for GameSir controllers on Windows, where it opens a second interface of the
 * controller. It is built against fakes of SDL_hid_*() and of the functions of Windows that find
 * and describe HID devices. */
#include "SDL_internal.h"

#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>

#include "joystick/SDL_sysjoystick.h"
#include "joystick/usb_ids.h"
#include "joystick/hidapi/SDL_hidapijoystick_c.h"

typedef struct FakeInterface
{
    const char *path;
    const char *container_id;
    int interface_number;
    Uint16 usage; /* 0 if SDL_hid_enumerate() leaves it out, because it isn't a gamepad */
    USHORT report_length;
} FakeInterface;

/* All interfaces, the last one has no path */
static const FakeInterface *fake_interfaces;

static const FakeInterface *fake_last_write;
static const FakeInterface *fake_last_read;

static const FakeInterface *FindInterface(const char *path)
{
    const FakeInterface *i;

    for (i = fake_interfaces; i->path; ++i) {
        if (SDL_strcmp(i->path, path) == 0) {
            return i;
        }
    }
    return NULL;
}

static char *FakeGetContainerID(const char *path)
{
    const FakeInterface *i = FindInterface(path);
    return (i && i->container_id) ? SDL_strdup(i->container_id) : NULL;
}

static SDL_hid_device_info *FakeEnumerate(unsigned short vendor_id, unsigned short product_id)
{
    SDL_hid_device_info *devs = NULL;
    SDL_hid_device_info **next = &devs;
    const FakeInterface *i;

    for (i = fake_interfaces; i->path; ++i) {
        if (i->usage) {
            SDL_hid_device_info *info = (SDL_hid_device_info *)SDL_calloc(1, sizeof(*info));
            info->path = SDL_strdup(i->path);
            info->vendor_id = vendor_id;
            info->product_id = product_id;
            info->interface_number = i->interface_number;
            info->usage_page = USB_USAGEPAGE_GENERIC_DESKTOP;
            info->usage = i->usage;
            *next = info;
            next = &info->next;
        }
    }
    return devs;
}

static void FakeFreeEnumeration(SDL_hid_device_info *devs)
{
    while (devs) {
        SDL_hid_device_info *next = devs->next;
        SDL_free(devs->path);
        SDL_free(devs);
        devs = next;
    }
}

static SDL_hid_device *FakeOpenPath(const char *path)
{
    return (SDL_hid_device *)FindInterface(path);
}

static int FakeClose(SDL_hid_device *device)
{
    return 0;
}

static int FakeWrite(SDL_hid_device *device, const unsigned char *data, size_t length)
{
    fake_last_write = (const FakeInterface *)device;
    return (int)length;
}

static int FakeReadTimeout(SDL_hid_device *device, unsigned char *data, size_t length, int milliseconds)
{
    fake_last_read = (const FakeInterface *)device;
    return 0;
}

static bool FakeJoystickConnected(SDL_HIDAPI_Device *device, SDL_JoystickID *id)
{
    return true;
}

static HDEVINFO WINAPI FakeGetClassDevs(const GUID *guid, PCSTR enumerator, HWND parent, DWORD flags)
{
    return (HDEVINFO)fake_interfaces;
}

static BOOL WINAPI FakeEnumDeviceInterfaces(HDEVINFO set, PSP_DEVINFO_DATA info, const GUID *guid, DWORD index, PSP_DEVICE_INTERFACE_DATA data)
{
    data->Reserved = (ULONG_PTR)&fake_interfaces[index];
    return fake_interfaces[index].path != NULL;
}

static BOOL WINAPI FakeGetDeviceInterfaceDetail(HDEVINFO set, PSP_DEVICE_INTERFACE_DATA data, PSP_DEVICE_INTERFACE_DETAIL_DATA_A detail, DWORD size, PDWORD required, PSP_DEVINFO_DATA info)
{
    const char *path = ((const FakeInterface *)data->Reserved)->path;
    const DWORD needed = (DWORD)(offsetof(SP_DEVICE_INTERFACE_DETAIL_DATA_A, DevicePath) + SDL_strlen(path) + 1);

    if (required) {
        *required = needed;
    }
    if (!detail || size < needed) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    SDL_memcpy(detail->DevicePath, path, SDL_strlen(path) + 1);
    return TRUE;
}

static BOOL WINAPI FakeDestroyDeviceInfoList(HDEVINFO set)
{
    return TRUE;
}

static HANDLE WINAPI FakeCreateFile(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD disposition, DWORD flags, HANDLE file)
{
    const FakeInterface *i = FindInterface(path);
    return i ? (HANDLE)i : INVALID_HANDLE_VALUE;
}

static BOOL WINAPI FakeCloseHandle(HANDLE handle)
{
    return TRUE;
}

static BOOLEAN WINAPI FakeGetAttributes(HANDLE handle, PHIDD_ATTRIBUTES attributes)
{
    attributes->VendorID = USB_VENDOR_GAMESIR;
    attributes->ProductID = USB_PRODUCT_GAMESIR_GAMEPAD_G7_PRO_8K;
    return TRUE;
}

static BOOLEAN WINAPI FakeGetPreparsedData(HANDLE handle, PHIDP_PREPARSED_DATA *data)
{
    *data = (PHIDP_PREPARSED_DATA)handle;
    return TRUE;
}

static BOOLEAN WINAPI FakeFreePreparsedData(PHIDP_PREPARSED_DATA data)
{
    return TRUE;
}

static NTSTATUS WINAPI FakeGetCaps(PHIDP_PREPARSED_DATA data, PHIDP_CAPS caps)
{
    SDL_zerop(caps);
    caps->InputReportByteLength = ((const FakeInterface *)data)->report_length;
    caps->OutputReportByteLength = caps->InputReportByteLength;
    return HIDP_STATUS_SUCCESS;
}

#undef SDL_hid_enumerate
#undef SDL_hid_free_enumeration
#undef SDL_hid_open_path
#undef SDL_hid_close
#undef SDL_hid_write
#undef SDL_hid_read_timeout
#undef SetupDiGetClassDevs
#undef SetupDiGetDeviceInterfaceDetail
#undef CreateFile
#define SDL_hid_enumerate                   FakeEnumerate
#define SDL_hid_free_enumeration            FakeFreeEnumeration
#define SDL_hid_open_path                   FakeOpenPath
#define SDL_hid_close                       FakeClose
#define SDL_hid_write                       FakeWrite
#define SDL_hid_read_timeout                FakeReadTimeout
#define HIDAPI_JoystickConnected            FakeJoystickConnected
#define WIN_GetContainerIDFromInterfacePath FakeGetContainerID
#define SetupDiGetClassDevs                 FakeGetClassDevs
#define SetupDiEnumDeviceInterfaces         FakeEnumDeviceInterfaces
#define SetupDiGetDeviceInterfaceDetail     FakeGetDeviceInterfaceDetail
#define SetupDiDestroyDeviceInfoList        FakeDestroyDeviceInfoList
#define CreateFile                          FakeCreateFile
#define CloseHandle                         FakeCloseHandle
#define HidD_GetAttributes                  FakeGetAttributes
#define HidD_GetPreparsedData               FakeGetPreparsedData
#define HidD_FreePreparsedData              FakeFreePreparsedData
#define HidP_GetCaps                        FakeGetCaps

#include "joystick/hidapi/SDL_hidapi_gamesir.c"

#include "regression.h"

#define PATH "\\\\?\\hid#vid_3537&pid_10b8"

static void CheckPath(const char *what, const FakeInterface *actual, const char *expected)
{
    const char *path = actual ? actual->path : "nothing";

    if (SDL_strcmp(path, expected) != 0) {
        printf("%s goes to %s, expected %s\n", what, path, expected);
        CHECK(!"the right controller is used");
    }
}

/* Checks a controller that SDL has found at "path", and that should be used through "output_path" */
static void CheckController(const char *path, const char *output_path)
{
    const FakeInterface *i = FindInterface(path);
    SDL_HIDAPI_Device device;

    SDL_zero(device);
    device.name = SDL_strdup("fake");
    device.path = SDL_strdup(path);
    device.vendor_id = USB_VENDOR_GAMESIR;
    device.product_id = USB_PRODUCT_GAMESIR_GAMEPAD_G7_PRO_8K;
    device.interface_number = i->interface_number;
    device.usage_page = USB_USAGEPAGE_GENERIC_DESKTOP;
    device.usage = i->usage;
    device.is_bluetooth = (i->interface_number == -1);
    device.dev = FakeOpenPath(path);

    fake_last_write = NULL;
    fake_last_read = NULL;
    CHECK(SDL_HIDAPI_DriverGameSir.InitDevice(&device));
    CHECK(SDL_HIDAPI_DriverGameSir.RumbleJoystick(&device, NULL, 0xFFFF, 0xFFFF));
    CheckPath("rumble", fake_last_write, output_path);
    CHECK(SDL_HIDAPI_DriverGameSir.UpdateDevice(&device));
    CheckPath("reading input", fake_last_read, output_path);
    SDL_HIDAPI_DriverGameSir.FreeDevice(&device);

    SDL_free(device.name);
    SDL_free(device.path);
}

static void two_usb_controllers(void)
{
    static const FakeInterface interfaces[] = {
        { PATH "&mi_01#1", "{1}", 1, USB_USAGE_GENERIC_GAMEPAD, 64 },
        { PATH "&mi_01#2", "{2}", 1, USB_USAGE_GENERIC_GAMEPAD, 64 },
        { NULL }
    };

    fake_interfaces = interfaces;
    CheckController(PATH "&mi_01#1", PATH "&mi_01#1");
    CheckController(PATH "&mi_01#2", PATH "&mi_01#2");
}

static void two_bluetooth_controllers(void)
{
    static const FakeInterface interfaces[] = {
        { PATH "#1", "{1}", -1, USB_USAGE_GENERIC_GAMEPAD, 64 },
        { PATH "#2", "{2}", -1, USB_USAGE_GENERIC_GAMEPAD, 64 },
        { NULL }
    };

    fake_interfaces = interfaces;
    CheckController(PATH "#1", PATH "#1");
    CheckController(PATH "#2", PATH "#2");
}

/* The output reports are in another collection than the gamepad */
static void two_controllers_with_collections(void)
{
    static const FakeInterface interfaces[] = {
        { PATH "&mi_00&col01#1", "{1}", 0, USB_USAGE_GENERIC_GAMEPAD, 9 },
        { PATH "&mi_00&col02#1", "{1}", 0, 0, 64 },
        { PATH "&mi_00&col01#2", "{2}", 0, USB_USAGE_GENERIC_GAMEPAD, 9 },
        { PATH "&mi_00&col02#2", "{2}", 0, 0, 64 },
        { NULL }
    };

    fake_interfaces = interfaces;
    CheckController(PATH "&mi_00&col01#1", PATH "&mi_00&col02#1");
    CheckController(PATH "&mi_00&col01#2", PATH "&mi_00&col02#2");
}

/* Windows doesn't have a usable container ID for every device */
static void controllers_without_container_id(void)
{
    static const FakeInterface usb[] = {
        { PATH "&mi_01#1", NULL, 1, USB_USAGE_GENERIC_GAMEPAD, 64 },
        { PATH "&mi_01#2", NULL, 1, USB_USAGE_GENERIC_GAMEPAD, 64 },
        { NULL }
    };
    static const FakeInterface collections[] = {
        { PATH "&mi_00&col01#1", NULL, 0, USB_USAGE_GENERIC_GAMEPAD, 9 },
        { PATH "&mi_00&col02#1", NULL, 0, 0, 64 },
        { NULL }
    };

    fake_interfaces = usb;
    CheckController(PATH "&mi_01#1", PATH "&mi_01#1");
    CheckController(PATH "&mi_01#2", PATH "&mi_01#2");

    fake_interfaces = collections;
    CheckController(PATH "&mi_00&col01#1", PATH "&mi_00&col02#1");
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "two_usb_controllers", two_usb_controllers },
        { "two_bluetooth_controllers", two_bluetooth_controllers },
        { "two_controllers_with_collections", two_controllers_with_collections },
        { "controllers_without_container_id", controllers_without_container_id },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
