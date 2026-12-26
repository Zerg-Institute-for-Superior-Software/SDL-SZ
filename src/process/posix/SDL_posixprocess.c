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

#ifdef SDL_PROCESS_POSIX

#include <dirent.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#if !defined(HAVE_PIPE2) && !defined(SDL_THREADS_DISABLED)
#include <pthread.h>
#endif

#include "../SDL_sysprocess.h"
#include "../../io/SDL_iostream_c.h"


#if defined(HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR_NP) && \
    !defined(HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR)
#define HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR
#define posix_spawn_file_actions_addchdir posix_spawn_file_actions_addchdir_np
#endif

#define READ_END 0
#define WRITE_END 1

// A process that another thread creates must not inherit a new pipe. Without pipe2() that could happen until the pipe has
// the close-on-exec flag, so no process can be created in the meantime.
#if !defined(HAVE_PIPE2) && !defined(SDL_THREADS_DISABLED)
static pthread_mutex_t inherit_lock = PTHREAD_MUTEX_INITIALIZER;
#define LockInheritance()   pthread_mutex_lock(&inherit_lock)
#define UnlockInheritance() pthread_mutex_unlock(&inherit_lock)
#else
#define LockInheritance()
#define UnlockInheritance()
#endif

struct SDL_ProcessData {
    pid_t pid;
    SDL_ProcessData *next;
};

// Processes that were still running when they were destroyed. Somebody has to wait for them once they exit, or they stay
// around as zombies.
static SDL_SpinLock destroyed_processes_lock;
static SDL_ProcessData *destroyed_processes;

// What the child that launches a background process reports back
typedef struct BackgroundLaunch
{
    pid_t pid;
    int error;
} BackgroundLaunch;

static void CleanupStream(void *userdata, void *value)
{
    SDL_Process *process = (SDL_Process *)value;
    const char *property = (const char *)userdata;

    SDL_ClearProperty(process->props, property);
}

// The stream owns the file descriptor. It is also closed if this fails.
static bool SetupStream(SDL_Process *process, int fd, const char *mode, const char *property)
{
    // Set the file descriptor to non-blocking mode
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);

    SDL_IOStream *io = SDL_IOFromFD(fd, true);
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

// Set if SIGPIPE is ignored because of SDL and not because of the application
static SDL_AtomicInt sigpipe_ignored;

