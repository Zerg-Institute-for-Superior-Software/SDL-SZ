/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The keyboard code of the X11 driver without an X server.
 *
 * The preedit cases call the functions that Xlib calls when an input method changes the text that is being composed,
 * with the arguments that Xlib has for them.
 */
#include "video/x11/SDL_x11keyboard.c"

#include "regression.h"

/* The parts of an X11 window that the input method uses. The window that has the focus belongs to the dummy driver. */
static SDL_WindowData data;
static SDL_VideoData videodata;

static void StartComposition(void)
{
    SDL_Window *window;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("x11keyboard", 320, 240, 0);
    REQUIRE(window != NULL);
    SDL_SetKeyboardFocus(window);
    REQUIRE(SDL_StartTextInput(window));
    data.window = window;
    data.videodata = &videodata;
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void EndComposition(void)
{
    X11_DestroyInputContext(&data);
    SDL_Quit();
}

/* The input method replaces chg_length characters at chg_first. */
static void Draw(int chg_first, int chg_length, int caret, XIMText *text)
{
    XIMPreeditDrawCallbackStruct change;

    SDL_zero(change);
    change.caret = caret;
    change.chg_first = chg_first;
    change.chg_length = chg_length;
    change.text = text;
    preedit_draw_callback(NULL, (XPointer)&data, &change);
}

/* The length is the number of items in feedback. If that is NULL, it is the length of the string in bytes. */
static void DrawText(int chg_first, int chg_length, int caret, const char *string, const XIMFeedback *feedback, int length)
{
    XIMText text;

    SDL_zero(text);
    text.length = (unsigned short)length;
    text.feedback = (XIMFeedback *)feedback;
    text.string.multi_byte = (char *)string;
    Draw(chg_first, chg_length, caret, &text);
}

/* Checks what the application has been told last. */
static void CheckEditing(const char *text, int start, int length, int line)
{
    SDL_Event event;
    int count = 0;

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_TEXT_EDITING) {
            ++count;
            if (SDL_strcmp(event.edit.text, text) != 0 || event.edit.start != start || event.edit.length != length) {
                ++regression_failures;
                printf("%s:%d: the composition is \"%s\" with %d, %d, expected \"%s\" with %d, %d\n", __FILE__, line,
                       event.edit.text, (int)event.edit.start, (int)event.edit.length, text, start, length);
                fflush(stdout);
            }
        }
    }
    if (count != 1) {
        ++regression_failures;
        printf("%s:%d: got %d events, expected 1\n", __FILE__, line, count);
        fflush(stdout);
    }
}

/* If nothing is highlighted, start is the position of the caret and length is 0. */
#define CHECK_EDITING(text, start, length) CheckEditing(text, start, length, __LINE__)

/* Xlib has no string if the input method sends an empty one. */
static void preedit_empty_text(void)
{
    const XIMFeedback feedback[] = { XIMUnderline, XIMReverse, XIMReverse };

    StartComposition();
    DrawText(0, 0, 3, "abc", feedback, 3);
    CHECK_EDITING("abc", 1, 2);
    DrawText(1, 2, 1, NULL, NULL, 0);
    CHECK_EDITING("a", 1, 0);
    DrawText(0, 1, 0, NULL, feedback, 0);
    CHECK_EDITING("", 0, 0);
    EndComposition();
}

/* A feedback without a string is for the text that is already there. */
static void preedit_highlight_only(void)
{
    const XIMFeedback underline[] = { XIMUnderline, XIMUnderline, XIMUnderline, XIMUnderline };
    const XIMFeedback reverse[] = { XIMReverse, XIMReverse, XIMReverse, XIMReverse };

    StartComposition();
    DrawText(0, 0, 3, "abc", underline, 3);
    CHECK_EDITING("abc", 3, 0);
    DrawText(1, 1, 3, NULL, reverse, 1);
    CHECK_EDITING("abc", 1, 1);
    DrawText(0, 3, 3, NULL, underline, 3);
    CHECK_EDITING("abc", 3, 0);

    /* There is one character less than the feedback has items */
    DrawText(1, 3, 3, NULL, reverse, 3);
    CHECK_EDITING("abc", 1, 2);
    EndComposition();
}

static void preedit_text_without_feedback(void)
{
    const XIMFeedback reverse[] = { XIMReverse };

    StartComposition();
    DrawText(0, 0, 3, "abc", NULL, 3);
    CHECK_EDITING("abc", 3, 0);
    DrawText(0, 3, 1, "d", reverse, 1);
    CHECK_EDITING("d", 0, 1);
    DrawText(0, 1, 2, "ef", NULL, 2);
    CHECK_EDITING("ef", 2, 0);
    EndComposition();
}

