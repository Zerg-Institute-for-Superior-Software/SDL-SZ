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

#include <errno.h>
#include <spawn.h>
#ifdef SDL_PLATFORM_CYGWIN
#include <pthread.h>
#endif
#ifdef SDL_PLATFORM_LINUX
#include <sys/prctl.h>
#endif
#include <sys/time.h>
#include <unistd.h>

#ifdef TEST_WITHOUT_PIPE2
#undef HAVE_PIPE2
#endif

/* Lets a test do something right after SDL has created a pipe, and right before it creates a process */
static void (*pipe_hook)(void);
static void (*spawn_hook)(void);

/* How many more pipes can be created until that fails, or -1 */
static int available_pipes = -1;

static bool CanCreatePipe(void)
{
    if (available_pipes == 0) {
        errno = EMFILE;
        return false;
    }
    if (available_pipes > 0) {
        --available_pipes;
    }
    return true;
}

#ifdef HAVE_PIPE2
static int Pipe2WithHook(int fds[2], int flags)
{
    const int result = CanCreatePipe() ? pipe2(fds, flags) : -1;
    if (pipe_hook) {
        pipe_hook();
    }
    return result;
}
#else
static int PipeWithHook(int fds[2])
{
    const int result = CanCreatePipe() ? pipe(fds) : -1;
    if (pipe_hook) {
        pipe_hook();
    }
    return result;
}
#endif

static bool fail_fork;

static pid_t ForkWithHook(void)
{
    if (fail_fork) {
        errno = EAGAIN;
        return -1;
    }
    if (spawn_hook) {
        spawn_hook();
    }
    return fork();
}

/* How long the process that launches a background process takes for each step */
static Uint32 launch_delay;

static int SpawnWithHook(pid_t *pid, const char *file, const posix_spawn_file_actions_t *actions,
                         const posix_spawnattr_t *attributes, char * const argv[], char * const envp[])
{
    if (spawn_hook) {
        spawn_hook();
    }
    SDL_Delay(launch_delay);
    return posix_spawnp(pid, file, actions, attributes, argv, envp);
}

static ssize_t DelayedWrite(int fd, const void *data, size_t size)
{
    const ssize_t result = write(fd, data, size);
    SDL_Delay(launch_delay);
    return result;
}

/* Counts attempts to close something that isn't open. It could belong to another thread by then. */
static int bad_closes;

static int CloseWithCheck(int fd)
{
    const int result = close(fd);
    if (result < 0 && errno == EBADF) {
        ++bad_closes;
    }
    return result;
}

#define close        CloseWithCheck
#define pipe         PipeWithHook
#define pipe2        Pipe2WithHook
#define fork         ForkWithHook
#define posix_spawnp SpawnWithHook
#define write        DelayedWrite
#include "process/posix/SDL_posixprocess.c"
#undef close
#undef pipe
#undef pipe2
#undef fork
#undef posix_spawnp
#undef write

#include "regression.h"

#include "../../testautomation_memory.h"
#include "checkedmemory.h"

/* This program can also be the process that a test starts: "--child <mode> ..." */
static const char *program;

static const struct
{
    int number;
    const char *name;
} signals[] = {
    { SIGHUP, "SIGHUP" },
    { SIGINT, "SIGINT" },
    { SIGQUIT, "SIGQUIT" },
    { SIGPIPE, "SIGPIPE" },
    { SIGALRM, "SIGALRM" },
    { SIGTERM, "SIGTERM" },
    { SIGWINCH, "SIGWINCH" },
    { SIGVTALRM, "SIGVTALRM" },
    { SIGPROF, "SIGPROF" },
    { SIGCHLD, "SIGCHLD" },
    { SIGUSR1, "SIGUSR1" },
    { SIGUSR2, "SIGUSR2" },
};

static void ChildDelay(Uint32 ms)
{
#ifdef SDL_PLATFORM_CYGWIN
    /* Cygwin delivers POSIX signals during usleep(), but not during a native Windows wait. */
    usleep(ms * 1000);
#else
    SDL_Delay(ms);
#endif
}

static int RunChild(char *argv[])
{
    if (SDL_strcmp(argv[0], "sleep") == 0) { /* milliseconds, exit code */
        ChildDelay((Uint32)SDL_atoi(argv[1]));
        return SDL_atoi(argv[2]);
    }
    if (SDL_strcmp(argv[0], "print") == 0) { /* milliseconds, text */
        SDL_Delay((Uint32)SDL_atoi(argv[1]));
        printf("%s\n", argv[2]);
        return 0;
    }
    if (SDL_strcmp(argv[0], "nonblocking") == 0) { /* the exit code has a bit for every non-blocking standard stream */
        int result = 0;
        int fd;
        for (fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd) {
            result |= (fcntl(fd, F_GETFL) & O_NONBLOCK) ? (1 << fd) : 0;
        }
        return result;
    }
    if (SDL_strcmp(argv[0], "blocked") == 0) { /* prints the blocked signals */
        sigset_t mask;
        int i;
        sigprocmask(SIG_SETMASK, NULL, &mask);
        for (i = 0; i < SDL_arraysize(signals); ++i) {
            if (sigismember(&mask, signals[i].number)) {
                printf("%s ", signals[i].name);
            }
        }
        return 0;
    }
    if (SDL_strcmp(argv[0], "ignored") == 0) { /* prints the ignored signals */
        struct sigaction action;
        int i;
        for (i = 0; i < SDL_arraysize(signals); ++i) {
            if (sigaction(signals[i].number, NULL, &action) == 0 && action.sa_handler == SIG_IGN) {
                printf("%s ", signals[i].name);
            }
        }
        return 0;
    }
    if (SDL_strcmp(argv[0], "spawn_grandchild") == 0) {
        pid_t gpid = fork();
        if (gpid == 0) {
            ChildDelay(20000);
            _exit(0);
        }
        if (gpid < 0) {
            return 98;
        }
        printf("grandchild=%lld\n", (long long)gpid);
        fflush(stdout);
        ChildDelay(20000);
        return 0;
    }
    return 99;
}

