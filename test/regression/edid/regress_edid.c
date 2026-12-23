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

/* HDR static metadata data block that gives a luminance of 50 * 2^(64/32) = 200 */
static const uchar hdr_block[7] = { 0xe6, 0x06, 0x07, 0x01, 64, 64, 64 };

static double max_luminance(const uchar *edid)
{
    MonitorInfo *info = decode_edid(edid, 256);
    double result = -1.0;

    CHECK(info != NULL);
    if (info) {
        result = info->max_luminance;
        SDL_free(info);
    }
    return result;
}

static void cta_block_bounds(void)
{
    /* The third block is memory after the EDID */
    uchar edid[384] = { 0 };
    uchar *cta = &edid[128];

    fill_base_block(edid);
    cta[0] = 0x02;
    cta[1] = 3;

    /* A data block that fits */
    cta[2] = 4 + sizeof(hdr_block);
    memcpy(&cta[4], hdr_block, sizeof(hdr_block));
    CHECK_INT(max_luminance(edid), 200);

    /* The same bytes after the data blocks are part of a timing descriptor */
    cta[2] = 4;
    CHECK_INT(max_luminance(edid), 0);

    /* No data blocks and no timing descriptors */
    cta[2] = 0;
    CHECK_INT(max_luminance(edid), 0);

    /* A data block that runs past the end of the EDID */
    memset(&cta[4], 0, 124);
    cta[2] = 127;
    cta[4] = 0x1f;
    cta[4 + 32] = 0x1f;
    cta[4 + 64] = 0x1f;
    cta[4 + 96] = 0x40 | 23;
    memcpy(&cta[124], hdr_block, sizeof(hdr_block));
    CHECK_INT(max_luminance(edid), 0);
}

static const RegressionCase cases[] = {
    { "empty_edid", empty_edid },
    { "cta_block_bounds", cta_block_bounds },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
