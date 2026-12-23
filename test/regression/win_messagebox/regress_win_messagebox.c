/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The functions that show a dialog are replaced, so nothing appears on the screen. */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"

static FARPROC WINAPI FakeGetProcAddress(HMODULE module, LPCSTR name);
static INT_PTR WINAPI FakeDialogBoxIndirectParam(HINSTANCE instance, LPCDLGTEMPLATE dialog, HWND parent, DLGPROC proc, LPARAM param);
#undef DialogBoxIndirectParam
#define DialogBoxIndirectParam FakeDialogBoxIndirectParam
#define GetProcAddress FakeGetProcAddress
#include "video/windows/SDL_windowsmessagebox.c"
#undef GetProcAddress

#include "regression.h"

/* An allocator that knows its blocks and that can fail */
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static void *blocks[1024];
static int num_blocks;
static int num_allocations;
static int failing_allocation; /* counts from 1 */
static int num_bad_frees;

static void *SDLCALL test_malloc(size_t size)
{
    void *mem;

    if (++num_allocations == failing_allocation) {
        return NULL;
    }
    mem = original_malloc(size);
    REQUIRE(mem != NULL && num_blocks < (int)SDL_arraysize(blocks));
    memset(mem, 0xEE, size);
    blocks[num_blocks++] = mem;
    return mem;
}

static void *SDLCALL test_calloc(size_t nmemb, size_t size)
{
    void *mem = test_malloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static bool ForgetBlock(void *mem)
{
    int i;

    for (i = 0; i < num_blocks; ++i) {
        if (blocks[i] == mem) {
            blocks[i] = blocks[--num_blocks];
            return true;
        }
    }
    ++num_bad_frees;
    return false;
}

static void SDLCALL test_free(void *mem)
{
    if (mem && ForgetBlock(mem)) {
        original_free(mem);
    }
}

static void *SDLCALL test_realloc(void *mem, size_t size)
{
    void *new_mem;

    if (!mem) {
        return test_malloc(size);
    }
    if (++num_allocations == failing_allocation) {
        return NULL;
    }
    REQUIRE(ForgetBlock(mem));
    new_mem = original_realloc(mem, size);
    REQUIRE(new_mem != NULL);
    blocks[num_blocks++] = new_mem;
    return new_mem;
}

static void UseTestAllocator(void)
{
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(test_malloc, test_calloc, test_realloc, test_free));

    /* The error message has a buffer that is kept */
    SDL_SetError("%0200d", 0);
    SDL_ClearError();
}

/* The DPI awareness of the thread. These functions don't exist before Windows 10 1607. */
static DPI_AWARENESS GetThreadAwareness(void)
{
    typedef DPI_AWARENESS_CONTEXT (WINAPI *GetContextFunc)(void);
    typedef DPI_AWARENESS (WINAPI *GetAwarenessFunc)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleA("user32.dll");
    GetContextFunc get_context = (GetContextFunc)(void *)GetProcAddress(user32, "GetThreadDpiAwarenessContext");
    GetAwarenessFunc get_awareness = (GetAwarenessFunc)(void *)GetProcAddress(user32, "GetAwarenessFromDpiAwarenessContext");

    return (get_context && get_awareness) ? get_awareness(get_context()) : DPI_AWARENESS_INVALID;
}