static SDL_realloc_func original_realloc;
static SDL_AtomicInt fail_large_realloc;

static void *SDLCALL ReallocWithFailure(void *mem, size_t size)
{
    if (size > 64 * 1024 && SDL_CompareAndSwapAtomicInt(&fail_large_realloc, 1, 0)) {
        return NULL;
    }
    return original_realloc(mem, size);
}

typedef struct ReadProcessCall
{
    SDL_Process *process;
    SDL_Semaphore *done;
    void *data;
    size_t size;
    int exit_code;
    char error[128];
} ReadProcessCall;

static int SDLCALL ReadProcessThread(void *userdata)
{
    ReadProcessCall *call = (ReadProcessCall *)userdata;

    SDL_ClearError();
    call->data = SDL_ReadProcess(call->process, &call->size, &call->exit_code);
    SDL_strlcpy(call->error, SDL_GetError(), sizeof(call->error));
    SDL_SignalSemaphore(call->done);
    return 0;
}

/* Reads the output of a process that writes 300000 bytes, which is more than a pipe can hold, with a pause in between. */
static void ReadLargeOutput(ReadProcessCall *call)
{
    const char *script = "dd if=/dev/zero bs=1000 count=100 2>/dev/null; sleep 0.1; dd if=/dev/zero bs=1000 count=200 2>/dev/null; exit 7";
    const char *args[] = { "sh", "-c", script, NULL };
    SDL_Thread *thread;

    SDL_zerop(call);
    call->process = SDL_CreateProcess(args, true);
    call->done = SDL_CreateSemaphore(0);
    REQUIRE(call->process && call->done);
    thread = SDL_CreateThread(ReadProcessThread, "read", call);
    REQUIRE(thread != NULL);
    if (!SDL_WaitSemaphoreTimeout(call->done, 10000)) {
        CHECK(!"SDL_ReadProcess() returns");
        kill(call->process->internal->pid, SIGKILL);
    }
    SDL_WaitThread(thread, NULL);
    SDL_DestroySemaphore(call->done);
    SDL_DestroyProcess(call->process);
}

static void read_out_of_memory(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_free_func free_func;
    ReadProcessCall call;

    ReadLargeOutput(&call);
    CHECK(call.data != NULL);
    CHECK_INT(call.size, 300000);
    CHECK_INT(call.exit_code, 7);
    SDL_free(call.data);

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &original_realloc, &free_func);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, ReallocWithFailure, free_func));
    SDL_SetAtomicInt(&fail_large_realloc, 1);
    ReadLargeOutput(&call);
    CHECK_INT(SDL_GetAtomicInt(&fail_large_realloc), 0);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, original_realloc, free_func));
    CHECK(call.data == NULL);
    CHECK_INT(call.exit_code, 7);
    CHECK(SDL_strcmp(call.error, "Out of memory") == 0);
}

static SDL_Process *CreateBackgroundProcess(const char * const *args)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;

    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    return process;
}

/* A child that has exited, but that nobody waited for, counts as well. */
static bool HasChildren(void)
{
#ifdef SDL_PLATFORM_CYGWIN
    /* Cygwin has no waitid(). All callers expect no children, so reaping one is already a test failure. */
    pid_t result;
    do {
        result = waitpid(-1, NULL, WNOHANG);
    } while (result < 0 && errno == EINTR);
    return result >= 0 || errno != ECHILD;
#else
    siginfo_t info;

    return waitid(P_ALL, 0, &info, WEXITED | WNOHANG | WNOWAIT) == 0;
#endif
}

static void background_launch_failure(void)
{
    const char *args[] = { "true", NULL };
    const char *bad_args[] = { "/nonexistent/program", NULL };
    SDL_Process *process;

    CHECK(!HasChildren());

    process = CreateBackgroundProcess(args);
    CHECK(process != NULL);
    CHECK(!HasChildren()); /* it's a child of a process that is gone */
    SDL_DestroyProcess(process);

    SDL_ClearError();
    process = CreateBackgroundProcess(bad_args);
    CHECK(process == NULL);
    CHECK(!HasChildren());
    printf("error: %s\n", SDL_GetError());
    CHECK(SDL_strstr(SDL_GetError(), strerror(ENOENT)) != NULL);
}

static volatile sig_atomic_t signal_count;

static void CountSignal(int sig)
{
    ++signal_count;
}

