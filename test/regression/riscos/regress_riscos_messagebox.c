/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The message boxes of the RISC OS video driver, which are error boxes of the window manager */

#include "SDL_internal.h"

#include <kernel.h>
#include <swis.h>

#include "../../../src/video/riscos/SDL_riscosmessagebox.h"

#include "../regression.h"

#define FIRST_CUSTOM_BOX 3 /* 1 and 2 are the standard boxes for OK and Cancel */

/* The boxes with a custom label that the user sees, from the first one, and which one gets clicked */
static char boxes[8][64];
static int num_boxes;
static const char *clicked_box;

/* A register only holds the lower half of a pointer of the host. The string is on the stack, like the argument. */
static const char *get_stack_pointer(int reg, const void *near_pointer)
{
    const Uint64 near_address = (Uint64)(uintptr_t)near_pointer;
    Uint64 address = (near_address & ~SDL_UINT64_C(0xFFFFFFFF)) | (Uint32)reg;

    if (address > near_address && address - near_address > SDL_UINT64_C(0x80000000)) {
        address -= SDL_UINT64_C(0x100000000);
    } else if (address < near_address && near_address - address > SDL_UINT64_C(0x80000000)) {
        address += SDL_UINT64_C(0x100000000);
    }
    return (const char *)(uintptr_t)address;
}

/* R5 has a list of labels, with commas between them, and there is one box for each of them.
 * R1 is 0 if no box was clicked, and otherwise the number of the box. */
_kernel_oserror *_kernel_swi(int no, _kernel_swi_regs *in, _kernel_swi_regs *out)
{
    const char *labels = get_stack_pointer(in->r[5], in);

    CHECK_INT(no, Wimp_ReportError);
    CHECK(in->r[1] & (1 << 8)); /* There are custom labels */
    out->r[1] = 0;
    num_boxes = 0;
    while (*labels) {
        const size_t length = strcspn(labels, ",");

        REQUIRE(num_boxes < (int)SDL_arraysize(boxes) && length < sizeof(boxes[0]));
        SDL_strlcpy(boxes[num_boxes], labels, length + 1);
        if (clicked_box && SDL_strcmp(boxes[num_boxes], clicked_box) == 0) {
            out->r[1] = FIRST_CUSTOM_BOX + num_boxes;
        }
        ++num_boxes;
        labels += length;
        if (*labels) {
            ++labels;
        }
    }
    return NULL;
}

/* Shows a message box, and returns the button that the application gets if the user clicks a box. */
static int click(const SDL_MessageBoxButtonData *buttons, int num_buttons, const char *box)
{
    SDL_MessageBoxData data;
    int button = 12345;

    SDL_zero(data);
    data.title = "title";
    data.message = "message";
    data.buttons = buttons;
    data.numbuttons = num_buttons;
    clicked_box = box;
    CHECK(RISCOS_ShowMessageBox(&data, &button));
    CHECK_INT(num_boxes, num_buttons);
    return button;
}

/* Every button has a box, and the application gets the one that was clicked. */
static void test_comma_in_label(void)
{
    /* The last ones are not part of the message box */
    static const SDL_MessageBoxButtonData buttons[] = {
        { 0, 10, "Yes" }, { 0, 11, "No" }, { 0, 99, "Unused" }, { 0, 99, "Unused" }
    };
    static const SDL_MessageBoxButtonData buttons_with_commas[] = {
        { 0, 20, "Yes, always" }, { 0, 21, "Only now, not later, ever" }, { 0, 22, "No" }, { 0, 99, "Unused" }, { 0, 99, "Unused" }, { 0, 99, "Unused" }
    };

    CHECK_INT(click(buttons, 2, "Yes"), 10);
    CHECK_INT(click(buttons, 2, "No"), 11);
    CHECK_INT(click(buttons, 2, NULL), -1);

    CHECK_INT(click(buttons_with_commas, 3, "No"), 22);
    CHECK(SDL_strncmp(boxes[0], "Yes", 3) == 0 && SDL_strstr(boxes[0], " always") != NULL);
    CHECK(SDL_strncmp(boxes[1], "Only now", 8) == 0 && SDL_strstr(boxes[1], " ever") != NULL);
}

static const RegressionCase cases[] = {
    { "comma_in_label", test_comma_in_label },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
