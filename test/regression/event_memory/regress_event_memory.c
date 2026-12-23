/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The memory of events with strings, while a callback of the application pumps events.
   The events are sent with the internal functions that the drivers use. */

#include "SDL_internal.h"
#include "events/SDL_clipboardevents_c.h"
#include "events/SDL_events_c.h"
#include "events/SDL_keyboard_c.h"
#include "events/SDL_notificationevents_c.h"
#include "video/SDL_clipboard_c.h"

#include "regression.h"
#include "checkedmemory.h"
#include "../../testautomation_memory.h"

static SDL_Window *window;

static void InitVideo(void)
{
    REQUIRE(InstallCheckedMemory());
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("event_memory", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetKeyboardFocus(window));
    REQUIRE(SDL_StartTextInput(window));
    SDL_SendDropText(NULL, "first drop"); /* Only this one has an SDL_EVENT_DROP_BEGIN */
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void QuitVideo(void)
{
    SDL_Quit();
    CHECK_INT(checked_memory.num_double_frees, 0);
    CHECK_INT(checked_memory.num_overflows, 0);
}

static bool IsInUse(const void *mem)
{
    return ((const CheckedBlock *)((const Uint8 *)mem - CHECKED_BLOCK_HEADER_SIZE))->in_use;
}

static bool CheckString(const char *string, const char *expected)
{
    REQUIRE(string != NULL);
    return IsInUse(string) && SDL_strcmp(string, expected) == 0;
}

/* These are in one block with the strings */
static bool CheckStringList(const char *const *list, int count, const char *const *expected, int expected_count)
{
    const CheckedBlock *block;
    int i;

    REQUIRE(list != NULL);
    if (count != expected_count || !IsInUse(list)) {
        return false;
    }
    block = (const CheckedBlock *)((const Uint8 *)list - CHECKED_BLOCK_HEADER_SIZE);
    for (i = 0; i < count; ++i) {
        const uintptr_t offset = (uintptr_t)list[i] - (uintptr_t)list;
        if (offset >= block->size || SDL_strcmp(list[i], expected[i]) != 0) {
            return false;
        }
    }
    return list[count] == NULL;
}

static const char *const candidates[] = { "candidate one", "candidate two" };
static const char *const mime_types[] = { "text/plain", "text/html", "image/png" };

static const void *SDLCALL GetClipboardData(void *userdata, const char *mime_type, size_t *size)
{
    *size = 4;
    return "data";
}

static void SendDropFile(void)
{
    SDL_SendDropFile(NULL, "source application", "dropped file");
}

static void SendDropText(void)
{
    SDL_SendDropText(NULL, "dropped text");
}

static void SendText(void)
{
    SDL_SendKeyboardText("typed text");
}

static void SendEditingText(void)
{
    SDL_SendEditingText("edited text", 0, 6);
}

static void SendEditingTextCandidates(void)
{
    SDL_SendEditingTextCandidates((char **)candidates, SDL_arraysize(candidates), 0, false);
}

static void SendClipboardUpdate(void)
{
    CHECK(SDL_SetClipboardData(GetClipboardData, NULL, NULL, mime_types, SDL_arraysize(mime_types)));
}

static void SendNotificationAction(void)
{
    SDL_SendNotificationAction(7, "snooze");
}

static const struct
{
    Uint32 type;
    void (*send)(void);
} senders[] = {
    { SDL_EVENT_DROP_FILE, SendDropFile },
    { SDL_EVENT_DROP_TEXT, SendDropText },
    { SDL_EVENT_TEXT_INPUT, SendText },
    { SDL_EVENT_TEXT_EDITING, SendEditingText },
    { SDL_EVENT_TEXT_EDITING_CANDIDATES, SendEditingTextCandidates },
    { SDL_EVENT_CLIPBOARD_UPDATE, SendClipboardUpdate },
    { SDL_EVENT_NOTIFICATION_ACTION_INVOKED, SendNotificationAction }
};

/* Tells whether the memory of an event that was sent by one of the functions above is right */
static bool IsEventIntact(const SDL_Event *event)
{
    switch (event->type) {
    case SDL_EVENT_DROP_FILE:
        return CheckString(event->drop.source, "source application") && CheckString(event->drop.data, "dropped file");
    case SDL_EVENT_DROP_TEXT:
        return CheckString(event->drop.data, "dropped text");
    case SDL_EVENT_TEXT_INPUT:
        return CheckString(event->text.text, "typed text");
    case SDL_EVENT_TEXT_EDITING:
        return CheckString(event->edit.text, "edited text");
    case SDL_EVENT_TEXT_EDITING_CANDIDATES:
        return CheckStringList(event->edit_candidates.candidates, event->edit_candidates.num_candidates, candidates, SDL_arraysize(candidates));
    case SDL_EVENT_CLIPBOARD_UPDATE:
        return CheckStringList((const char *const *)event->clipboard.mime_types, event->clipboard.num_mime_types, mime_types, SDL_arraysize(mime_types));
    case SDL_EVENT_NOTIFICATION_ACTION_INVOKED:
        return CheckString(event->notification.action_id, "snooze");
    default:
        return true;
    }
}

/* All ways to pump events */
static void Pump(void)
{
    SDL_PumpEvents();
}

static void PumpTwice(void)
{
    SDL_PumpEvents();
    SDL_PumpEvents();
}

static void PollWithoutEvent(void)
{
    SDL_PollEvent(NULL);
    SDL_PumpEvents();
}

static void PollAllEvents(void)
{
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        CHECK(IsEventIntact(&event));
    }
}