/* Interrupts the system calls of this process with a signal every 50 ms. */
static void InterruptSystemCalls(bool enabled)
{
    struct sigaction action;
    struct itimerval timer;

    SDL_zero(action);
    action.sa_handler = CountSignal; /* without SA_RESTART */
    sigemptyset(&action.sa_mask);
    REQUIRE(sigaction(SIGALRM, &action, NULL) == 0);

    SDL_zero(timer);
    timer.it_value.tv_usec = enabled ? 50000 : 0;
    timer.it_interval = timer.it_value;
    REQUIRE(setitimer(ITIMER_REAL, &timer, NULL) == 0);
    signal_count = 0;
}

static void wait_interrupted(void)
{
    const char *args[] = { program, "--child", "sleep", "500", "7", NULL };
    SDL_Process *process = SDL_CreateProcess(args, false);
    int exit_code = -1;

    REQUIRE(process != NULL);
    InterruptSystemCalls(true);
    CHECK(SDL_WaitProcess(process, true, &exit_code));
    CHECK(signal_count > 0);
    InterruptSystemCalls(false);
    CHECK_INT(exit_code, 7);
    SDL_DestroyProcess(process);
}

static void background_launch_interrupted(void)
{
    const char *args[] = { "true", NULL };
    SDL_Process *process;

    launch_delay = 200;
    InterruptSystemCalls(true);
    process = CreateBackgroundProcess(args);
    CHECK(signal_count > 0);
    InterruptSystemCalls(false);
    launch_delay = 0;
    if (!process) {
        printf("error: %s\n", SDL_GetError());
    }
    CHECK(process != NULL);
    CHECK(!HasChildren());
    SDL_DestroyProcess(process);
}

static bool IsNonBlocking(SDL_IOStream *io)
{
    const int fd = (int)SDL_GetNumberProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);

    return (fcntl(fd, F_GETFL) & O_NONBLOCK) != 0;
}

/* Starts a process that uses the given streams, or a new pipe for the output if there is no stream for it. */
static SDL_Process *CreateRedirectedProcess(const char * const *args, SDL_IOStream *in, SDL_IOStream *out, SDL_IOStream *err)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;

    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_POINTER, in);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, out ? SDL_PROCESS_STDIO_REDIRECT : SDL_PROCESS_STDIO_APP);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, out);
    if (err) {
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_POINTER, err);
    }
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    return process;
}

static void redirect_process_streams(void)
{
    const char *cat_args[] = { "cat", NULL };
    const char *print_args[] = { program, "--child", "print", "200", "hello", NULL };
    const char *nonblocking_args[] = { program, "--child", "nonblocking", NULL };
    const char *bad_args[] = { "/nonexistent/program", NULL };
    SDL_Process *first, *second, *third;
    SDL_IOStream *in, *out, *err;
    char *text;
    int exit_code = -1;

    /* The second process has to wait for its input */
    first = SDL_CreateProcess(print_args, true);
    REQUIRE(first != NULL);
    second = CreateRedirectedProcess(cat_args, SDL_GetProcessOutput(first), NULL, NULL);
    REQUIRE(second != NULL);
    text = (char *)SDL_ReadProcess(second, NULL, &exit_code);
    CHECK(text && SDL_strcmp(text, "hello\n") == 0);
    CHECK_INT(exit_code, 0);
    SDL_free(text);
    SDL_DestroyProcess(second);
    CHECK(SDL_WaitProcess(first, true, NULL));
    SDL_DestroyProcess(first);

    first = SDL_CreateProcess(cat_args, true);
    third = SDL_CreateProcess(cat_args, true);
    REQUIRE(first && third);
    in = SDL_GetProcessInput(first);
    out = SDL_GetProcessOutput(first);
    err = SDL_GetProcessInput(third);
    CHECK(IsNonBlocking(in));
    CHECK(IsNonBlocking(out));
    CHECK(IsNonBlocking(err));

    /* The application keeps the streams if there is no second process */
    CHECK(!CreateRedirectedProcess(bad_args, out, in, err));
    CHECK(IsNonBlocking(in));
    CHECK(IsNonBlocking(out));
    CHECK(IsNonBlocking(err));

    second = CreateRedirectedProcess(nonblocking_args, out, in, err);
    REQUIRE(second != NULL);
    CHECK(SDL_WaitProcess(second, true, &exit_code));
    CHECK_INT(exit_code, 0);
    SDL_DestroyProcess(second);

    SDL_CloseIO(in);
    SDL_CloseIO(err);
    CHECK(SDL_WaitProcess(first, true, NULL));
    CHECK(SDL_WaitProcess(third, true, NULL));
    SDL_DestroyProcess(first);
    SDL_DestroyProcess(third);
}

/* Runs this program with the given mode, and checks what it prints. */
static void CheckChildOutput(const char *mode, bool background, const char *expected)
{
    const char *args[] = { program, "--child", mode, NULL };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;
    char *text;

    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, background);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);

    text = (char *)SDL_ReadProcess(process, NULL, NULL);
    REQUIRE(text != NULL);
    if (SDL_strcmp(text, expected) != 0) {
        printf("%s process, %s: \"%s\", expected \"%s\"\n", background ? "background" : "normal", mode, text, expected);
        CHECK(!"the output is as expected");
    }
    SDL_free(text);
    SDL_DestroyProcess(process);
}

/* Replaces the signal mask of this thread. */
static void BlockSignals(int sig1, int sig2)
{
    sigset_t mask;

    sigemptyset(&mask);
    if (sig1) {
        sigaddset(&mask, sig1);
    }
    if (sig2) {
        sigaddset(&mask, sig2);
    }
    REQUIRE(pthread_sigmask(SIG_SETMASK, &mask, NULL) == 0);
}