/* The composition ends without another change of the text, and the next input method starts from nothing. */
static void preedit_after_input_method_quit(void)
{
    const XIMFeedback feedback[] = { XIMUnderline, XIMUnderline, XIMUnderline };

    StartComposition();
    DrawText(0, 0, 3, "abc", feedback, 3);
    CHECK_EDITING("abc", 3, 0);
    ic_destroyed_handler(NULL, (XPointer)&data, NULL);
    CHECK_EDITING("", 0, 0);
    X11_ClearComposition(&data);
    DrawText(0, 0, 1, "de", feedback, 2);
    CHECK_EDITING("de", 1, 0);
    EndComposition();
}

/* Positions are in characters, and these have three bytes in UTF-8. */
#define HIRAGANA_A  "\xE3\x81\x82"
#define HIRAGANA_I  "\xE3\x81\x84"
#define HIRAGANA_U  "\xE3\x81\x86"

static void preedit_insert_text(void)
{
    const XIMFeedback underline[] = { XIMUnderline, XIMUnderline };
    const XIMFeedback reverse[] = { XIMReverse };

    StartComposition();
    DrawText(0, 0, 2, "ac", underline, 2);
    CHECK_EDITING("ac", 2, 0);
    DrawText(1, 0, 2, "b", reverse, 1);
    CHECK_EDITING("abc", 1, 1);
    DrawText(3, 0, 4, "d", underline, 1);
    CHECK_EDITING("abcd", 1, 1);
    DrawText(0, 0, 1, "e", underline, 1);
    CHECK_EDITING("eabcd", 2, 1);

    DrawText(0, 5, 2, HIRAGANA_A HIRAGANA_U, underline, 2);
    CHECK_EDITING(HIRAGANA_A HIRAGANA_U, 2, 0);
    DrawText(1, 0, 2, HIRAGANA_I, reverse, 1);
    CHECK_EDITING(HIRAGANA_A HIRAGANA_I HIRAGANA_U, 1, 1);
    EndComposition();
}

/* The highlighting stays with the characters that it is for. */
static void preedit_delete_text(void)
{
    const XIMFeedback feedback[] = { XIMUnderline, XIMUnderline, XIMUnderline, XIMReverse, XIMUnderline };
    const XIMFeedback underline[] = { XIMUnderline };

    StartComposition();
    DrawText(0, 0, 5, "abcde", feedback, 5);
    CHECK_EDITING("abcde", 3, 1);
    Draw(0, 1, 4, NULL);
    CHECK_EDITING("bcde", 2, 1);
    DrawText(0, 2, 1, "f", underline, 1);
    CHECK_EDITING("fde", 1, 1);
    Draw(2, 1, 2, NULL);
    CHECK_EDITING("fd", 1, 1);
    Draw(1, 1, 1, NULL);
    CHECK_EDITING("f", 1, 0);
    EndComposition();
}

/* Xlib passes on as many items as the input method sends. */
static void preedit_text_with_less_feedback(void)
{
    /* What comes after the first item isn't part of the array */
    const XIMFeedback underline[] = { XIMUnderline, XIMReverse, XIMReverse };
    const XIMFeedback reverse[] = { XIMReverse, XIMReverse, XIMReverse };

    StartComposition();
    DrawText(0, 0, 3, "abc", underline, 1);
    CHECK_EDITING("abc", 3, 0);
    DrawText(0, 3, 3, HIRAGANA_A HIRAGANA_I HIRAGANA_U, reverse, 1);
    CHECK_EDITING(HIRAGANA_A HIRAGANA_I HIRAGANA_U, 0, 1);

    /* More items than characters */
    DrawText(1, 1, 3, "d", reverse, 3);
    CHECK_EDITING(HIRAGANA_A "d" HIRAGANA_U, 0, 2);
    EndComposition();
}

static const RegressionCase cases[] = {
    { "preedit_empty_text", preedit_empty_text },
    { "preedit_highlight_only", preedit_highlight_only },
    { "preedit_text_without_feedback", preedit_text_without_feedback },
    { "preedit_after_input_method_quit", preedit_after_input_method_quit },
    { "preedit_insert_text", preedit_insert_text },
    { "preedit_delete_text", preedit_delete_text },
    { "preedit_text_with_less_feedback", preedit_text_with_less_feedback },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
