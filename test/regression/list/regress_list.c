/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the internal linked list in SDL_list.c */

#include "SDL_internal.h"
#include "SDL_list.h"

#include "regression.h"

#define MAX_ENTRIES 8

static char entries[] = "abcdefgh";

/* The entries of a list are single letters in these tests */
static void CheckList(SDL_ListNode *list, const char *expected)
{
    char actual[2 * MAX_ENTRIES];
    int count = 0;
    SDL_ListNode *node;

    for (node = list; node && count < (int)sizeof(actual) - 1; node = node->next) {
        actual[count++] = *(const char *)node->entry;
    }
    actual[count] = '\0';

    CHECK(strcmp(actual, expected) == 0);
    if (strcmp(actual, expected) != 0) {
        printf("... the list is \"%s\", expected \"%s\"\n", actual, expected);
        fflush(stdout);
    }
    CHECK_INT(SDL_ListCountEntries(&list), strlen(expected));
}

static void insert_at_start(void)
{
    SDL_ListNode *list = NULL;

    CHECK(SDL_ListInsertAtPosition(&list, 0, &entries[0]));
    CheckList(list, "a");
    CHECK(SDL_ListInsertAtPosition(&list, 0, &entries[1]));
    CheckList(list, "ba");
    CHECK(SDL_ListInsertAtPosition(&list, 0, &entries[2]));
    CheckList(list, "cba");
    SDL_ListClear(&list);
}

static const RegressionCase cases[] = {
    { "insert_at_start", insert_at_start },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
