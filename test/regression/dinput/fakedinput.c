/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "redirect.h"
#include "fakedinput.h"

#include <stdlib.h>
#include <string.h>

#define IDLE_STATE { .rgdwPOV = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF } }

typedef struct FakeInstance
{
    IDirectInputDevice8W iface;
    LONG refcount;
    FakeDevice *device;
} FakeInstance;

typedef struct FakeEffect
{
    IDirectInputEffect iface;
    LONG refcount;
} FakeEffect;

FakeDevice fake_wheel = {
    .name = L"Fake Wheel",
    .product = 0x0101,
    .dev_class = DI8DEVCLASS_GAMECTRL,
    .dev_type = DIDEVTYPE_HID | (DI8DEVTYPEDRIVING_COMBINEDPEDALS << 8) | DI8DEVTYPE_DRIVING,
    .num_povs = 1,
    .num_buttons = 4,
    .attached = true,
    .state = IDLE_STATE
};

FakeDevice fake_mouse = {
    .name = L"Fake Mouse",
    .product = 0x0202,
    .dev_class = DI8DEVCLASS_POINTER,
    .dev_type = DIDEVTYPE_HID | (DI8DEVTYPEMOUSE_TRADITIONAL << 8) | DI8DEVTYPE_MOUSE,
    .num_buttons = 3,
    .state = IDLE_STATE
};

int fake_num_devices;
int fake_num_effects;
DIEFFECT fake_last_effect;

static FakeDevice *devices[] = { &fake_wheel, &fake_mouse };
static WCHAR interface_generation = L'A';

void FakeDInput_Attach(FakeDevice *device, bool attached)
{
    device->attached = attached;
    ++interface_generation;
}

void FakeDInput_SetValue(FakeDevice *device, DWORD offset, DWORD value)
{
    DIDEVICEOBJECTDATA *event = &device->events[device->num_events++];

    if (device->num_events > SDL_arraysize(device->events)) {
        SDL_Log("The test changed too many values");
        abort();
    }
    memset(event, 0, sizeof(*event));
    event->dwOfs = offset;
    event->dwData = value;
    if (offset >= DIJOFS_BUTTON(0) && offset < DIJOFS_BUTTON(SDL_arraysize(device->state.rgbButtons))) {
        device->state.rgbButtons[offset - DIJOFS_BUTTON(0)] = (BYTE)value;
    } else {
        memcpy((BYTE *)&device->state + offset, &value, sizeof(value));
    }
}

/* Only has to be different after something was plugged in or out */
WCHAR *FakeGetHIDDeviceInterfaces(ULONG *length)
{
    WCHAR *list = (WCHAR *)SDL_calloc(3, sizeof(*list));

    if (list) {
        list[0] = interface_generation;
        *length = 3;
    }
    return list;
}

static GUID GetInstanceGUID(const FakeDevice *device)
{
    GUID guid = { 0, 0x1234, 0x5678, { 1, 2, 3, 4, 5, 6, 7, 8 } };

    guid.Data1 = device->product;
    return guid;
}

static void GetInstance(const FakeDevice *device, DIDEVICEINSTANCEW *instance)
{
    memset(instance, 0, sizeof(*instance));
    instance->dwSize = sizeof(*instance);
    instance->guidInstance = GetInstanceGUID(device);
    instance->guidProduct = instance->guidInstance;
    instance->dwDevType = device->dev_type;
    SDL_wcslcpy(instance->tszInstanceName, device->name, SDL_arraysize(instance->tszInstanceName));
    SDL_wcslcpy(instance->tszProductName, device->name, SDL_arraysize(instance->tszProductName));
}

/* IDirectInputEffect */

static ULONG WINAPI Effect_AddRef(IDirectInputEffect *iface)
{
    FakeEffect *effect = (FakeEffect *)iface;
    return (ULONG)++effect->refcount;
}

static ULONG WINAPI Effect_Release(IDirectInputEffect *iface)
{
    FakeEffect *effect = (FakeEffect *)iface;
    const LONG refcount = --effect->refcount;

    if (refcount == 0) {
        free(effect);
        --fake_num_effects;
    }
    return (ULONG)refcount;
}

