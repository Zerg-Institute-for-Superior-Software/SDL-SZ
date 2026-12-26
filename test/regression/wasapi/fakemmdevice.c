/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "SDL_internal.h"

#include "fakemmdevice.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ENDPOINTS 8
#define PERIOD_MS     10
#define PERIOD_FRAMES 480
#define BUFFER_FRAMES (2 * PERIOD_FRAMES)

/* The object that contains an interface */
#define CONTAINER(iface, type, member) ((type *)((BYTE *)(iface) - offsetof(type, member)))

static const IID iid_IMMEndpoint = { 0x1be09788, 0x6894, 0x4089, { 0x85, 0x86, 0x9a, 0x2a, 0x6c, 0x26, 0x5a, 0xc5 } };
static const IID iid_IAudioRenderClient = { 0xf294acfc, 0x3146, 0x4483, { 0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2 } };
static const IID iid_IAudioCaptureClient = { 0xc8adbd64, 0xe71e, 0x48a0, { 0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17 } };
static const GUID subtype_float = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID key_friendly_name = { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } };
static const GUID key_device_format = { 0xf19f064d, 0x082c, 0x4e27, { 0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c } };

/* One stream, from IMMDevice::Activate() until everything is released */
typedef struct FakeClient
{
    IAudioClient client;
    IAudioRenderClient render;
    IAudioCaptureClient capture;
    LONG refcount;
    FakeEndpoint *endpoint;
    int generation;
    HANDLE event;
    LONG running;
    LONG has_packet;
    LONG playback_padding;
    BYTE *buffer;
    struct FakeClient *next;
} FakeClient;

FakeHooks fake_hooks;
SDL_AtomicInt fake_unknown_ids;
SDL_AtomicInt fake_num_clients;

static FakeEndpoint endpoints[MAX_ENDPOINTS];
static int num_endpoints;
static FakeEndpoint *default_endpoints[2];  /* playback and recording */

static SRWLOCK clients_lock = SRWLOCK_INIT;
static FakeClient *clients;

static SRWLOCK notification_lock = SRWLOCK_INIT;
static IMMNotificationClient *notification_client;

static HRESULT STDMETHODCALLTYPE UnsupportedInterface(void **object)
{
    *object = NULL;
    return E_NOINTERFACE;
}

static HRESULT GetClientState(const FakeClient *client)
{
    FakeEndpoint *endpoint = client->endpoint;
    const HRESULT error = (HRESULT)SDL_GetAtomicInt(&endpoint->error);

    if (error) {
        return error;
    } else if (SDL_GetAtomicInt(&endpoint->unplugged) || client->generation != SDL_GetAtomicInt(&endpoint->generation)) {
        return AUDCLNT_E_DEVICE_INVALIDATED;
    }
    return S_OK;
}

static ULONG ReleaseClient(FakeClient *client)
{
    const LONG refcount = InterlockedDecrement(&client->refcount);

    if (refcount == 0) {
        FakeClient **link;

        AcquireSRWLockExclusive(&clients_lock);
        for (link = &clients; *link != client; link = &(*link)->next) {
        }
        *link = client->next;
        ReleaseSRWLockExclusive(&clients_lock);

        free(client->buffer);
        free(client);
        SDL_AddAtomicInt(&fake_num_clients, -1);
    }
    return (ULONG)refcount;
}

/* IAudioRenderClient */

static HRESULT STDMETHODCALLTYPE Render_QueryInterface(IAudioRenderClient *iface, REFIID iid, void **object)
{
    return UnsupportedInterface(object);
}

static ULONG STDMETHODCALLTYPE Render_AddRef(IAudioRenderClient *iface)
{
    return (ULONG)InterlockedIncrement(&CONTAINER(iface, FakeClient, render)->refcount);
}

static ULONG STDMETHODCALLTYPE Render_Release(IAudioRenderClient *iface)
{
    return ReleaseClient(CONTAINER(iface, FakeClient, render));
}

