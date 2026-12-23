/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Runs the input method code of the "windows" video driver with a hidden window. The functions of
   the input method manager are replaced, so this needs no input method and doesn't change the real one. */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"
#include <imm.h>

#define FAKE_CONTEXT ((HIMC)(UINT_PTR)0x1234)

/* What the input method of the test does */
static HKL keyboard_layout;
static const WCHAR *result_string = L"";
static const WCHAR *composition_string = L"";
static LONG composition_cursor;

static HKL WINAPI FakeGetKeyboardLayout(DWORD thread)
{
    (void)thread;
    return keyboard_layout;
}

static HIMC WINAPI FakeImmGetContext(HWND hwnd)
{
    (void)hwnd;
    return FAKE_CONTEXT;
}

static BOOL WINAPI FakeImmReleaseContext(HWND hwnd, HIMC himc)
{
    (void)hwnd;
    return (himc == FAKE_CONTEXT);
}

/* The sizes are in bytes, and the string isn't terminated */
static LONG WINAPI FakeImmGetCompositionStringW(HIMC himc, DWORD index, LPVOID buffer, DWORD size)
{
    const WCHAR *string;
    DWORD length;

    (void)himc;
    switch (index) {
    case GCS_CURSORPOS:
        return composition_cursor;
    case GCS_RESULTSTR:
        string = result_string;
        break;
    case GCS_COMPSTR:
        string = composition_string;
        break;
    default:
        return 0;
    }
    length = (DWORD)(SDL_wcslen(string) * sizeof(WCHAR));
    if (size > 0) {
        length = SDL_min(length, size);
        SDL_memcpy(buffer, string, length);
    }
    return (LONG)length;
}

static BOOL WINAPI FakeImmNotifyIME(HIMC himc, DWORD action, DWORD index, DWORD value)
{
    (void)himc;
    (void)action;
    (void)index;
    (void)value;
    return TRUE;
}

static BOOL WINAPI FakeImmSetCompositionStringW(HIMC himc, DWORD index, LPVOID composition, DWORD composition_size, LPVOID reading, DWORD reading_size)
{
    (void)himc;
    (void)index;
    (void)composition;
    (void)composition_size;
    (void)reading;
    (void)reading_size;
    return TRUE;
}

static BOOL WINAPI FakeImmGetCompositionFontW(HIMC himc, LPLOGFONTW font)
{
    (void)himc;
    (void)font;
    return FALSE;
}

static BOOL WINAPI FakeImmSetCompositionWindow(HIMC himc, LPCOMPOSITIONFORM form)
{
    (void)himc;
    (void)form;
    return TRUE;
}

static BOOL WINAPI FakeImmSetCandidateWindow(HIMC himc, LPCANDIDATEFORM form)
{
    (void)himc;
    (void)form;
    return TRUE;
}

static UINT WINAPI FakeImmGetIMEFileNameA(HKL layout, LPSTR name, UINT size)
{
    (void)layout;
    (void)name;
    (void)size;
    return 0;
}

#undef ImmGetCompositionString
#undef ImmSetCompositionString
#define GetKeyboardLayout          FakeGetKeyboardLayout
#define ImmGetContext              FakeImmGetContext
#define ImmReleaseContext          FakeImmReleaseContext
#define ImmGetCompositionStringW   FakeImmGetCompositionStringW
#define ImmGetCompositionString    FakeImmGetCompositionStringW
#define ImmNotifyIME               FakeImmNotifyIME
#define ImmSetCompositionString    FakeImmSetCompositionStringW
#define ImmGetCompositionFontW     FakeImmGetCompositionFontW
#define ImmSetCompositionWindow    FakeImmSetCompositionWindow
#define ImmSetCandidateWindow      FakeImmSetCandidateWindow
#define ImmGetIMEFileNameA         FakeImmGetIMEFileNameA
#include "video/windows/SDL_windowskeyboard.c"

#include "regression.h"

#define LAYOUT_CHINESE_SIMPLIFIED  ((HKL)(UINT_PTR)0x08040804)
#define LAYOUT_CHINESE_TRADITIONAL ((HKL)(UINT_PTR)0x04040404)
#define LAYOUT_JAPANESE            ((HKL)(UINT_PTR)0x04110411)

static const HKL layouts[] = { LAYOUT_CHINESE_SIMPLIFIED, LAYOUT_CHINESE_TRADITIONAL, LAYOUT_JAPANESE };

