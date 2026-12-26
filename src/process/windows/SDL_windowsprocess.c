/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#ifdef SDL_PROCESS_WINDOWS

#include "../../core/windows/SDL_windows.h"
#include "../SDL_sysprocess.h"
#include "../../io/SDL_iostream_c.h"

#define READ_END 0
#define WRITE_END 1

// The handles for the standard I/O of a new process are inheritable until it is created. Without a lock, a process that
// another thread creates in the meantime would get them too and keep pipes open that the application waits for.
static SDL_InitState create_process_init;
static CRITICAL_SECTION create_process_lock;

struct SDL_ProcessData {
    PROCESS_INFORMATION process_information;
    HANDLE job_handle;
};

static void CleanupStream(void *userdata, void *value)
{
    SDL_Process *process = (SDL_Process *)value;
    const char *property = (const char *)userdata;

    SDL_ClearProperty(process->props, property);
}

// The stream owns the handle. It is also closed if this fails.
static bool SetupStream(SDL_Process *process, HANDLE *handle, const char *mode, const char *property)
{
    SDL_IOStream *io = SDL_IOFromHandle(*handle, mode, true);
    *handle = INVALID_HANDLE_VALUE;
    if (!io) {
        return false;
    }

    SDL_PropertiesID props = SDL_GetIOProperties(io);
    if (!props ||
        !SDL_SetPointerPropertyWithCleanup(props, "SDL.internal.process", process, CleanupStream, (void *)property) ||
        !SDL_SetPointerProperty(process->props, property, io)) {
        SDL_CloseIO(io);
        return false;
    }
    return true;
}

static bool SetupRedirect(SDL_PropertiesID props, const char *property, HANDLE *result)
{
    SDL_IOStream *io = (SDL_IOStream *)SDL_GetPointerProperty(props, property, NULL);
    if (!io) {
        SDL_SetError("%s is not set", property);
        return false;
    }

    HANDLE handle = (HANDLE)SDL_GetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, INVALID_HANDLE_VALUE);
    if (handle == INVALID_HANDLE_VALUE) {
        SDL_SetError("%s doesn't have SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER available", property);
        return false;
    }

    if (!DuplicateHandle(GetCurrentProcess(), handle,
                         GetCurrentProcess(), result,
                         0, TRUE, DUPLICATE_SAME_ACCESS)) {
        WIN_SetError("DuplicateHandle()");
        return false;
    }

    if (GetFileType(*result) == FILE_TYPE_PIPE) {
        DWORD wait_mode = PIPE_WAIT;
        if (!SetNamedPipeHandleState(*result, &wait_mode, NULL, NULL)) {
            WIN_SetError("SetNamedPipeHandleState()");
            return false;
        }
    }
    return true;
}

static bool is_batch_file_path(const char *path) {
    size_t len_path = SDL_strlen(path);
    /* Windows ignores dots and spaces at the end of a file name, and also "\." after it */
    while (len_path > 0 && SDL_strchr(". \\/", path[len_path - 1])) {
        len_path--;
    }
    if (len_path < 4) {
        return false;
    }
    if (SDL_strncasecmp(path + len_path - 4, ".bat", 4) == 0 || SDL_strncasecmp(path + len_path - 4, ".cmd", 4) == 0) {
        return true;
    }
    return false;
}

/* cmd.exe has no escape character for the percent sign on a command line. This is a percent sign followed by an empty
   substring of the variable CD, which always exists, so the first sign can't be the start of a variable. */
#define BATCH_PERCENT "%%cd:~,%"

/* only escape backslashes in a run that precedes a double quote (including the enclosing double quote) */
static bool escape_backslash(const char *a, bool quotes)
{
    while (*a == '\\') {
        a++;
    }
    return *a == '"' || (quotes && *a == '\0');
}

/* cmd.exe also separates arguments at these spaces, which are not in ASCII */
static bool has_unicode_space(const char *a)
{
    Uint32 ch;

    while ((ch = SDL_StepUTF8(&a, NULL)) != 0) {
        if (ch == 0x0085 || ch == 0x00A0 || ch == 0x1680 || ch == 0x180E || (ch >= 0x2000 && ch <= 0x200A) ||
            ch == 0x2028 || ch == 0x2029 || ch == 0x202F || ch == 0x205F || ch == 0x3000) {
            return true;
        }
    }
    return false;
}

