/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the DirectSound driver with the audio subsystem on top. A small fake replaces DSOUND.DLL, with one
   microphone that records silence. */

#include "SDL_internal.h"

/* Use the functions of DirectSound to find devices, so that the test doesn't depend on the ones of this machine */
#undef HAVE_MMDEVICEAPI_H

static SDL_SharedObject *FakeLoadObject(const char *sofile);
static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *handle, const char *name);
static void FakeUnloadObject(SDL_SharedObject *handle);

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#define SDL_LoadObject   FakeLoadObject
#define SDL_LoadFunction FakeLoadFunction
#define SDL_UnloadObject FakeUnloadObject

#include "audio/directsound/SDL_directsound.c"

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject

#include "regression.h"

#define MAX_BUFFERS 16

typedef struct FakeCaptureBuffer
{
    IDirectSoundCaptureBuffer iface;
    int refcount;
    BYTE *data;
    DWORD size;
} FakeCaptureBuffer;

/* The memory of the buffers is kept until the end of a check, so that calls with a dangling pointer can be counted */
static FakeCaptureBuffer buffers[MAX_BUFFERS];
static int num_buffers;
static int num_dangling_calls;
static int num_failing_starts;  /* so many buffers can't be started */

static GUID microphone_guid = { 0x12345678, 0x1234, 0x1234, { 1, 2, 3, 4, 5, 6, 7, 8 } };

static FakeCaptureBuffer *GetFakeBuffer(IDirectSoundCaptureBuffer *iface)
{
    FakeCaptureBuffer *buffer = (FakeCaptureBuffer *)iface;

    if (buffer->refcount <= 0) {
        num_dangling_calls++;
    }
    return buffer;
}

static ULONG STDMETHODCALLTYPE Buffer_Release(IDirectSoundCaptureBuffer *iface)
{
    return (ULONG)--GetFakeBuffer(iface)->refcount;
}

