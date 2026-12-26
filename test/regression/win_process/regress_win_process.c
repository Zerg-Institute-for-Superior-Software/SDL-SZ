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

/* Lets a test do something at the point where SDL creates the process */
static void (*create_process_hook)(void);

static BOOL WINAPI CreateProcessWithHook(LPCWSTR application, LPWSTR cmdline, LPSECURITY_ATTRIBUTES process_attributes,
                                         LPSECURITY_ATTRIBUTES thread_attributes, BOOL inherit_handles, DWORD flags,
                                         LPVOID environment, LPCWSTR directory, LPSTARTUPINFOW startup_info,
                                         LPPROCESS_INFORMATION info)
{
    if (create_process_hook) {
        create_process_hook();
    }
    return CreateProcessW(application, cmdline, process_attributes, thread_attributes, inherit_handles, flags,
                          environment, directory, startup_info, info);
}

/* Counts attempts to close something that isn't open. It could belong to another thread by then. */
static int bad_closes;

static BOOL WINAPI CloseHandleWithCheck(HANDLE handle)
{
    const BOOL result = CloseHandle(handle);

    if (!result && handle) {
        ++bad_closes;
    }
    return result;
}

#define CreateProcessW CreateProcessWithHook
#define CloseHandle    CloseHandleWithCheck
#include "process/windows/SDL_windowsprocess.c"
#undef CreateProcessW
#undef CloseHandle

#include "regression.h"

#include "../../testautomation_memory.h"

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

/* Passes an argument to a batch file and checks that %~1 is the same text there.
   The cases can run at the same time in the same folder, so each one needs its own names for its files. */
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

/* cmd.exe also separates arguments at a form feed and at many spaces that aren't ASCII */
static void batch_unicode_spaces(void)
{
    static const struct
    {
        Uint32 ch;
        bool is_space;
    } characters[] = {
        { 0x000C, true }, { 0x0085, true }, { 0x00A0, true }, { 0x1680, true }, { 0x180E, true },
        { 0x2000, true }, { 0x2005, true }, { 0x200A, true }, { 0x2028, true }, { 0x2029, true },
        { 0x202F, true }, { 0x205F, true }, { 0x3000, true },
        /* the characters next to some of them, and others */
        { 0x0084, false }, { 0x00A1, false }, { 0x1FFF, false }, { 0x200B, false }, { 0x202A, false },
        { 0x3001, false }, { 0x00E9, false }, { 0x4E00, false }, { 0x1F600, false },
    };
    static const Uint32 path_characters[] = { 0x00A0, 0x3000, 0x00E9 };
    /* Prints the first argument without the character, and what %1 starts with, which is a quote if it is in quotes.
       The character itself isn't printed, because that depends on the code page. */
    static const char script[] =
        "@echo off\r\n"
        "setlocal\r\n"
        "set \"argument=%~1\"\r\n"
        "set raw=%1\r\n"
        "echo [%argument:~0,1%%argument:~-1%] [%~2] [%~3] [%raw:~0,1%]\r\n";
    const char *path = ".\\regress_spaces.bat";
    int i;

    REQUIRE(SDL_SaveFile(path, script, sizeof(script) - 1));
    for (i = 0; i < SDL_arraysize(characters); ++i) {
        char argument[8];
        char *end = argument;
        const char *args[] = { path, argument, "last", NULL };

        *end++ = 'a';
        end = SDL_UCS4ToUTF8(characters[i].ch, end);
        *end++ = 'b';
        *end = '\0';
        printf("U+%04X\n", (unsigned int)characters[i].ch);
        CheckProcessOutput(args, characters[i].is_space ? "[ab] [last] [] [\"]\r\n" : "[ab] [last] [] [a]\r\n");
    }
    CHECK(SDL_RemovePath(path));

    /* The path of the batch file is also an argument for cmd.exe */
    for (i = 0; i < SDL_arraysize(path_characters); ++i) {
        char character[5];
        char batch_path[64];

        *SDL_UCS4ToUTF8(path_characters[i], character) = '\0';
        SDL_snprintf(batch_path, sizeof(batch_path), ".\\regress%sspaces.bat", character);
        CheckBatchArgument(batch_path, "plain");
        CheckBatchArgument(batch_path, "John Smith");
    }
}