/* surround an argument with double quotes if it is the executable path, empty, or contains whitespaces */
static bool needs_quotes(const char *a, bool batch_file, bool is_path)
{
    const char *special = " \r\n\t\v";
    if (is_path) {
        /* Always quote argv[0] so CreateProcessW(NULL, cmdline, ...) never searches across spaces
           into args[1] (CWE-428 unquoted search path execution). */
        return true;
    }
    if (batch_file) {
        if (*a == '"' && SDL_strpbrk(a, "&|<>")) {
            /* %~1 would remove the first quote of the argument, and a batch file that writes "%~1" would then take
               the operators out of its quotes. */
            return true;
        }
        /* cmd.exe also separates arguments at these characters */
        special = " \r\n\t\v\f,;=";
    }
    if (batch_file && has_unicode_space(a)) {
        return true;
    }
    return *a == '\0' || SDL_strpbrk(a, special) != NULL;
}

static bool join_arguments(const char * const *args, LPWSTR *args_out)
{
    size_t len;
    int i;
    size_t i_out;
    char *result;
    bool batch_file = is_batch_file_path(args[0]);

    /* CreateProcessW() does not support backslash-escaped double quotes in argv[0], and '"' is illegal in Windows paths. */
    if (SDL_strchr(args[0], '"') != NULL) {
        *args_out = NULL;
        return SDL_SetError("Executable path can't contain double quotes");
    }
    if (batch_file && SDL_strchr(args[0], '%') != NULL) {
        *args_out = NULL;
        return SDL_SetError("Batch file path can't contain percent signs");
    }

    len = 0;
    for (i = 0; args[i]; i++) {
        const char *a = args[i];
        bool quotes = needs_quotes(a, batch_file, i == 0);

        /* cmd.exe ends the command at a line feed and drops carriage returns, even in quotes, and can't escape them */
        if (batch_file && SDL_strpbrk(a, "\r\n")) {
            *args_out = NULL;
            return SDL_SetError("The arguments of a batch file can't contain line breaks");
        }

        if (quotes) {
            len += 2;
        }

        for (; *a; a++) {
            switch (*a) {
            case '"':
                len += 2;
                break;
            case '\\':
                len += (i > 0 && escape_backslash(a, quotes)) ? 2 : 1;
                break;
            case '%':
                len += (batch_file && i > 0) ? sizeof(BATCH_PERCENT) - 1 : 1;
                break;
            case '^':
            case '&':
            case '|':
            case '<':
            case '>':
                if (batch_file && i > 0) {
                    len += 2;
                } else {
                    len += 1;
                }
                break;
            default:
                len += 1;
                break;
            }
        }
        /* space separator or final '\0' */
        len += 1;
    }

    result = SDL_malloc(len);
    if (!result) {
        *args_out = NULL;
        return false;
    }

    i_out = 0;
    for (i = 0; args[i]; i++) {
        const char *a = args[i];
        bool quotes = needs_quotes(a, batch_file, i == 0);

        if (quotes) {
            result[i_out++] = '"';
        }
        for (; *a; a++) {
            switch (*a) {
            case '"':
                if (batch_file) {
                    result[i_out++] = '"';
                } else {
                    result[i_out++] = '\\';
                }
                result[i_out++] = *a;
                break;
            case '\\':
                result[i_out++] = *a;
                if (i > 0 && escape_backslash(a, quotes)) {
                    result[i_out++] = *a;
                }
                break;
            case '%':
                if (batch_file && i > 0) {
                    SDL_memcpy(&result[i_out], BATCH_PERCENT, sizeof(BATCH_PERCENT) - 1);
                    i_out += sizeof(BATCH_PERCENT) - 1;
                } else {
                    result[i_out++] = *a;
                }
                break;
            case '^':
            case '&':
            case '|':
            case '<':
            case '>':
                /* cmd.exe only removes a caret outside of quotes, so the batch file sees it in an argument with a space.
                   It is needed because a batch file that writes "%1" takes such an argument out of its quotes. */
                if (batch_file && i > 0) {
                    result[i_out++] = '^';
                }
                result[i_out++] = *a;
                break;
            default:
                result[i_out++] = *a;
                break;
            }
        }
        if (quotes) {
            result[i_out++] = '"';
        }
        result[i_out++] = ' ';
    }
    SDL_assert(i_out == len);
    result[len - 1] = '\0';

    *args_out = (LPWSTR)SDL_iconv_string("UTF-16LE", "UTF-8", (const char *)result, len);
    SDL_free(result);
    if (!*args_out) {
        return false;
    }
    return true;
}

