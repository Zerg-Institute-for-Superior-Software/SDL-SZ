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
#include "regression.h"

#include "filesystem/SDL_filesystem_c.h"

#if defined(SDL_FSOPS_WINDOWS) && !defined(SDL_PLATFORM_XBOXONE) && !defined(SDL_PLATFORM_XBOXSERIES)
#define TEST_PATHWATCH_SUPPORTED 1
#elif defined(SDL_FSOPS_POSIX) && defined(HAVE_INOTIFY)
#define TEST_PATHWATCH_SUPPORTED 1
#else
#define TEST_PATHWATCH_SUPPORTED 0
#endif

typedef struct WatchRecord
{
    SDL_PathWatchEventType type;
    char *path;
} WatchRecord;

typedef struct WatchCollector
{
    SDL_Mutex *lock;
    SDL_Condition *cond;
    WatchRecord records[64];
    int count;
} WatchCollector;

#if TEST_PATHWATCH_SUPPORTED
static void CollectorInit(WatchCollector *c)
{
    SDL_zero(*c);
    c->lock = SDL_CreateMutex();
    c->cond = SDL_CreateCondition();
    REQUIRE(c->lock != NULL);
    REQUIRE(c->cond != NULL);
}

static void CollectorDestroy(WatchCollector *c)
{
    for (int i = 0; i < c->count; ++i) {
        SDL_free(c->records[i].path);
    }
    SDL_DestroyCondition(c->cond);
    SDL_DestroyMutex(c->lock);
}

static void SDLCALL CollectorCallback(void *userdata, const char *path, SDL_PathWatchEventType ev)
{
    WatchCollector *c = (WatchCollector *)userdata;
    SDL_LockMutex(c->lock);
    if (c->count < (int)SDL_arraysize(c->records)) {
        c->records[c->count].type = ev;
        c->records[c->count].path = path ? SDL_strdup(path) : NULL;
        c->count++;
    }
    SDL_BroadcastCondition(c->cond);
    SDL_UnlockMutex(c->lock);
}

static bool CollectorHasEvent(WatchCollector *c, SDL_PathWatchEventType type, const char *substr)
{
    for (int i = 0; i < c->count; ++i) {
        if (c->records[i].type == type) {
            if (!substr || (c->records[i].path && SDL_strstr(c->records[i].path, substr) != NULL)) {
                return true;
            }
        }
    }
    return false;
}

static bool WaitForWatchEvent(WatchCollector *c, SDL_PathWatchEventType type, const char *substr, Uint64 timeout_ms)
{
    const Uint64 deadline = SDL_GetTicks() + timeout_ms;
    SDL_LockMutex(c->lock);
    for (;;) {
        if (CollectorHasEvent(c, type, substr)) {
            SDL_UnlockMutex(c->lock);
            return true;
        }
        const Uint64 now = SDL_GetTicks();
        if (now >= deadline) {
            SDL_UnlockMutex(c->lock);
            return false;
        }
        Uint64 rem = deadline - now;
        (void)SDL_WaitConditionTimeout(c->cond, c->lock, (Sint32)(rem > 200 ? 200 : rem));
    }
}

static bool WriteFileContent(const char *path, const char *content)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    if (!io) {
        return false;
    }
    const size_t len = SDL_strlen(content);
    const size_t written = SDL_WriteIO(io, content, len);
    const bool closed = SDL_CloseIO(io);
    return (written == len) && closed;
}

static char *JoinTempPath(const char *dir, const char *name)
{
    char *out = NULL;
    const size_t dlen = SDL_strlen(dir);
    const bool has_sep = (dlen > 0) && (dir[dlen - 1] == '/' || dir[dlen - 1] == '\\');
    if (SDL_asprintf(&out, "%s%s%s", dir, has_sep ? "" : "/", name) < 0) {
        return NULL;
    }
    return out;
}
#endif

