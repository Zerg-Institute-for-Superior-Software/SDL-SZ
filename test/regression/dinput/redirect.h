/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Include this before a source file of SDL to build it against the fake DirectInput, see fakedinput.h. It doesn't include
   dinput.h, because the joystick driver wants to do that itself, after defining INITGUID. */
#ifndef redirect_h_
#define redirect_h_

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"
#include "core/windows/SDL_hid.h"

#include <objbase.h>

extern HRESULT WINAPI FakeCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, LPVOID *result);
extern WCHAR *FakeGetHIDDeviceInterfaces(ULONG *length);

#define CoCreateInstance            FakeCoCreateInstance
#define WIN_GetHIDDeviceInterfaces  FakeGetHIDDeviceInterfaces

#endif /* redirect_h_ */