static HRESULT STDMETHODCALLTYPE Render_GetBuffer(IAudioRenderClient *iface, UINT32 frames, BYTE **data)
{
    FakeClient *client = CONTAINER(iface, FakeClient, render);
    const HRESULT result = GetClientState(client);

    *data = NULL;
    if (FAILED(result)) {
        return result;
    } else if (frames > BUFFER_FRAMES || (UINT32)InterlockedCompareExchange(&client->playback_padding, 0, 0) + frames > BUFFER_FRAMES) {
        return AUDCLNT_E_BUFFER_TOO_LARGE;
    }
    *data = client->buffer;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Render_ReleaseBuffer(IAudioRenderClient *iface, UINT32 frames, DWORD flags)
{
    FakeClient *client = CONTAINER(iface, FakeClient, render);
    const HRESULT result = GetClientState(client);

    if (SUCCEEDED(result)) {
        const LONG new_padding = InterlockedExchangeAdd(&client->playback_padding, (LONG)frames) + (LONG)frames;
        for (;;) {
            const int prev = SDL_GetAtomicInt(&client->endpoint->max_padding);
            if (new_padding <= prev || SDL_CompareAndSwapAtomicInt(&client->endpoint->max_padding, prev, (int)new_padding)) {
                break;
            }
        }
        SDL_AddAtomicInt(&client->endpoint->rendered, 1);
    }
    return result;
}

static IAudioRenderClientVtbl render_vtbl = {
    Render_QueryInterface,
    Render_AddRef,
    Render_Release,
    Render_GetBuffer,
    Render_ReleaseBuffer
};

/* IAudioCaptureClient */

static HRESULT STDMETHODCALLTYPE Capture_QueryInterface(IAudioCaptureClient *iface, REFIID iid, void **object)
{
    return UnsupportedInterface(object);
}

static ULONG STDMETHODCALLTYPE Capture_AddRef(IAudioCaptureClient *iface)
{
    return (ULONG)InterlockedIncrement(&CONTAINER(iface, FakeClient, capture)->refcount);
}

static ULONG STDMETHODCALLTYPE Capture_Release(IAudioCaptureClient *iface)
{
    return ReleaseClient(CONTAINER(iface, FakeClient, capture));
}

static HRESULT STDMETHODCALLTYPE Capture_GetBuffer(IAudioCaptureClient *iface, BYTE **data, UINT32 *frames, DWORD *flags, UINT64 *device_position, UINT64 *qpc_position)
{
    FakeClient *client = CONTAINER(iface, FakeClient, capture);
    HRESULT result;

    if (fake_hooks.get_capture_buffer) {
        fake_hooks.get_capture_buffer(client->endpoint);
    }
    result = GetClientState(client);
    *frames = 0;
    if (FAILED(result)) {
        return result;
    } else if (!InterlockedExchange(&client->has_packet, 0)) {
        return AUDCLNT_S_BUFFER_EMPTY;
    }
    *data = client->buffer;
    *frames = PERIOD_FRAMES;
    *flags = 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Capture_ReleaseBuffer(IAudioCaptureClient *iface, UINT32 frames)
{
    return GetClientState(CONTAINER(iface, FakeClient, capture));
}

static HRESULT STDMETHODCALLTYPE Capture_GetNextPacketSize(IAudioCaptureClient *iface, UINT32 *frames)
{
    FakeClient *client = CONTAINER(iface, FakeClient, capture);

    *frames = InterlockedCompareExchange(&client->has_packet, 0, 0) ? PERIOD_FRAMES : 0;
    return GetClientState(client);
}

static IAudioCaptureClientVtbl capture_vtbl = {
    Capture_QueryInterface,
    Capture_AddRef,
    Capture_Release,
    Capture_GetBuffer,
    Capture_ReleaseBuffer,
    Capture_GetNextPacketSize
};

/* IAudioClient */

static HRESULT STDMETHODCALLTYPE Client_QueryInterface(IAudioClient *iface, REFIID iid, void **object)
{
    return UnsupportedInterface(object);  /* like Windows 7, without IAudioClient2 and IAudioClient3 */
}

static ULONG STDMETHODCALLTYPE Client_AddRef(IAudioClient *iface)
{
    return (ULONG)InterlockedIncrement(&CONTAINER(iface, FakeClient, client)->refcount);
}

static ULONG STDMETHODCALLTYPE Client_Release(IAudioClient *iface)
{
    return ReleaseClient(CONTAINER(iface, FakeClient, client));
}

static HRESULT STDMETHODCALLTYPE Client_Initialize(IAudioClient *iface, AUDCLNT_SHAREMODE sharemode, DWORD flags, REFERENCE_TIME duration, REFERENCE_TIME period, const WAVEFORMATEX *format, LPCGUID session)
{
    FakeClient *client = CONTAINER(iface, FakeClient, client);
    const HRESULT result = GetClientState(client);

    if (SUCCEEDED(result)) {
        client->buffer = (BYTE *)calloc(BUFFER_FRAMES, format->nBlockAlign);
        return client->buffer ? S_OK : E_OUTOFMEMORY;
    }
    return result;
}

static HRESULT STDMETHODCALLTYPE Client_GetBufferSize(IAudioClient *iface, UINT32 *frames)
{
    *frames = BUFFER_FRAMES;
    return GetClientState(CONTAINER(iface, FakeClient, client));
}

static HRESULT STDMETHODCALLTYPE Client_GetStreamLatency(IAudioClient *iface, REFERENCE_TIME *latency)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Client_GetCurrentPadding(IAudioClient *iface, UINT32 *frames)
{
    FakeClient *client = CONTAINER(iface, FakeClient, client);

    if (fake_hooks.get_current_padding) {
        fake_hooks.get_current_padding(client->endpoint);
    }
    if (client->endpoint->flow == eCapture) {
        *frames = InterlockedCompareExchange(&client->has_packet, 0, 0) ? PERIOD_FRAMES : 0;
    } else {
        const LONG pad = InterlockedCompareExchange(&client->playback_padding, 0, 0);
        *frames = (pad > 0) ? (UINT32)pad : 0;
    }
    return GetClientState(client);
}

static HRESULT STDMETHODCALLTYPE Client_IsFormatSupported(IAudioClient *iface, AUDCLNT_SHAREMODE sharemode, const WAVEFORMATEX *format, WAVEFORMATEX **closest)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Client_GetMixFormat(IAudioClient *iface, WAVEFORMATEX **result_format)
{
    FakeClient *client = CONTAINER(iface, FakeClient, client);
    const HRESULT result = GetClientState(client);
    WAVEFORMATEXTENSIBLE *format;

    *result_format = NULL;
    if (FAILED(result)) {
        return result;
    }
    format = (WAVEFORMATEXTENSIBLE *)CoTaskMemAlloc(sizeof(*format));
    if (!format) {
        return E_OUTOFMEMORY;
    }
    memset(format, 0, sizeof(*format));
    format->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format->Format.nChannels = (WORD)SDL_GetAtomicInt(&client->endpoint->channels);
    format->Format.nSamplesPerSec = PERIOD_FRAMES * 1000 / PERIOD_MS;
    format->Format.wBitsPerSample = 32;
    format->Format.nBlockAlign = format->Format.nChannels * sizeof(float);
    format->Format.nAvgBytesPerSec = format->Format.nSamplesPerSec * format->Format.nBlockAlign;
    format->Format.cbSize = sizeof(*format) - sizeof(format->Format);
    format->Samples.wValidBitsPerSample = 32;
    format->SubFormat = subtype_float;
    *result_format = &format->Format;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Client_GetDevicePeriod(IAudioClient *iface, REFERENCE_TIME *default_period, REFERENCE_TIME *minimum_period)
{
    if (default_period) {
        *default_period = PERIOD_MS * 10000;
    }
    if (minimum_period) {
        *minimum_period = PERIOD_MS * 10000;
    }
    return GetClientState(CONTAINER(iface, FakeClient, client));
}

static HRESULT STDMETHODCALLTYPE Client_Start(IAudioClient *iface)
{
    FakeClient *client = CONTAINER(iface, FakeClient, client);
    const HRESULT result = GetClientState(client);

    if (SUCCEEDED(result)) {
        InterlockedExchange(&client->running, 1);
        SDL_AddAtomicInt(&client->endpoint->started, 1);
    }
    return result;
}

static HRESULT STDMETHODCALLTYPE Client_Stop(IAudioClient *iface)
{
    InterlockedExchange(&CONTAINER(iface, FakeClient, client)->running, 0);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Client_Reset(IAudioClient *iface)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Client_SetEventHandle(IAudioClient *iface, HANDLE event)
{
    FakeClient *client = CONTAINER(iface, FakeClient, client);

    AcquireSRWLockExclusive(&clients_lock);
    client->event = event;
    ReleaseSRWLockExclusive(&clients_lock);
    return GetClientState(client);
}

static HRESULT STDMETHODCALLTYPE Client_GetService(IAudioClient *iface, REFIID iid, void **object)
{
    FakeClient *client = CONTAINER(iface, FakeClient, client);
    const HRESULT result = GetClientState(client);

    *object = NULL;
    if (FAILED(result)) {
        return result;
    } else if (memcmp(iid, &iid_IAudioRenderClient, sizeof(*iid)) == 0) {
        *object = &client->render;
    } else if (memcmp(iid, &iid_IAudioCaptureClient, sizeof(*iid)) == 0) {
        *object = &client->capture;
    } else {
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&client->refcount);
    return S_OK;
}

static IAudioClientVtbl client_vtbl = {
    Client_QueryInterface,
    Client_AddRef,
    Client_Release,
    Client_Initialize,
    Client_GetBufferSize,
    Client_GetStreamLatency,
    Client_GetCurrentPadding,
    Client_IsFormatSupported,
    Client_GetMixFormat,
    Client_GetDevicePeriod,
    Client_Start,
    Client_Stop,
    Client_Reset,
    Client_SetEventHandle,
    Client_GetService
};

/* Every period, a buffer was played and a packet was recorded */
static DWORD WINAPI AudioEngineThread(LPVOID data)
{
    for (;;) {
        FakeClient *client;

        Sleep(PERIOD_MS);
        AcquireSRWLockExclusive(&clients_lock);
        for (client = clients; client; client = client->next) {
            if (client->event && InterlockedCompareExchange(&client->running, 0, 0)) {
                if (client->endpoint->flow == eRender && SDL_GetAtomicInt(&client->endpoint->pause_engine)) {
                    continue;
                }
                if (client->endpoint->flow == eRender) {
                    LONG prev;
                    LONG next;
                    do {
                        prev = InterlockedCompareExchange(&client->playback_padding, 0, 0);
                        next = (prev > PERIOD_FRAMES) ? (prev - PERIOD_FRAMES) : 0;
                    } while (InterlockedCompareExchange(&client->playback_padding, next, prev) != prev);
                    if (prev < PERIOD_FRAMES && SDL_GetAtomicInt(&client->endpoint->rendered) > 0) {
                        SDL_AddAtomicInt(&client->endpoint->underruns, 1);
                    }
                }
                InterlockedExchange(&client->has_packet, 1);
                SetEvent(client->event);
            }
        }
        ReleaseSRWLockExclusive(&clients_lock);
    }
    return 0;  /* some compilers warn without this */
}

/* IPropertyStore */

static HRESULT STDMETHODCALLTYPE Properties_QueryInterface(IPropertyStore *iface, REFIID iid, void **object)
{
    return UnsupportedInterface(object);
}

static ULONG STDMETHODCALLTYPE Properties_AddRef(IPropertyStore *iface)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Properties_Release(IPropertyStore *iface)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE Properties_GetCount(IPropertyStore *iface, DWORD *count)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Properties_GetAt(IPropertyStore *iface, DWORD index, PROPERTYKEY *key)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Properties_GetValue(IPropertyStore *iface, REFPROPERTYKEY key, PROPVARIANT *value)
{
    FakeEndpoint *endpoint = CONTAINER(iface, FakeEndpoint, properties);

    memset(value, 0, sizeof(*value));  /* VT_EMPTY, for unknown properties */
    if (memcmp(&key->fmtid, &key_friendly_name, sizeof(key->fmtid)) == 0 && key->pid == 14) {
        value->pwszVal = (LPWSTR)CoTaskMemAlloc(sizeof(endpoint->name));
        if (!value->pwszVal) {
            return E_OUTOFMEMORY;
        }
        memcpy(value->pwszVal, endpoint->name, sizeof(endpoint->name));
        value->vt = VT_LPWSTR;
    } else if (memcmp(&key->fmtid, &key_device_format, sizeof(key->fmtid)) == 0 && key->pid == 0) {
        WAVEFORMATEXTENSIBLE *format = (WAVEFORMATEXTENSIBLE *)CoTaskMemAlloc(sizeof(*format));
        if (!format) {
            return E_OUTOFMEMORY;
        }
        memset(format, 0, sizeof(*format));
        format->Format.nChannels = (WORD)SDL_GetAtomicInt(&endpoint->channels);
        format->Format.nSamplesPerSec = PERIOD_FRAMES * 1000 / PERIOD_MS;
        value->blob.cbSize = sizeof(*format);
        value->blob.pBlobData = (BYTE *)format;
        value->vt = VT_BLOB;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Properties_SetValue(IPropertyStore *iface, REFPROPERTYKEY key, REFPROPVARIANT value)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Properties_Commit(IPropertyStore *iface)
{
    return E_NOTIMPL;
}

static IPropertyStoreVtbl properties_vtbl = {
    Properties_QueryInterface,
    Properties_AddRef,
    Properties_Release,
    Properties_GetCount,
    Properties_GetAt,
    Properties_GetValue,
    Properties_SetValue,
    Properties_Commit
};

/* IMMEndpoint */

static HRESULT STDMETHODCALLTYPE Endpoint_QueryInterface(IMMEndpoint *iface, REFIID iid, void **object)
{
    return UnsupportedInterface(object);
}

static ULONG STDMETHODCALLTYPE Endpoint_AddRef(IMMEndpoint *iface)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Endpoint_Release(IMMEndpoint *iface)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE Endpoint_GetDataFlow(IMMEndpoint *iface, EDataFlow *flow)
{
    *flow = CONTAINER(iface, FakeEndpoint, endpoint)->flow;
    return S_OK;
}

static IMMEndpointVtbl endpoint_vtbl = {
    Endpoint_QueryInterface,
    Endpoint_AddRef,
    Endpoint_Release,
    Endpoint_GetDataFlow
};

/* IMMDevice */

static HRESULT STDMETHODCALLTYPE Device_QueryInterface(IMMDevice *iface, REFIID iid, void **object)
{
    if (memcmp(iid, &iid_IMMEndpoint, sizeof(*iid)) == 0) {
        *object = &CONTAINER(iface, FakeEndpoint, device)->endpoint;
        return S_OK;
    }
    return UnsupportedInterface(object);
}

static ULONG STDMETHODCALLTYPE Device_AddRef(IMMDevice *iface)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Device_Release(IMMDevice *iface)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE Device_Activate(IMMDevice *iface, REFIID iid, DWORD context, PROPVARIANT *params, void **object)
{
    FakeEndpoint *endpoint = CONTAINER(iface, FakeEndpoint, device);
    FakeClient *client;

    *object = NULL;
    if (fake_hooks.activate) {
        fake_hooks.activate(endpoint);
    }
    {
        const HRESULT activate_err = (HRESULT)SDL_GetAtomicInt(&endpoint->activate_error);
        if (FAILED(activate_err)) {
            return activate_err;
        }
    }
    if (SDL_GetAtomicInt(&endpoint->unplugged)) {
        return AUDCLNT_E_DEVICE_INVALIDATED;
    }

    client = (FakeClient *)calloc(1, sizeof(*client));
    if (!client) {
        return E_OUTOFMEMORY;
    }
    client->client.lpVtbl = &client_vtbl;
    client->render.lpVtbl = &render_vtbl;
    client->capture.lpVtbl = &capture_vtbl;
    client->refcount = 1;
    client->endpoint = endpoint;
    client->generation = SDL_GetAtomicInt(&endpoint->generation);
    SDL_AddAtomicInt(&fake_num_clients, 1);
    SDL_AddAtomicInt(&endpoint->activated, 1);

    AcquireSRWLockExclusive(&clients_lock);
    client->next = clients;
    clients = client;
    ReleaseSRWLockExclusive(&clients_lock);

    *object = &client->client;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Device_OpenPropertyStore(IMMDevice *iface, DWORD access, IPropertyStore **properties)
{
    *properties = &CONTAINER(iface, FakeEndpoint, device)->properties;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Device_GetId(IMMDevice *iface, LPWSTR *id)
{
    FakeEndpoint *endpoint = CONTAINER(iface, FakeEndpoint, device);

    *id = (LPWSTR)CoTaskMemAlloc(sizeof(endpoint->id));
    if (!*id) {
        return E_OUTOFMEMORY;
    }
    memcpy(*id, endpoint->id, sizeof(endpoint->id));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Device_GetState(IMMDevice *iface, DWORD *state)
{
    *state = SDL_GetAtomicInt(&CONTAINER(iface, FakeEndpoint, device)->unplugged) ? DEVICE_STATE_NOTPRESENT : DEVICE_STATE_ACTIVE;
    return S_OK;
}

static IMMDeviceVtbl device_vtbl = {
    Device_QueryInterface,
    Device_AddRef,
    Device_Release,
    Device_Activate,
    Device_OpenPropertyStore,
    Device_GetId,
    Device_GetState
};

/* IMMDeviceCollection, one for each direction */

static IMMDeviceCollection collections[2];

static HRESULT STDMETHODCALLTYPE Collection_QueryInterface(IMMDeviceCollection *iface, REFIID iid, void **object)
{
    return UnsupportedInterface(object);
}

static ULONG STDMETHODCALLTYPE Collection_AddRef(IMMDeviceCollection *iface)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Collection_Release(IMMDeviceCollection *iface)
{
    return 1;
}

/* The device with this index, or NULL. The index becomes smaller by the number of devices before it. */
static FakeEndpoint *FindInCollection(IMMDeviceCollection *iface, UINT *index)
{
    const EDataFlow flow = (iface == &collections[1]) ? eCapture : eRender;
    int i;

    for (i = 0; i < num_endpoints; i++) {
        if (endpoints[i].flow == flow && !SDL_GetAtomicInt(&endpoints[i].unplugged)) {
            if (*index == 0) {
                return &endpoints[i];
            }
            --*index;
        }
    }
    return NULL;
}

static HRESULT STDMETHODCALLTYPE Collection_GetCount(IMMDeviceCollection *iface, UINT *count)
{
    UINT index = MAX_ENDPOINTS;

    FindInCollection(iface, &index);
    *count = MAX_ENDPOINTS - index;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Collection_Item(IMMDeviceCollection *iface, UINT index, IMMDevice **device)
{
    FakeEndpoint *endpoint = FindInCollection(iface, &index);

    *device = endpoint ? &endpoint->device : NULL;
    return endpoint ? S_OK : E_INVALIDARG;
}

static IMMDeviceCollectionVtbl collection_vtbl = {
    Collection_QueryInterface,
    Collection_AddRef,
    Collection_Release,
    Collection_GetCount,
    Collection_Item
};

static IMMDeviceCollection collections[2] = { { &collection_vtbl }, { &collection_vtbl } };

/* IMMDeviceEnumerator */

static HRESULT STDMETHODCALLTYPE Enumerator_QueryInterface(IMMDeviceEnumerator *iface, REFIID iid, void **object)
{
    return UnsupportedInterface(object);
}

static ULONG STDMETHODCALLTYPE Enumerator_AddRef(IMMDeviceEnumerator *iface)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Enumerator_Release(IMMDeviceEnumerator *iface)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE Enumerator_EnumAudioEndpoints(IMMDeviceEnumerator *iface, EDataFlow flow, DWORD state_mask, IMMDeviceCollection **collection)
{
    *collection = &collections[flow == eCapture];
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Enumerator_GetDefaultAudioEndpoint(IMMDeviceEnumerator *iface, EDataFlow flow, ERole role, IMMDevice **device)
{
    FakeEndpoint *endpoint = default_endpoints[flow == eCapture];

    *device = endpoint ? &endpoint->device : NULL;
    return endpoint ? S_OK : E_NOTFOUND;
}

static HRESULT STDMETHODCALLTYPE Enumerator_GetDevice(IMMDeviceEnumerator *iface, LPCWSTR id, IMMDevice **device)
{
    int i;

    *device = NULL;
    for (i = 0; i < num_endpoints; i++) {
        if (SDL_wcscmp(id, endpoints[i].id) == 0) {
            const bool found = !SDL_GetAtomicInt(&endpoints[i].not_found);
            if (fake_hooks.get_device) {
                fake_hooks.get_device(id);
            }
            if (!found) {
                return E_NOTFOUND;
            }
            *device = &endpoints[i].device;
            return S_OK;
        }
    }
    SDL_AddAtomicInt(&fake_unknown_ids, 1);
    return E_NOTFOUND;
}

static HRESULT STDMETHODCALLTYPE Enumerator_RegisterEndpointNotificationCallback(IMMDeviceEnumerator *iface, IMMNotificationClient *client)
{
    AcquireSRWLockExclusive(&notification_lock);
    notification_client = client;
    ReleaseSRWLockExclusive(&notification_lock);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Enumerator_UnregisterEndpointNotificationCallback(IMMDeviceEnumerator *iface, IMMNotificationClient *client)
{
    if (fake_hooks.unregister) {
        fake_hooks.unregister();
    }
    AcquireSRWLockExclusive(&notification_lock);  /* this waits for a callback that is running */
    notification_client = NULL;
    ReleaseSRWLockExclusive(&notification_lock);
    return S_OK;
}

static IMMDeviceEnumeratorVtbl enumerator_vtbl = {
    Enumerator_QueryInterface,
    Enumerator_AddRef,
    Enumerator_Release,
    Enumerator_EnumAudioEndpoints,
    Enumerator_GetDefaultAudioEndpoint,
    Enumerator_GetDevice,
    Enumerator_RegisterEndpointNotificationCallback,
    Enumerator_UnregisterEndpointNotificationCallback
};

HRESULT WINAPI FakeCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, LPVOID *object)
{
    static IMMDeviceEnumerator enumerator = { &enumerator_vtbl };
    static HANDLE engine_thread;

    if (!engine_thread) {
        engine_thread = CreateThread(NULL, 0, AudioEngineThread, NULL, 0, NULL);
        if (!engine_thread) {
            return E_FAIL;
        }
    }
    *object = &enumerator;
    return S_OK;
}

/* What the test uses */

FakeEndpoint *FakeAddEndpoint(EDataFlow flow, const WCHAR *name)
{
    FakeEndpoint *endpoint = &endpoints[num_endpoints];

    SDL_assert_release(num_endpoints < MAX_ENDPOINTS);

    endpoint->device.lpVtbl = &device_vtbl;
    endpoint->endpoint.lpVtbl = &endpoint_vtbl;
    endpoint->properties.lpVtbl = &properties_vtbl;
    endpoint->flow = flow;
    SDL_wcslcpy(endpoint->name, name, SDL_arraysize(endpoint->name));
    SDL_wcslcpy(endpoint->id, L"{0.0.0.00000000}.", SDL_arraysize(endpoint->id));
    SDL_wcslcat(endpoint->id, name, SDL_arraysize(endpoint->id));
    SDL_SetAtomicInt(&endpoint->channels, 2);
    if (!default_endpoints[flow == eCapture]) {
        default_endpoints[flow == eCapture] = endpoint;
    }
    num_endpoints++;
    return endpoint;
}

typedef struct Notification
{
    FakeEndpoint *endpoint;
    DWORD state;  /* 0 if the default device changed */
} Notification;

static DWORD WINAPI NotificationThread(LPVOID data)
{
    Notification *notification = (Notification *)data;
    FakeEndpoint *endpoint = notification->endpoint;

    AcquireSRWLockShared(&notification_lock);
    if (notification_client) {
        if (notification->state) {
            IMMNotificationClient_OnDeviceStateChanged(notification_client, endpoint->id, notification->state);
        } else {
            IMMNotificationClient_OnDefaultDeviceChanged(notification_client, endpoint->flow, eConsole, endpoint->id);
            IMMNotificationClient_OnDefaultDeviceChanged(notification_client, endpoint->flow, eMultimedia, endpoint->id);
            IMMNotificationClient_OnDefaultDeviceChanged(notification_client, endpoint->flow, eCommunications, endpoint->id);
        }
    }
    ReleaseSRWLockShared(&notification_lock);
    free(notification);
    return 0;
}

static bool Notify(FakeEndpoint *endpoint, DWORD state)
{
    Notification *notification = (Notification *)malloc(sizeof(*notification));
    HANDLE thread;
    DWORD result;

    if (!notification) {
        return false;
    }
    notification->endpoint = endpoint;
    notification->state = state;
    thread = CreateThread(NULL, 0, NotificationThread, notification, 0, NULL);
    if (!thread) {
        free(notification);
        return false;
    }
    result = WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    return (result == WAIT_OBJECT_0);
}

bool FakeNotifyDefaultDevice(FakeEndpoint *endpoint)
{
    default_endpoints[endpoint->flow == eCapture] = endpoint;
    return Notify(endpoint, 0);
}

bool FakeNotifyDeviceState(FakeEndpoint *endpoint, DWORD state)
{
    SDL_SetAtomicInt(&endpoint->unplugged, state != DEVICE_STATE_ACTIVE);
    return Notify(endpoint, state);
}