static void SetThreadAwareness(DPI_AWARENESS awareness)
{
    typedef DPI_AWARENESS_CONTEXT (WINAPI *SetContextFunc)(DPI_AWARENESS_CONTEXT);
    SetContextFunc set_context = (SetContextFunc)(void *)GetProcAddress(GetModuleHandleA("user32.dll"), "SetThreadDpiAwarenessContext");

    set_context(awareness == DPI_AWARENESS_UNAWARE ? DPI_AWARENESS_CONTEXT_UNAWARE : DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
}

#define NUM_BUTTONS 3

/* Both act as if the user clicked on the second button */
static bool have_task_dialog = true;
static int num_dialogs;
static int num_old_dialogs;
static DPI_AWARENESS dialog_awareness;
static wchar_t dialog_buttons[NUM_BUTTONS][2048];

static HRESULT WINAPI FakeTaskDialogIndirect(const TASKDIALOGCONFIG *config, int *button, int *radio_button, BOOL *verification_checked)
{
    UINT i;

    (void)radio_button;
    (void)verification_checked;
    ++num_dialogs;
    dialog_awareness = GetThreadAwareness();
    SDL_zeroa(dialog_buttons);
    REQUIRE(config->cButtons == NUM_BUTTONS);
    for (i = 0; i < NUM_BUTTONS; ++i) {
        if (config->pButtons[i].pszButtonText) {
            SDL_wcslcpy(dialog_buttons[i], config->pButtons[i].pszButtonText, SDL_arraysize(dialog_buttons[i]));
        }
    }
    *button = IDBUTTONINDEX0 + 1;
    return S_OK;
}

static INT_PTR WINAPI FakeDialogBoxIndirectParam(HINSTANCE instance, LPCDLGTEMPLATE dialog, HWND parent, DLGPROC proc, LPARAM param)
{
    (void)instance;
    (void)dialog;
    (void)parent;
    (void)proc;
    (void)param;
    ++num_old_dialogs;
    return IDBUTTONINDEX0 + 1;
}

static FARPROC WINAPI FakeGetProcAddress(HMODULE module, LPCSTR name)
{
    if (strcmp(name, "TaskDialogIndirect") == 0) {
        return have_task_dialog ? (FARPROC)(void *)FakeTaskDialogIndirect : NULL;
    }
    return GetProcAddress(module, name);
}

static SDL_MessageBoxButtonData buttons[NUM_BUTTONS];
static char button_texts[NUM_BUTTONS][2048];

/* Fills in a message box where every button needs memory for escaping its text */
static void InitMessageBox(SDL_MessageBoxData *data, SDL_MessageBoxFlags flags)
{
    int i;

    for (i = 0; i < NUM_BUTTONS; ++i) {
        const int length = 10 + i * 700;

        SDL_memset(button_texts[i], 'a' + i, length);
        button_texts[i][length - 1] = '&';
        button_texts[i][length] = '\0';
        buttons[i].flags = 0;
        buttons[i].buttonID = 10 + i;
        buttons[i].text = button_texts[i];
    }
    SDL_zerop(data);
    data->flags = flags;
    data->title = "Title";
    data->message = "Message";
    data->numbuttons = NUM_BUTTONS;
    data->buttons = buttons;
}

static void out_of_memory(void)
{
    static const SDL_MessageBoxFlags orders[] = { SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT, SDL_MESSAGEBOX_BUTTONS_RIGHT_TO_LEFT };
    SDL_MessageBoxData data;
    int i, j, button;
    int num_blocks_before;
    int num_failures;
    bool result;

    UseTestAllocator();
    for (i = 0; i < (int)SDL_arraysize(orders); ++i) {
        InitMessageBox(&data, SDL_MESSAGEBOX_ERROR | orders[i]);

        num_dialogs = 0;
        button = -1;
        num_blocks_before = num_blocks;
        CHECK(WIN_ShowMessageBox(&data, &button));
        CHECK_INT(button, 11);
        CHECK_INT(num_dialogs, 1);
        CHECK_INT(num_blocks, num_blocks_before);
        for (j = 0; j < NUM_BUTTONS; ++j) {
            /* The dialog shows them in the order of the array, and a double ampersand as a single one */
            const int index = (orders[i] == SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT) ? j : (NUM_BUTTONS - 1 - j);
            CHECK_INT(SDL_wcslen(dialog_buttons[j]), SDL_strlen(button_texts[index]) + 1);
            CHECK_INT(dialog_buttons[j][0], button_texts[index][0]);
        }

        num_failures = 0;
        for (failing_allocation = 1;; ++failing_allocation) {
            num_allocations = 0;
            num_blocks_before = num_blocks;
            SDL_ClearError();
            result = WIN_ShowMessageBox(&data, &button);
            if (num_allocations < failing_allocation) {
                break;
            }
            printf("%s, allocation %d failed: %s\n", i ? "right to left" : "left to right", failing_allocation, result ? "shown" : SDL_GetError());
            if (!result) {
                ++num_failures;
                CHECK(SDL_GetError()[0] != '\0');
            }
            CHECK_INT(num_bad_frees, 0);
            CHECK_INT(num_blocks, num_blocks_before);
            num_bad_frees = 0;
        }
        failing_allocation = 0;
        CHECK(result);

        /* The array of buttons and the escaped text for each of them */
        CHECK(num_failures >= 1 + NUM_BUTTONS);
    }
}

static void dpi_awareness_restored(void)
{
    static const DPI_AWARENESS awareness[] = { DPI_AWARENESS_UNAWARE, DPI_AWARENESS_SYSTEM_AWARE };
    SDL_MessageBoxData data;
    int i, button;
    bool result;

    if (GetThreadAwareness() == DPI_AWARENESS_INVALID) {
        SKIP("This version of Windows has no DPI awareness for threads");
    }

    UseTestAllocator();
    InitMessageBox(&data, SDL_MESSAGEBOX_ERROR);
    for (i = 0; i < (int)SDL_arraysize(awareness); ++i) {
        SetThreadAwareness(awareness[i]);
        REQUIRE(GetThreadAwareness() == awareness[i]);

        num_dialogs = 0;
        CHECK(WIN_ShowMessageBox(&data, &button));
        CHECK_INT(num_dialogs, 1);
        CHECK_INT(dialog_awareness, DPI_AWARENESS_PER_MONITOR_AWARE);
        CHECK_INT(GetThreadAwareness(), awareness[i]);

        for (failing_allocation = 1;; ++failing_allocation) {
            num_allocations = 0;
            result = WIN_ShowMessageBox(&data, &button);
            if (num_allocations < failing_allocation) {
                break;
            }
            if (GetThreadAwareness() != awareness[i]) {
                printf("Allocation %d failed: %s\n", failing_allocation, result ? "shown" : SDL_GetError());
            }
            CHECK_INT(GetThreadAwareness(), awareness[i]);
            SetThreadAwareness(awareness[i]);
        }
        failing_allocation = 0;
    }
}

static void old_dialog_gdi_objects(void)
{
    SDL_MessageBoxData data;
    DWORD before, after;
    int i, button;

    /* Like in an application without a manifest for version 6 of the common controls */
    have_task_dialog = false;
    InitMessageBox(&data, SDL_MESSAGEBOX_ERROR);

    /* The first one can create things that are kept */
    CHECK(WIN_ShowMessageBox(&data, &button));
    CHECK_INT(button, 11);
    CHECK_INT(num_old_dialogs, 1);
    CHECK_INT(num_dialogs, 0);

    before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    REQUIRE(before > 0);
    for (i = 0; i < 50; ++i) {
        CHECK(WIN_ShowMessageBox(&data, &button));
    }
    CHECK_INT(num_old_dialogs, 51);
    after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    printf("GDI objects: %lu, %lu after 50 more dialogs\n", before, after);
    CHECK(after < before + 10);
}

static const RegressionCase cases[] = {
    { "out_of_memory", out_of_memory },
    { "dpi_awareness_restored", dpi_awareness_restored },
    { "old_dialog_gdi_objects", old_dialog_gdi_objects },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