static void WaitForEvents(void)
{
    SDL_Event event;

    while (SDL_WaitEventTimeout(&event, 1)) {
        CHECK(IsEventIntact(&event));
    }
}

static const struct
{
    const char *name;
    void (*pump)(void);
} pumps[] = {
    { "SDL_PumpEvents", Pump },
    { "SDL_PumpEvents twice", PumpTwice },
    { "SDL_PollEvent(NULL)", PollWithoutEvent },
    { "SDL_PollEvent", PollAllEvents },
    { "SDL_WaitEventTimeout", WaitForEvents }
};

/* The callbacks pump events once, when they get an event of this type */
static Uint32 pump_at_type;
static void (*pump_in_callback)(void);
static bool reject_event;
static int num_pumped;
static int num_seen;

static bool SDLCALL PumpingCallback(void *userdata, SDL_Event *event)
{
    if (event->type != pump_at_type) {
        return true;
    }
    pump_at_type = 0;
    CHECK(IsEventIntact(event));
    pump_in_callback();
    CHECK(IsEventIntact(event));
    ++num_pumped;
    return !reject_event;
}

/* This is called after PumpingCallback() */
static bool SDLCALL CheckingWatch(void *userdata, SDL_Event *event)
{
    CHECK(IsEventIntact(event));
    ++num_seen;
    return true;
}

static void SDLCALL PumpingLogFunction(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    if (pump_at_type) {
        pump_at_type = 0;
        pump_in_callback();
        ++num_pumped;
    }
}

/* Sends each event in turn. The application gets it after a callback has pumped events, and then the memory is freed. */
static void CheckAllEvents(void)
{
    int num_blocks = 0;
    int round, i, j;

    REQUIRE(SDL_AddEventWatch(CheckingWatch, NULL));

    /* The first round allocates memory that is used again */
    for (round = 0; round < 2; ++round) {
        for (i = 0; i < SDL_arraysize(senders); ++i) {
            for (j = 0; j < SDL_arraysize(pumps); ++j) {
                const int failures = regression_failures;
                SDL_Event event;
                int num_received = 0;

                /* The callback may find this one in the queue */
                SendDropText();

                num_pumped = num_seen = 0;
                pump_in_callback = pumps[j].pump;
                pump_at_type = senders[i].type;
                senders[i].send();
                CHECK_INT(num_pumped, 1);
                CHECK_INT(num_seen, reject_event ? 0 : 1);

                while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
                    CHECK(IsEventIntact(&event));
                    if (event.type == senders[i].type) {
                        ++num_received;
                    }
                }
                if (senders[i].type != SDL_EVENT_DROP_TEXT) {
                    CHECK_INT(num_received, reject_event ? 0 : 1);
                }
                SDL_PumpEvents();

                if (regression_failures != failures) {
                    printf("  this was event 0x%x with %s\n", (unsigned int)senders[i].type, pumps[j].name);
                }
            }
        }
        if (round == 0) {
            num_blocks = GetNumCheckedBlocks();
        } else {
            CHECK_INT(GetNumCheckedBlocks(), num_blocks);
        }
    }
}

static void pump_in_event_watch(void)
{
    InitVideo();
    REQUIRE(SDL_AddEventWatch(PumpingCallback, NULL));
    CheckAllEvents();
    QuitVideo();
}

static void pump_in_event_filter(void)
{
    InitVideo();
    SDL_SetEventFilter(PumpingCallback, NULL);
    CheckAllEvents();
    QuitVideo();
}

static void pump_in_event_filter_and_reject(void)
{
    InitVideo();
    SDL_SetEventFilter(PumpingCallback, NULL);
    reject_event = true;
    CheckAllEvents();
    QuitVideo();
}

