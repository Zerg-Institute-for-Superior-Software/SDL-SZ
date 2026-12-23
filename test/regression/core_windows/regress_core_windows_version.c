/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The checks for the version of Windows, on several fake versions */

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"

static OSVERSIONINFOW fake_version;

static LONG NTAPI FakeRtlGetVersion(LPOSVERSIONINFOW info)
{
    *info = fake_version;
    return 0;
}

static FARPROC WINAPI HookedGetProcAddress(HMODULE module, LPCSTR name)
{
    if (SDL_strcmp(name, "RtlGetVersion") == 0) {
        return (FARPROC)FakeRtlGetVersion;
    }
    return GetProcAddress(module, name);
}

/* A program that doesn't say in its manifest that it knows a newer version gets the results of Windows 8 */
static BOOL WINAPI FakeVerifyVersionInfoW(LPOSVERSIONINFOEXW info, DWORD type_mask, DWORDLONG condition_mask)
{
    const DWORD version = (fake_version.dwMajorVersion << 8) | fake_version.dwMinorVersion;

    return SDL_min(version, 0x602) >= ((info->dwMajorVersion << 8) | info->dwMinorVersion);
}

#undef GetProcAddress
#define GetProcAddress HookedGetProcAddress
#undef VerifyVersionInfoW
#define VerifyVersionInfoW FakeVerifyVersionInfoW

#include "../../../src/core/windows/SDL_windows.c"

#include "../regression.h"

static void CheckVersion(DWORD major, DWORD minor, DWORD build, bool is_81, bool is_10, bool is_11)
{
    fake_version.dwOSVersionInfoSize = sizeof(fake_version);
    fake_version.dwMajorVersion = major;
    fake_version.dwMinorVersion = minor;
    fake_version.dwBuildNumber = build;
    WIN_BuildNumber = 0;

    printf("Windows %u.%u.%u\n", (unsigned int)major, (unsigned int)minor, (unsigned int)build);
    CHECK_INT(WIN_IsWindows81OrGreater() != FALSE, is_81);
    CHECK_INT(WIN_IsWindows10OrGreater() != FALSE, is_10);
    CHECK_INT(WIN_IsWindows11OrGreater() != FALSE, is_11);
}

static void without_manifest(void)
{
    CheckVersion(10, 0, 26100, true, true, true);
    CheckVersion(10, 0, 22000, true, true, true);
    CheckVersion(10, 0, 19045, true, true, false);
    CheckVersion(10, 0, 10240, true, true, false);
    CheckVersion(6, 3, 9600, true, false, false);
    CheckVersion(6, 2, 9200, false, false, false);
    CheckVersion(6, 1, 7601, false, false, false);
}

static const RegressionCase cases[] = {
    { "without_manifest", without_manifest },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