static HRESULT WINAPI Effect_SetParameters(IDirectInputEffect *iface, LPCDIEFFECT params, DWORD flags)
{
    return DI_OK;
}

static HRESULT WINAPI Effect_Start(IDirectInputEffect *iface, DWORD iterations, DWORD flags)
{
    return DI_OK;
}

static HRESULT WINAPI Effect_Stop(IDirectInputEffect *iface)
{
    return DI_OK;
}

/* Only removes the effect from the device, the object still belongs to the caller */
static HRESULT WINAPI Effect_Unload(IDirectInputEffect *iface)
{
    return DI_OK;
}

static IDirectInputEffectVtbl effect_vtbl = {
    .AddRef = Effect_AddRef,
    .Release = Effect_Release,
    .SetParameters = Effect_SetParameters,
    .Start = Effect_Start,
    .Stop = Effect_Stop,
    .Unload = Effect_Unload
};

/* IDirectInputDevice8 */

static FakeDevice *GetDevice(IDirectInputDevice8W *iface)
{
    return ((FakeInstance *)iface)->device;
}

static ULONG WINAPI Device_AddRef(IDirectInputDevice8W *iface)
{
    FakeInstance *instance = (FakeInstance *)iface;
    return (ULONG)++instance->refcount;
}

static ULONG WINAPI Device_Release(IDirectInputDevice8W *iface)
{
    FakeInstance *instance = (FakeInstance *)iface;
    const LONG refcount = --instance->refcount;

    if (refcount == 0) {
        free(instance);
        --fake_num_devices;
    }
    return (ULONG)refcount;
}

static HRESULT WINAPI Device_GetCapabilities(IDirectInputDevice8W *iface, LPDIDEVCAPS caps)
{
    const FakeDevice *device = GetDevice(iface);

    caps->dwFlags = DIDC_ATTACHED | DIDC_FORCEFEEDBACK;
    caps->dwDevType = device->dev_type;
    caps->dwAxes = 2 + device->num_sliders;
    caps->dwButtons = device->num_buttons;
    caps->dwPOVs = device->num_povs;
    return DI_OK;
}

static BOOL EnumObject(LPDIENUMDEVICEOBJECTSCALLBACKW callback, LPVOID userdata, const GUID *type, DWORD object_type, int instance, DWORD flags)
{
    DIDEVICEOBJECTINSTANCEW object;

    memset(&object, 0, sizeof(object));
    object.dwSize = sizeof(object);
    object.guidType = *type;
    object.dwType = object_type | DIDFT_MAKEINSTANCE(instance);
    object.dwFlags = flags;
    return callback(&object, userdata);
}

static HRESULT WINAPI Device_EnumObjects(IDirectInputDevice8W *iface, LPDIENUMDEVICEOBJECTSCALLBACKW callback, LPVOID userdata, DWORD flags)
{
    const FakeDevice *device = GetDevice(iface);
    int i;

    if (flags & DIDFT_AXIS) {
        if (!EnumObject(callback, userdata, &GUID_XAxis, DIDFT_ABSAXIS, 0, DIDOI_FFACTUATOR) ||
            !EnumObject(callback, userdata, &GUID_YAxis, DIDFT_ABSAXIS, 1, DIDOI_FFACTUATOR)) {
            return DI_OK;
        }
        for (i = 0; i < device->num_sliders; ++i) {
            if (!EnumObject(callback, userdata, &GUID_Slider, DIDFT_ABSAXIS, 2 + i, 0)) {
                return DI_OK;
            }
        }
    }
    if (flags & DIDFT_BUTTON) {
        for (i = 0; i < device->num_buttons; ++i) {
            if (!EnumObject(callback, userdata, &GUID_Button, DIDFT_PSHBUTTON, i, 0)) {
                return DI_OK;
            }
        }
    }
    if (flags & DIDFT_POV) {
        for (i = 0; i < device->num_povs; ++i) {
            if (!EnumObject(callback, userdata, &GUID_POV, DIDFT_POV, i, 0)) {
                return DI_OK;
            }
        }
    }
    return DI_OK;
}

