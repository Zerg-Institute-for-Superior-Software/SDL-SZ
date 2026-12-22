/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A minimal harness for white-box regression tests, see README.md.
 *
 * Include this from exactly one source file of the test, after any SDL source
 * file or fake system header that the test needs.
 */
#ifndef regression_h_
#define regression_h_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SDL_internal.h includes SDL_main.h, which renames main() on some platforms */
#undef main

#define REGRESSION_SKIPPED 77

typedef struct RegressionCase
{
    const char *name;
    void (*run)(void);
} RegressionCase;

static int regression_failures = 0;

/* Reports a failed condition and carries on. */
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            ++regression_failures;                                               \
            printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);      \
            fflush(stdout);                                                      \
        }                                                                        \
    } while (0)

/* Like CHECK() for two integers, and prints both values. */
#define CHECK_INT(actual, expected)                                              \
    do {                                                                         \
        const long long regression_a = (long long)(actual);                      \
        const long long regression_e = (long long)(expected);                    \
        if (regression_a != regression_e) {                                      \
            ++regression_failures;                                               \
            printf("%s:%d: %s is %lld, expected %lld\n",                         \
                   __FILE__, __LINE__, #actual, regression_a, regression_e);     \
            fflush(stdout);                                                      \
        }                                                                        \
    } while (0)

/* Stops the test if it can't go on, for example because its setup failed. */
#define REQUIRE(cond)                                                            \
    do {                                                                         \
        if (!(cond)) {                                                           \
            printf("%s:%d: requirement failed: %s\n", __FILE__, __LINE__, #cond);\
            fflush(stdout);                                                      \
            exit(1);                                                             \
        }                                                                        \
    } while (0)

/* Ends the test without a result, for example because a device or library is missing. */
#define SKIP(reason)                                                             \
    do {                                                                         \
        printf("skipped: %s\n", reason);                                         \
        fflush(stdout);                                                          \
        exit(REGRESSION_SKIPPED);                                                \
    } while (0)

/* Runs the cases named on the command line, or all of them. CTest runs one case per process. */
static int RunRegressionCases(int argc, char *argv[], const RegressionCase *cases)
{
    int i;
    int ran = 0;

    for (; cases->name; ++cases) {
        bool selected = (argc < 2);
        for (i = 1; i < argc; ++i) {
            if (strcmp(argv[i], cases->name) == 0) {
                selected = true;
            }
        }
        if (selected) {
            const int before = regression_failures;
            printf("%s: running\n", cases->name);
            fflush(stdout);
            cases->run();
            printf("%s: %s\n", cases->name, (regression_failures == before) ? "passed" : "FAILED");
            fflush(stdout);
            ++ran;
        }
    }
    if (!ran) {
        printf("no such test case\n");
        return 2;
    }
    return regression_failures ? 1 : 0;
}

#endif /* regression_h_ */