static void IgnoreSignal(int sig)
{
    struct sigaction action;

    sigaction(SIGPIPE, NULL, &action);
#ifdef HAVE_SA_SIGACTION
    if (action.sa_handler == SIG_DFL && (void (*)(int))action.sa_sigaction == SIG_DFL) {
#else
    if (action.sa_handler == SIG_DFL) {
#endif
        if (sig == SIGPIPE) {
            SDL_SetAtomicInt(&sigpipe_ignored, 1);
        }
        action.sa_handler = SIG_IGN;
        sigaction(sig, &action, NULL);
    }
}

static bool CreatePipe(int fds[2])
{
    // Make sure the pipe isn't accidentally inherited by another thread creating a process
#ifdef HAVE_PIPE2
    if (pipe2(fds, O_CLOEXEC) < 0) {
        return SDL_SetError("pipe2() failed: %s", strerror(errno));
    }
#else
    LockInheritance();
    if (pipe(fds) < 0) {
        SDL_SetError("pipe() failed: %s", strerror(errno));
        UnlockInheritance();
        return false;
    }
    fcntl(fds[READ_END], F_SETFD, fcntl(fds[READ_END], F_GETFD) | FD_CLOEXEC);
    fcntl(fds[WRITE_END], F_SETFD, fcntl(fds[WRITE_END], F_GETFD) | FD_CLOEXEC);
    UnlockInheritance();
#endif

    // Make sure we don't crash if we write when the pipe is closed
    IgnoreSignal(SIGPIPE);

    return true;
}

// Threads created by SDL block these signals, see SDL_SYS_SetupThread(). A new process inherits the mask, but it should get
// them. If only some of them are blocked, that's up to the application.
static void UnblockThreadSignals(sigset_t *mask)
{
    static const int thread_signals[] = {
        SIGHUP, SIGINT, SIGQUIT, SIGPIPE, SIGALRM, SIGTERM, SIGWINCH,
        SIGVTALRM, SIGPROF
    };

    for (int i = 0; i < SDL_arraysize(thread_signals); ++i) {
        if (!sigismember(mask, thread_signals[i])) {
            return;
        }
    }
    for (int i = 0; i < SDL_arraysize(thread_signals); ++i) {
        sigdelset(mask, thread_signals[i]);
    }
}

// A new process should start with the signal state of the application, without the changes that SDL made
static bool SetSpawnAttributes(posix_spawnattr_t *attr, bool process_group)
{
    struct sigaction action;
    sigset_t mask;
    sigset_t default_signals;
    short flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
    int result;

#ifdef SDL_THREADS_DISABLED
    sigprocmask(SIG_SETMASK, NULL, &mask);
#else
    pthread_sigmask(SIG_SETMASK, NULL, &mask);
#endif
    UnblockThreadSignals(&mask);

    // SDL can start to ignore SIGPIPE at any time before the process is created, even if it doesn't do that yet
    sigemptyset(&default_signals);
    sigaction(SIGPIPE, NULL, &action);
    if (action.sa_handler != SIG_IGN || SDL_GetAtomicInt(&sigpipe_ignored)) {
        sigaddset(&default_signals, SIGPIPE);
    }

    result = posix_spawnattr_setsigmask(attr, &mask);
    if (result == 0) {
        result = posix_spawnattr_setsigdefault(attr, &default_signals);
    }
    if (result == 0 && process_group) {
        flags |= POSIX_SPAWN_SETPGROUP;
        result = posix_spawnattr_setpgroup(attr, 0);
    }
    if (result == 0) {
        result = posix_spawnattr_setflags(attr, flags);
    }
    if (result != 0) {
        return SDL_SetError("Couldn't set the spawn attributes of the process: %s", strerror(result));
    }
    return true;
}

static pid_t WaitForPID(pid_t pid, int *status, int options)
{
    pid_t result;
    do {
        result = waitpid(pid, status, options);
    } while (result < 0 && errno == EINTR);
    return result;
}

static void ReapDestroyedProcesses(void)
{
    SDL_LockSpinlock(&destroyed_processes_lock);
    SDL_ProcessData **link = &destroyed_processes;
    while (*link) {
        SDL_ProcessData *data = *link;
        if (WaitForPID(data->pid, NULL, WNOHANG) == 0) {
            // Still running
            link = &data->next;
        } else {
            *link = data->next;
            SDL_free(data);
        }
    }
    SDL_UnlockSpinlock(&destroyed_processes_lock);
}

static bool GetStreamFD(SDL_PropertiesID props, const char *property, int *result, int *nonblocking_fd)
{
    SDL_IOStream *io = (SDL_IOStream *)SDL_GetPointerProperty(props, property, NULL);
    if (!io) {
        SDL_SetError("%s is not set", property);
        return false;
    }

    int fd = (int)SDL_GetNumberProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);
    if (fd < 0) {
        SDL_SetError("%s doesn't have SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER available", property);
        return false;
    }

    // The streams of a process are non-blocking. The new process would share this mode, and programs don't expect it.
    int flags = fcntl(fd, F_GETFL);
    if (flags >= 0 && (flags & O_NONBLOCK)) {
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
        *nonblocking_fd = fd;
    }

    *result = fd;
    return true;
}

