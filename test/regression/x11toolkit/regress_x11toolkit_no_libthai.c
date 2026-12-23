/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The X11 toolkit in a build without libthai, which is optional */

#include "SDL_internal.h"

#undef HAVE_LIBTHAI_H

#include "video/x11/SDL_x11toolkit.c"

#include "regression.h"

/* "file" in Thai, 3 bytes for each character */
#define THAI_WORD "\xE0\xB9\x84\xE0\xB8\x9F\xE0\xB8\xA5\xE0\xB9\x8C"

/* What is on the screen: every byte is as wide as one column */
static char screen[64];

static void DrawToScreen(int x, int y, const char *text, int length)
{
    CHECK_INT(y, 9);
    REQUIRE(x >= 0 && x + length < (int)sizeof(screen));
    memcpy(screen + x, text, (size_t)length);
}

static int TestTextExtents(XFontStruct *font, _Xconst char *text, int length, int *direction, int *ascent, int *descent, XCharStruct *overall)
{
    *direction = FontLeftToRight;
    *ascent = 10;
    *descent = 4;
    SDL_zerop(overall);
    overall->width = (short)length;
    overall->ascent = 9;
    overall->descent = 3;
    return 0;
}

static int TestDrawString(Display *display, Drawable drawable, GC gc, int x, int y, _Xconst char *text, int length)
{
    DrawToScreen(x, y, text, length);
    return 0;
}

#ifdef X_HAVE_UTF8_STRING
static void TestUtf8DrawString(Display *display, Drawable drawable, XFontSet font_set, GC gc, int x, int y, _Xconst char *text, int length)
{
    DrawToScreen(x, y, text, length);
}
#endif

static void CheckDrawing(SDL_ToolkitWindowX11 *window, const char *text)
{
    char *copy = SDL_strdup(text);
    SDL_ListNode *list;

#ifdef HAVE_FRIBIDI_H
    list = X11Toolkit_MakeTextElements(window, copy, strlen(copy), NULL);
#else
    list = X11Toolkit_MakeTextElements(window, copy, strlen(copy));
#endif
    X11Toolkit_ShapeTextElements(window, list);

    SDL_zeroa(screen);
    window->utf8 = false;
    X11Toolkit_DrawTextElements(window, list, 0, 0);
    CHECK(strcmp(screen, text) == 0);

#ifdef X_HAVE_UTF8_STRING
    SDL_zeroa(screen);
    window->utf8 = true;
    X11Toolkit_DrawTextElements(window, list, 0, 0);
    CHECK(strcmp(screen, text) == 0);
    window->utf8 = false;
#endif

    X11Toolkit_FreeTextElements(list);
    SDL_free(copy);
}

static void thai_text_is_visible(void)
{
    SDL_ToolkitWindowX11 window;

    X11_XTextExtents = TestTextExtents;
    X11_XDrawString = TestDrawString;
#ifdef X_HAVE_UTF8_STRING
    X11_Xutf8DrawString = TestUtf8DrawString;
#endif

    SDL_zero(window);
    window.thai_font = SDL_TOOLKIT_THAI_FONT_X11_CELL;
    CheckDrawing(&window, "Open");
    CheckDrawing(&window, THAI_WORD);
    CheckDrawing(&window, "Open " THAI_WORD " failed");

    window.thai_font = SDL_TOOLKIT_THAI_FONT_X11_OFFSET;
    CheckDrawing(&window, "Open " THAI_WORD " failed");
}

static const RegressionCase cases[] = {
    { "thai_text_is_visible", thai_text_is_visible },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