static void pump_in_log_function(void)
{
    InitVideo();
    SDL_SetLogOutputFunction(PumpingLogFunction, NULL);
    REQUIRE(SDL_SetHint(SDL_HINT_EVENT_LOGGING, "1"));
    CheckAllEvents();
    QuitVideo();
}

/* Every event sends the next one from its watch */
#define NUM_LEVELS 5

static int current_level;

static void GetLevelText(int level, char *text, size_t size)
{
    (void)SDL_snprintf(text, size, "text of level %d", level);
}

static bool SDLCALL NestedWatch(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_DROP_TEXT) {
        const int level = current_level++;
        char text[32];
        SDL_Event polled;

        GetLevelText(level, text, sizeof(text));
        CHECK(CheckString(event->drop.data, text));

        /* This gives the watch an event of its own */
        SendNotificationAction();
        SDL_PumpEvents();
        REQUIRE(SDL_PeepEvents(&polled, 1, SDL_GETEVENT, SDL_EVENT_NOTIFICATION_ACTION_INVOKED, SDL_EVENT_NOTIFICATION_ACTION_INVOKED) == 1);
        CHECK(IsEventIntact(&polled));
        CHECK(CheckString(event->drop.data, text));

        if (level + 1 < NUM_LEVELS) {
            char next_text[32];

            GetLevelText(level + 1, next_text, sizeof(next_text));
            CHECK(SDL_SendDropText(NULL, next_text));
            CHECK(IsEventIntact(&polled));
            CHECK(CheckString(event->drop.data, text));
        }

        /* The watch is done with its own event, but not with the one that it was called for */
        SDL_PumpEvents();
        CHECK(!IsInUse(polled.notification.action_id));
        CHECK(CheckString(event->drop.data, text));
    }
    return true;
}

static void nested_event_watches(void)
{
    char text[32];
    int level;

    InitVideo();
    REQUIRE(SDL_AddEventWatch(NestedWatch, NULL));
    GetLevelText(0, text, sizeof(text));
    CHECK(SDL_SendDropText(NULL, text));
    CHECK_INT(current_level, NUM_LEVELS);

    for (level = NUM_LEVELS; level--;) {
        SDL_Event event;

        GetLevelText(level, text, sizeof(text));
        REQUIRE(SDL_PollEvent(&event));
        CHECK_INT(event.type, SDL_EVENT_DROP_TEXT);
        CHECK(CheckString(event.drop.data, text));
    }
    QuitVideo();
}

/* The application is still using an event when it calls something that sends another one */
static void polled_event_while_watch_pumps(void)
{
    SDL_Event polled, other;

    InitVideo();
    REQUIRE(SDL_AddEventWatch(PumpingCallback, NULL));
    SendText();
    REQUIRE(SDL_PollEvent(&polled));
    CHECK_INT(polled.type, SDL_EVENT_TEXT_INPUT);

    SDL_zero(other);
    other.type = SDL_EVENT_USER;
    pump_at_type = SDL_EVENT_USER;
    pump_in_callback = Pump;
    CHECK(SDL_PushEvent(&other));
    CHECK_INT(num_pumped, 1);
    CHECK(IsEventIntact(&polled));

    SDL_PumpEvents();
    CHECK(!IsInUse(polled.text.text));
    QuitVideo();
}

/* For example a dialog of the application that is opened by a dropped file, and runs until the user closes it */
static bool SDLCALL DialogWatch(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_DROP_FILE) {
        int num_blocks = 0;
        int i;

        for (i = 0; i < 1000; ++i) {
            SDL_Event polled;

            SendText();
            REQUIRE(SDL_PollEvent(&polled));
            CHECK_INT(polled.type, SDL_EVENT_TEXT_INPUT);
            CHECK(IsEventIntact(&polled));
            CHECK(!SDL_PollEvent(&polled));

            if (i == 10) {
                num_blocks = GetNumCheckedBlocks();
            }
        }
        /* The texts that were typed don't pile up */
        CHECK_INT(GetNumCheckedBlocks(), num_blocks);
        CHECK(IsEventIntact(event));
        ++num_pumped;
    }
    return true;
}

static void event_loop_in_watch(void)
{
    SDL_Event event;

    InitVideo();
    REQUIRE(SDL_AddEventWatch(DialogWatch, NULL));
    SendDropFile();
    CHECK_INT(num_pumped, 1);

    REQUIRE(SDL_PollEvent(&event));
    CHECK_INT(event.type, SDL_EVENT_DROP_FILE);
    CHECK(IsEventIntact(&event));
    CHECK(!SDL_PollEvent(&event));
    QuitVideo();
}

