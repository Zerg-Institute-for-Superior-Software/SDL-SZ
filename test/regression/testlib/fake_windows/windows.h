/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of windows.h that SDL_test_memory.c needs */
#ifndef fake_windows_h_
#define fake_windows_h_

#include <SDL3/SDL_stdinc.h>

#define WINAPI
#ifndef __declspec
#define __declspec(attribute)
#endif
#define TRUE  1
#define FALSE 0

typedef int BOOL;
typedef char CHAR;
typedef char TCHAR;
typedef Uint16 USHORT;
typedef Uint32 ULONG;
typedef Uint32 DWORD;
typedef Uint64 ULONG64;
typedef Uint64 DWORD64;
typedef void *PVOID;
typedef void *HANDLE;
typedef const char *PCSTR;
typedef char *PCHAR;
typedef ULONG *PULONG;
typedef DWORD *PDWORD;
typedef DWORD64 *PDWORD64;

HANDLE WINAPI GetCurrentProcess(void);

#endif /* fake_windows_h_ */