/* Passes arguments to a batch file that uses "%1" and "%~1". An operator in them must not start a command. */
static void CheckBatchOperators(const char *path, const char * const *arguments, int count)
{
    static const char script[] = "@echo off\r\necho \"%1\"\r\necho \"%~1\"\r\n";
    int i;

    REQUIRE(SDL_SaveFile(path, script, sizeof(script) - 1));
    for (i = 0; i < count; ++i) {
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
        CHECK_INT(lines, 2);
        CHECK(!SDL_strstr(output, "\nABCDE")); /* the output of the command */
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
    /* An argument with a space comes in quotes. With the ones around "%1" there are two on each side, so the text between
       them isn't quoted anymore. */
    static const char * const operators[] = {
        "a&echo.ABCDE",
        "a &echo.ABCDE",
        "a |echo.ABCDE",
        "a=b&echo.ABCDE",
        "\" &echo.ABCDE",
        "x %CMDCMDLINE:~-1%&echo.ABCDE",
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
    CheckBatchOperators(".\\regress_quotes.bat", operators, SDL_arraysize(operators));

    for (i = 0; i < SDL_arraysize(folders); ++i) {
        char path[64];

        REQUIRE(SDL_CreateDirectory(folders[i]));
        SDL_snprintf(path, sizeof(path), ".\\%s\\test.bat", folders[i]);
        CheckBatchArgument(path, "plain");
        CheckBatchArgument(path, "John Smith");
        CHECK(SDL_RemovePath(folders[i]));
    }
}

/* %~1 is the argument without the quotes around it. If the argument starts with a quote of its own, that one must not be
   taken for them, or the rest of the text in "%~1" isn't quoted anymore. */
static void batch_leading_quote(void)
{
    static const char * const arguments[] = {
        "\"&echo.ABCDE",
        "\"a|echo.ABCDE",
        "\"a\"&echo.ABCDE",
        "\"a&echo.ABCDE&\"",
        "\"\"\"&echo.ABCDE",
        "a\"&echo.ABCDE",
        "a\"b\"&echo.ABCDE",
        "a&echo.ABCDE\"",
    };

    CheckBatchOperators(".\\regress_leading_quote.bat", arguments, SDL_arraysize(arguments));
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

static void RejectProcess(void)
{
    CHECK(!"no process is created");
}

static void batch_line_breaks(void)
{
    static const char * const arguments[] = {
        "a\nb",
        "a\rb",
        "a\r\nb",
        "a b\n",
        "\n",
    };
    static const char * const paths[] = {
        ".\\regress_lines.bat",
        ".\\regress_lines.CMD",
    };
    static const char script[] = "@echo off\r\necho [%~1] [%~2] [%~3]\r\n";
    /* Other programs get them. The child prints a \n as \r\n. */
    const char *program_args[] = { GetChildPath(), "print", "a\nb", "c\rd", "e f\r\n", "\n", "last.bat", NULL };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(paths); ++i) {
        const char *args[] = { paths[i], "first", "second", "third", NULL };

        REQUIRE(SDL_SaveFile(paths[i], script, sizeof(script) - 1));
        CheckProcessOutput(args, "[first] [second] [third]\r\n");

        /* cmd.exe would end the command there, so the batch file wouldn't get the rest */
        create_process_hook = RejectProcess;
        for (j = 1; j <= 3; ++j) {
            const char *argument = args[j];

            for (k = 0; k < SDL_arraysize(arguments); ++k) {
                SDL_Process *process;

                args[j] = arguments[k];
                SDL_ClearError();
                process = SDL_CreateProcess(args, true);
                CHECK(process == NULL);
                CHECK(SDL_strstr(SDL_GetError(), "line break") != NULL);
                if (process) {
                    char *output = (char *)SDL_ReadProcess(process, NULL, NULL);

                    printf("argument %d, text %d: %s", j, k, output ? output : "(nothing)\n");
                    SDL_free(output);
                    SDL_DestroyProcess(process);
                }
            }
            args[j] = argument;
        }
        create_process_hook = NULL;
        CHECK(SDL_RemovePath(paths[i]));
    }

    CheckProcessOutput(program_args, "[a\r\nb]\r\n[c\rd]\r\n[e f\r\r\n]\r\n[\r\n]\r\n[last.bat]\r\n");
}

static SDL_ThreadID first_thread;
static SDL_Semaphore *first_has_pipes;
static SDL_Semaphore *second_is_created;

/* Holds the first process back until the second one exists, or until it's clear that the second one has to wait */
static void WaitForSecondProcess(void)
{
    if (SDL_GetCurrentThreadID() == first_thread) {
        SDL_SignalSemaphore(first_has_pipes);
        SDL_WaitSemaphoreTimeout(second_is_created, 1000);
    }
}

static int SDLCALL CreateSecondProcess(void *userdata)
{
    const char *args[] = { GetChildPath(), "wait", NULL };

    SDL_WaitSemaphore(first_has_pipes);
    *(SDL_Process **)userdata = SDL_CreateProcess(args, true);
    SDL_SignalSemaphore(second_is_created);
    return 0;
}

static void inherited_pipes(void)
{
    const char *args[] = { GetChildPath(), "print", "hello", NULL };
    char output[64];
    SDL_Process *first = NULL;
    SDL_Process *second = NULL;
    SDL_Thread *thread;

    first_thread = SDL_GetCurrentThreadID();
    first_has_pipes = SDL_CreateSemaphore(0);
    second_is_created = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(CreateSecondProcess, "second", &second);
    REQUIRE(first_has_pipes && second_is_created && thread);

    create_process_hook = WaitForSecondProcess;
    first = SDL_CreateProcess(args, true);
    SDL_WaitThread(thread, NULL);
    create_process_hook = NULL;
    REQUIRE(first && second);

    /* The output of the first process ends when that process does, whatever the second one is doing */
    CHECK(WaitForExit(first, 10000));
    CHECK(ReadOutput(first, NULL, output, sizeof(output), 2000));
    CHECK(SDL_strcmp(output, "[hello]\r\n") == 0);
    CHECK(!SDL_WaitProcess(second, false, NULL));

    /* The second process waits for the end of its input */
    CHECK(SDL_CloseIO(SDL_GetProcessInput(second)));
    CHECK(WaitForExit(second, 10000));

    SDL_DestroyProcess(first);
    SDL_DestroyProcess(second);
    SDL_DestroySemaphore(first_has_pipes);
    SDL_DestroySemaphore(second_is_created);
}

static int RunHandlesChild(bool stderr_to_stdout)
{
    const char *args[] = { GetChildPath(), "handles", NULL };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;
    int exit_code = -1;

    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, stderr_to_stdout);
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (process) {
        CHECK(SDL_WaitProcess(process, true, &exit_code));
        SDL_DestroyProcess(process);
    }
    return exit_code;
}

static void invalid_standard_handles(void)
{
    static const DWORD ids[] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    HANDLE saved[SDL_arraysize(ids)];
    int valid, invalid, redirected;
    int i;

    valid = RunHandlesChild(false);

    /* A launcher can start an application like this. The value is also the pseudo handle of the current process. */
    for (i = 0; i < SDL_arraysize(ids); ++i) {
        saved[i] = GetStdHandle(ids[i]);
        SetStdHandle(ids[i], INVALID_HANDLE_VALUE);
    }
    invalid = RunHandlesChild(false);
    redirected = RunHandlesChild(true);
    for (i = 0; i < SDL_arraysize(ids); ++i) {
        SetStdHandle(ids[i], saved[i]);
    }

    /* The exit code has a bit for every standard handle that is a handle to a process */
    CHECK_INT(valid, 0);
    CHECK_INT(invalid, 0);
    CHECK_INT(redirected, 0);
}

/* Asks for the exit code of a process that exits with 7, after a first call that doesn't. */
static int GetExitCodeLate(bool background)
{
    const char *args[] = { GetChildPath(), "exit7", NULL };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;
    int exit_code = -1;

    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, background);
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);

    CHECK(SDL_WaitProcess(process, true, NULL));
    CHECK(SDL_WaitProcess(process, true, &exit_code));
    SDL_DestroyProcess(process);
    return exit_code;
}