static HRESULT STDMETHODCALLTYPE Buffer_GetCurrentPosition(IDirectSoundCaptureBuffer *iface, LPDWORD capture, LPDWORD read)
{
    FakeCaptureBuffer *buffer = GetFakeBuffer(iface);

    *capture = *read = (DWORD)(((SDL_GetTicks() / 5) % 8) * (buffer->size / 8));
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer_Lock(IDirectSoundCaptureBuffer *iface, DWORD offset, DWORD len, LPVOID *ptr1, LPDWORD len1, LPVOID *ptr2, LPDWORD len2, DWORD flags)
{
    FakeCaptureBuffer *buffer = GetFakeBuffer(iface);

    if (offset > buffer->size || len > buffer->size - offset) {
        return DSERR_INVALIDPARAM;
    }
    *ptr1 = buffer->data + offset;
    *len1 = len;
    *ptr2 = NULL;
    *len2 = 0;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer_Start(IDirectSoundCaptureBuffer *iface, DWORD flags)
{
    GetFakeBuffer(iface);
    if (num_failing_starts > 0) {
        num_failing_starts--;
        return DSERR_ALLOCATED;
    }
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer_Stop(IDirectSoundCaptureBuffer *iface)
{
    GetFakeBuffer(iface);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer_Unlock(IDirectSoundCaptureBuffer *iface, LPVOID ptr1, DWORD len1, LPVOID ptr2, DWORD len2)
{
    GetFakeBuffer(iface);
    return DS_OK;
}

static IDirectSoundCaptureBufferVtbl buffer_vtbl = {
    .Release = Buffer_Release,
    .GetCurrentPosition = Buffer_GetCurrentPosition,
    .Lock = Buffer_Lock,
    .Start = Buffer_Start,
    .Stop = Buffer_Stop,
    .Unlock = Buffer_Unlock
};

static ULONG STDMETHODCALLTYPE Capture_Release(IDirectSoundCapture *iface)
{
    return 0;
}

static HRESULT STDMETHODCALLTYPE Capture_CreateCaptureBuffer(IDirectSoundCapture *iface, LPCDSCBUFFERDESC desc, LPDIRECTSOUNDCAPTUREBUFFER *result, LPUNKNOWN outer)
{
    FakeCaptureBuffer *buffer;

    REQUIRE(num_buffers < MAX_BUFFERS);
    buffer = &buffers[num_buffers++];
    buffer->iface.lpVtbl = &buffer_vtbl;
    buffer->refcount = 1;
    buffer->size = desc->dwBufferBytes;
    buffer->data = (BYTE *)calloc(1, buffer->size);
    REQUIRE(buffer->data != NULL);
    *result = &buffer->iface;
    return DS_OK;
}

static IDirectSoundCaptureVtbl capture_vtbl = {
    .Release = Capture_Release,
    .CreateCaptureBuffer = Capture_CreateCaptureBuffer
};

static HRESULT WINAPI FakeDirectSoundCaptureCreate8(LPCGUID guid, LPDIRECTSOUNDCAPTURE8 *result, LPUNKNOWN outer)
{
    static IDirectSoundCapture capture = { &capture_vtbl };

    CHECK(SDL_memcmp(guid, &microphone_guid, sizeof(*guid)) == 0);
    *result = (LPDIRECTSOUNDCAPTURE8)&capture;
    return DS_OK;
}

static HRESULT WINAPI FakeDirectSoundCaptureEnumerateW(LPDSENUMCALLBACKW callback, LPVOID userdata)
{
    callback(&microphone_guid, L"Microphone", L"", userdata);
    return DS_OK;
}

static HRESULT WINAPI FakeDirectSoundCreate8(LPGUID guid, LPDIRECTSOUND *result, LPUNKNOWN outer)
{
    *result = NULL;
    return DSERR_NODRIVER;
}

static HRESULT WINAPI FakeDirectSoundEnumerateW(LPDSENUMCALLBACKW callback, LPVOID userdata)
{
    return DS_OK;
}

static HRESULT WINAPI FakeGetDeviceID(LPCGUID source, LPGUID dest)
{
    if (SDL_memcmp(source, &SDL_DSDEVID_DefaultCapture, sizeof(*source)) != 0) {
        return DSERR_NODRIVER;
    }
    *dest = microphone_guid;
    return DS_OK;
}

static SDL_SharedObject *FakeLoadObject(const char *sofile)
{
    return (SDL_SharedObject *)&microphone_guid;  /* anything but NULL */
}

static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *handle, const char *name)
{
    static const struct
    {
        const char *name;
        SDL_FunctionPointer function;
    } functions[] = {
        { "DirectSoundCreate8", (SDL_FunctionPointer)FakeDirectSoundCreate8 },
        { "DirectSoundEnumerateW", (SDL_FunctionPointer)FakeDirectSoundEnumerateW },
        { "DirectSoundCaptureCreate8", (SDL_FunctionPointer)FakeDirectSoundCaptureCreate8 },
        { "DirectSoundCaptureEnumerateW", (SDL_FunctionPointer)FakeDirectSoundCaptureEnumerateW },
        { "GetDeviceID", (SDL_FunctionPointer)FakeGetDeviceID }
    };
    size_t i;

    for (i = 0; i < SDL_arraysize(functions); i++) {
        if (SDL_strcmp(functions[i].name, name) == 0) {
            return functions[i].function;
        }
    }
    return NULL;
}

static void FakeUnloadObject(SDL_SharedObject *handle)
{
}

/* Opens and closes the microphone. The driver tries another format each time that a buffer can't be started. */
static void CheckOpenMicrophone(int failing_starts, bool expected)
{
    SDL_AudioDeviceID devid;
    int i;

    num_buffers = 0;
    num_dangling_calls = 0;
    num_failing_starts = failing_starts;

    devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, NULL);
    CHECK((devid != 0) == expected);
    if (devid) {
        CHECK_INT(num_buffers, failing_starts + 1);
        SDL_CloseAudioDevice(devid);
    } else {
        CHECK(SDL_strstr(SDL_GetError(), "DirectSound Start") != NULL);
    }

    CHECK(num_buffers > 0);
    CHECK_INT(num_dangling_calls, 0);
    for (i = 0; i < num_buffers; i++) {
        CHECK_INT(buffers[i].refcount, 0);
        free(buffers[i].data);
    }
}

static void capture_buffer_start_fails(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "directsound", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    CheckOpenMicrophone(0, true);
    CheckOpenMicrophone(1, true);
    CheckOpenMicrophone(1000, false);
    CheckOpenMicrophone(0, true);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "capture_buffer_start_fails", capture_buffer_start_fails },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