static void case_param_validation_and_quit_cycle(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    // Safe no-ops before any watch is added.
    SDL_RemovePathWatch(NULL, NULL, NULL);
    SDL_RemovePathWatch("", NULL, NULL);
    SDL_RemovePathWatch("/definitely/does/not/exist/sdl_sz_pw", NULL, NULL);

    // Invalid parameters must fail cleanly.
    REQUIRE(!SDL_AddPathWatch(NULL, NULL, NULL));
    REQUIRE(!SDL_AddPathWatch("", NULL, NULL));
    REQUIRE(!SDL_AddPathWatch("/definitely/does/not/exist/sdl_sz_pw_999999", NULL, NULL));

    // Verify SDL_GetEventDescription covers all 5 path watch event types.
    const SDL_EventType types[5] = {
        SDL_EVENT_PATH_MODIFIED,
        SDL_EVENT_PATH_CREATED,
        SDL_EVENT_PATH_REMOVED,
        SDL_EVENT_PATH_REMOVED_SELF,
        SDL_EVENT_PATH_WATCH_ERROR
    };
    for (int i = 0; i < 5; ++i) {
        SDL_Event ev;
        char desc[256];
        SDL_zero(ev);
        ev.type = types[i];
        ev.path_watch.path = (types[i] == SDL_EVENT_PATH_WATCH_ERROR) ? NULL : "/tmp/demo.txt";
        int n = SDL_GetEventDescription(&ev, desc, sizeof(desc));
        REQUIRE(n > 0);
        REQUIRE(SDL_strstr(desc, "SDL_EVENT_PATH_") != NULL);
    }

    // Quit and re-init cycle must leave watcher reusable.
    SDL_Quit();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

#if TEST_PATHWATCH_SUPPORTED
    char *dir = SDL_CreateTempDirectory();
    REQUIRE(dir != NULL);
    REQUIRE(SDL_AddPathWatch(dir, NULL, NULL));
    SDL_RemovePathWatch(dir, NULL, NULL);
    SDL_Quit();
    REQUIRE(SDL_RemovePath(dir));
    SDL_free(dir);
#else
    char *dir = SDL_CreateTempDirectory();
    REQUIRE(dir != NULL);
    REQUIRE(!SDL_AddPathWatch(dir, NULL, NULL));
    SDL_Quit();
    REQUIRE(SDL_RemovePath(dir));
    SDL_free(dir);
#endif
}

static void case_directory_create_modify_rename_remove(void)
{
#if !TEST_PATHWATCH_SUPPORTED
    SKIP("path watching not supported on this platform");
#else
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    char *dir = SDL_CreateTempDirectory();
    REQUIRE(dir != NULL);

    WatchCollector col;
    CollectorInit(&col);

    REQUIRE(SDL_AddPathWatch(dir, CollectorCallback, &col));

    char *file_a = JoinTempPath(dir, "alpha.txt");
    char *file_b = JoinTempPath(dir, "beta.txt");
    REQUIRE(file_a != NULL);
    REQUIRE(file_b != NULL);

    // Create + write
    REQUIRE(WriteFileContent(file_a, "hello-1"));
    REQUIRE(WaitForWatchEvent(&col, SDL_PATHWATCH_CREATED, "alpha.txt", 3000));

    // Modify
    REQUIRE(WriteFileContent(file_a, "hello-2-modified"));
    REQUIRE(WaitForWatchEvent(&col, SDL_PATHWATCH_MODIFIED, "alpha.txt", 3000));

    // Rename -> REMOVED(alpha) + CREATED(beta)
    REQUIRE(SDL_RenamePath(file_a, file_b));
    REQUIRE(WaitForWatchEvent(&col, SDL_PATHWATCH_REMOVED, "alpha.txt", 3000));
    REQUIRE(WaitForWatchEvent(&col, SDL_PATHWATCH_CREATED, "beta.txt", 3000));

    // Remove
    REQUIRE(SDL_RemovePath(file_b));
    REQUIRE(WaitForWatchEvent(&col, SDL_PATHWATCH_REMOVED, "beta.txt", 3000));

    // Also verify SDL_EVENT_PATH_* arrived in the SDL event queue!
    bool saw_queue_created = false;
    bool saw_queue_removed = false;
    const Uint64 qdeadline = SDL_GetTicks() + 1000;
    while (SDL_GetTicks() < qdeadline && (!saw_queue_created || !saw_queue_removed)) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_PATH_CREATED && ev.path_watch.path && SDL_strstr(ev.path_watch.path, "alpha.txt")) {
                saw_queue_created = true;
            } else if (ev.type == SDL_EVENT_PATH_REMOVED && ev.path_watch.path && SDL_strstr(ev.path_watch.path, "beta.txt")) {
                saw_queue_removed = true;
            }
        }
        if (!saw_queue_created || !saw_queue_removed) {
            SDL_Delay(10);
        }
    }
    REQUIRE(saw_queue_created);
    REQUIRE(saw_queue_removed);

    SDL_RemovePathWatch(dir, CollectorCallback, &col);
    SDL_Quit();

    CollectorDestroy(&col);
    (void)SDL_RemovePath(file_a);
    (void)SDL_RemovePath(file_b);
    REQUIRE(SDL_RemovePath(dir));
    SDL_free(file_a);
    SDL_free(file_b);
    SDL_free(dir);
