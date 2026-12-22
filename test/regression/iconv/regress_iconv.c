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

static void input_byte_order_mark(void)
{
    /* U+20AC and a letter behind a byte order mark. The mark is not a part of the text. */
    static const struct
    {
        const char *encoding;
        const char *text;
        size_t size;
        size_t mark_size;
    } inputs[] = {
        { "UTF-16", "\xFF\xFE\xAC\x20\x61\x00", 6, 2 },
        { "UTF-16", "\xFE\xFF\x20\xAC\x00\x61", 6, 2 },
        { "UTF-32", "\xFF\xFE\x00\x00\xAC\x20\x00\x00\x61\x00\x00\x00", 12, 4 },
        { "UTF-32", "\x00\x00\xFE\xFF\x00\x00\x20\xAC\x00\x00\x00\x61", 12, 4 }
    };
    static const char expected[] = "\xE2\x82\xAC\x61";
    static const Uint16 no_mark16[] = { 0x20AC, 'a', 0 };
    static const Uint32 no_mark32[] = { 0x20AC, 'a', 0 };
    static const Uint16 inside16[] = { 0xFEFF, 'a', 0xFEFF, 'b', 0 };
    static const Uint32 inside32[] = { 0xFEFF, 'a', 0xFEFF, 'b', 0 };
    char output[16];
    char *string;
    int i;

    for (i = 0; i < SDL_arraysize(inputs); ++i) {
        const int failures = regression_failures;
        SDL_iconv_t cd;
        const char *in = inputs[i].text;
        size_t in_left = inputs[i].size;
        char *out = output;
        size_t out_left;

        string = SDL_iconv_string("UTF-8", inputs[i].encoding, inputs[i].text, inputs[i].size);
        REQUIRE(string != NULL);
        CHECK(strcmp(string, expected) == 0);
        SDL_free(string);

        /* There is nothing left if there is only the mark */
        string = SDL_iconv_string("UTF-8", inputs[i].encoding, inputs[i].text, inputs[i].mark_size);
        REQUIRE(string != NULL);
        CHECK(strcmp(string, "") == 0);
        SDL_free(string);

        /* The mark must not come back if the first character doesn't fit into the output buffer */
        cd = SDL_iconv_open("UTF-8", inputs[i].encoding);
        REQUIRE(cd != (SDL_iconv_t)SDL_ICONV_ERROR);
        out_left = 2;
        CHECK(SDL_iconv(cd, &in, &in_left, &out, &out_left) == SDL_ICONV_E2BIG);
        CHECK_INT(out_left, 2);
        CHECK_INT(in - inputs[i].text, inputs[i].mark_size);
        CHECK_INT(in_left, inputs[i].size - inputs[i].mark_size);
        out_left = 4;
        CHECK_INT(SDL_iconv(cd, &in, &in_left, &out, &out_left), 2);
        CHECK_INT(in_left, 0);
        CHECK_INT(out_left, 0);
        CHECK(memcmp(output, expected, 4) == 0);
        SDL_iconv_close(cd);

        if (regression_failures != failures) {
            printf("... for input %d\n", i);
            fflush(stdout);
        }
    }

    /* Text without a mark is in host order */
    string = SDL_iconv_string("UTF-8", "UTF-16", (const char *)no_mark16, sizeof(no_mark16));
    REQUIRE(string != NULL);
    CHECK(strcmp(string, expected) == 0);
    SDL_free(string);
    string = SDL_iconv_string("UTF-8", "UTF-32", (const char *)no_mark32, sizeof(no_mark32));
    REQUIRE(string != NULL);
    CHECK(strcmp(string, expected) == 0);
    SDL_free(string);

    /* Anywhere else, or if the encoding says what the byte order is, this is a character */
    for (i = 0; i < 2; ++i) { /* with and without a mark at the start */
        string = SDL_iconv_string("UTF-8", "UTF-16", (const char *)(inside16 + i), sizeof(inside16) - i * sizeof(*inside16));
        REQUIRE(string != NULL);
        CHECK(strcmp(string, "a\xEF\xBB\xBF" "b") == 0);
        SDL_free(string);
        string = SDL_iconv_string("UTF-8", "UTF-32", (const char *)(inside32 + i), sizeof(inside32) - i * sizeof(*inside32));
        REQUIRE(string != NULL);
        CHECK(strcmp(string, "a\xEF\xBB\xBF" "b") == 0);
        SDL_free(string);
    }
    string = SDL_iconv_string("UTF-8", "UTF-16LE", "\xFF\xFE\x61\x00\x00\x00", 6);
    REQUIRE(string != NULL);
    CHECK(strcmp(string, "\xEF\xBB\xBF" "a") == 0);
    SDL_free(string);
}

