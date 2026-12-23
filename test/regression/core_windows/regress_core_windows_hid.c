/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* What SDL reads about HID devices from the configuration manager of Windows, with a fake device */

#include "../../../src/core/windows/SDL_hid.c"

#include <initguid.h>
#include <devpkey.h>

#include "../regression.h"

#define DEVICE_PATH     "\\\\?\\HID#VID_1234&PID_5678#1&2&3&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}"
#define DEVICE_INSTANCE L"HID\\VID_1234&PID_5678\\1&2&3&0000"
#define DEVICE_NODE     42

/* The filter drivers, two strings and the end of the list */
typedef WCHAR FilterList[32];

static const FilterList *upper_filters;
static const FilterList *lower_filters;

static bool IsKey(const DEVPROPKEY *a, const DEVPROPKEY *b)
{
    return a->pid == b->pid && SDL_memcmp(&a->fmtid, &b->fmtid, sizeof(a->fmtid)) == 0;
}

static DWORD StoreProperty(DEVPROPTYPE type, const void *value, ULONG value_size, DEVPROPTYPE *out_type, PBYTE buffer, PULONG size)
{
    const ULONG buffer_size = *size;

    *out_type = type;
    *size = value_size;
    if (buffer_size < value_size) {
        return CR_BUFFER_SMALL;
    }
    SDL_memcpy(buffer, value, value_size);
    return CR_SUCCESS;
}

static DWORD WINAPI FakeGetDeviceInterfaceProperty(LPCWSTR path, const DEVPROPKEY *key, DEVPROPTYPE *type, PBYTE buffer, PULONG size, ULONG flags)
{
    CHECK(IsKey(key, &DEVPKEY_Device_InstanceId));
    return StoreProperty(DEVPROP_TYPE_STRING, DEVICE_INSTANCE, sizeof(DEVICE_INSTANCE), type, buffer, size);
}

static DWORD WINAPI FakeLocateDevNode(PDWORD node, WCHAR *instance, ULONG flags)
{
    CHECK(SDL_wcscmp(instance, DEVICE_INSTANCE) == 0);
    *node = DEVICE_NODE;
    return CR_SUCCESS;
}

static DWORD WINAPI FakeGetDevNodeProperty(DWORD node, const DEVPROPKEY *key, DEVPROPTYPE *type, PBYTE buffer, PULONG size, ULONG flags)
{
    CHECK_INT(node, DEVICE_NODE);
    if (upper_filters && IsKey(key, &DEVPKEY_Device_UpperFilters)) {
        return StoreProperty(DEVPROP_TYPE_STRING_LIST, *upper_filters, sizeof(*upper_filters), type, buffer, size);
    }
    if (lower_filters && IsKey(key, &DEVPKEY_Device_LowerFilters)) {
        return StoreProperty(DEVPROP_TYPE_STRING_LIST, *lower_filters, sizeof(*lower_filters), type, buffer, size);
    }
    return 0x25; /* CR_NO_SUCH_VALUE */
}

/* Controllers that work with XInput have the driver xinputhid as an upper filter */
static void xinputhid_filter(void)
{
    static const FilterList xinputhid = L"xinputhid\0";
    static const FilterList two_filters = L"otherfilter\0XInputHID\0";
    static const FilterList other_filter = L"otherfilter\0";

    REQUIRE(WIN_LoadCfgMgr32());
    SDL_CM_Get_Device_Interface_PropertyW = FakeGetDeviceInterfaceProperty;
    SDL_CM_Locate_DevNodeW = FakeLocateDevNode;
    SDL_CM_Get_DevNode_PropertyW = FakeGetDevNodeProperty;

    CHECK(!WIN_IsXInputHIDInterfacePath(DEVICE_PATH));

    upper_filters = &xinputhid;
    CHECK(WIN_IsXInputHIDInterfacePath(DEVICE_PATH));

    upper_filters = &two_filters;
    lower_filters = &other_filter;
    CHECK(WIN_IsXInputHIDInterfacePath(DEVICE_PATH));

    upper_filters = &other_filter;
    CHECK(!WIN_IsXInputHIDInterfacePath(DEVICE_PATH));

    upper_filters = NULL;
    lower_filters = &xinputhid;
    CHECK(!WIN_IsXInputHIDInterfacePath(DEVICE_PATH));
}

static const RegressionCase cases[] = {
    { "xinputhid_filter", xinputhid_filter },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
