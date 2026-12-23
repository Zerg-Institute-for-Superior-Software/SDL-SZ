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

#define TWO_POW_31 2147483648.0
#define TWO_POW_32 4294967296.0
#define TWO_POW_40 1099511627776.0
#define TWO_POW_52 4503599627370496.0

/* The result overflows or underflows, and has the sign of the base if the exponent is odd */
static void pow_huge_exponent(void)
{
    CHECK_POW(-2.0, 1025.0, -INFINITY);
    CHECK_POW(-2.0, -1077.0, -0.0);
    CHECK_POW(-2.0, TWO_POW_31 + 1.0, -INFINITY);

    CHECK_POW(2.0, TWO_POW_32 + 1.0, INFINITY);
    CHECK_POW(2.0, -(TWO_POW_32 + 1.0), 0.0);
    CHECK_POW(0.5, TWO_POW_32 + 1.0, 0.0);
    CHECK_POW(0.5, -(TWO_POW_32 + 1.0), INFINITY);

    CHECK_POW(-2.0, TWO_POW_32 + 1.0, -INFINITY);
    CHECK_POW(-2.0, -(TWO_POW_32 + 1.0), -0.0);
    CHECK_POW(-0.5, TWO_POW_32 + 1.0, -0.0);
    CHECK_POW(-0.5, -(TWO_POW_32 + 1.0), -INFINITY);

    CHECK_POW(-2.0, TWO_POW_32, INFINITY);
    CHECK_POW(-2.0, -TWO_POW_32, 0.0);
    CHECK_POW(-0.5, TWO_POW_32, 0.0);
    CHECK_POW(-0.5, -TWO_POW_32, INFINITY);

    CHECK_POW(-2.0, TWO_POW_32 + 0.5, NAN);

    /* All numbers of this size are even */
    CHECK_POW(-2.0, 1e30, INFINITY);
    CHECK_POW(-0.5, 1e30, 0.0);
}

/* The result is neither infinite nor zero. The expected values were calculated with 120 digits. */
static void pow_huge_exponent_base_near_one(void)
{
    const double above_one = 1.0 + 1.0 / TWO_POW_40;
    const double below_one = 1.0 - 1.0 / TWO_POW_40;
    const double just_above_one = 1.0 + 1.0 / TWO_POW_52;

    CHECK_POW(above_one, TWO_POW_40, 2.718281828457809);
    CHECK_POW(below_one, TWO_POW_40, 0.367879441171275);

    CHECK_POW(-above_one, TWO_POW_40, 2.718281828457809);
    CHECK_POW(-below_one, TWO_POW_40, 0.367879441171275);
    CHECK_POW(-above_one, TWO_POW_40 + 1.0, -2.7182818284602814);
    CHECK_POW(just_above_one, TWO_POW_52 + 1.0, 2.718281828459045);
    CHECK_POW(-just_above_one, TWO_POW_52 + 1.0, -2.718281828459045);
    CHECK_POW(-(1.0 + 1.0 / 16777216.0), TWO_POW_32 + 1.0, -1.51141622385801e+111);
    CHECK_POW(-(1.0 - 1.0 / 16777216.0), TWO_POW_32 + 1.0, -6.616210184477233e-112);
}

static void check_scalbn(int line, double x, int n, double expected)
{
    const double result = SDL_uclibc_scalbn(x, n);
    const bool ok = (result == expected && IsNegative(result) == IsNegative(expected));

    if (!ok) {
        printf("line %d: scalbn(%.17g, %d) is %.17g, expected %.17g\n", line, x, n, result, expected);
    }
    CHECK(ok);
}

#define CHECK_SCALBN(x, n, expected) check_scalbn(__LINE__, x, n, expected)

static void scalbn_huge_exponent(void)
{
    const double smallest = 4.9406564584124654e-324; /* 2 to the power of -1074 */

    CHECK_SCALBN(3.0, 4, 48.0);
    CHECK_SCALBN(-1.0, -1074, -smallest);
    CHECK_SCALBN(smallest, 1074, 1.0);
    CHECK_SCALBN(-smallest, 2097, -8.98846567431158e+307);
    CHECK_SCALBN(smallest, 2098, INFINITY);
    CHECK_SCALBN(smallest, -1, 0.0);
    CHECK_SCALBN(1.0, 0, 1.0);

    CHECK_SCALBN(1.0, SDL_MAX_SINT32, INFINITY);
    CHECK_SCALBN(-1.0, SDL_MAX_SINT32, -INFINITY);
    CHECK_SCALBN(smallest, SDL_MAX_SINT32, INFINITY);
    CHECK_SCALBN(1.0, SDL_MIN_SINT32, 0.0);
    CHECK_SCALBN(-1.0, SDL_MIN_SINT32, -0.0);
    CHECK_SCALBN(smallest, SDL_MIN_SINT32, 0.0);
    CHECK_SCALBN(-smallest, SDL_MIN_SINT32, -0.0);
    CHECK_SCALBN(0.0, SDL_MAX_SINT32, 0.0);
    CHECK_SCALBN(INFINITY, SDL_MIN_SINT32, INFINITY);
}

static const RegressionCase cases[] = {
    { "pow_result_below_one", pow_result_below_one },
    { "pow_huge_exponent", pow_huge_exponent },
    { "pow_huge_exponent_base_near_one", pow_huge_exponent_base_near_one },
    { "scalbn_huge_exponent", scalbn_huge_exponent },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
