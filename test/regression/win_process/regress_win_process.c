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

/* Starts a process and checks everything that it prints. */
static void CheckProcessOutput(const char * const *args, const char *expected)
{
    SDL_Process *process = SDL_CreateProcess(args, true);
    char *output;

    if (!process) {
        printf("couldn't start %s: %s\n", args[0], SDL_GetError());
        CHECK(process != NULL);
        return;
    }
    output = (char *)SDL_ReadProcess(process, NULL, NULL);
    if (!output || SDL_strcmp(output, expected) != 0) {
        printf("output:\n%s\nexpected:\n%s\n", output ? output : "(none)", expected);
        CHECK(!"the output is as expected");
    }
    SDL_free(output);
    SDL_DestroyProcess(process);
}

static void backslashes_before_quote(void)
{
    static const char * const arguments[] = {
        /* one backslash, and backslashes that need no escaping */
        "C:\\My Games\\",
        "a\\\"b",
        "\\\\server\\share\\\\",
        "\\\\server\\my share",
        /* two or more backslashes before the closing quote or a quote in the argument */
        "C:\\My Games\\\\",
        "\\\\server\\my share\\\\\\",
        "a\\\\\"b",
        "a\\\\\\\"b c\\\\\\\\",
        "{\"path\":\"C:\\\\Games\\\\\"}",
    };
    int i;

    for (i = 0; i < SDL_arraysize(arguments); ++i) {
        const char *args[] = { GetChildPath(), "print", arguments[i], "next", NULL };
        char expected[128];

        SDL_snprintf(expected, sizeof(expected), "[%s]\r\n[next]\r\n", arguments[i]);
        CheckProcessOutput(args, expected);
    }
}

/* Passes an argument to a batch file and checks that %~1 is the same text there. */
static void CheckBatchArgument(const char *path, const char *argument)
{
    static const char script[] =
        "@echo off\r\n"
        "setlocal\r\n"
        "set \"batch_argument1=%~1\"\r\n"
        "set \"batch_argument2=%~2\"\r\n"
        "set batch_argument\r\n";
    const char *args[] = { path, argument, NULL };
    const char *more_args[] = { path, argument, "next", NULL };
    char expected[256];

    REQUIRE(SDL_SaveFile(path, script, sizeof(script) - 1));
    SDL_snprintf(expected, sizeof(expected), "batch_argument1=%s\r\n", argument);
    CheckProcessOutput(args, expected);
    SDL_snprintf(expected, sizeof(expected), "batch_argument1=%s\r\nbatch_argument2=next\r\n", argument);
    CheckProcessOutput(more_args, expected);
    CHECK(SDL_RemovePath(path));
}

static void batch_percent(void)
{
    static const char * const arguments[] = {
        /* no percent sign */
        "plain",
        "a&b",
        /* percent signs that don't belong to a variable */
        "50%",
        "%d%%%s",
        /* the name of a variable */
        "100%REGRESS_VALUE%",
    };
    /* The 30th character from the end of the command line is the first one of this argument.
       If cmd.exe expands it, the result is a bare '&' and the rest is a command. */
    static const char *injection[] = { ".\\regress_percent.bat", "&%CMDCMDLINE:~-30,1%echo.ABCDE", NULL };
    static const char script[] = "@echo off\r\necho batch file\r\n";
    int i;

    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "REGRESS_VALUE", "expanded", true);
    for (i = 0; i < SDL_arraysize(arguments); ++i) {
        CheckBatchArgument(injection[0], arguments[i]);
    }

    REQUIRE(SDL_SaveFile(injection[0], script, sizeof(script) - 1));
    CheckProcessOutput(injection, "batch file\r\n");
    CHECK(SDL_RemovePath(injection[0]));
}

static void batch_separators(void)
{
    static const char * const arguments[] = {
        "--size=3",
        "1,2;3",
        "C:\\a,b\\c=d;e.txt",
        "%CMDCMDLINE:~-5,1%",
    };
    int i;

    for (i = 0; i < SDL_arraysize(arguments); ++i) {
        CheckBatchArgument(".\\regress_separators.bat", arguments[i]);
    }
}