static bool join_env(char **env, LPWSTR *env_out)
{
    size_t len;
    char **var;
    char *result;

    len = 0;
    for (var = env; *var; var++) {
        len += SDL_strlen(*var) + 1;
    }
    result = SDL_malloc(len + 1);
    if (!result) {
        return false;
    }

    len = 0;
    for (var = env; *var; var++) {
        size_t l = SDL_strlen(*var);
        SDL_memcpy(result + len, *var, l);
        result[len + l] = '\0';
        len += l + 1;
    }
    result[len] = '\0';

    *env_out = (LPWSTR)SDL_iconv_string("UTF-16LE", "UTF-8", (const char *)result, len);
    SDL_free(result);
    if (!*env_out) {
        return false;
    }
    return true;
}

bool SDL_SYS_CreateProcessWithProperties(SDL_Process *process, SDL_PropertiesID props)
{
    const char * const *args = SDL_GetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, NULL);
    const char *cmdline = SDL_GetStringProperty(props, SDL_PROP_PROCESS_CREATE_CMDLINE_STRING, NULL);
    SDL_Environment *env = SDL_GetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, SDL_GetEnvironment());
    char **envp = NULL;
    const char *working_directory = SDL_GetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, NULL);
    SDL_ProcessIO stdin_option = (SDL_ProcessIO)SDL_GetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_ProcessIO stdout_option = (SDL_ProcessIO)SDL_GetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_ProcessIO stderr_option = (SDL_ProcessIO)SDL_GetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    bool redirect_stderr = SDL_GetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, false) &&
                           !SDL_HasProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER);
    bool hidden = SDL_GetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_HIDDEN_BOOLEAN, false);
    LPWSTR createprocess_cmdline = NULL;
    LPWSTR createprocess_env = NULL;
    LPWSTR createprocess_cwd = NULL;
    STARTUPINFOW startup_info;
    DWORD creation_flags;
    SECURITY_ATTRIBUTES security_attributes;
    HANDLE stdin_pipe[2] = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE };
    HANDLE stdout_pipe[2] = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE };
    HANDLE stderr_pipe[2] = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE };
    HANDLE handle;
    DWORD pipe_mode = PIPE_NOWAIT;
    bool result = false;

    // Keep the malloc() before exec() so that an OOM won't run a process at all
    envp = SDL_GetEnvironmentVariables(env);
    if (!envp) {
        return false;
    }

    SDL_ProcessData *data = SDL_calloc(1, sizeof(*data));
    if (!data) {
        SDL_free(envp);
        return false;
    }
    process->internal = data;
    data->process_information.hProcess = INVALID_HANDLE_VALUE;
    data->process_information.hThread = INVALID_HANDLE_VALUE;

    creation_flags = CREATE_UNICODE_ENVIRONMENT;

    SDL_zero(startup_info);
    startup_info.cb = sizeof(startup_info);
    startup_info.dwFlags |= STARTF_USESTDHANDLES;
    startup_info.hStdInput = INVALID_HANDLE_VALUE;
    startup_info.hStdOutput = INVALID_HANDLE_VALUE;
    startup_info.hStdError = INVALID_HANDLE_VALUE;

    SDL_zero(security_attributes);
    security_attributes.nLength = sizeof(SECURITY_ATTRIBUTES);
    security_attributes.bInheritHandle = TRUE;
    security_attributes.lpSecurityDescriptor = NULL;

    if (SDL_ShouldInit(&create_process_init)) {
        InitializeCriticalSection(&create_process_lock);
        SDL_SetInitialized(&create_process_init, true);
    }
    EnterCriticalSection(&create_process_lock);

    if (cmdline) {
        createprocess_cmdline = WIN_UTF8ToString(cmdline);
        if (!createprocess_cmdline) {
            goto done;
        }
    } else if (!join_arguments(args, &createprocess_cmdline)) {
        goto done;
    }

    if (!join_env(envp, &createprocess_env)) {
        goto done;
    }

    if (working_directory) {
        createprocess_cwd = WIN_UTF8ToStringW(working_directory);
        if (!createprocess_cwd) {
            goto done;
        }
    }

    // Background processes don't have access to the terminal
    // This isn't necessary on Windows, but we keep the same behavior as the POSIX implementation.
    if (process->background) {
        if (stdin_option == SDL_PROCESS_STDIO_INHERITED) {
            stdin_option = SDL_PROCESS_STDIO_NULL;
        }
        if (stdout_option == SDL_PROCESS_STDIO_INHERITED) {
            stdout_option = SDL_PROCESS_STDIO_NULL;
        }
        if (stderr_option == SDL_PROCESS_STDIO_INHERITED) {
            stderr_option = SDL_PROCESS_STDIO_NULL;
        }
        creation_flags |= CREATE_NO_WINDOW;
    } else if (hidden) {
        creation_flags |= CREATE_NO_WINDOW;
    }

    if (process->process_group) {
        data->job_handle = CreateJobObjectW(NULL, NULL);
        if (!data->job_handle) {
            WIN_SetError("CreateJobObjectW()");
            goto done;
        }
        if (process->kill_on_exit) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION job_info;
            SDL_zero(job_info);
            job_info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(data->job_handle, JobObjectExtendedLimitInformation, &job_info, sizeof(job_info))) {
                WIN_SetError("SetInformationJobObject()");
                goto done;
            }
        }
        creation_flags |= CREATE_SUSPENDED;
    }

    switch (stdin_option) {
    case SDL_PROCESS_STDIO_REDIRECT:
        if (!SetupRedirect(props, SDL_PROP_PROCESS_CREATE_STDIN_POINTER, &startup_info.hStdInput)) {
            goto done;
        }
        break;
    case SDL_PROCESS_STDIO_APP:
        if (!CreatePipe(&stdin_pipe[READ_END], &stdin_pipe[WRITE_END], &security_attributes, 0)) {
            stdin_pipe[READ_END] = INVALID_HANDLE_VALUE;
            stdin_pipe[WRITE_END] = INVALID_HANDLE_VALUE;
            goto done;
        }
        if (!SetNamedPipeHandleState(stdin_pipe[WRITE_END], &pipe_mode, NULL, NULL)) {
            WIN_SetError("SetNamedPipeHandleState()");
            goto done;
        }
        if (!SetHandleInformation(stdin_pipe[WRITE_END], HANDLE_FLAG_INHERIT, 0) ) {
            WIN_SetError("SetHandleInformation()");
            goto done;
        }
        startup_info.hStdInput = stdin_pipe[READ_END];
        break;
    case SDL_PROCESS_STDIO_NULL:
        startup_info.hStdInput = CreateFile(TEXT("\\\\.\\NUL"), (GENERIC_READ | GENERIC_WRITE), 0, &security_attributes, OPEN_EXISTING, 0, NULL);
        break;
    case SDL_PROCESS_STDIO_INHERITED:
    default:
        handle = GetStdHandle(STD_INPUT_HANDLE);
        if (!handle || handle == INVALID_HANDLE_VALUE) {
            startup_info.hStdInput = NULL;
        } else if (!DuplicateHandle(GetCurrentProcess(), handle,
                             GetCurrentProcess(), &startup_info.hStdInput,
                             0, TRUE, DUPLICATE_SAME_ACCESS)) {
            startup_info.hStdInput = INVALID_HANDLE_VALUE;
            WIN_SetError("DuplicateHandle()");
            goto done;
        }
        break;
    }

    switch (stdout_option) {
    case SDL_PROCESS_STDIO_REDIRECT:
        if (!SetupRedirect(props, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, &startup_info.hStdOutput)) {
            goto done;
        }
        break;
    case SDL_PROCESS_STDIO_APP:
        if (!CreatePipe(&stdout_pipe[READ_END], &stdout_pipe[WRITE_END], &security_attributes, 0)) {
            stdout_pipe[READ_END] = INVALID_HANDLE_VALUE;
            stdout_pipe[WRITE_END] = INVALID_HANDLE_VALUE;
            goto done;
        }
        if (!SetNamedPipeHandleState(stdout_pipe[READ_END], &pipe_mode, NULL, NULL)) {
            WIN_SetError("SetNamedPipeHandleState()");
            goto done;
        }
        if (!SetHandleInformation(stdout_pipe[READ_END], HANDLE_FLAG_INHERIT, 0) ) {
            WIN_SetError("SetHandleInformation()");
            goto done;
        }
        startup_info.hStdOutput = stdout_pipe[WRITE_END];
        break;
    case SDL_PROCESS_STDIO_NULL:
        startup_info.hStdOutput = CreateFile(TEXT("\\\\.\\NUL"), (GENERIC_READ | GENERIC_WRITE), 0, &security_attributes, OPEN_EXISTING, 0, NULL);
        break;
    case SDL_PROCESS_STDIO_INHERITED:
    default:
        handle = GetStdHandle(STD_OUTPUT_HANDLE);
        if (!handle || handle == INVALID_HANDLE_VALUE) {
            startup_info.hStdOutput = NULL;
        } else if (!DuplicateHandle(GetCurrentProcess(), handle,
                             GetCurrentProcess(), &startup_info.hStdOutput,
                             0, TRUE, DUPLICATE_SAME_ACCESS)) {
            startup_info.hStdOutput = INVALID_HANDLE_VALUE;
            WIN_SetError("DuplicateHandle()");
            goto done;
        }
        break;
    }

    if (redirect_stderr) {
        handle = startup_info.hStdOutput;
        if (!handle || handle == INVALID_HANDLE_VALUE) {
            startup_info.hStdError = NULL;
        } else if (!DuplicateHandle(GetCurrentProcess(), handle,
                             GetCurrentProcess(), &startup_info.hStdError,
                             0, TRUE, DUPLICATE_SAME_ACCESS)) {
            startup_info.hStdError = INVALID_HANDLE_VALUE;
            WIN_SetError("DuplicateHandle()");
            goto done;
        }
    } else {
        switch (stderr_option) {
        case SDL_PROCESS_STDIO_REDIRECT:
            if (!SetupRedirect(props, SDL_PROP_PROCESS_CREATE_STDERR_POINTER, &startup_info.hStdError)) {
                goto done;
            }
            break;
        case SDL_PROCESS_STDIO_APP:
            if (!CreatePipe(&stderr_pipe[READ_END], &stderr_pipe[WRITE_END], &security_attributes, 0)) {
                stderr_pipe[READ_END] = INVALID_HANDLE_VALUE;
                stderr_pipe[WRITE_END] = INVALID_HANDLE_VALUE;
                goto done;
            }
            if (!SetNamedPipeHandleState(stderr_pipe[READ_END], &pipe_mode, NULL, NULL)) {
                WIN_SetError("SetNamedPipeHandleState()");
                goto done;
            }
            if (!SetHandleInformation(stderr_pipe[READ_END], HANDLE_FLAG_INHERIT, 0) ) {
                WIN_SetError("SetHandleInformation()");
                goto done;
            }
            startup_info.hStdError = stderr_pipe[WRITE_END];
            break;
        case SDL_PROCESS_STDIO_NULL:
            startup_info.hStdError = CreateFile(TEXT("\\\\.\\NUL"), (GENERIC_READ | GENERIC_WRITE), 0, &security_attributes, OPEN_EXISTING, 0, NULL);
            break;
        case SDL_PROCESS_STDIO_INHERITED:
        default:
            handle = GetStdHandle(STD_ERROR_HANDLE);
            if (!handle || handle == INVALID_HANDLE_VALUE) {
                startup_info.hStdError = NULL;
            } else if (!DuplicateHandle(GetCurrentProcess(), handle,
                                 GetCurrentProcess(), &startup_info.hStdError,
                                 0, TRUE, DUPLICATE_SAME_ACCESS)) {
                startup_info.hStdError = INVALID_HANDLE_VALUE;
                WIN_SetError("DuplicateHandle()");
                goto done;
            }
            break;
        }
    }

    // Set up the streams before there is a process, SDL_DestroyProcess() closes them if it can't be created
    if (stdin_option == SDL_PROCESS_STDIO_APP) {
        if (!SetupStream(process, &stdin_pipe[WRITE_END], "wb", SDL_PROP_PROCESS_STDIN_POINTER)) {
            goto done;
        }
    }
    if (stdout_option == SDL_PROCESS_STDIO_APP) {
        if (!SetupStream(process, &stdout_pipe[READ_END], "rb", SDL_PROP_PROCESS_STDOUT_POINTER)) {
            goto done;
        }
    }
    if (stderr_option == SDL_PROCESS_STDIO_APP) {
        if (!SetupStream(process, &stderr_pipe[READ_END], "rb", SDL_PROP_PROCESS_STDERR_POINTER)) {
            goto done;
        }
    }

    // Changing the value once the ID is known can't fail
    if (!SDL_SetNumberProperty(process->props, SDL_PROP_PROCESS_PID_NUMBER, 0)) {
        goto done;
    }

    if (!CreateProcessW(NULL, createprocess_cmdline, NULL, NULL, TRUE, creation_flags, createprocess_env, createprocess_cwd, &startup_info, &data->process_information)) {
        WIN_SetError("CreateProcess");
        goto done;
    }

    if (data->job_handle) {
        if (!AssignProcessToJobObject(data->job_handle, data->process_information.hProcess)) {
            WIN_SetError("AssignProcessToJobObject()");
            TerminateProcess(data->process_information.hProcess, 1);
            CloseHandle(data->process_information.hThread);
            CloseHandle(data->process_information.hProcess);
            data->process_information.hThread = INVALID_HANDLE_VALUE;
            data->process_information.hProcess = INVALID_HANDLE_VALUE;
            goto done;
        }
        if (ResumeThread(data->process_information.hThread) == (DWORD)-1) {
            WIN_SetError("ResumeThread()");
            TerminateJobObject(data->job_handle, 1);
            CloseHandle(data->process_information.hThread);
            CloseHandle(data->process_information.hProcess);
            data->process_information.hThread = INVALID_HANDLE_VALUE;
            data->process_information.hProcess = INVALID_HANDLE_VALUE;
            goto done;
        }
    }

    SDL_SetNumberProperty(process->props, SDL_PROP_PROCESS_PID_NUMBER, data->process_information.dwProcessId);

    result = true;

