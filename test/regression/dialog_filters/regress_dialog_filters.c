/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The filters of file dialogs are checked with internal functions here, because the public API can open a real dialog. */
#include "SDL_internal.h"

#include "dialog/SDL_dialog_utils.h"

#include "regression.h"

static bool is_valid(const char *pattern)
{
    SDL_DialogFileFilter filter;

    filter.name = "Name";
    filter.pattern = pattern;
    return validate_filters(&filter, 1) == NULL;
}

static bool converts_to(const char *pattern, const char *expected)
{
    char *converted = convert_ext_list(pattern, "*.", ";*.", "", false);
    const bool equal = expected ? (converted && SDL_strcmp(converted, expected) == 0) : !converted;

    SDL_free(converted);
    return equal;
}

static void empty_pattern(void)
{
    /* The result must not depend on the character before the pattern */
    static const char after_letter[] = { 'x', '\0' };
    static const char after_semicolon[] = { ';', '\0' };

    CHECK(is_valid("*"));
    CHECK(is_valid("png"));
    CHECK(is_valid("jpg;jpeg"));
    CHECK(!is_valid("png;"));
    CHECK(!is_valid(";"));
    CHECK(!is_valid(after_letter + 1));
    CHECK(!is_valid(after_semicolon + 1));

    CHECK(converts_to("*", "*.*"));
    CHECK(converts_to("png", "*.png"));
    CHECK(converts_to("jpg;jpeg", "*.jpg;*.jpeg"));
    CHECK(converts_to("png;", NULL));
    CHECK(converts_to(";", NULL));
    CHECK(converts_to(after_letter + 1, NULL));
    CHECK(converts_to(after_semicolon + 1, NULL));
}

static const RegressionCase cases[] = {
    { "empty_pattern", empty_pattern },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