/* An argument with a space comes in quotes. With the ones around "%1" there are two on each side, so the text between
   them isn't quoted anymore. An operator in it still must not start a command. */
static void CheckBatchOperators(void)
{
    static const char * const arguments[] = {
        "a&echo.ABCDE",
        "a &echo.ABCDE",
        "a |echo.ABCDE",
        "a=b&echo.ABCDE",
        "\" &echo.ABCDE",
        "x %CMDCMDLINE:~-1%&echo.ABCDE",
    };
    static const char script[] = "@echo off\r\necho \"%1\"\r\necho \"%~1\"\r\n";
    const char *path = ".\\regress_quotes.bat";
    int i;

    REQUIRE(SDL_SaveFile(path, script, sizeof(script) - 1));
    for (i = 0; i < SDL_arraysize(arguments); ++i) {
        const char *args[] = { path, arguments[i], NULL };
        SDL_Process *process = SDL_CreateProcess(args, true);
        char *output;
        int lines = 0;
        int j;

        REQUIRE(process != NULL);
        output = (char *)SDL_ReadProcess(process, NULL, NULL);
        REQUIRE(output != NULL);
        for (j = 0; output[j]; ++j) {
            lines += (output[j] == '\n');
        }
        printf("<%s> printed:\n%s", arguments[i], output);
        CHECK(output[0] == '"');
        CHECK_INT(lines, 2); /* the output of a command would be on a line of its own */
        SDL_free(output);
        SDL_DestroyProcess(process);
    }
    CHECK(SDL_RemovePath(path));
}

static void batch_quotes(void)
{
    static const char * const arguments[] = {
        /* no quotes needed */
        "plain",
        "a^b&c|d<e>f",
        /* spaces */
        "John Smith",
        "C:\\Program Files\\Game (x86)",
        "50% off",
    };
    static const char * const folders[] = {
        "regress my tools",
        "regress_r&d",
        "regress_a^b",
        "regress_(a,b;c=d)",
    };
    int i;

    for (i = 0; i < SDL_arraysize(arguments); ++i) {
        CheckBatchArgument(".\\regress_quotes.bat", arguments[i]);
    }
    CheckBatchOperators();

    for (i = 0; i < SDL_arraysize(folders); ++i) {
        char path[64];

        REQUIRE(SDL_CreateDirectory(folders[i]));
        SDL_snprintf(path, sizeof(path), ".\\%s\\test.bat", folders[i]);
        CheckBatchArgument(path, "plain");
        CheckBatchArgument(path, "John Smith");
        CHECK(SDL_RemovePath(folders[i]));
    }
}

static void batch_trailing_dots(void)
{
    /* Windows opens the same file for all of these */
    static const char * const paths[] = {
        ".\\regress_dots.bat",
        ".\\regress_dots.bat ",
        ".\\regress_dots.bat.",
        ".\\regress_dots.bat. .",
        ".\\regress_dots.bat\\.",
        ".\\regress_dots.bat/.",
    };
    static const char script[] = "@echo off\r\necho batch file\r\n";
    int i;

    REQUIRE(SDL_SaveFile(paths[0], script, sizeof(script) - 1));
    for (i = 0; i < SDL_arraysize(paths); ++i) {
        const char *args[] = { paths[i], "a&echo.ABCDE", NULL };
        SDL_Process *process = SDL_CreateProcess(args, true);

        CHECK(process || i > 0); /* cmd.exe may not find the other names */
        if (process) {
            char *output = (char *)SDL_ReadProcess(process, NULL, NULL);

            printf("'%s' printed: %s\n", paths[i], output ? output : "(nothing)");
            CHECK(!output || !SDL_strstr(output, "ABCDE"));
            SDL_free(output);
            SDL_DestroyProcess(process);
        }
    }
    CHECK(SDL_RemovePath(paths[0]));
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
    { "backslashes_before_quote", backslashes_before_quote },
    { "batch_percent", batch_percent },
    { "batch_quotes", batch_quotes },
    { "batch_separators", batch_separators },
    { "batch_trailing_dots", batch_trailing_dots },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (argc == 2 && SDL_strcmp(argv[1], "--stop-console-child") == 0) {
        return StopConsoleChild();
    }
    return RunRegressionCases(argc, argv, cases);
}