#endif
}

static void case_single_file_modify_and_remove_self(void)
{
#if !TEST_PATHWATCH_SUPPORTED
    SKIP("path watching not supported on this platform");
#else
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    char *dir = SDL_CreateTempDirectory();
    REQUIRE(dir != NULL);
    char *target = JoinTempPath(dir, "solo.txt");
    REQUIRE(target != NULL);
    REQUIRE(WriteFileContent(target, "v1"));

    WatchCollector col;
    CollectorInit(&col);

    REQUIRE(SDL_AddPathWatch(target, CollectorCallback, &col));

    REQUIRE(WriteFileContent(target, "v2-updated"));
    REQUIRE(WaitForWatchEvent(&col, SDL_PATHWATCH_MODIFIED, "solo.txt", 3000));

    REQUIRE(SDL_RemovePath(target));
    REQUIRE(WaitForWatchEvent(&col, SDL_PATHWATCH_REMOVED_SELF, "solo.txt", 3000));

    // Removing an already auto-removed watch must be a safe no-op.
    SDL_RemovePathWatch(target, CollectorCallback, &col);

    SDL_Quit();
    CollectorDestroy(&col);
    REQUIRE(SDL_RemovePath(dir));
    SDL_free(target);
    SDL_free(dir);
#endif
}

#if TEST_PATHWATCH_SUPPORTED
typedef struct ReentrantCtx
{
    const char *dir1;
    const char *dir2;
    WatchCollector *col2;
    SDL_AtomicInt calls;
    SDL_AtomicInt reentered;
    SDL_AtomicInt saw_second;
} ReentrantCtx;

static void SDLCALL ReentrantSelfRemoveCallback(void *userdata, const char *path, SDL_PathWatchEventType ev)
{
    ReentrantCtx *ctx = (ReentrantCtx *)userdata;
    (void)ev;
    if (path && SDL_strstr(path, "second.txt") != NULL) {
        SDL_AddAtomicInt(&ctx->saw_second, 1);
    }
    int prev = SDL_AddAtomicInt(&ctx->calls, 1);
    if (prev == 0) {
        // Re-entrantly remove ourselves AND add a brand-new watch while inside the callback!
        SDL_RemovePathWatch(ctx->dir1, ReentrantSelfRemoveCallback, ctx);
        bool added = SDL_AddPathWatch(ctx->dir2, CollectorCallback, ctx->col2);
        SDL_SetAtomicInt(&ctx->reentered, added ? 1 : -1);
    }
}
#endif