/* A thread that ends in a callback doesn't leave memory behind */
static bool SDLCALL CleanupFilter(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_DROP_TEXT) {
        const char *text = event->drop.data;

        SDL_PumpEvents();
        CHECK(IsEventIntact(event));
        SDL_CleanupTLS();
        CHECK(!IsInUse(text));
        return false;
    }
    return true;
}

static void thread_cleanup_in_event_filter(void)
{
    SDL_Event event;

    InitVideo();
    SDL_SetEventFilter(CleanupFilter, NULL);
    SendDropText();

    /* This works as usual after that */
    SendText();
    REQUIRE(SDL_PollEvent(&event));
    CHECK_INT(event.type, SDL_EVENT_TEXT_INPUT);
    CHECK(IsEventIntact(&event));
    SDL_PumpEvents();
    CHECK(!IsInUse(event.text.text));
    QuitVideo();
}

/* Another program takes the clipboard, and the function that frees the data of the application pumps events */
static void SDLCALL PumpingCleanup(void *userdata)
{
    ++*(int *)userdata;
    pump_in_callback();
}

/* Returns whether the allocation failed that was chosen, -1 is none */
static bool SendUpdateOfOtherProgram(int failing_allocation)
{
    static const char *const own_types[] = { "text/own" };
    char **list;
    int num_cleanups = 0;
    bool failed = false;

    CHECK(SDL_SetClipboardData(GetClipboardData, PumpingCleanup, &num_cleanups, own_types, SDL_arraysize(own_types)));
    CHECK(SDL_HasClipboardData("text/own"));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_PumpEvents();

    list = SDL_CopyClipboardMimeTypes(mime_types, SDL_arraysize(mime_types), true);
    REQUIRE(list != NULL);
    REQUIRE(SDL_AddEventWatch(CheckingWatch, NULL));
    num_seen = 0;
    if (failing_allocation >= 0) {
        FailAllocation(failing_allocation);
    }
    SDL_SendClipboardUpdate(false, list, SDL_arraysize(mime_types));
    if (failing_allocation >= 0) {
        failed = RestoreAllocations();
    }
    SDL_RemoveEventWatch(CheckingWatch, NULL);
    CHECK_INT(num_cleanups, 1);
    CHECK(!SDL_HasClipboardData("text/own"));

    PollAllEvents();
    SDL_PumpEvents();
    CHECK(!IsInUse(list));
    return failed;
}

static void pump_in_clipboard_cleanup(void)
{
    int num_blocks = 0;
    int round, i, j;

    InitVideo();

    /* The first round allocates memory that is used again */
    for (round = 0; round < 2; ++round) {
        for (i = 0; i < SDL_arraysize(pumps); ++i) {
            pump_in_callback = pumps[i].pump;

            SendUpdateOfOtherProgram(-1);
            CHECK_INT(num_seen, 1);
            for (j = 0; j < SDL_arraysize(mime_types); ++j) {
                CHECK(SDL_HasClipboardData(mime_types[j]));
            }

            SDL_SetEventEnabled(SDL_EVENT_CLIPBOARD_UPDATE, false);
            SendUpdateOfOtherProgram(-1);
            CHECK_INT(num_seen, 0);
            for (j = 0; j < SDL_arraysize(mime_types); ++j) {
                CHECK(SDL_HasClipboardData(mime_types[j]));
            }
            SDL_SetEventEnabled(SDL_EVENT_CLIPBOARD_UPDATE, true);
        }
        for (i = 0; SendUpdateOfOtherProgram(i); ++i) {
        }
        CHECK(i >= 1 + SDL_arraysize(mime_types)); /* The list and a copy of each type */

        if (round == 0) {
            num_blocks = GetNumCheckedBlocks();
        } else {
            CHECK_INT(GetNumCheckedBlocks(), num_blocks);
        }
    }
    QuitVideo();
}

static const RegressionCase cases[] = {
    { "pump_in_event_watch", pump_in_event_watch },
    { "pump_in_event_filter", pump_in_event_filter },
    { "pump_in_event_filter_and_reject", pump_in_event_filter_and_reject },
    { "pump_in_log_function", pump_in_log_function },
    { "nested_event_watches", nested_event_watches },
    { "polled_event_while_watch_pumps", polled_event_while_watch_pumps },
    { "event_loop_in_watch", event_loop_in_watch },
    { "thread_cleanup_in_event_filter", thread_cleanup_in_event_filter },
    { "pump_in_clipboard_cleanup", pump_in_clipboard_cleanup },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