static void background_exit_code(void)
{
    CHECK_INT(GetExitCodeLate(false), 7);
    CHECK_INT(GetExitCodeLate(true), 0); /* documented to be always 0 */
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

/* Without the memory for the command line, there must be no attempt to start a process without one */
static void out_of_memory(void)
{
    const char *args[] = { GetChildPath(), "exit7", NULL };
    SDL_PropertiesID props = SDL_CreateProperties();
    int failures = 0;
    int i;

    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_GetEnvironment();

    for (i = 0; i < 1000; ++i) {
        SDL_Process *process;
        bool failed;

        SDL_ClearError();
        FailAllocation(i);
        process = SDL_CreateProcessWithProperties(props);
        failed = RestoreAllocations();
        if (process) {
            SDL_WaitProcess(process, true, NULL);
            SDL_DestroyProcess(process);
        } else {
            ++failures;
            if (!SDL_strstr(SDL_GetError(), "Out of memory")) {
                printf("allocation %d failed: %s\n", i, SDL_GetError());
                CHECK(!"the error is the missing memory");
            }
        }
        if (!failed) {
            CHECK(process != NULL);
            break;
        }
    }
    CHECK(failures > 0);
    SDL_DestroyProperties(props);
}

static int created_processes;

static void CountCreatedProcess(void)
{
    ++created_processes;
}

static DWORD CountHandles(void)
{
    DWORD count = 0;

    CHECK(GetProcessHandleCount(GetCurrentProcess(), &count));
    return count;
}

/* Checks that a process has everything that was requested, and ends it. */
static void CheckNewProcess(SDL_Process *process)
{
    const SDL_PropertiesID props = SDL_GetProcessProperties(process);
    SDL_IOStream *in = (SDL_IOStream *)SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDIN_POINTER, NULL);

    CHECK_INT(bad_closes, 0);
    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_PROCESS_PID_NUMBER, 0), process->internal->process_information.dwProcessId);
    CHECK(SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDOUT_POINTER, NULL) != NULL);
    CHECK(SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDERR_POINTER, NULL) != NULL);
    REQUIRE(in != NULL); /* the process ends when this is closed */
    CHECK(SDL_CloseIO(in));
    REQUIRE(!SDL_HasProperty(props, SDL_PROP_PROCESS_STDIN_POINTER)); /* or SDL_DestroyProcess() closes it again */
    CHECK(SDL_WaitProcess(process, true, NULL));
    SDL_DestroyProcess(process);
}