static void case_multi_watcher_same_path_and_reentrant_callback(void)
{
#if !TEST_PATHWATCH_SUPPORTED
    SKIP("path watching not supported on this platform");
#else
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    char *dir1 = SDL_CreateTempDirectory();
    char *dir2 = SDL_CreateTempDirectory();
    REQUIRE(dir1 != NULL);
    REQUIRE(dir2 != NULL);

    WatchCollector col1;
    WatchCollector col2;
    CollectorInit(&col1);
    CollectorInit(&col2);

    ReentrantCtx rctx;
    SDL_zero(rctx);
    rctx.dir1 = dir1;
    rctx.dir2 = dir2;
    rctx.col2 = &col2;

    // Two distinct subscribers on the EXACT same path!
    REQUIRE(SDL_AddPathWatch(dir1, CollectorCallback, &col1));
    REQUIRE(SDL_AddPathWatch(dir1, ReentrantSelfRemoveCallback, &rctx));

    char *f1 = JoinTempPath(dir1, "first.txt");
    char *f2 = JoinTempPath(dir1, "second.txt");
    char *f3 = JoinTempPath(dir2, "third.txt");
    REQUIRE(f1 && f2 && f3);

    REQUIRE(WriteFileContent(f1, "one"));
    REQUIRE(WaitForWatchEvent(&col1, SDL_PATHWATCH_CREATED, "first.txt", 3000));

    // Wait for re-entrant callback to complete without deadlocking.
    const Uint64 deadline = SDL_GetTicks() + 3000;
    while (SDL_GetAtomicInt(&rctx.reentered) == 0 && SDL_GetTicks() < deadline) {
        SDL_Delay(5);
    }
    REQUIRE(SDL_GetAtomicInt(&rctx.reentered) == 1);

    // Now dir1's second subscriber (col1) MUST still work even after rctx removed itself!
    REQUIRE(WriteFileContent(f2, "two"));
    REQUIRE(WaitForWatchEvent(&col1, SDL_PATHWATCH_CREATED, "second.txt", 3000));

    // And the watch added re-entrantly on dir2 MUST receive events!
    REQUIRE(WriteFileContent(f3, "three"));
    REQUIRE(WaitForWatchEvent(&col2, SDL_PATHWATCH_CREATED, "third.txt", 3000));

    // rctx must NOT have received events for second.txt after self-removal.
    REQUIRE(SDL_GetAtomicInt(&rctx.calls) >= 1);
    REQUIRE(SDL_GetAtomicInt(&rctx.saw_second) == 0);

    SDL_RemovePathWatch(dir1, CollectorCallback, &col1);
    SDL_RemovePathWatch(dir2, CollectorCallback, &col2);
    SDL_Quit();

    CollectorDestroy(&col1);
    CollectorDestroy(&col2);
    (void)SDL_RemovePath(f1);
    (void)SDL_RemovePath(f2);
    (void)SDL_RemovePath(f3);
    REQUIRE(SDL_RemovePath(dir1));
    REQUIRE(SDL_RemovePath(dir2));
    SDL_free(f1);
    SDL_free(f2);
    SDL_free(f3);
    SDL_free(dir1);
    SDL_free(dir2);
#endif
}

#if TEST_PATHWATCH_SUPPORTED
typedef struct StressWorkerArg
{
    const char *dir;
    SDL_AtomicInt *ready;
    SDL_AtomicInt *go;
    SDL_AtomicInt *failures;
    int id;
} StressWorkerArg;

static void SDLCALL StressNoopCallback(void *userdata, const char *path, SDL_PathWatchEventType ev)
{
    (void)userdata;
    (void)path;
    (void)ev;
}

static int SDLCALL StressWorkerThread(void *arg)
{
    StressWorkerArg *w = (StressWorkerArg *)arg;
    SDL_AddAtomicInt(w->ready, 1);
    while (SDL_GetAtomicInt(w->go) == 0) {
        SDL_Delay(1);
    }

    for (int i = 0; i < 20; ++i) {
        void *tag = (void *)(uintptr_t)(w->id * 1000 + i + 1);
        if (!SDL_AddPathWatch(w->dir, StressNoopCallback, tag)) {
            SDL_AddAtomicInt(w->failures, 1);
            break;
        }
        SDL_RemovePathWatch(w->dir, StressNoopCallback, tag);
    }
    return 0;
}
#endif