static bool AddFileDescriptorCloseActions(posix_spawn_file_actions_t *fa)
{
    DIR *dir = opendir("/proc/self/fd");
    if (!dir) {
        dir = opendir("/dev/fd");
    }
    if (dir) {
        int dir_fd = dirfd(dir);
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            int fd = SDL_atoi(entry->d_name);
            if (fd <= STDERR_FILENO || fd == dir_fd) {
                continue;
            }

            int flags = fcntl(fd, F_GETFD);
            if (flags < 0 || (flags & FD_CLOEXEC)) {
                continue;
            }
            if (posix_spawn_file_actions_addclose(fa, fd) != 0) {
                closedir(dir);
                return SDL_SetError("posix_spawn_file_actions_addclose failed: %s", strerror(errno));
            }
        }
        closedir(dir);
    } else {
        long max_fd = sysconf(_SC_OPEN_MAX);
        if (max_fd <= 0) {
            max_fd = 1024;
        } else if (max_fd > 65536) {
            max_fd = 65536;
        }
        for (int fd = (int)(max_fd - 1); fd > STDERR_FILENO; --fd) {
            int flags = fcntl(fd, F_GETFD);
            if (flags < 0 || (flags & FD_CLOEXEC)) {
                continue;
            }
            if (posix_spawn_file_actions_addclose(fa, fd) != 0) {
                return SDL_SetError("posix_spawn_file_actions_addclose failed: %s", strerror(errno));
            }
        }
    }
    return true;
}