static void invalid_utf8_near_end(void)
{
    /* A character that was started is invalid if the next byte doesn't belong to it, no matter
       how many bytes are left. What follows must be converted. */
    static const struct
    {
        const char *text;
        const char *expected;
    } inputs[] = {
        { "Ni\xF1o", "Ni\xEF\xBF\xBDo" },
        { "x\xF0y", "x\xEF\xBF\xBDy" },
        { "x\xF0yz", "x\xEF\xBF\xBDyz" },
        { "x\xF0yz.", "x\xEF\xBF\xBDyz." },
        { "x\xF0\x9Fy", "x\xEF\xBF\xBDy" },
        { "x\xF0\x9F\x98y", "x\xEF\xBF\xBDy" },
        { "x\xE2y", "x\xEF\xBF\xBDy" },
        { "x\xE2\x82y", "x\xEF\xBF\xBDy" },
        { "x\xC3y", "x\xEF\xBF\xBDy" },
        { "x\xF0\xC3\xA9", "x\xEF\xBF\xBD\xC3\xA9" },
        { "x\xF0\x9F\x98\x80y", "x\xF0\x9F\x98\x80y" }
    };
    /* These end inside of a character */
    static const char *incomplete[] = {
        "\xF0\x9F\x98", "\xF0\x9F", "\xF0", "\xE2\x82", "\xE2", "\xC3"
    };
    char *string;
    int i;

    for (i = 0; i < SDL_arraysize(inputs); ++i) {
        const int failures = regression_failures;
        const size_t length = strlen(inputs[i].text);
        size_t size;

        for (size = length; size <= length + 1; ++size) { /* without and with the null terminator */
            string = SDL_iconv_string("UTF-8", "UTF-8", inputs[i].text, size);
            REQUIRE(string != NULL);
            CHECK(strcmp(string, inputs[i].expected) == 0);
            SDL_free(string);
        }
        if (regression_failures != failures) {
            printf("... for input %d\n", i);
            fflush(stdout);
        }
    }

    for (i = 0; i < SDL_arraysize(incomplete); ++i) {
        SDL_iconv_t cd = SDL_iconv_open("UTF-16LE", "UTF-8");
        const size_t length = strlen(incomplete[i]);
        char text[8];
        const char *in = text;
        size_t in_left = 1 + length;
        char output[8];
        char *out = output;
        size_t out_left = sizeof(output);

        REQUIRE(cd != (SDL_iconv_t)SDL_ICONV_ERROR);
        text[0] = 'x';
        memcpy(text + 1, incomplete[i], length + 1);
        CHECK(SDL_iconv(cd, &in, &in_left, &out, &out_left) == SDL_ICONV_EINVAL);
        CHECK_INT(in - text, 1);
        CHECK_INT(in_left, length);
        CHECK_INT(out - output, 2);
        SDL_iconv_close(cd);

        string = SDL_iconv_string("UTF-8", "UTF-8", text, 1 + length);
        REQUIRE(string != NULL);
        CHECK(strcmp(string, "x") == 0);
        SDL_free(string);
    }
}

static void lone_surrogate(void)
{
    /* Half of a surrogate pair is invalid, but what follows isn't a part of it */
    static const struct
    {
        Uint16 text[6];
        const char *expected;
    } inputs[] = {
        { { 'a', 0xD83D, 'b', 'c' }, "a\xEF\xBF\xBD" "bc" },
        { { 0xD83D, 0x20AC }, "\xEF\xBF\xBD\xE2\x82\xAC" },
        { { 0xD83D, 0xD83D, 0xDE00, 'x' }, "\xEF\xBF\xBD\xF0\x9F\x98\x80x" },
        { { 'a', 0xD83D }, "a\xEF\xBF\xBD" },
        { { 0xDE00, 'b' }, "\xEF\xBF\xBD" "b" },
        { { 0xD83D, 0xDE00, 'b' }, "\xF0\x9F\x98\x80" "b" }
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(inputs); ++i) {
        const int failures = regression_failures;
        char little[SDL_arraysize(inputs[i].text) * 2];
        char big[SDL_arraysize(inputs[i].text) * 2];
        char *string;

        for (j = 0; j < SDL_arraysize(inputs[i].text); ++j) {
            const Uint16 unit = inputs[i].text[j];
            little[j * 2 + 0] = (char)(unit & 0xFF);
            little[j * 2 + 1] = (char)(unit >> 8);
            big[j * 2 + 0] = (char)(unit >> 8);
            big[j * 2 + 1] = (char)(unit & 0xFF);
        }

        string = SDL_iconv_string("UTF-8", "UTF-16LE", little, sizeof(little));
        REQUIRE(string != NULL);
        CHECK(strcmp(string, inputs[i].expected) == 0);
        SDL_free(string);

        string = SDL_iconv_string("UTF-8", "UTF-16BE", big, sizeof(big));
        REQUIRE(string != NULL);
        CHECK(strcmp(string, inputs[i].expected) == 0);
        SDL_free(string);

        if (regression_failures != failures) {
            printf("... for input %d\n", i);
            fflush(stdout);
        }
    }
}

static const RegressionCase cases[] = {
    { "output_byte_order_mark", output_byte_order_mark },
    { "input_byte_order_mark", input_byte_order_mark },
    { "invalid_utf8_near_end", invalid_utf8_near_end },
    { "lone_surrogate", lone_surrogate },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