static HWND StartIME(HKL layout, SDL_Window **window)
{
    HWND hwnd;

    keyboard_layout = layout;
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_IME_IMPLEMENTED_UI, "composition", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }
    *window = SDL_CreateWindow("win_keyboard", 320, 240, SDL_WINDOW_HIDDEN);
    REQUIRE(*window != NULL);
    hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(*window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    REQUIRE(hwnd != NULL);

    /* Only for SDL, a hidden window never gets the real focus */
    SDL_SetKeyboardFocus(*window);
    REQUIRE(SDL_StartTextInput(*window));
    return hwnd;
}

static void StopIME(SDL_Window *window)
{
    SDL_StopTextInput(window);
    SDL_SetKeyboardFocus(NULL);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* Checks the text of the first event of this type, or that there is none if the text is empty */
static void CheckTextEvent(Uint32 type, const WCHAR *expected)
{
    char *utf8 = WIN_StringToUTF8W(expected);
    const char *text = "";
    SDL_Event event;

    REQUIRE(utf8 != NULL);
    if (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) == 1) {
        text = (type == SDL_EVENT_TEXT_INPUT) ? event.text.text : event.edit.text;
    }
    if (SDL_strcmp(text, utf8) != 0) {
        printf("Layout 0x%x: got \"%s\", expected \"%s\"\n", (unsigned int)(UINT_PTR)keyboard_layout, text, utf8);
    }
    CHECK(SDL_strcmp(text, utf8) == 0);
    SDL_free(utf8);
}

static void ime_result_with_space(void)
{
    static const WCHAR *const results[] = {
        L"\x4f60\x597d",       /* no space */
        L"\x3000\x4f60\x597d", /* with an ideographic space */
        L" ok",
        L"\x3000",
        L" "
    };
    SDL_Window *window;
    HWND hwnd;
    int i, j, k;

    for (i = 0; i < (int)SDL_arraysize(layouts); ++i) {
        hwnd = StartIME(layouts[i], &window);
        for (j = 0; j < (int)SDL_arraysize(results); ++j) {
            /* Without and with the position of the cursor */
            for (k = 0; k < 3; ++k) {
                SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
                result_string = results[j];
                composition_cursor = (k == 2) ? 1 : 0;
                SendMessageW(hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
                SendMessageW(hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR | (k ? GCS_CURSORPOS : 0));
                SendMessageW(hwnd, WM_IME_ENDCOMPOSITION, 0, 0);
                CheckTextEvent(SDL_EVENT_TEXT_INPUT, results[j]);
            }
        }
        StopIME(window);
    }
}

static void ime_composition_with_placeholder(void)
{
    static const struct
    {
        const WCHAR *composition;
        int cursor; /* -1 if the input method doesn't tell */
        const WCHAR *expected;
    } tests[] = {
        { L"\x4f60\x597d", -1, L"\x4f60\x597d" },
        { L"\x4f60\x597d", 1, L"\x4f60\x597d" },
        { L"\x4f60\x597d", 2, L"\x4f60\x597d" },
        /* Only a placeholder */
        { L"\x3000", -1, L"" },
        { L"\x3000", 1, L"" },
        { L" ", -1, L"" },
        { L" ", 1, L"" },
        /* A placeholder at the cursor */
        { L"\x3000\x3000\x597d", 1, L"\x3000\x597d" },
        /* The cursor is at the end, and not at a placeholder */
        { L"\x3000\x4f60\x597d", -1, L"\x3000\x4f60\x597d" },
        { L"\x3000\x4f60\x597d", 3, L"\x3000\x4f60\x597d" },
        { L" ok", -1, L" ok" },
        { L" ok", 3, L" ok" }
    };
    SDL_Window *window;
    HWND hwnd;
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(layouts); ++i) {
        hwnd = StartIME(layouts[i], &window);
        for (j = 0; j < (int)SDL_arraysize(tests); ++j) {
            const bool has_placeholder = (layouts[i] != LAYOUT_JAPANESE);

            SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
            composition_string = tests[j].composition;
            composition_cursor = SDL_max(tests[j].cursor, 0);
            SendMessageW(hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
            SendMessageW(hwnd, WM_IME_COMPOSITION, 0, GCS_COMPSTR | (tests[j].cursor >= 0 ? GCS_CURSORPOS : 0));
            CheckTextEvent(SDL_EVENT_TEXT_EDITING, has_placeholder ? tests[j].expected : tests[j].composition);
            SendMessageW(hwnd, WM_IME_ENDCOMPOSITION, 0, 0);
        }
        StopIME(window);
    }
}

static const RegressionCase cases[] = {
    { "ime_result_with_space", ime_result_with_space },
    { "ime_composition_with_placeholder", ime_composition_with_placeholder },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
