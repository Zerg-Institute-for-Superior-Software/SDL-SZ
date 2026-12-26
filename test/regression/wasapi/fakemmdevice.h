/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A small part of the MMDevice API and WASAPI, with audio devices that a test can plug in, unplug and break.
   The streams play and record silence, a period takes 10 ms. */

#ifndef fakemmdevice_h_
#define fakemmdevice_h_

#include "core/windows/SDL_windows.h"

#define COBJMACROS
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propsys.h>

typedef struct FakeEndpoint
{
    IMMDevice device;
    IMMEndpoint endpoint;
    IPropertyStore properties;
    WCHAR id[64];
    WCHAR name[64];
    EDataFlow flow;

    /* The state of the hardware, which can change at any time */
    SDL_AtomicInt unplugged;      /* streams fail with AUDCLNT_E_DEVICE_INVALIDATED */
    SDL_AtomicInt not_found;      /* IMMDeviceEnumerator::GetDevice() fails with E_NOTFOUND */
    SDL_AtomicInt error;          /* streams fail with this HRESULT */
    SDL_AtomicInt activate_error; /* IMMDevice::Activate() fails with this HRESULT */
    SDL_AtomicInt channels;
    SDL_AtomicInt generation;     /* increase this to invalidate the streams that are open now */

    /* What the driver did */
    SDL_AtomicInt activated;   /* successful calls of IMMDevice::Activate() */
    SDL_AtomicInt started;     /* calls of IAudioClient::Start() */
    SDL_AtomicInt rendered;    /* played buffers */
    SDL_AtomicInt max_padding; /* high-water mark of queued playback frames */
    SDL_AtomicInt underruns;   /* engine periods ticked with insufficient queued playback frames */
    SDL_AtomicInt pause_engine; /* when non-zero, engine thread does not advance or signal playback event */
} FakeEndpoint;

/* Functions of the test that run at the start of a call into the fake, on the thread of the caller. Set them before SDL_Init(). */
typedef struct FakeHooks
{
    void (*get_device)(LPCWSTR id);  /* after the state of the device was read */
    void (*activate)(FakeEndpoint *endpoint);
    void (*get_current_padding)(FakeEndpoint *endpoint);
    void (*get_capture_buffer)(FakeEndpoint *endpoint);
    void (*unregister)(void);
} FakeHooks;

extern FakeHooks fake_hooks;
extern SDL_AtomicInt fake_unknown_ids;  /* how often GetDevice() got an id that no device ever had */
extern SDL_AtomicInt fake_num_clients;  /* streams that were not released yet */

/* The first device for each direction becomes the default device */
FakeEndpoint *FakeAddEndpoint(EDataFlow flow, const WCHAR *name);

/* These call the notification client on a thread of the operating system. They return false if it blocks that thread. */
bool FakeNotifyDefaultDevice(FakeEndpoint *endpoint);
bool FakeNotifyDeviceState(FakeEndpoint *endpoint, DWORD state);

HRESULT WINAPI FakeCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, LPVOID *object);

#endif /* fakemmdevice_h_ */
