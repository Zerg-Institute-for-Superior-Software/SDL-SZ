/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the locks in SDL_log.c. They can block forever, so they don't belong in testautomation. */

#include "SDL_log.c"

#include "regression.h"

#define TIMEOUT_MS 5000

typedef struct ThreadData
{
    SDL_Semaphore *start;
    SDL_Semaphore *finished;
} ThreadData;

static void InitThreadData(ThreadData *data)
{
    data->start = SDL_CreateSemaphore(0);
    data->finished = SDL_CreateSemaphore(0);
    REQUIRE(data->start != NULL);
    REQUIRE(data->finished != NULL);
}

static void DestroyThreadData(ThreadData *data)
{
    SDL_DestroySemaphore(data->start);
    SDL_DestroySemaphore(data->finished);
}

static int SDLCALL ResetPrioritiesThread(void *userdata)
{
    ThreadData *data = (ThreadData *)userdata;

    SDL_WaitSemaphore(data->start);
    SDL_ResetLogPriorities();
    SDL_SignalSemaphore(data->finished);
    return 0;
}

static int SDLCALL SetHintThread(void *userdata)
{
    ThreadData *data = (ThreadData *)userdata;

    SDL_SetHint(SDL_HINT_LOGGING, "app=warn");
    SDL_SignalSemaphore(data->finished);
    return 0;
}

/* This is called before the callback of SDL_log.c, because it was added later */
static void SDLCALL StartResetInHintCallback(void *userdata, const char *name, const char *oldValue, const char *newValue)
{
    ThreadData *data = (ThreadData *)userdata;

    if (newValue && SDL_strcmp(newValue, "app=warn") == 0) {
        SDL_SignalSemaphore(data->start);
        SDL_Delay(200);
    }
}

static void reset_while_hint_changes(void)
{
    ThreadData reset, set;
    SDL_Thread *reset_thread, *set_thread;

    SDL_SetHint(SDL_HINT_LOGGING, "app=error");
    CHECK_INT(SDL_GetLogPriority(SDL_LOG_CATEGORY_APPLICATION), SDL_LOG_PRIORITY_ERROR);

    /* One thread resets the priorities while the callbacks for a new hint are running in another one */
    InitThreadData(&reset);
    InitThreadData(&set);
    reset_thread = SDL_CreateThread(ResetPrioritiesThread, "reset", &reset);
    REQUIRE(reset_thread != NULL);
    SDL_AddHintCallback(SDL_HINT_LOGGING, StartResetInHintCallback, &reset);
    set_thread = SDL_CreateThread(SetHintThread, "set", &set);
    REQUIRE(set_thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(set.finished, TIMEOUT_MS));
    REQUIRE(SDL_WaitSemaphoreTimeout(reset.finished, TIMEOUT_MS));
    SDL_WaitThread(reset_thread, NULL);
    SDL_WaitThread(set_thread, NULL);
    SDL_RemoveHintCallback(SDL_HINT_LOGGING, StartResetInHintCallback, &reset);
    CHECK_INT(SDL_GetLogPriority(SDL_LOG_CATEGORY_APPLICATION), SDL_LOG_PRIORITY_WARN);

    /* The hint changes after the other thread has started the reset, but before it can set the priorities */
    reset_thread = SDL_CreateThread(ResetPrioritiesThread, "reset", &reset);
    REQUIRE(reset_thread != NULL);
    SDL_LockMutex(SDL_log_lock);
    SDL_SignalSemaphore(reset.start);
    SDL_Delay(200);
    SDL_SetHint(SDL_HINT_LOGGING, "app=critical");
    CHECK_INT(SDL_GetLogPriority(SDL_LOG_CATEGORY_APPLICATION), SDL_LOG_PRIORITY_CRITICAL);
    SDL_UnlockMutex(SDL_log_lock);
    REQUIRE(SDL_WaitSemaphoreTimeout(reset.finished, TIMEOUT_MS));
    SDL_WaitThread(reset_thread, NULL);
    CHECK_INT(SDL_GetLogPriority(SDL_LOG_CATEGORY_APPLICATION), SDL_LOG_PRIORITY_CRITICAL);

    DestroyThreadData(&reset);
    DestroyThreadData(&set);
    SDL_ResetHint(SDL_HINT_LOGGING);
    SDL_Quit();
}

static int SDLCALL LogThread(void *userdata)
{
    ThreadData *data = (ThreadData *)userdata;

    SDL_WaitSemaphore(data->start);
    SDL_Log("second message");
    SDL_SignalSemaphore(data->finished);
    return 0;
}

static ThreadData log_data;
static int message_count;

/* The function is called with SDL_log_function_lock held, so the message of the other thread has to wait */
static void SDLCALL RemoveOutputFunction(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    ++message_count;
    SDL_SignalSemaphore(log_data.start);
    SDL_Delay(200);
    SDL_SetLogOutputFunction(NULL, NULL);
}

static void remove_output_function(void)
{
    SDL_LogOutputFunction function;
    void *userdata;
    SDL_Thread *thread;

    InitThreadData(&log_data);
    thread = SDL_CreateThread(LogThread, "log", &log_data);
    REQUIRE(thread != NULL);

    SDL_GetLogOutputFunction(&function, &userdata);
    SDL_SetLogOutputFunction(RemoveOutputFunction, NULL);
    SDL_Log("first message");
    REQUIRE(SDL_WaitSemaphoreTimeout(log_data.finished, TIMEOUT_MS));
    SDL_WaitThread(thread, NULL);
    SDL_Log("third message");
    SDL_SetLogOutputFunction(function, userdata);
    CHECK_INT(message_count, 1);

    DestroyThreadData(&log_data);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "reset_while_hint_changes", reset_while_hint_changes },
    { "remove_output_function", remove_output_function },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