done:
    if (startup_info.hStdInput != NULL &&
        startup_info.hStdInput != INVALID_HANDLE_VALUE &&
        startup_info.hStdInput != stdin_pipe[READ_END]) {
        CloseHandle(startup_info.hStdInput);
    }
    if (startup_info.hStdOutput != NULL &&
        startup_info.hStdOutput != INVALID_HANDLE_VALUE &&
        startup_info.hStdOutput != stdout_pipe[WRITE_END]) {
        CloseHandle(startup_info.hStdOutput);
    }
    if (startup_info.hStdError != NULL &&
        startup_info.hStdError != INVALID_HANDLE_VALUE &&
        startup_info.hStdError != stderr_pipe[WRITE_END]) {
        CloseHandle(startup_info.hStdError);
    }
    if (stdin_pipe[READ_END] != INVALID_HANDLE_VALUE) {
        CloseHandle(stdin_pipe[READ_END]);
    }
    if (stdout_pipe[WRITE_END] != INVALID_HANDLE_VALUE) {
        CloseHandle(stdout_pipe[WRITE_END]);
    }
    if (stderr_pipe[WRITE_END] != INVALID_HANDLE_VALUE) {
        CloseHandle(stderr_pipe[WRITE_END]);
    }
    SDL_free(createprocess_cmdline);
    SDL_free(createprocess_env);
    SDL_free(createprocess_cwd);
    SDL_free(envp);

    if (!result) {
        if (data->job_handle) {
            CloseHandle(data->job_handle);
            data->job_handle = NULL;
        }
        if (stdin_pipe[WRITE_END] != INVALID_HANDLE_VALUE) {
            CloseHandle(stdin_pipe[WRITE_END]);
        }
        if (stdout_pipe[READ_END] != INVALID_HANDLE_VALUE) {
            CloseHandle(stdout_pipe[READ_END]);
        }
        if (stderr_pipe[READ_END] != INVALID_HANDLE_VALUE) {
            CloseHandle(stderr_pipe[READ_END]);
        }
    }
    LeaveCriticalSection(&create_process_lock);
    return result;
}