static void case_concurrent_init_add_remove_stress(void)
{
#if !TEST_PATHWATCH_SUPPORTED
    SKIP("path watching not supported on this platform");
#else
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    char *dir = SDL_CreateTempDirectory();
    REQUIRE(dir != NULL);

    SDL_AtomicInt ready;
    SDL_AtomicInt go;
    SDL_AtomicInt failures;
    SDL_SetAtomicInt(&ready, 0);
    SDL_SetAtomicInt(&go, 0);
    SDL_SetAtomicInt(&failures, 0);

    SDL_Thread *threads[4];
    StressWorkerArg args[4];
    for (int i = 0; i < 4; ++i) {
        args[i].dir = dir;
        args[i].ready = &ready;
        args[i].go = &go;
        args[i].failures = &failures;
        args[i].id = i;
        threads[i] = SDL_CreateThread(StressWorkerThread, "pw_stress", &args[i]);
        REQUIRE(threads[i] != NULL);
    }

    while (SDL_GetAtomicInt(&ready) < 4) {
        SDL_Delay(1);
    }
    SDL_SetAtomicInt(&go, 1);

    for (int i = 0; i < 4; ++i) {
        SDL_WaitThread(threads[i], NULL);
    }
    REQUIRE(SDL_GetAtomicInt(&failures) == 0);

    SDL_Quit();
    REQUIRE(SDL_RemovePath(dir));
    SDL_free(dir);
#endif
}

#if TEST_PATHWATCH_SUPPORTED
typedef struct QuitRaceCtx
{
    const char *dir2;
    SDL_AtomicInt entered;
    SDL_AtomicInt add_result;
} QuitRaceCtx;

static void SDLCALL QuitRaceCallback(void *userdata, const char *path, SDL_PathWatchEventType ev)
{
    QuitRaceCtx *ctx = (QuitRaceCtx *)userdata;
    (void)path;
    (void)ev;
    if (SDL_CompareAndSwapAtomicInt(&ctx->entered, 0, 1)) {
        // Give the main thread time to enter SDL_Quit() -> SDL_QuitPathWatch().
        SDL_Delay(120);
        const bool added = SDL_AddPathWatch(ctx->dir2, NULL, NULL);
        SDL_SetAtomicInt(&ctx->add_result, added ? 1 : -1);
    }
}

typedef struct OverflowCtx
{
    SDL_AtomicInt stalled;
    SDL_AtomicInt saw_removed_self;
    SDL_AtomicInt saw_after_burst;
} OverflowCtx;

static void SDLCALL OverflowBurstCallback(void *userdata, const char *path, SDL_PathWatchEventType ev)
{
    OverflowCtx *ctx = (OverflowCtx *)userdata;
    if (SDL_CompareAndSwapAtomicInt(&ctx->stalled, 0, 1)) {
        // Stall worker thread briefly so rapid directory churn overflows the OS notify buffer.
        SDL_Delay(350);
    }
    if (ev == SDL_PATHWATCH_REMOVED_SELF) {
        SDL_AddAtomicInt(&ctx->saw_removed_self, 1);
    }
    if (path && SDL_strstr(path, "after_burst.txt") != NULL) {
        SDL_AddAtomicInt(&ctx->saw_after_burst, 1);
    }
}
#endif

static void case_callback_add_during_quit_no_deadlock(void)
{
#if !TEST_PATHWATCH_SUPPORTED
    SKIP("path watching not supported on this platform");
#else
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    char *dir1 = SDL_CreateTempDirectory();
    char *dir2 = SDL_CreateTempDirectory();
    REQUIRE(dir1 != NULL && dir2 != NULL);

    QuitRaceCtx ctx;
    SDL_zero(ctx);
    ctx.dir2 = dir2;

    REQUIRE(SDL_AddPathWatch(dir1, QuitRaceCallback, &ctx));

    char *trigger = JoinTempPath(dir1, "trigger_quit.txt");
    REQUIRE(trigger != NULL);
    REQUIRE(WriteFileContent(trigger, "wake"));

    const Uint64 deadline = SDL_GetTicks() + 3000;
    while (SDL_GetAtomicInt(&ctx.entered) == 0 && SDL_GetTicks() < deadline) {
        SDL_Delay(2);
    }
    REQUIRE(SDL_GetAtomicInt(&ctx.entered) == 1);

    // Must not deadlock when QuitRaceCallback calls SDL_AddPathWatch() during shutdown!
    SDL_Quit();
    REQUIRE(SDL_GetAtomicInt(&ctx.add_result) == -1);

    // Subsystem must remain cleanly reusable after shutdown race.
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    REQUIRE(SDL_AddPathWatch(dir2, NULL, NULL));
    SDL_RemovePathWatch(dir2, NULL, NULL);
    SDL_Quit();

    (void)SDL_RemovePath(trigger);
    REQUIRE(SDL_RemovePath(dir1));
    REQUIRE(SDL_RemovePath(dir2));
    SDL_free(trigger);
    SDL_free(dir1);
    SDL_free(dir2);
#endif
}

