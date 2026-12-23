/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The common code of the clipboard with the dummy driver, while memory runs out or in callbacks of the application */

#include "SDL_internal.h"
#include "events/SDL_clipboardevents_c.h"
#include "video/SDL_clipboard_c.h"
#include "video/SDL_sysvideo.h"

#include "regression.h"
#include "checkedmemory.h"
#include "../../testautomation_memory.h"

static const char *const mime_types[] = { "text/plain", "text/html", "image/png" };

static void InitVideo(void)
{
    REQUIRE(InstallCheckedMemory());
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

static const void *SDLCALL GetData(void *userdata, const char *mime_type, size_t *size)
{
    *size = 4;
    return "data";
}

/* Frees what is left of the events */
static void ClearClipboard(void)
{
    CHECK(SDL_ClearClipboardData());
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_PumpEvents();
}

static void mime_types_out_of_memory(void)
{
    int num_blocks;
    int i;

    InitVideo();

    /* This allocates memory for events and errors, which is used again */
    CHECK(SDL_SetClipboardData(GetData, NULL, NULL, mime_types, SDL_arraysize(mime_types)));
    CHECK(SDL_HasClipboardData("image/png"));
    ClearClipboard();
    CHECK(!SDL_HasClipboardData("image/png"));
    SDL_OutOfMemory();
    num_blocks = GetNumCheckedBlocks();

    /* The list and a copy of each name are allocated first */
    for (i = 0; i < 1 + SDL_arraysize(mime_types); ++i) {
        bool result;

        FailAllocation(i);
        result = SDL_SetClipboardData(GetData, NULL, NULL, mime_types, SDL_arraysize(mime_types));
        CHECK(RestoreAllocations());
        CHECK(!result);
        CHECK(!SDL_HasClipboardData("text/plain"));
        ClearClipboard();
        CHECK_INT(GetNumCheckedBlocks(), num_blocks);
    }

    CHECK(SDL_SetClipboardData(GetData, NULL, NULL, mime_types, SDL_arraysize(mime_types)));
    CHECK(SDL_HasClipboardData("image/png"));
    ClearClipboard();
    CHECK_INT(GetNumCheckedBlocks(), num_blocks);
    SDL_Quit();
}

/* A driver that can only store text, like the ones for Android, iOS and Haiku */
static char driver_text[32];

static bool SetDriverText(SDL_VideoDevice *_this, const char *text)
{
    SDL_strlcpy(driver_text, text, sizeof(driver_text));
    return true;
}

static void driver_text_out_of_memory(void)
{
    int i;

    InitVideo();
    SDL_GetVideoDevice()->SetClipboardText = SetDriverText;

    /* The list and a copy of each name are allocated first, and then a copy of the text */
    for (i = 0; i < 2 + SDL_arraysize(mime_types); ++i) {
        SDL_strlcpy(driver_text, "previous", sizeof(driver_text));
        FailAllocation(i);
        CHECK(!SDL_SetClipboardData(GetData, NULL, NULL, mime_types, SDL_arraysize(mime_types)));
        CHECK(RestoreAllocations());
        CHECK(SDL_strcmp(driver_text, "") == 0);
    }

    CHECK(SDL_SetClipboardData(GetData, NULL, NULL, mime_types, SDL_arraysize(mime_types)));
    CHECK(SDL_strcmp(driver_text, "data") == 0);
    ClearClipboard();
    CHECK(SDL_strcmp(driver_text, "") == 0);
    SDL_Quit();
}

/* The functions must not say that they stored a text that they couldn't copy */
static void CheckTextOutOfMemory(bool (SDLCALL *set_text)(const char *text), char *(SDLCALL *get_text)(void))
{
    char *text;

    CHECK(set_text("previous"));
    FailAllocation(0);
    CHECK(!set_text("text"));
    CHECK(RestoreAllocations());
    text = get_text();
    REQUIRE(text != NULL);
    CHECK(SDL_strcmp(text, "previous") == 0);
    SDL_free(text);

    CHECK(set_text("text"));
    text = get_text();
    REQUIRE(text != NULL);
    CHECK(SDL_strcmp(text, "text") == 0);
    SDL_free(text);
}

static void set_text_out_of_memory(void)
{
    InitVideo();
    CheckTextOutOfMemory(SDL_SetClipboardText, SDL_GetClipboardText);
    CheckTextOutOfMemory(SDL_SetPrimarySelectionText, SDL_GetPrimarySelectionText);
    SDL_Quit();
}

/* A driver that uses the list of types until it gets another one, like the one for X11. It answers other programs
 * when events are pumped, so the list has to exist while the data is cleaned up. */
static char **driver_types;
static size_t num_driver_types;

static bool SetDriverData(SDL_VideoDevice *_this)
{
    driver_types = _this->clipboard_mime_types;
    num_driver_types = _this->num_clipboard_mime_types;
    return true;
}

static bool IsInUse(const void *mem)
{
    return ((const CheckedBlock *)((const Uint8 *)mem - CHECKED_BLOCK_HEADER_SIZE))->in_use;
}

static void CheckDriverTypes(void)
{
    size_t i;

    REQUIRE(num_driver_types > 0 && IsInUse(driver_types));
    for (i = 0; i < num_driver_types; ++i) {
        CHECK(IsInUse(driver_types[i]));
    }
}

/* Data of the application. When it's cleaned up, the application may put other data in the clipboard. */
typedef struct OwnData
{
    const char *text;
    struct OwnData *next;
    int num_cleanups;
} OwnData;

static void CheckText(const char *expected)
{
    char *text = SDL_GetClipboardText();

    REQUIRE(text != NULL);
    if (SDL_strcmp(text, expected) != 0) {
        printf("The clipboard has \"%s\", expected \"%s\"\n", text, expected);
        CHECK(!"wrong text");
    }
    SDL_free(text);
}

static const void *SDLCALL GetOwnData(void *userdata, const char *mime_type, size_t *size)
{
    const OwnData *data = (const OwnData *)userdata;

    CHECK_INT(data->num_cleanups, 0);
    *size = SDL_strlen(data->text);
    return data->text;
}

static bool SetOwnData(OwnData *data);

static void SDLCALL CleanUpOwnData(void *userdata)
{
    OwnData *data = (OwnData *)userdata;

    CheckDriverTypes();
    if (++data->num_cleanups == 1 && data->next) {
        CHECK(SetOwnData(data->next));
        CheckText(data->next->text);
    }
}

static bool SetOwnData(OwnData *data)
{
    static const char *const text_types[] = { "text/plain;charset=utf-8", "text/own" };

    return SDL_SetClipboardData(GetOwnData, CleanUpOwnData, data, text_types, SDL_arraysize(text_types));
}

/* Another program takes the clipboard, and the application sets it again when its data is cleaned up */
static void set_in_cleanup_after_update(void)
{
    OwnData second = { "second" };
    OwnData first = { "first", &second };
    SDL_Event event;

    InitVideo();
    SDL_GetVideoDevice()->SetClipboardData = SetDriverData;
    CHECK(SetOwnData(&first));
    CheckText("first");
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    SDL_SendClipboardUpdate(false, SDL_CopyClipboardMimeTypes(mime_types, SDL_arraysize(mime_types), true), SDL_arraysize(mime_types));
    CHECK_INT(first.num_cleanups, 1);
    CHECK_INT(second.num_cleanups, 0);
    CheckText("second");
    CHECK(SDL_HasClipboardData("text/own"));
    CHECK(!SDL_HasClipboardData("image/png"));

    /* The events are in the same order */
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_CLIPBOARD_UPDATE, SDL_EVENT_CLIPBOARD_UPDATE) == 1);
    CHECK(!event.clipboard.owner);
    CHECK_INT(event.clipboard.num_mime_types, SDL_arraysize(mime_types));
    CHECK(SDL_strcmp(event.clipboard.mime_types[2], "image/png") == 0);
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_CLIPBOARD_UPDATE, SDL_EVENT_CLIPBOARD_UPDATE) == 1);
    CHECK(event.clipboard.owner);
    CHECK_INT(event.clipboard.num_mime_types, 2);
    CHECK(SDL_strcmp(event.clipboard.mime_types[1], "text/own") == 0);
    CHECK(!SDL_HasEvent(SDL_EVENT_CLIPBOARD_UPDATE));

    /* The other program takes it once more */
    SDL_SendClipboardUpdate(false, SDL_CopyClipboardMimeTypes(mime_types, SDL_arraysize(mime_types), true), SDL_arraysize(mime_types));
    CHECK_INT(first.num_cleanups, 1);
    CHECK_INT(second.num_cleanups, 1);
    CHECK(!SDL_HasClipboardData("text/own"));
    CHECK(SDL_HasClipboardData("image/png"));
    CHECK(!IsInUse(driver_types));
    SDL_Quit();
    CHECK_INT(second.num_cleanups, 1);
}

