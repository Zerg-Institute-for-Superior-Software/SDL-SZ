/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A plain console program for regress_win_process.c, see main() for what it can do. */

#include <windows.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char *argv[])
{
    const char *mode = (argc > 1) ? argv[1] : "";

    if (strcmp(mode, "exit7") == 0) {
        return 7;
    }

    /* Prints the other arguments */
    if (strcmp(mode, "print") == 0) {
        int i;
        for (i = 2; i < argc; ++i) {
            printf("[%s]\n", argv[i]);
        }
        return 0;
    }

    /* The exit code tells which of the standard handles refer to a process */
    if (strcmp(mode, "handles") == 0) {
        return (GetProcessId(GetStdHandle(STD_INPUT_HANDLE)) ? 1 : 0) |
               (GetProcessId(GetStdHandle(STD_OUTPUT_HANDLE)) ? 2 : 0) |
               (GetProcessId(GetStdHandle(STD_ERROR_HANDLE)) ? 4 : 0);
    }

    /* Runs until the end of its input */
    if (strcmp(mode, "wait") == 0) {
        while (getchar() != EOF) {
        }
        return 0;
    }

    /* Says that it is running and stays for a while */
    if (strcmp(mode, "sleep") == 0) {
        printf("ready\n");
        fflush(stdout);
        Sleep(20000);
        return 0;
    }

    /* Spawns a sleeping grandchild and prints its PID, then sleeps */
    if (strcmp(mode, "spawn_grandchild") == 0) {
        char cmdline[1024];
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        ZeroMemory(&pi, sizeof(pi));
        _snprintf(cmdline, sizeof(cmdline), "\"%s\" sleep", argv[0]);
        cmdline[sizeof(cmdline) - 1] = '\0';
        if (!CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            fprintf(stderr, "CreateProcessA failed: %lu\n", (unsigned long)GetLastError());
            return 98;
        }
        printf("grandchild=%lu\n", (unsigned long)pi.dwProcessId);
        fflush(stdout);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Sleep(20000);
        return 0;
    }

    fprintf(stderr, "unknown mode '%s'\n", mode);
    return 99;
}