static int SDLCALL CheckSignalMaskThread(void *userdata)
{
    const char *expected = (const char *)userdata;
    const char *args[] = { program, "--child", "sleep", "3000", "0", NULL };
    SDL_Process *process;
    int exit_code = 0;

    CheckChildOutput("blocked", false, expected);
    CheckChildOutput("blocked", true, expected);

    process = SDL_CreateProcess(args, false);
    REQUIRE(process != NULL);
    CHECK(SDL_KillProcess(process, false));
    CHECK(SDL_WaitProcess(process, true, &exit_code));
    CHECK_INT(exit_code, -SIGTERM);
    SDL_DestroyProcess(process);
    return 0;
}

static int SDLCALL CheckBlockedSignalThread(void *userdata)
{
#ifdef SDL_PLATFORM_CYGWIN
    /* SDL uses native Windows threads here. They don't inherit the creating thread's POSIX signal mask. */
    BlockSignals(SIGUSR1, 0);
#endif
    return CheckSignalMaskThread(userdata);
}

static void child_signal_mask(void)
{
    SDL_Thread *thread;

    BlockSignals(0, 0);
    CheckSignalMaskThread("");
    thread = SDL_CreateThread(CheckSignalMaskThread, "signals", "");
    REQUIRE(thread != NULL);
    SDL_WaitThread(thread, NULL);

    /* If the application blocks a signal, new processes inherit that */
    BlockSignals(SIGUSR1, 0);
    CheckSignalMaskThread("SIGUSR1 ");
    thread = SDL_CreateThread(CheckBlockedSignalThread, "signals", "SIGUSR1 ");
    REQUIRE(thread != NULL);
    SDL_WaitThread(thread, NULL);

    BlockSignals(SIGINT, SIGTERM);
    CheckChildOutput("blocked", false, "SIGINT SIGTERM ");
    BlockSignals(0, 0);
}