static BOOL CALLBACK terminate_app(HWND hwnd, LPARAM lparam)
{
    DWORD current_proc_id = 0, *term_info = (DWORD *) lparam;
    GetWindowThreadProcessId(hwnd, &current_proc_id);
    if (current_proc_id == term_info[0] && PostMessage(hwnd, WM_CLOSE, 0, 0)) {
        term_info[1]++;
    }
    return TRUE;
}

bool SDL_SYS_KillProcess(SDL_Process *process, bool force)
{
    if (!force) {
        // term_info[0] is the process ID, term_info[1] is number of successful tries
        DWORD term_info[2];
        term_info[0] = process->internal->process_information.dwProcessId;
        term_info[1] = 0;
        EnumWindows(terminate_app, (LPARAM) &term_info);
        if (term_info[1] || PostThreadMessage(process->internal->process_information.dwThreadId, WM_CLOSE, 0, 0)) {
            return true;
        }
        // Don't use GenerateConsoleCtrlEvent() here. The process isn't the root of a process group, so the event could reach this application.
    }
    if (process->internal->job_handle) {
        if (!TerminateJobObject(process->internal->job_handle, 1)) {
            return WIN_SetError("TerminateJobObject failed");
        }
        return true;
    }
    if (!TerminateProcess(process->internal->process_information.hProcess, 1)) {
        return WIN_SetError("TerminateProcess failed");
    }
    return true;
}