/* Asks for a process that can't be created, with the same streams. */
static void CheckMissingProgram(SDL_PropertiesID props)
{
    const char *args[] = { ".\\nonexistent\\program.exe", NULL };
    void *previous = SDL_GetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, NULL);

    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    CHECK(!SDL_CreateProcessWithProperties(props));
    CHECK(SDL_strstr(SDL_GetError(), "CreateProcess") != NULL);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, previous);
}

static void streams_out_of_memory(void)
{
    const char *args[] = { GetChildPath(), "wait", NULL };
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;
    DWORD handles;
    int i;

    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);

    /* Windows opens some handles of its own for the first process */
    process = SDL_CreateProcessWithProperties(props);
    REQUIRE(process != NULL);
    CheckNewProcess(process);
    CheckMissingProgram(props);
    handles = CountHandles();

    /* Each allocation fails once, until there are enough of them for the whole process */
    create_process_hook = CountCreatedProcess;
    for (i = 0;; ++i) {
        bool failed;

        SDL_ClearError();
        created_processes = 0;
        FailAllocation(i);
        process = SDL_CreateProcessWithProperties(props);
        failed = RestoreAllocations();

        if (process) {
            CheckNewProcess(process);
        } else {
            CHECK_INT(created_processes, 0);
            CHECK(SDL_strstr(SDL_GetError(), "Out of memory") != NULL);
        }
        CHECK_INT(CountHandles(), handles);
        CHECK_INT(bad_closes, 0);
        if (!failed) {
            CHECK(process != NULL);
            break;
        }
    }
    printf("%d allocations\n", i);
    CHECK(i > 10);

    /* The streams don't stay open if there is no process for them */
    for (i = 0; i < 3; ++i) {
        CheckMissingProgram(props);
    }
    CHECK_INT(CountHandles(), handles);
    CHECK_INT(bad_closes, 0);

    create_process_hook = NULL;
    SDL_DestroyProperties(props);
}

/* CreateProcessW(NULL, cmdline, ...) must not concatenate args[1] onto an unquoted args[0] (CWE-428),
   and must reject double quotes inside args[0] which could break out of argv[0] quoting. */