/* The application replaces, clears or loses its data, and sets the clipboard when that is cleaned up */
static void set_in_cleanup(void)
{
    InitVideo();
    SDL_GetVideoDevice()->SetClipboardData = SetDriverData;
    {
        OwnData other = { "other" };
        OwnData first = { "first", &other };
        OwnData second = { "second" };

        CHECK(SetOwnData(&first));
        CHECK(SetOwnData(&second));
        CHECK_INT(first.num_cleanups, 1);
        CHECK_INT(other.num_cleanups, 1);
        CHECK_INT(second.num_cleanups, 0);
        CheckText("second");
        CHECK(SDL_ClearClipboardData());
        CHECK_INT(second.num_cleanups, 1);
        CheckText("");
    }
    {
        OwnData other = { "other" };
        OwnData first = { "first", &other };

        CHECK(SetOwnData(&first));
        CHECK(SDL_ClearClipboardData());
        CHECK_INT(first.num_cleanups, 1);
        CHECK_INT(other.num_cleanups, 1);
        CheckText("");
    }
    {
        /* This is how the drivers for X11 and Wayland say that another program has replaced the data */
        OwnData other = { "other" };
        OwnData first = { "first", &other };
        Uint32 sequence;

        CHECK(SetOwnData(&first));
        sequence = SDL_GetVideoDevice()->clipboard_sequence;
        SDL_CancelClipboardData(sequence);
        CHECK_INT(first.num_cleanups, 1);
        CHECK_INT(other.num_cleanups, 0);
        CheckText("other");
        SDL_CancelClipboardData(sequence);
        CheckText("other");
        SDL_Quit();
        CHECK_INT(other.num_cleanups, 1);
    }
}

