/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL's own SDL_iconv(), which is used on platforms without HAVE_ICONV, such as Windows.
 *
 * This file defines everything that is in SDL_iconv.c, so the linker doesn't take
 * that file from the library and all of SDL uses these functions here.
 */
#include "SDL_internal.h"

#undef HAVE_ICONV
#undef HAVE_ICONV_H
#include "stdlib/SDL_iconv.c"

#include "regression.h"

/* Converts a text with an output buffer of the given size, which is emptied when it is full.
   Returns the number of bytes that were written to output. */
static size_t convert_in_steps(const char *tocode, const char *fromcode, const void *input, size_t input_size,
                               size_t step, char *output, size_t output_size)
{
    SDL_iconv_t cd = SDL_iconv_open(tocode, fromcode);
    const char *in = (const char *)input;
    size_t written = 0;
    size_t result;

    REQUIRE(cd != (SDL_iconv_t)SDL_ICONV_ERROR);
    do {
        Uint32 buffer[4];
        char *out = (char *)buffer;
        size_t left = step;

        REQUIRE(step <= sizeof(buffer));
        result = SDL_iconv(cd, &in, &input_size, &out, &left);
        CHECK_INT(out - (char *)buffer, step - left);
        if (left == step && result == SDL_ICONV_E2BIG) {
            break; /* not even one character fits */
        }
        REQUIRE(written + (step - left) <= output_size);
        memcpy(output + written, buffer, step - left);
        written += step - left;
    } while (result == SDL_ICONV_E2BIG);

    CHECK(result != SDL_ICONV_ERROR && result != SDL_ICONV_E2BIG && result != SDL_ICONV_EILSEQ && result != SDL_ICONV_EINVAL);
    CHECK_INT(input_size, 0);
    SDL_iconv_close(cd);
    return written;
}

static void output_byte_order_mark(void)
{
    static const char text[] = "0123456789";
    /* U+1F4BB and a letter */
    static const char pair[] = "\xF0\x9F\x92\xBB" "a";
    static const Uint16 pair16[] = { 0xFEFF, 0xD83D, 0xDCBB, 'a' };
    static const Uint32 pair32[] = { 0xFEFF, 0x1F4BB, 'a' };
    Uint16 text16[SDL_arraysize(text)];
    Uint32 text32[SDL_arraysize(text)];
    char output[64];
    size_t length, step;
    int i;

    text16[0] = 0xFEFF;
    text32[0] = 0xFEFF;
    for (i = 0; i < 10; ++i) {
        text16[1 + i] = (Uint16)text[i];
        text32[1 + i] = (Uint32)text[i];
    }

    for (length = 1; length <= 10; ++length) {
        const int failures = regression_failures;
        char *string;

        string = SDL_iconv_string("UTF-16", "UTF-8", text, length);
        REQUIRE(string != NULL);
        CHECK(memcmp(string, text16, (1 + length) * sizeof(Uint16)) == 0);
        SDL_free(string);

        string = SDL_iconv_string("UTF-32", "UTF-8", text, length);
        REQUIRE(string != NULL);
        CHECK(memcmp(string, text32, (1 + length) * sizeof(Uint32)) == 0);
        SDL_free(string);

        if (regression_failures != failures) {
            printf("... for %d characters\n", (int)length);
            fflush(stdout);
        }
    }

    /* The mark is only written once */
    for (step = 4; step <= 16; ++step) {
        const int failures = regression_failures;

        CHECK_INT(convert_in_steps("UTF-16", "UTF-8", pair, 5, step, output, sizeof(output)), sizeof(pair16));
        CHECK(memcmp(output, pair16, sizeof(pair16)) == 0);
        CHECK_INT(convert_in_steps("UTF-32", "UTF-8", pair, 5, step, output, sizeof(output)), sizeof(pair32));
        CHECK(memcmp(output, pair32, sizeof(pair32)) == 0);

        if (regression_failures != failures) {
            printf("... with a buffer of %d bytes\n", (int)step);
            fflush(stdout);
        }
    }

    /* An encoding with a known byte order has none */
    CHECK_INT(convert_in_steps("UTF-16LE", "UTF-8", "a", 1, 16, output, sizeof(output)), 2);
    CHECK(memcmp(output, "a\0", 2) == 0);
    CHECK_INT(convert_in_steps("UTF-32BE", "UTF-8", "a", 1, 16, output, sizeof(output)), 4);
    CHECK(memcmp(output, "\0\0\0a", 4) == 0);
}

static const RegressionCase cases[] = {
    { "output_byte_order_mark", output_byte_order_mark },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
