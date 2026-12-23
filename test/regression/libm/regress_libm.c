/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL's own math functions. The library only uses them on systems without a C library,
   so the tests of SDL_pow() and others in testautomation usually don't reach them. */

#include "SDL_internal.h"
#include "libm/math_libm.h"

#include "regression.h"

#include <math.h>

static bool IsNegative(double value)
{
    return SDL_copysign(1.0, value) < 0.0;
}

static void check_pow(int line, double x, double y, double expected)
{
    const double result = SDL_uclibc_pow(x, y);
    bool ok;

    if (SDL_isnan(expected)) {
        ok = (SDL_isnan(result) != 0);
    } else if (SDL_isinf(expected) || expected == 0.0) {
        ok = (result == expected && IsNegative(result) == IsNegative(expected));
    } else {
        ok = (SDL_fabs(result - expected) <= SDL_fabs(expected) * 1e-12);
    }
    if (!ok) {
        printf("line %d: pow(%.17g, %.17g) is %.17g, expected %.17g\n", line, x, y, result, expected);
    }
    CHECK(ok);
}

#define CHECK_POW(x, y, expected) check_pow(__LINE__, x, y, expected)

static void pow_result_below_one(void)
{
    CHECK_POW(2.0, 10.0, 1024.0);
    CHECK_POW(2.0, -10.0, 0.0009765625);
    CHECK_POW(0.5, 3.0, 0.125);
    CHECK_POW(-2.0, -3.0, -0.125);
    CHECK_POW(10.0, -3.0, 0.001);
}

static const RegressionCase cases[] = {
    { "pow_result_below_one", pow_result_below_one },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