static void child_ignored_signals(void)
{
    const char *args[] = { "true", NULL };
    SDL_Process *process;
    int i;

    /* This program may have inherited some from nohup or a shell */
    for (i = 0; i < SDL_arraysize(signals); ++i) {
        signal(signals[i].number, SIG_DFL);
    }

    /* If the application ignores a signal, new processes inherit that. This is about what happens before SDL creates its
       first pipe, so no other case can run before this one in the same process. */
    signal(SIGUSR1, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    CheckChildOutput("ignored", false, "SIGPIPE SIGUSR1 ");
    CheckChildOutput("ignored", true, "SIGPIPE SIGUSR1 ");
    signal(SIGUSR1, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);

    /* SDL ignores SIGPIPE to survive writing to a process that has exited. That isn't meant for other processes. */
    CheckChildOutput("ignored", false, "");
    process = SDL_CreateProcess(args, true);
    REQUIRE(process != NULL);
    CHECK(SDL_WaitProcess(process, true, NULL));
    CHECK_INT(SDL_WriteIO(SDL_GetProcessInput(process), "text", 4), 0);
    SDL_DestroyProcess(process);
    CheckChildOutput("ignored", false, "");
    CheckChildOutput("ignored", true, "");
}

static SDL_ThreadID main_thread;
static SDL_Semaphore *second_has_descriptors;
static SDL_Semaphore *first_has_pipe;
static SDL_Semaphore *second_is_created;

/* The second process inherits what is inheritable now. Waits for the pipe of the first process, or until it's clear that
   there won't be one before the second process exists. */
static void WaitForPipeOfFirstProcess(void)
{
    spawn_hook = NULL;
    SDL_SignalSemaphore(second_has_descriptors);
    SDL_WaitSemaphoreTimeout(first_has_pipe, 1000);
}

static void WaitForSecondProcess(void)
{
    if (SDL_GetCurrentThreadID() == main_thread) {
        SDL_SignalSemaphore(first_has_pipe);
        SDL_WaitSemaphoreTimeout(second_is_created, 5000);
    }
}

typedef struct SecondProcess
{
    bool background;
    SDL_Process *process;
} SecondProcess;

#ifdef SDL_PLATFORM_CYGWIN
static void *CreateSecondProcess(void *userdata)
#else
static int SDLCALL CreateSecondProcess(void *userdata)
#endif
{
    const char *args[] = { program, "--child", "sleep", "20000", "0", NULL };
    SecondProcess *second = (SecondProcess *)userdata;

    second->process = second->background ? CreateBackgroundProcess(args) : SDL_CreateProcess(args, false);
    SDL_SignalSemaphore(second_is_created);
    return 0;
}

/* Reads until the end of the output. */
static bool HasOutputEnded(SDL_Process *process, Uint64 timeout)
{
    SDL_IOStream *io = SDL_GetProcessOutput(process);
    const Uint64 deadline = SDL_GetTicks() + timeout;
    char buffer[256];

    while (SDL_ReadIO(io, buffer, sizeof(buffer)) > 0 || SDL_GetIOStatus(io) == SDL_IO_STATUS_NOT_READY) {
        if (SDL_GetTicks() >= deadline) {
            return false;
        }
        SDL_Delay(1);
    }
    return SDL_GetIOStatus(io) == SDL_IO_STATUS_EOF;
}

/* Two threads create a process at the same time. */
static void CheckInheritedPipe(bool background)
{
    const char *args[] = { program, "--child", "print", "0", "hello", NULL };
    SecondProcess second = { background, NULL };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *first;
#ifdef SDL_PLATFORM_CYGWIN
    pthread_t thread;
#else
    SDL_Thread *thread;
#endif

    REQUIRE(props != 0);
    main_thread = SDL_GetCurrentThreadID();
    second_has_descriptors = SDL_CreateSemaphore(0);
    first_has_pipe = SDL_CreateSemaphore(0);
    second_is_created = SDL_CreateSemaphore(0);
    REQUIRE(second_has_descriptors && first_has_pipe && second_is_created);

    spawn_hook = WaitForPipeOfFirstProcess;
#ifdef SDL_PLATFORM_CYGWIN
    /* Cygwin needs a POSIX thread context to fork the background launcher reliably. */
    REQUIRE(pthread_create(&thread, NULL, CreateSecondProcess, &second) == 0);
#else
    thread = SDL_CreateThread(CreateSecondProcess, "second", &second);
    REQUIRE(thread != NULL);
#endif
    REQUIRE(SDL_WaitSemaphoreTimeout(second_has_descriptors, 5000));

    pipe_hook = WaitForSecondProcess;
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    first = SDL_CreateProcessWithProperties(props);
#ifdef SDL_PLATFORM_CYGWIN
    REQUIRE(pthread_join(thread, NULL) == 0);
#else
    SDL_WaitThread(thread, NULL);
#endif
    pipe_hook = NULL;
    REQUIRE(first && second.process);

    /* The output of the first process ends when that process does, whatever the second one is doing */
    CHECK(SDL_WaitProcess(first, true, NULL));
    CHECK(!SDL_WaitProcess(second.process, false, NULL));
    CHECK(HasOutputEnded(first, 1000));

    CHECK(SDL_KillProcess(second.process, true));
    CHECK(SDL_WaitProcess(second.process, true, NULL));
    SDL_DestroyProcess(second.process);
    SDL_DestroyProcess(first);
    SDL_DestroySemaphore(second_has_descriptors);
    SDL_DestroySemaphore(first_has_pipe);
    SDL_DestroySemaphore(second_is_created);
    SDL_DestroyProperties(props);
}

static void inherited_pipe(void)
{
    CheckInheritedPipe(false);
    CheckInheritedPipe(true);
}

static int CountDescriptors(void)
{
    int count = 0;
    int fd;

    for (fd = 0; fd < 256; ++fd) {
        count += (fcntl(fd, F_GETFD) >= 0);
    }
    return count;
}

/* Checks that a process has everything that was requested, and ends it. */
static void CheckNewProcess(SDL_Process *process)
{
    const SDL_PropertiesID props = SDL_GetProcessProperties(process);
    SDL_IOStream *in = (SDL_IOStream *)SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDIN_POINTER, NULL);

    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_PROCESS_PID_NUMBER, 0), process->internal->pid);
    CHECK(in != NULL);
    CHECK(SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDOUT_POINTER, NULL) != NULL);
    CHECK(SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDERR_POINTER, NULL) != NULL);
    if (in) {
        /* This is the way to end the input */
        CHECK(SDL_CloseIO(in));
        CHECK(SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDIN_POINTER, NULL) == NULL);
    }
    if (!in || SDL_HasProperty(props, SDL_PROP_PROCESS_STDIN_POINTER)) {
        exit(1); /* the process wouldn't end, or SDL_DestroyProcess() would close the stream again */
    }
    CHECK(SDL_WaitProcess(process, true, NULL));
    SDL_DestroyProcess(process);
}

static void create_out_of_memory(void)
{
    const char *args[] = { "cat", NULL };
    const char *bad_args[] = { "/nonexistent/program", NULL };
    const SDL_PropertiesID props = SDL_CreateProperties();
    int descriptors;
    int i;

    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);
    descriptors = CountDescriptors();

    /* Each allocation fails once, until there are enough of them for the whole process */
    for (i = 0;; ++i) {
        SDL_Process *process;
        bool failed;

        FailAllocation(i);
        process = SDL_CreateProcessWithProperties(props);
        failed = RestoreAllocations();

        if (process) {
            CheckNewProcess(process);
        } else {
            CHECK(!HasChildren());
        }
        CHECK_INT(CountDescriptors(), descriptors);
        CHECK_INT(bad_closes, 0);
        if (!failed) {
            CHECK(process != NULL);
            break;
        }
    }
    printf("%d allocations\n", i);
    CHECK(i > 10);

    /* The same without a process for the streams */
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)bad_args);
    CHECK(!SDL_CreateProcessWithProperties(props));
    CHECK(SDL_strstr(SDL_GetError(), strerror(ENOENT)) != NULL);
    CHECK_INT(CountDescriptors(), descriptors);
    CHECK_INT(bad_closes, 0);

    SDL_DestroyProperties(props);
}

