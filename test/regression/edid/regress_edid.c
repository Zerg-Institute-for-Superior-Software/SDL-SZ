/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parser has no dependencies, so this includes it to run on every platform. */
#include "../../../src/video/x11/edid-parse.c"

#include "regression.h"

/* The smallest base block that decode_edid() accepts */
static void fill_base_block(uchar *edid)
{
    static const uchar header[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };

    memcpy(edid, header, sizeof(header));
    edid[0x12] = 1; /* EDID 1.3 */
    edid[0x13] = 3;
}

static void empty_edid(void)
{
    uchar edid[128] = { 0 };
    MonitorInfo *info;

    fill_base_block(edid);
    info = decode_edid(edid, sizeof(edid));
    CHECK(info != NULL);
    SDL_free(info);

    /* An output property may exist and be empty: nothing may be read then */
    info = decode_edid(edid, 0);
    CHECK(info == NULL);
    SDL_free(info);
}

static const RegressionCase cases[] = {
    { "empty_edid", empty_edid },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