/* An application that always wants to have something in the clipboard */
static int num_sets;

static void SDLCALL SetAgain(void *userdata)
{
    static bool busy;

    if (!busy) {
        static const char *const text_types[] = { "text/plain;charset=utf-8" };
        static OwnData data = { "again" };

        busy = true;
        REQUIRE(++num_sets < 100);
        CHECK(SDL_SetClipboardData(GetOwnData, SetAgain, &data, text_types, SDL_arraysize(text_types)));
        busy = false;
    }
}

static void always_set_in_cleanup(void)
{
    static const char *const text_types[] = { "text/plain;charset=utf-8" };
    OwnData first = { "first" };

    InitVideo();
    CHECK(SDL_SetClipboardData(GetOwnData, SetAgain, &first, text_types, SDL_arraysize(text_types)));
    CHECK(SDL_SetClipboardText("text"));
    CheckText("text");
    CHECK(num_sets > 0);

    CHECK(SDL_SetClipboardData(GetOwnData, SetAgain, &first, text_types, SDL_arraysize(text_types)));
    SDL_SendClipboardUpdate(false, SDL_CopyClipboardMimeTypes(mime_types, SDL_arraysize(mime_types), true), SDL_arraysize(mime_types));
    CheckText("again");
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "mime_types_out_of_memory", mime_types_out_of_memory },
    { "driver_text_out_of_memory", driver_text_out_of_memory },
    { "set_text_out_of_memory", set_text_out_of_memory },
    { "set_in_cleanup_after_update", set_in_cleanup_after_update },
    { "set_in_cleanup", set_in_cleanup },
    { "always_set_in_cleanup", always_set_in_cleanup },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