bool SDL_SYS_WaitProcess(SDL_Process *process, bool block, int *exitcode)
{
    DWORD result;

    result = WaitForSingleObject(process->internal->process_information.hProcess, block ? INFINITE : 0);

    if (result == WAIT_OBJECT_0) {
        DWORD rc;
        if (!GetExitCodeProcess(process->internal->process_information.hProcess, &rc)) {
            return WIN_SetError("GetExitCodeProcess");
        }
        if (exitcode) {
            *exitcode = (int)rc;
        }
        return true;
    } else if (result == WAIT_FAILED) {
        return WIN_SetError("WaitForSingleObject(hProcess) returned WAIT_FAILED");
    } else {
        SDL_ClearError();
        return false;
    }
}

void SDL_SYS_DestroyProcess(SDL_Process *process)
{
    SDL_ProcessData *data = process->internal;
    SDL_IOStream *io;

    io = (SDL_IOStream *)SDL_GetPointerProperty(process->props, SDL_PROP_PROCESS_STDIN_POINTER, NULL);
    if (io) {
        SDL_CloseIO(io);
    }
    io = (SDL_IOStream *)SDL_GetPointerProperty(process->props, SDL_PROP_PROCESS_STDERR_POINTER, NULL);
    if (io) {
        SDL_CloseIO(io);
    }
    io = (SDL_IOStream *)SDL_GetPointerProperty(process->props, SDL_PROP_PROCESS_STDOUT_POINTER, NULL);
    if (io) {
        SDL_CloseIO(io);
    }
    if (data) {
        if (data->job_handle) {
            CloseHandle(data->job_handle);
        }
        if (data->process_information.hThread != INVALID_HANDLE_VALUE) {
            CloseHandle(data->process_information.hThread);
        }
        if (data->process_information.hProcess != INVALID_HANDLE_VALUE) {
            CloseHandle(data->process_information.hProcess);
        }
    }
    SDL_free(data);
}

int SDL_SYS_GetCurrentProcessId(void)
{
    return (int)GetCurrentProcessId();
}

char *SDL_SYS_GetCurrentProcessName(void)
{
    char *path = WIN_GetModulePath(NULL);
    if (!path) {
        return NULL;
    }

    const char *slash = SDL_strrchr(path, '\\');
    const char *fslash = SDL_strrchr(path, '/');
    const char *sep = (fslash && (!slash || fslash > slash)) ? fslash : slash;
    if (sep && sep[1] != '\0') {
        const size_t slen = SDL_strlen(sep + 1) + 1;
        SDL_memmove(path, sep + 1, slen);
        char *shrunk = (char *)SDL_realloc(path, slen);
        return shrunk ? shrunk : path;
    }

    return path;
}

#endif // SDL_PROCESS_WINDOWS