/* An option that got lost must not result in another kind of process. */
static void create_options_out_of_memory(void)
{
    const char *args[] = { "cat", NULL };
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;
    bool failed;
    int i;

    for (i = 0, failed = true; failed; ++i) {
        FailAllocation(i);
        process = SDL_CreateProcess(args, true);
        failed = RestoreAllocations();

        CHECK(process || failed);
        if (process) {
            CHECK(SDL_GetProcessInput(process) != NULL);
            CHECK(SDL_GetProcessOutput(process) != NULL);
            CHECK(SDL_CloseIO(SDL_GetProcessInput(process)));
            CHECK(SDL_WaitProcess(process, true, NULL));
            SDL_DestroyProcess(process);
        }
    }
    CHECK(i > 10);

    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    for (i = 0, failed = true; failed; ++i) {
        FailAllocation(i);
        process = SDL_CreateProcessWithProperties(props);
        failed = RestoreAllocations();

        CHECK(process || failed);
        if (process) {
            CHECK(SDL_GetBooleanProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_BACKGROUND_BOOLEAN, false));
            CHECK(SDL_WaitProcess(process, true, NULL));
            SDL_DestroyProcess(process);
        }
    }
    CHECK(i > 10);
    SDL_DestroyProperties(props);
}

static void fork_failure(void)
{
    const char *args[] = { "true", NULL };
    const int descriptors = CountDescriptors();

    fail_fork = true;
    CHECK(!CreateBackgroundProcess(args));
    fail_fork = false;
    CHECK(SDL_strstr(SDL_GetError(), strerror(EAGAIN)) != NULL);
    CHECK_INT(CountDescriptors(), descriptors);
}

static void pipe_failure(void)
{
    const char *args[] = { "cat", NULL };
    const SDL_PropertiesID props = SDL_CreateProperties();
    const int descriptors = CountDescriptors();
    int i;

    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);

    /* One pipe for each stream, and one for the PID */
    for (i = 0; i < 4; ++i) {
        available_pipes = i;
        SDL_ClearError();
        CHECK(!SDL_CreateProcessWithProperties(props));
        CHECK_INT(available_pipes, 0);
        CHECK(SDL_strstr(SDL_GetError(), strerror(EMFILE)) != NULL);
        CHECK_INT(CountDescriptors(), descriptors);
        CHECK(!HasChildren());
    }
    available_pipes = -1;
    SDL_DestroyProperties(props);
}

/* Waits until a child has exited, but leaves it to others to clean up after it. They may have done that already. */
static void WaitForChildExit(pid_t pid)
{
#ifdef SDL_PLATFORM_CYGWIN
    /* Observe the zombie without reaping it, so SDL still has to perform the cleanup. */
    const Uint64 deadline = SDL_GetTicks() + 10000;
    char path[64];

    SDL_snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    do {
        char buf[512];
        const char *state;
        ssize_t size;
        const int fd = open(path, O_RDONLY);
        if (fd < 0 && (errno == ENOENT || errno == ESRCH)) {
            return; /* Already reaped */
        }
        REQUIRE(fd >= 0);
        size = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        REQUIRE(size > 0);
        buf[size] = '\0';
        state = SDL_strrchr(buf, ')');
        if (state && SDL_strncmp(state, ") Z ", 4) == 0) {
            return;
        }
        SDL_Delay(1);
    } while (SDL_GetTicks() < deadline);
    REQUIRE(!"Timed out waiting for child exit");
#else
    siginfo_t info;

    REQUIRE(waitid(P_PID, (id_t)pid, &info, WEXITED | WNOWAIT) == 0 || errno == ECHILD);
#endif
}

static void destroy_running_process(void)
{
    const char *cat_args[] = { "cat", NULL };
    const char *sleep_args[] = { program, "--child", "sleep", "20000", "0", NULL };
    pid_t pids[5];
    pid_t running;
    SDL_Process *process;
    int allocations;
    int i;

    REQUIRE(InstallCheckedMemory());
    REQUIRE(!HasChildren());

    /* This allocates memory that is kept, like the environment */
    process = SDL_CreateProcess(sleep_args, false);
    REQUIRE(process != NULL);
    CHECK(SDL_KillProcess(process, true));
    CHECK(SDL_WaitProcess(process, true, NULL));
    SDL_DestroyProcess(process);
#ifdef SDL_PLATFORM_CYGWIN
    /* Initialize the clock used by WaitForChildExit before counting allocations. */
    (void)SDL_GetTicks();
#endif
    allocations = GetNumCheckedBlocks();

    /* These are running until SDL_DestroyProcess() closes their input */
    for (i = 0; i < SDL_arraysize(pids); ++i) {
        process = SDL_CreateProcess(cat_args, true);
        REQUIRE(process != NULL);
        pids[i] = process->internal->pid;
        CHECK(!SDL_WaitProcess(process, false, NULL));
        SDL_DestroyProcess(process);
    }
    for (i = 0; i < SDL_arraysize(pids); ++i) {
        WaitForChildExit(pids[i]);
    }

    /* Creating another process gets rid of them, but not of this one, which keeps running */
    process = SDL_CreateProcess(sleep_args, false);
    REQUIRE(process != NULL);
    running = process->internal->pid;
    for (i = 0; i < SDL_arraysize(pids); ++i) {
        CHECK_INT(waitpid(pids[i], NULL, WNOHANG), -1);
    }
    SDL_DestroyProcess(process);
    CHECK_INT(waitpid(running, NULL, WNOHANG), 0);

    /* Destroying another process is enough, too, whether that one is running or not */
    process = SDL_CreateProcess(sleep_args, false);
    REQUIRE(process != NULL);
    pids[0] = process->internal->pid;
    CHECK(kill(running, SIGKILL) == 0);
    WaitForChildExit(running);
    SDL_DestroyProcess(process);
    CHECK_INT(waitpid(running, NULL, WNOHANG), -1);
    CHECK_INT(waitpid(pids[0], NULL, WNOHANG), 0);

    process = SDL_CreateProcess(sleep_args, false);
    REQUIRE(process != NULL);
    CHECK(kill(pids[0], SIGKILL) == 0);
    WaitForChildExit(pids[0]);
    CHECK(SDL_KillProcess(process, true));
    CHECK(SDL_WaitProcess(process, true, NULL));
    SDL_DestroyProcess(process);
    CHECK(!HasChildren());
    CHECK_INT(GetNumCheckedBlocks(), allocations);
}