static HRESULT WINAPI Device_GetProperty(IDirectInputDevice8W *iface, REFGUID property, LPDIPROPHEADER header)
{
    const FakeDevice *device = GetDevice(iface);

    if (property == DIPROP_GUIDANDPATH) {
        DIPROPGUIDANDPATH *result = (DIPROPGUIDANDPATH *)header;
        SDL_swprintf(result->wszPath, SDL_arraysize(result->wszPath), L"\\\\?\\hid#vid_%04x&pid_%04x#fake", FAKE_VENDOR, device->product);
        return DI_OK;
    } else if (property == DIPROP_PRODUCTNAME) {
        DIPROPSTRING *result = (DIPROPSTRING *)header;
        SDL_wcslcpy(result->wsz, device->name, SDL_arraysize(result->wsz));
        return DI_OK;
    } else if (property == DIPROP_VIDPID) {
        ((DIPROPDWORD *)header)->dwData = MAKELONG(FAKE_VENDOR, device->product);
        return DI_OK;
    }
    return DIERR_UNSUPPORTED;
}

static HRESULT WINAPI Device_SetProperty(IDirectInputDevice8W *iface, REFGUID property, LPCDIPROPHEADER header)
{
    if (property == DIPROP_BUFFERSIZE && GetDevice(iface)->polled) {
        return DI_POLLEDDEVICE;
    }
    return DI_OK;
}

static HRESULT WINAPI Device_Acquire(IDirectInputDevice8W *iface)
{
    return DI_OK;
}

static HRESULT WINAPI Device_Unacquire(IDirectInputDevice8W *iface)
{
    return DI_OK;
}

static HRESULT WINAPI Device_GetDeviceState(IDirectInputDevice8W *iface, DWORD size, LPVOID data)
{
    const FakeDevice *device = GetDevice(iface);

    if (size != sizeof(device->state)) {
        return DIERR_INVALIDPARAM;
    }
    memcpy(data, &device->state, size);
    return DI_OK;
}

static HRESULT WINAPI Device_GetDeviceData(IDirectInputDevice8W *iface, DWORD object_size, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags)
{
    FakeDevice *device = GetDevice(iface);

    if (object_size != sizeof(*data) || *count < device->num_events) {
        return DIERR_INVALIDPARAM;
    }
    memcpy(data, device->events, device->num_events * sizeof(*data));
    *count = device->num_events;
    device->num_events = 0;
    return DI_OK;
}

static HRESULT WINAPI Device_SetDataFormat(IDirectInputDevice8W *iface, LPCDIDATAFORMAT format)
{
    return (format->dwDataSize == sizeof(DIJOYSTATE2)) ? DI_OK : DIERR_INVALIDPARAM;
}

static HRESULT WINAPI Device_SetCooperativeLevel(IDirectInputDevice8W *iface, HWND hwnd, DWORD flags)
{
    return DI_OK;
}

static HRESULT WINAPI Device_GetDeviceInfo(IDirectInputDevice8W *iface, LPDIDEVICEINSTANCEW instance)
{
    if (instance->dwSize != sizeof(*instance)) {
        return DIERR_INVALIDPARAM;
    }
    GetInstance(GetDevice(iface), instance);
    return DI_OK;
}

static HRESULT WINAPI Device_CreateEffect(IDirectInputDevice8W *iface, REFGUID type, LPCDIEFFECT params, LPDIRECTINPUTEFFECT *result, LPUNKNOWN outer)
{
    FakeEffect *effect = (FakeEffect *)calloc(1, sizeof(*effect));

    if (!effect) {
        return DIERR_OUTOFMEMORY;
    }
    effect->iface.lpVtbl = &effect_vtbl;
    effect->refcount = 1;
    fake_last_effect = *params;
    ++fake_num_effects;
    *result = &effect->iface;
    return DI_OK;
}