static void unquoted_path_split(void)
{
    const char *dir = ".\\regress_split dir";
    const char *copied_exe = ".\\regress_split dir\\child.exe";
    const char *valid_args[] = { copied_exe, "print", "ok", NULL };
    const char *split_args[] = { ".\\regress_split", "dir\\child.exe", "print", "injected", NULL };
    const char *quoted_argv0[] = { ".\\regress_split\" dir\\child.exe", NULL };
    SDL_Process *process;

    REQUIRE(SDL_CreateDirectory(dir));
    REQUIRE(SDL_CopyFile(GetChildPath(), copied_exe));

    /* Direct path with space still works */
    CheckProcessOutput(valid_args, "[ok]\r\n");

    /* Splitting path across args[0] and args[1] must fail instead of executing child.exe */
    process = SDL_CreateProcess(split_args, true);
    CHECK(process == NULL);
    if (process) {
        SDL_DestroyProcess(process);
    }

    /* Double quote inside args[0] must be rejected before CreateProcessW */
    create_process_hook = RejectProcess;
    SDL_ClearError();
    process = SDL_CreateProcess(quoted_argv0, true);
    CHECK(process == NULL);
    CHECK(SDL_strstr(SDL_GetError(), "double quotes") != NULL);
    create_process_hook = NULL;

    CHECK(SDL_RemovePath(copied_exe));
    CHECK(SDL_RemovePath(dir));
}

/* Environment variables whose names end in '^' must not be expanded via ^%VAR^% tricks in batch files. */
static void batch_caret_env_var(void)
{
    static const char script[] =
        "@echo off\r\n"
        "setlocal\r\n"
        "set \"batch_argument1=%~1\"\r\n"
        "set batch_argument1\r\n";
    const char *path = ".\\regress_caret_env.bat";
    const char *args[] = { path, "%REGRESS_CARET%", NULL };

    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "REGRESS_CARET^", "&echo.INJECTED", true);
    REQUIRE(SDL_SaveFile(path, script, sizeof(script) - 1));
    CheckProcessOutput(args, "batch_argument1=%REGRESS_CARET%\r\n");
    CHECK(SDL_RemovePath(path));
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "REGRESS_CARET^");
}

typedef struct
{
    int expected_pid;
    const char *expected_name;
    SDL_AtomicInt failures;
} CurrentProcessThreadCtx;

static int SDLCALL CurrentProcessWorker(void *userdata)
{
    CurrentProcessThreadCtx *ctx = (CurrentProcessThreadCtx *)userdata;
    int i;
    for (i = 0; i < 64; ++i) {
        const int pid = SDL_GetCurrentProcessId();
        const char *name = SDL_GetCurrentProcessName();
        if (pid != ctx->expected_pid || !name || name != ctx->expected_name) {
            SDL_AddAtomicInt(&ctx->failures, 1);
            return 1;
        }
    }
    return 0;
}

static void current_process_id_and_name(void)
{
    const int os_pid = (int)GetCurrentProcessId();
    const int pid = SDL_GetCurrentProcessId();
    const char *name1;
    const char *name2;
    const char *name3;
    CurrentProcessThreadCtx ctx;
    SDL_Thread *threads[4];
    int i;

    CHECK_INT(pid, os_pid);
    CHECK(pid > 0);

    name1 = SDL_GetCurrentProcessName();
    REQUIRE(name1 != NULL);
    CHECK(name1[0] != '\0');
    CHECK(SDL_strchr(name1, '\\') == NULL);
    CHECK(SDL_strchr(name1, '/') == NULL);
    CHECK(SDL_strstr(name1, "regress_win_process") != NULL);

    name2 = SDL_GetCurrentProcessName();
    CHECK(name2 == name1);

    /* Stress concurrent thread-safe initialization after a clean SDL_Quit() reset. */
    SDL_Quit();

    ctx.expected_pid = os_pid;
    ctx.expected_name = SDL_GetCurrentProcessName();
    REQUIRE(ctx.expected_name != NULL);
    SDL_SetAtomicInt(&ctx.failures, 0);

    for (i = 0; i < SDL_arraysize(threads); ++i) {
        threads[i] = SDL_CreateThread(CurrentProcessWorker, "proc_worker", &ctx);
        REQUIRE(threads[i] != NULL);
    }
    for (i = 0; i < SDL_arraysize(threads); ++i) {
        int status = -1;
        SDL_WaitThread(threads[i], &status);
        CHECK_INT(status, 0);
    }
    CHECK_INT(SDL_GetAtomicInt(&ctx.failures), 0);

    SDL_Quit();
    name3 = SDL_GetCurrentProcessName();
    REQUIRE(name3 != NULL);
    CHECK(SDL_strstr(name3, "regress_win_process") != NULL);
    SDL_Quit();
}