static void wait_background_zombie(void)
{
#ifdef SDL_PLATFORM_LINUX
    SDL_Process fake_process;
    SDL_ProcessData fake_data;
    int exit_code = -1;
    pid_t zombie;

    zombie = fork();
    REQUIRE(zombie >= 0);
    if (zombie == 0) {
        _exit(0);
    }

    /* Wait until the child has exited without reaping it, leaving a zombie */
    WaitForChildExit(zombie);
    CHECK_INT(kill(zombie, 0), 0);
    CHECK(!IsBackgroundProcessAlive(zombie));

    SDL_zero(fake_process);
    SDL_zero(fake_data);
    fake_process.alive = true;
    fake_process.background = true;
    fake_process.internal = &fake_data;
    fake_data.pid = zombie;

    CHECK(SDL_SYS_WaitProcess(&fake_process, false, &exit_code));
    CHECK_INT(exit_code, 0);
    exit_code = -1;
    CHECK(SDL_SYS_WaitProcess(&fake_process, true, &exit_code));
    CHECK_INT(exit_code, 0);

    CHECK_INT(waitpid(zombie, NULL, 0), zombie);

    /* Verify a process whose comm contains ") Z " is not misclassified as a zombie while alive */
    {
        int ready_pipe[2];
        char byte = 0;
        ssize_t nread;

        REQUIRE(pipe(ready_pipe) == 0);
        zombie = fork();
        REQUIRE(zombie >= 0);
        if (zombie == 0) {
            close(ready_pipe[0]);
            prctl(PR_SET_NAME, "foo) Z ", 0, 0, 0);
            if (write(ready_pipe[1], "1", 1) != 1) {
                _exit(1);
            }
            close(ready_pipe[1]);
            for (;;) {
                pause();
            }
        }
        close(ready_pipe[1]);
        do {
            nread = read(ready_pipe[0], &byte, 1);
        } while (nread < 0 && errno == EINTR);
        close(ready_pipe[0]);
        REQUIRE(nread == 1);

        CHECK(IsBackgroundProcessAlive(zombie));

        REQUIRE(kill(zombie, SIGKILL) == 0);
        WaitForChildExit(zombie);
        CHECK_INT(kill(zombie, 0), 0);
        CHECK(!IsBackgroundProcessAlive(zombie));
        CHECK_INT(waitpid(zombie, NULL, 0), zombie);
    }
#else
    SKIP("Linux-only /proc zombie detection test");
#endif
}

typedef struct
{
    int expected_pid;
    SDL_AtomicInt failures;
} PosixCurrentProcessThreadCtx;

static int SDLCALL PosixCurrentProcessWorker(void *userdata)
{
    PosixCurrentProcessThreadCtx *ctx = (PosixCurrentProcessThreadCtx *)userdata;
    const char *first_name = NULL;
    int i;
    for (i = 0; i < 64; ++i) {
        const int pid = SDL_GetCurrentProcessId();
        const char *name = SDL_GetCurrentProcessName();
        if (pid != ctx->expected_pid || !name || name[0] == '\0') {
            SDL_AddAtomicInt(&ctx->failures, 1);
            return 1;
        }
        if (!first_name) {
            first_name = name;
        } else if (name != first_name) {
            SDL_AddAtomicInt(&ctx->failures, 1);
            return 1;
        }
    }
    return 0;
}

static void current_process_id_and_name(void)
{
    const int os_pid = (int)getpid();
    const int pid = SDL_GetCurrentProcessId();
    const char *name1;
    const char *name2;
    const char *name3;
    PosixCurrentProcessThreadCtx ctx;
    SDL_Thread *threads[4];
    int i;

    CHECK_INT(pid, os_pid);
    CHECK(pid > 0);

    name1 = SDL_GetCurrentProcessName();
    REQUIRE(name1 != NULL);
    CHECK(name1[0] != '\0');
    CHECK(SDL_strchr(name1, '/') == NULL);
    CHECK(SDL_strstr(name1, "regress_process_posix") != NULL);

    name2 = SDL_GetCurrentProcessName();
    CHECK(name2 == name1);

    /* Reset cached process name via SDL_Quit() and stress concurrent cold-init across threads. */
    SDL_Quit();

    ctx.expected_pid = os_pid;
    SDL_SetAtomicInt(&ctx.failures, 0);
    for (i = 0; i < SDL_arraysize(threads); ++i) {
        threads[i] = SDL_CreateThread(PosixCurrentProcessWorker, "posix_proc_worker", &ctx);
        REQUIRE(threads[i] != NULL);
    }
    for (i = 0; i < SDL_arraysize(threads); ++i) {
        int status = -1;
        SDL_WaitThread(threads[i], &status);
        CHECK_INT(status, 0);
    }
    CHECK_INT(SDL_GetAtomicInt(&ctx.failures), 0);

    name3 = SDL_GetCurrentProcessName();
    REQUIRE(name3 != NULL);
    CHECK(SDL_strstr(name3, "regress_process_posix") != NULL);
    SDL_Quit();
}