static void case_burst_overflow_keeps_watch_alive(void)
{
#if !TEST_PATHWATCH_SUPPORTED
    SKIP("path watching not supported on this platform");
#else
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    char *dir = SDL_CreateTempDirectory();
    REQUIRE(dir != NULL);

    OverflowCtx ctx;
    SDL_zero(ctx);
    REQUIRE(SDL_AddPathWatch(dir, OverflowBurstCallback, &ctx));

    char *trigger = JoinTempPath(dir, "000_trigger.txt");
    REQUIRE(trigger != NULL);
    REQUIRE(WriteFileContent(trigger, "go"));

    const Uint64 wait_dl = SDL_GetTicks() + 3000;
    while (SDL_GetAtomicInt(&ctx.stalled) == 0 && SDL_GetTicks() < wait_dl) {
        SDL_Delay(2);
    }
    REQUIRE(SDL_GetAtomicInt(&ctx.stalled) == 1);

    // Generate >64KB of directory notifications while the worker thread is stalled.
    for (int i = 0; i < 400; ++i) {
        char name[96];
        SDL_snprintf(name, sizeof(name), "overflow_burst_long_filename_padding_0123456789_%04d.txt", i);
        char *f = JoinTempPath(dir, name);
        REQUIRE(f != NULL);
        (void)WriteFileContent(f, "z");
        (void)SDL_RemovePath(f);
        SDL_free(f);
    }

    // Allow the worker thread to finish processing the burst / overflow notification.
    SDL_Delay(500);

    // Even if the OS buffer overflowed, the directory still exists: REMOVED_SELF must NOT fire,
    // and the watch MUST remain active for subsequent changes!
    char *after = JoinTempPath(dir, "after_burst.txt");
    REQUIRE(after != NULL);
    REQUIRE(WriteFileContent(after, "alive"));

    const Uint64 after_dl = SDL_GetTicks() + 3000;
    while (SDL_GetAtomicInt(&ctx.saw_after_burst) == 0 && SDL_GetTicks() < after_dl) {
        SDL_Delay(10);
    }
    REQUIRE(SDL_GetAtomicInt(&ctx.saw_removed_self) == 0);
    REQUIRE(SDL_GetAtomicInt(&ctx.saw_after_burst) > 0);

    SDL_RemovePathWatch(dir, OverflowBurstCallback, &ctx);
    SDL_Quit();

    (void)SDL_RemovePath(trigger);
    (void)SDL_RemovePath(after);
    REQUIRE(SDL_RemovePath(dir));
    SDL_free(trigger);
    SDL_free(after);
    SDL_free(dir);
#endif
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "param_validation_and_quit_cycle", case_param_validation_and_quit_cycle },
        { "directory_create_modify_rename_remove", case_directory_create_modify_rename_remove },
        { "single_file_modify_and_remove_self", case_single_file_modify_and_remove_self },
        { "multi_watcher_same_path_and_reentrant_callback", case_multi_watcher_same_path_and_reentrant_callback },
        { "concurrent_init_add_remove_stress", case_concurrent_init_add_remove_stress },
        { "callback_add_during_quit_no_deadlock", case_callback_add_during_quit_no_deadlock },
        { "burst_overflow_keeps_watch_alive", case_burst_overflow_keeps_watch_alive },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
