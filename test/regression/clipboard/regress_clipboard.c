/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The common code of the clipboard with the dummy driver, while memory runs out */

#include "SDL_internal.h"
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

static const RegressionCase cases[] = {
    { "mime_types_out_of_memory", mime_types_out_of_memory },
    { "driver_text_out_of_memory", driver_text_out_of_memory },
    { "set_text_out_of_memory", set_text_out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