static bool ReadLineWithTimeout(SDL_Process *process, char *buf, size_t bufsize, Uint64 timeout_ms)
{
    SDL_IOStream *io = SDL_GetProcessOutput(process);
    const Uint64 deadline = SDL_GetTicks() + timeout_ms;
    size_t len = 0;
    buf[0] = '\0';
    while (len + 1 < bufsize) {
        const size_t got = SDL_ReadIO(io, buf + len, bufsize - 1 - len);
        len += got;
        buf[len] = '\0';
        if (SDL_strchr(buf, '\n') != NULL) {
            return true;
        }
        if (got == 0) {
            if (SDL_GetIOStatus(io) != SDL_IO_STATUS_NOT_READY || SDL_GetTicks() >= deadline) {
                return false;
            }
            SDL_Delay(5);
        }
    }
    return false;
}

static bool WaitProcessDead(pid_t pid, Uint64 timeout_ms)
{
    const Uint64 deadline = SDL_GetTicks() + timeout_ms;
    while (IsBackgroundProcessAlive(pid)) {
        if (SDL_GetTicks() >= deadline) {
            return false;
        }
        SDL_Delay(10);
    }
    return true;
}

static void process_group_and_kill_on_exit(void)
{
    const char *args[] = { program, "--child", "spawn_grandchild", NULL };
    char line[128];
    const char *eq;
    pid_t child_pid;
    pid_t grand_pid;
    SDL_PropertiesID props;
    SDL_Process *process;
    int exitcode = 0;

    /* Subtest 1: SDL_PROP_PROCESS_CREATE_PROCESS_GROUP_BOOLEAN terminates full process tree on KillProcess. */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_PROCESS_GROUP_BOOLEAN, true));
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);
    CHECK(SDL_GetBooleanProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PROCESS_GROUP_BOOLEAN, false));
    child_pid = (pid_t)SDL_GetNumberProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PID_NUMBER, 0);
    REQUIRE(child_pid > 0);
    REQUIRE(ReadLineWithTimeout(process, line, sizeof(line), 5000));
    eq = SDL_strstr(line, "grandchild=");
    REQUIRE(eq != NULL);
    grand_pid = (pid_t)SDL_strtoll(eq + 11, NULL, 10);
    REQUIRE(grand_pid > 0);
    CHECK_INT((int)getpgid(child_pid), (int)child_pid);
    CHECK_INT((int)getpgid(grand_pid), (int)child_pid);
    CHECK(SDL_KillProcess(process, true));
    CHECK(SDL_WaitProcess(process, true, &exitcode));
    CHECK(exitcode < 0);
    if (!WaitProcessDead(grand_pid, 3000)) {
        kill(grand_pid, SIGKILL);
        CHECK(!"grandchild exited when process group was killed");
    }
    SDL_DestroyProcess(process);

    /* Subtest 2: SDL_PROP_PROCESS_CREATE_KILL_ON_EXIT_BOOLEAN terminates tree on SDL_DestroyProcess. */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_KILL_ON_EXIT_BOOLEAN, true));
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);
    CHECK(SDL_GetBooleanProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PROCESS_GROUP_BOOLEAN, false));
    REQUIRE(ReadLineWithTimeout(process, line, sizeof(line), 5000));
    eq = SDL_strstr(line, "grandchild=");
    REQUIRE(eq != NULL);
    grand_pid = (pid_t)SDL_strtoll(eq + 11, NULL, 10);
    REQUIRE(grand_pid > 0);
    SDL_DestroyProcess(process);
    if (!WaitProcessDead(grand_pid, 3000)) {
        kill(grand_pid, SIGKILL);
        CHECK(!"grandchild exited when kill_on_exit process was destroyed");
    }
}

static const RegressionCase cases[] = {
    { "child_ignored_signals", child_ignored_signals },
    { "read_out_of_memory", read_out_of_memory },
    { "background_launch_failure", background_launch_failure },
    { "wait_interrupted", wait_interrupted },
    { "background_launch_interrupted", background_launch_interrupted },
    { "redirect_process_streams", redirect_process_streams },
    { "child_signal_mask", child_signal_mask },
    { "inherited_pipe", inherited_pipe },
    { "create_out_of_memory", create_out_of_memory },
    { "create_options_out_of_memory", create_options_out_of_memory },
    { "fork_failure", fork_failure },
    { "pipe_failure", pipe_failure },
    { "destroy_running_process", destroy_running_process },
    { "wait_background_zombie", wait_background_zombie },
    { "current_process_id_and_name", current_process_id_and_name },
    { "process_group_and_kill_on_exit", process_group_and_kill_on_exit },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (argc > 2 && SDL_strcmp(argv[1], "--child") == 0) {
        return RunChild(&argv[2]);
    }
    program = argv[0];
    return RunRegressionCases(argc, argv, cases);
}