bool SDL_SYS_CreateProcessWithProperties(SDL_Process *process, SDL_PropertiesID props)
{
    char * const *args = SDL_GetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, NULL);
    SDL_Environment *env = SDL_GetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, SDL_GetEnvironment());
    char **envp = NULL;
    const char *working_directory = SDL_GetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, NULL);
    SDL_ProcessIO stdin_option = (SDL_ProcessIO)SDL_GetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_ProcessIO stdout_option = (SDL_ProcessIO)SDL_GetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_ProcessIO stderr_option = (SDL_ProcessIO)SDL_GetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    bool redirect_stderr = SDL_GetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, false) &&
                           !SDL_HasProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER);
    int stdin_pipe[2] = { -1, -1 };
    int stdout_pipe[2] = { -1, -1 };
    int stderr_pipe[2] = { -1, -1 };
    int nonblocking_fds[3] = { -1, -1, -1 };
    int fd = -1;

    ReapDestroyedProcesses();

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

    posix_spawnattr_t attr;
    posix_spawn_file_actions_t fa;

    // Changing the value once the PID is known can't fail
    if (!SDL_SetNumberProperty(process->props, SDL_PROP_PROCESS_PID_NUMBER, 0)) {
        goto posix_spawn_fail_none;
    }

    if (posix_spawnattr_init(&attr) != 0) {
        SDL_SetError("posix_spawnattr_init failed: %s", strerror(errno));
        goto posix_spawn_fail_none;
    }

    if (posix_spawn_file_actions_init(&fa) != 0) {
        SDL_SetError("posix_spawn_file_actions_init failed: %s", strerror(errno));
        goto posix_spawn_fail_attr;
    }

    if (!SetSpawnAttributes(&attr, process->process_group)) {
        goto posix_spawn_fail_all;
    }

    if (working_directory) {
#ifdef HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR
#ifdef SDL_PLATFORM_APPLE
        if (__builtin_available(macOS 10.15, *)) {
            if (posix_spawn_file_actions_addchdir_np(&fa, working_directory) != 0) {
                SDL_SetError("posix_spawn_file_actions_addchdir failed: %s", strerror(errno));
                goto posix_spawn_fail_all;
            }
        } else {
            SDL_SetError("Setting the working directory is only supported on macOS 10.15 and newer");
            goto posix_spawn_fail_all;
        }
#else
        if (posix_spawn_file_actions_addchdir(&fa, working_directory) != 0) {
            SDL_SetError("posix_spawn_file_actions_addchdir failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
#endif // SDL_PLATFORM_APPLE
#else
        SDL_SetError("Setting the working directory is not supported");
        goto posix_spawn_fail_all;
#endif
    }

    // Background processes don't have access to the terminal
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
    }

    switch (stdin_option) {
    case SDL_PROCESS_STDIO_REDIRECT:
        if (!GetStreamFD(props, SDL_PROP_PROCESS_CREATE_STDIN_POINTER, &fd, &nonblocking_fds[STDIN_FILENO])) {
            goto posix_spawn_fail_all;
        }
        if (posix_spawn_file_actions_adddup2(&fa, fd, STDIN_FILENO) != 0) {
            SDL_SetError("posix_spawn_file_actions_adddup2 failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
        break;
    case SDL_PROCESS_STDIO_APP:
        if (!CreatePipe(stdin_pipe)) {
            goto posix_spawn_fail_all;
        }
        if (posix_spawn_file_actions_adddup2(&fa, stdin_pipe[READ_END], STDIN_FILENO) != 0) {
            SDL_SetError("posix_spawn_file_actions_adddup2 failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
        break;
    case SDL_PROCESS_STDIO_NULL:
        if (posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0) != 0) {
            SDL_SetError("posix_spawn_file_actions_addopen failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
        break;
    case SDL_PROCESS_STDIO_INHERITED:
    default:
        break;
    }

    switch (stdout_option) {
    case SDL_PROCESS_STDIO_REDIRECT:
        if (!GetStreamFD(props, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, &fd, &nonblocking_fds[STDOUT_FILENO])) {
            goto posix_spawn_fail_all;
        }
        if (posix_spawn_file_actions_adddup2(&fa, fd, STDOUT_FILENO) != 0) {
            SDL_SetError("posix_spawn_file_actions_adddup2 failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
        break;
    case SDL_PROCESS_STDIO_APP:
        if (!CreatePipe(stdout_pipe)) {
            goto posix_spawn_fail_all;
        }
        if (posix_spawn_file_actions_adddup2(&fa, stdout_pipe[WRITE_END], STDOUT_FILENO) != 0) {
            SDL_SetError("posix_spawn_file_actions_adddup2 failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
        break;
    case SDL_PROCESS_STDIO_NULL:
        if (posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0644) != 0) {
            SDL_SetError("posix_spawn_file_actions_addopen failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
        break;
    case SDL_PROCESS_STDIO_INHERITED:
    default:
        break;
    }

    if (redirect_stderr) {
        if (posix_spawn_file_actions_adddup2(&fa, STDOUT_FILENO, STDERR_FILENO) != 0) {
            SDL_SetError("posix_spawn_file_actions_adddup2 failed: %s", strerror(errno));
            goto posix_spawn_fail_all;
        }
    } else {
        switch (stderr_option) {
        case SDL_PROCESS_STDIO_REDIRECT:
            if (!GetStreamFD(props, SDL_PROP_PROCESS_CREATE_STDERR_POINTER, &fd, &nonblocking_fds[STDERR_FILENO])) {
                goto posix_spawn_fail_all;
            }
            if (posix_spawn_file_actions_adddup2(&fa, fd, STDERR_FILENO) != 0) {
                SDL_SetError("posix_spawn_file_actions_adddup2 failed: %s", strerror(errno));
                goto posix_spawn_fail_all;
            }
            break;
        case SDL_PROCESS_STDIO_APP:
            if (!CreatePipe(stderr_pipe)) {
                goto posix_spawn_fail_all;
            }
            if (posix_spawn_file_actions_adddup2(&fa, stderr_pipe[WRITE_END], STDERR_FILENO) != 0) {
                SDL_SetError("posix_spawn_file_actions_adddup2 failed: %s", strerror(errno));
                goto posix_spawn_fail_all;
            }
            break;
        case SDL_PROCESS_STDIO_NULL:
            if (posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0644) != 0) {
                SDL_SetError("posix_spawn_file_actions_addopen failed: %s", strerror(errno));
                goto posix_spawn_fail_all;
            }
            break;
        case SDL_PROCESS_STDIO_INHERITED:
        default:
            break;
        }
    }

    // Set up the streams before there is a process, SDL_DestroyProcess() closes them if it can't be created
    if (stdin_option == SDL_PROCESS_STDIO_APP) {
        fd = stdin_pipe[WRITE_END];
        stdin_pipe[WRITE_END] = -1;
        if (!SetupStream(process, fd, "wb", SDL_PROP_PROCESS_STDIN_POINTER)) {
            goto posix_spawn_fail_all;
        }
    }

    if (stdout_option == SDL_PROCESS_STDIO_APP) {
        fd = stdout_pipe[READ_END];
        stdout_pipe[READ_END] = -1;
        if (!SetupStream(process, fd, "rb", SDL_PROP_PROCESS_STDOUT_POINTER)) {
            goto posix_spawn_fail_all;
        }
    }

    if (stderr_option == SDL_PROCESS_STDIO_APP) {
        fd = stderr_pipe[READ_END];
        stderr_pipe[READ_END] = -1;
        if (!SetupStream(process, fd, "rb", SDL_PROP_PROCESS_STDERR_POINTER)) {
            goto posix_spawn_fail_all;
        }
    }

    if (!AddFileDescriptorCloseActions(&fa)) {
        goto posix_spawn_fail_all;
    }

    // Spawn the new process
    if (process->background) {
        BackgroundLaunch launch;
        int pid_pipe[2];
        if (!CreatePipe(pid_pipe)) {
            goto posix_spawn_fail_all;
        }
        LockInheritance();
        const pid_t pid = fork();
        if (pid != 0) {
            UnlockInheritance();
        }
        switch (pid) {
        case -1:
            SDL_SetError("fork() failed: %s", strerror(errno));
            close(pid_pipe[READ_END]);
            close(pid_pipe[WRITE_END]);
            goto posix_spawn_fail_all;

        case 0:
            // Detach from the terminal and launch the process
            setsid();
            SDL_zero(launch);
            launch.error = posix_spawnp(&launch.pid, args[0], &fa, &attr, args, envp);
            // Write the PID back to the parent so it can be waited on
            close(pid_pipe[READ_END]);
            if (write(pid_pipe[WRITE_END], &launch, sizeof(launch)) != sizeof(launch)) {
                _exit(errno);
            }
            close(pid_pipe[WRITE_END]);
            _exit(0);

        default:
            // Wait for the child to launch and report the PID back
            close(pid_pipe[WRITE_END]);
            ssize_t bytes_read;
            do {
                bytes_read = read(pid_pipe[READ_END], &launch, sizeof(launch));
            } while (bytes_read < 0 && errno == EINTR);
            close(pid_pipe[READ_END]);
            // The child exits after its report, don't leave it as a zombie
            WaitForPID(pid, NULL, 0);
            if ((size_t)bytes_read != sizeof(launch)) {
                SDL_SetError("Failed to read child PID from pipe");
                goto posix_spawn_fail_all;
            }
            if (launch.error != 0) {
                SDL_SetError("posix_spawn() failed: %s", strerror(launch.error));
                goto posix_spawn_fail_all;
            }
            data->pid = launch.pid;
            break;
        }
    } else {
        LockInheritance();
        int result = posix_spawnp(&data->pid, args[0], &fa, &attr, args, envp);
        UnlockInheritance();
        if (result != 0) {
            SDL_SetError("posix_spawn() failed: %s", strerror(result));
            goto posix_spawn_fail_all;
        }
    }
    SDL_SetNumberProperty(process->props, SDL_PROP_PROCESS_PID_NUMBER, data->pid);

    if (stdin_option == SDL_PROCESS_STDIO_APP) {
        close(stdin_pipe[READ_END]);
    }
    if (stdout_option == SDL_PROCESS_STDIO_APP) {
        close(stdout_pipe[WRITE_END]);
    }
    if (stderr_option == SDL_PROCESS_STDIO_APP) {
        close(stderr_pipe[WRITE_END]);
    }

    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    SDL_free(envp);

    return true;

    /* --------------------------------------------------------------------- */

posix_spawn_fail_all:
    posix_spawn_file_actions_destroy(&fa);

posix_spawn_fail_attr:
    posix_spawnattr_destroy(&attr);

posix_spawn_fail_none:
    // The application can still use its streams, so put them back into the mode that they had
    for (int i = 0; i < SDL_arraysize(nonblocking_fds); ++i) {
        if (nonblocking_fds[i] >= 0) {
            fcntl(nonblocking_fds[i], F_SETFL, fcntl(nonblocking_fds[i], F_GETFL) | O_NONBLOCK);
        }
    }
    if (stdin_pipe[READ_END] >= 0) {
        close(stdin_pipe[READ_END]);
    }
    if (stdin_pipe[WRITE_END] >= 0) {
        close(stdin_pipe[WRITE_END]);
    }
    if (stdout_pipe[READ_END] >= 0) {
        close(stdout_pipe[READ_END]);
    }
    if (stdout_pipe[WRITE_END] >= 0) {
        close(stdout_pipe[WRITE_END]);
    }
    if (stderr_pipe[READ_END] >= 0) {
        close(stderr_pipe[READ_END]);
    }
    if (stderr_pipe[WRITE_END] >= 0) {
        close(stderr_pipe[WRITE_END]);
    }
    SDL_free(envp);
    return false;
}

bool SDL_SYS_KillProcess(SDL_Process *process, bool force)
{
    const int sig = force ? SIGKILL : SIGTERM;
    const pid_t pid = process->internal->pid;
    int ret;

    if (process->process_group && pid > 0) {
        ret = kill(-pid, sig);
        if (ret < 0 && errno == ESRCH) {
            ret = kill(pid, sig);
        }
    } else {
        ret = kill(pid, sig);
    }
    if (ret == 0) {
        return true;
    } else {
        return SDL_SetError("Could not kill(): %s", strerror(errno));
    }
}

static bool IsBackgroundProcessAlive(pid_t pid)
{
    if (kill(pid, 0) != 0 && errno != EPERM) {
        return false;
    }
#ifdef SDL_PLATFORM_LINUX
    // In containers where PID 1 does not reap orphaned grandchildren, an exited
    // background process remains a zombie and kill(pid, 0) keeps returning 0.
    char path[64];
    SDL_snprintf(path, sizeof(path), "/proc/%lld/stat", (long long)pid);
#ifdef O_CLOEXEC
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
#else
    const int fd = open(path, O_RDONLY);
#endif
    if (fd >= 0) {
        char buf[512];
        ssize_t len;
        do {
            len = read(fd, buf, sizeof(buf) - 1);
        } while (len < 0 && errno == EINTR);
        close(fd);
        if (len > 0) {
            buf[len] = '\0';
            const char *rparen = SDL_strrchr(buf, ')');
            if (rparen && rparen[1] == ' ' && (rparen[2] == 'Z' || rparen[2] == 'X' || rparen[2] == 'x')) {
                return false;
            }
        }
    }
#endif
    return true;
}

bool SDL_SYS_WaitProcess(SDL_Process *process, bool block, int *exitcode)
{
    int wstatus = 0;
    int ret;
    pid_t pid = process->internal->pid;

    if (process->background) {
        // We can't wait on the status, so we'll poll to see if it's alive
        if (block) {
            while (IsBackgroundProcessAlive(pid)) {
                SDL_Delay(10);
            }
        } else {
            if (IsBackgroundProcessAlive(pid)) {
                return false;
            }
        }
        *exitcode = 0;
        return true;
    } else {
        ret = WaitForPID(pid, &wstatus, block ? 0 : WNOHANG);
        if (ret < 0) {
            if (errno == ECHILD) {
                // We can't get the status because something else waited or
                // set the SIGCHLD signal to SIG_IGN.
                *exitcode = SDL_PROCESS_EXITCODE_UNKNOWN;
                return true;
            } else {
                return SDL_SetError("Could not waitpid(): %s", strerror(errno));
            }
        }

        if (ret == 0) {
            SDL_ClearError();
            return false;
        }

        if (WIFEXITED(wstatus)) {
            *exitcode = WEXITSTATUS(wstatus);
        } else if (WIFSIGNALED(wstatus)) {
            *exitcode = -WTERMSIG(wstatus);
        } else {
            *exitcode = SDL_PROCESS_EXITCODE_UNKNOWN;
        }

        return true;
    }
}

void SDL_SYS_DestroyProcess(SDL_Process *process)
{
    SDL_IOStream *io;

    io = (SDL_IOStream *)SDL_GetPointerProperty(process->props, SDL_PROP_PROCESS_STDIN_POINTER, NULL);
    if (io) {
        SDL_CloseIO(io);
    }

    io = (SDL_IOStream *)SDL_GetPointerProperty(process->props, SDL_PROP_PROCESS_STDOUT_POINTER, NULL);
    if (io) {
        SDL_CloseIO(io);
    }

    io = (SDL_IOStream *)SDL_GetPointerProperty(process->props, SDL_PROP_PROCESS_STDERR_POINTER, NULL);
    if (io) {
        SDL_CloseIO(io);
    }

    SDL_ProcessData *data = process->internal;
    if (process->alive && !process->background) {
        SDL_LockSpinlock(&destroyed_processes_lock);
        data->next = destroyed_processes;
        destroyed_processes = data;
        SDL_UnlockSpinlock(&destroyed_processes_lock);
    } else {
        SDL_free(data);
    }
    ReapDestroyedProcesses();
}

int SDL_SYS_GetCurrentProcessId(void)
{
    return (int)getpid();
}

char *SDL_SYS_GetCurrentProcessName(void)
{
#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_FREEBSD) || defined(SDL_PLATFORM_NETBSD) || defined(SDL_PLATFORM_OPENBSD) || defined(SDL_PLATFORM_DRAGONFLY)
    const char *name = getprogname();
    if (!name || !*name) {
        SDL_SetError("Unable to get current process name");
        return NULL;
    }
    return SDL_strdup(name);
#elif defined(SDL_PLATFORM_LINUX)
    // Prefer /proc/self/exe (portable across glibc, musl, and Android) and strip to basename.
    size_t buflen = 256;
    char *buf = NULL;

    while (buflen <= 65536) {
        char *ptr = (char *)SDL_realloc(buf, buflen);
        if (!ptr) {
            SDL_free(buf);
            return NULL;
        }
        buf = ptr;

        const ssize_t len = readlink("/proc/self/exe", buf, buflen - 1);
        if (len < 0) {
            SDL_free(buf);
            buf = NULL;
            break;
        }
        if ((size_t)len < buflen - 1) {
            buf[len] = '\0';
            const char *slash = SDL_strrchr(buf, '/');
            if (slash && slash[1] != '\0') {
                const size_t slen = SDL_strlen(slash + 1) + 1;
                SDL_memmove(buf, slash + 1, slen);
                char *shrunk = (char *)SDL_realloc(buf, slen);
                return shrunk ? shrunk : buf;
            }
            return buf;
        }
        buflen *= 2;
    }
    SDL_free(buf);

    // Fallback to /proc/self/comm when /proc/self/exe is restricted.
    {
        int flags = O_RDONLY;
#ifdef O_CLOEXEC
        flags |= O_CLOEXEC;
#endif
        const int fd = open("/proc/self/comm", flags);
        if (fd >= 0) {
            char comm[256];
            ssize_t nread;
            do {
                nread = read(fd, comm, sizeof(comm) - 1);
            } while (nread < 0 && errno == EINTR);
            close(fd);
            if (nread > 0) {
                while (nread > 0 && (comm[nread - 1] == '\n' || comm[nread - 1] == '\r')) {
                    --nread;
                }
                comm[nread] = '\0';
                if (nread > 0) {
                    return SDL_strdup(comm);
                }
            }
        }
    }

    SDL_SetError("Unable to get current process name");
    return NULL;
#else
    SDL_Unsupported();
    return NULL;
#endif
}

#endif // SDL_PROCESS_POSIX
