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
#include "core/windows/SDL_windows.h"

#include "regression.h"

static const char *GetChildPath(void)
{
    static char path[1024];

    SDL_snprintf(path, sizeof(path), "%sregress_win_process_child.exe", SDL_GetBasePath());
    return path;
}

/* Reads until the output contains text, or until the end of the output if text is NULL. */
static bool ReadOutput(SDL_Process *process, const char *text, char *buffer, size_t size, Uint64 timeout)
{
    SDL_IOStream *io = SDL_GetProcessOutput(process);
    const Uint64 deadline = SDL_GetTicks() + timeout;
    size_t length = 0;

    buffer[0] = '\0';
    while (length < size - 1) {
        const size_t amount = SDL_ReadIO(io, buffer + length, size - 1 - length);
        length += amount;
        buffer[length] = '\0';
        if (text && SDL_strstr(buffer, text)) {
            return true;
        }
        if (amount == 0) {
            if (SDL_GetIOStatus(io) == SDL_IO_STATUS_EOF) {
                return (text == NULL);
            }
            if (SDL_GetIOStatus(io) != SDL_IO_STATUS_NOT_READY || SDL_GetTicks() >= deadline) {
                return false;
            }
            SDL_Delay(5);
        }
    }
    return false;
}

static bool WaitForExit(SDL_Process *process, Uint64 timeout)
{
    const Uint64 deadline = SDL_GetTicks() + timeout;

    while (!SDL_WaitProcess(process, false, NULL)) {
        if (SDL_GetTicks() >= deadline) {
            return false;
        }
        SDL_Delay(5);
    }
    return true;
}

/* A console event goes to every process of a console, so this part runs in a console of its own. */
static int StopConsoleChild(void)
{
    const char *args[] = { GetChildPath(), "sleep", NULL };
    char output[64];
    SDL_Process *process = SDL_CreateProcess(args, true);

    if (!process) {
        return 2;
    }
    if (!ReadOutput(process, "ready", output, sizeof(output), 10000)) {
        return 3;
    }
    if (!SDL_KillProcess(process, false)) {
        return 4;
    }
    if (!WaitForExit(process, 3000)) {
        SDL_KillProcess(process, true);
        WaitForExit(process, 3000);
        SDL_Delay(500); /* the event may arrive when the child is gone */
        return 5;
    }
    SDL_DestroyProcess(process);
    SDL_Delay(500);
    return 0;
}

static void stop_console_child(void)
{
    WCHAR path[MAX_PATH];
    WCHAR cmdline[MAX_PATH + 32];
    STARTUPINFOW startup_info;
    PROCESS_INFORMATION info;
    DWORD exit_code = 0;

    REQUIRE(GetModuleFileNameW(NULL, path, SDL_arraysize(path)) < SDL_arraysize(path));
    SDL_wcslcpy(cmdline, L"\"", SDL_arraysize(cmdline));
    SDL_wcslcat(cmdline, path, SDL_arraysize(cmdline));
    SDL_wcslcat(cmdline, L"\" --stop-console-child", SDL_arraysize(cmdline));
    SDL_zero(startup_info);
    startup_info.cb = sizeof(startup_info);
    REQUIRE(CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup_info, &info));
    CHECK_INT(WaitForSingleObject(info.hProcess, 25000), WAIT_OBJECT_0);

    /* STATUS_CONTROL_C_EXIT (0xC000013A) means that SDL_KillProcess() stopped the process that called it */
    CHECK(GetExitCodeProcess(info.hProcess, &exit_code));
    CHECK_INT(exit_code, 0);

    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
}

static const RegressionCase cases[] = {
    { "stop_console_child", stop_console_child },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (argc == 2 && SDL_strcmp(argv[1], "--stop-console-child") == 0) {
        return StopConsoleChild();
    }
    return RunRegressionCases(argc, argv, cases);
}