static void process_group_job_and_hidden(void)
{
    const char *exit7_args[] = { GetChildPath(), "exit7", NULL };
    const char *tree_args[] = { GetChildPath(), "spawn_grandchild", NULL };
    char buffer[256];
    const char *eq;
    DWORD grand_pid;
    HANDLE hGrand;
    SDL_PropertiesID props;
    SDL_Process *process;
    int exitcode = -1;

    bad_closes = 0;

    /* Subtest 1: SDL_PROP_PROCESS_CREATE_HIDDEN_BOOLEAN hides console while preserving exit code. */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)exit7_args));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_HIDDEN_BOOLEAN, true));
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);
    CHECK(!SDL_GetBooleanProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_BACKGROUND_BOOLEAN, true));
    CHECK(SDL_WaitProcess(process, true, &exitcode));
    CHECK_INT(exitcode, 7);
    SDL_DestroyProcess(process);

    /* Subtest 2: SDL_PROP_PROCESS_CREATE_PROCESS_GROUP_BOOLEAN kills entire job tree via TerminateJobObject. */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)tree_args));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_PROCESS_GROUP_BOOLEAN, true));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_HIDDEN_BOOLEAN, true));
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);
    CHECK(SDL_GetBooleanProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PROCESS_GROUP_BOOLEAN, false));
    REQUIRE(ReadOutput(process, "\n", buffer, sizeof(buffer), 5000));
    eq = SDL_strstr(buffer, "grandchild=");
    REQUIRE(eq != NULL);
    grand_pid = (DWORD)SDL_strtoul(eq + 11, NULL, 10);
    REQUIRE(grand_pid != 0);
    hGrand = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, grand_pid);
    REQUIRE(hGrand != NULL);
    CHECK(SDL_KillProcess(process, true));
    CHECK(WaitForExit(process, 3000));
    if (WaitForSingleObject(hGrand, 3000) != WAIT_OBJECT_0) {
        TerminateProcess(hGrand, 1);
        CHECK(!"grandchild terminated by job object on KillProcess");
    }
    CloseHandle(hGrand);
    SDL_DestroyProcess(process);

    /* Subtest 3: SDL_PROP_PROCESS_CREATE_KILL_ON_EXIT_BOOLEAN terminates tree on SDL_DestroyProcess. */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)tree_args));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_KILL_ON_EXIT_BOOLEAN, true));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_HIDDEN_BOOLEAN, true));
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);
    CHECK(SDL_GetBooleanProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PROCESS_GROUP_BOOLEAN, false));
    REQUIRE(ReadOutput(process, "\n", buffer, sizeof(buffer), 5000));
    eq = SDL_strstr(buffer, "grandchild=");
    REQUIRE(eq != NULL);
    grand_pid = (DWORD)SDL_strtoul(eq + 11, NULL, 10);
    REQUIRE(grand_pid != 0);
    hGrand = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, grand_pid);
    REQUIRE(hGrand != NULL);
    SDL_DestroyProcess(process);
    if (WaitForSingleObject(hGrand, 3000) != WAIT_OBJECT_0) {
        TerminateProcess(hGrand, 1);
        CHECK(!"grandchild terminated by JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE on DestroyProcess");
    }
    CloseHandle(hGrand);
    CHECK_INT(bad_closes, 0);
}

static const RegressionCase cases[] = {
    { "stop_console_child", stop_console_child },
    { "backslashes_before_quote", backslashes_before_quote },
    { "batch_leading_quote", batch_leading_quote },
    { "batch_percent", batch_percent },
    { "batch_quotes", batch_quotes },
    { "batch_separators", batch_separators },
    { "batch_unicode_spaces", batch_unicode_spaces },
    { "batch_trailing_dots", batch_trailing_dots },
    { "batch_line_breaks", batch_line_breaks },
    { "unquoted_path_split", unquoted_path_split },
    { "batch_caret_env_var", batch_caret_env_var },
    { "inherited_pipes", inherited_pipes },
    { "invalid_standard_handles", invalid_standard_handles },
    { "background_exit_code", background_exit_code },
    { "out_of_memory", out_of_memory },
    { "streams_out_of_memory", streams_out_of_memory },
    { "current_process_id_and_name", current_process_id_and_name },
    { "process_group_job_and_hidden", process_group_job_and_hidden },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (argc == 2 && SDL_strcmp(argv[1], "--stop-console-child") == 0) {
        return StopConsoleChild();
    }
    return RunRegressionCases(argc, argv, cases);
}