static HRESULT WINAPI Device_EnumEffects(IDirectInputDevice8W *iface, LPDIENUMEFFECTSCALLBACKW callback, LPVOID userdata, DWORD type)
{
    const GUID *effects[] = { &GUID_ConstantForce, &GUID_Sine, &GUID_Spring, &GUID_RampForce, &GUID_CustomForce };
    size_t i;

    for (i = 0; i < SDL_arraysize(effects); ++i) {
        DIEFFECTINFOW info;

        memset(&info, 0, sizeof(info));
        info.dwSize = sizeof(info);
        info.guid = *effects[i];
        if (!callback(&info, userdata)) {
            break;
        }
    }
    return DI_OK;
}

static HRESULT WINAPI Device_SendForceFeedbackCommand(IDirectInputDevice8W *iface, DWORD flags)
{
    return DI_OK;
}

static HRESULT WINAPI Device_Poll(IDirectInputDevice8W *iface)
{
    return DI_OK;
}

static IDirectInputDevice8WVtbl device_vtbl = {
    .AddRef = Device_AddRef,
    .Release = Device_Release,
    .GetCapabilities = Device_GetCapabilities,
    .EnumObjects = Device_EnumObjects,
    .GetProperty = Device_GetProperty,
    .SetProperty = Device_SetProperty,
    .Acquire = Device_Acquire,
    .Unacquire = Device_Unacquire,
    .GetDeviceState = Device_GetDeviceState,
    .GetDeviceData = Device_GetDeviceData,
    .SetDataFormat = Device_SetDataFormat,
    .SetCooperativeLevel = Device_SetCooperativeLevel,
    .GetDeviceInfo = Device_GetDeviceInfo,
    .CreateEffect = Device_CreateEffect,
    .EnumEffects = Device_EnumEffects,
    .SendForceFeedbackCommand = Device_SendForceFeedbackCommand,
    .Poll = Device_Poll
};

/* IDirectInput8 */

static ULONG WINAPI DInput_Release(IDirectInput8W *iface)
{
    return 0;
}

static HRESULT WINAPI DInput_Initialize(IDirectInput8W *iface, HINSTANCE instance, DWORD version)
{
    return DI_OK;
}

static HRESULT WINAPI DInput_CreateDevice(IDirectInput8W *iface, REFGUID guid, LPDIRECTINPUTDEVICE8W *result, LPUNKNOWN outer)
{
    size_t i;

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        const GUID device_guid = GetInstanceGUID(devices[i]);

        if (devices[i]->attached && memcmp(guid, &device_guid, sizeof(*guid)) == 0) {
            FakeInstance *instance = (FakeInstance *)calloc(1, sizeof(*instance));

            if (!instance) {
                return DIERR_OUTOFMEMORY;
            }
            instance->iface.lpVtbl = &device_vtbl;
            instance->refcount = 1;
            instance->device = devices[i];
            devices[i]->num_events = 0;
            ++fake_num_devices;
            *result = &instance->iface;
            return DI_OK;
        }
    }
    return DIERR_DEVICENOTREG;
}

static HRESULT WINAPI DInput_EnumDevices(IDirectInput8W *iface, DWORD dev_class, LPDIENUMDEVICESCALLBACKW callback, LPVOID userdata, DWORD flags)
{
    size_t i;

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        DIDEVICEINSTANCEW instance;

        if (!devices[i]->attached || devices[i]->dev_class != dev_class) {
            continue;
        }
        GetInstance(devices[i], &instance);
        if (!callback(&instance, userdata)) {
            break;
        }
    }
    return DI_OK;
}

static IDirectInput8WVtbl dinput_vtbl = {
    .Release = DInput_Release,
    .CreateDevice = DInput_CreateDevice,
    .EnumDevices = DInput_EnumDevices,
    .Initialize = DInput_Initialize
};

HRESULT WINAPI FakeCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, LPVOID *result)
{
    static IDirectInput8W dinput = { &dinput_vtbl };

    if (memcmp(clsid, &CLSID_DirectInput8, sizeof(*clsid)) != 0) {
        *result = NULL;
        return REGDB_E_CLASSNOTREG;
    }
    *result = &dinput;
    return S_OK;
}
