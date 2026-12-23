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

/* Numbers for which the functions calculate with negative integers, or with ones that need more
   than 31 bits. If they do this wrong, UBSan notices it even if the results are right. */

static void check_result(int line, double result, double expected)
{
    const bool ok = (SDL_fabs(result - expected) <= SDL_fabs(expected) * 1e-15 && IsNegative(result) == IsNegative(expected));

    if (!ok) {
        printf("line %d: the result is %.17g, expected %.17g\n", line, result, expected);
    }
    CHECK(ok);
}

#define CHECK_RESULT(result, expected) check_result(__LINE__, result, expected)

static double DoubleFromBits(Uint64 bits)
{
    double value;

    SDL_memcpy(&value, &bits, sizeof(value));
    return value;
}

/* The low half of its bits is 0x80000000 */
#define JUST_ABOVE_ONE (1.0 + 1.0 / 2097152.0)

static void exp_integers(void)
{
    CHECK_RESULT(SDL_uclibc_exp(1.0), 2.718281828459045);
    CHECK_RESULT(SDL_uclibc_exp(-1.0), 0.36787944117144233);
    CHECK_RESULT(SDL_uclibc_exp(-700.0), 9.85967654375977e-305);
    CHECK_RESULT(SDL_uclibc_exp(-740.0), DoubleFromBits(85)); /* 4.2e-322 */
}

static void sqrt_integers(void)
{
    CHECK_RESULT(SDL_uclibc_sqrt(2.25), 1.5);
    CHECK_RESULT(SDL_uclibc_sqrt(0.25), 0.5);
    CHECK_RESULT(SDL_uclibc_sqrt(DoubleFromBits(4)), 4.445517498970155e-162);
    CHECK_RESULT(SDL_uclibc_sqrt(DoubleFromBits(0x90000000)), 1.0925303805469053e-157);
}

static void trigonometry_integers(void)
{
    CHECK_RESULT(SDL_uclibc_sin(2000000.0), -0.65571431556347);
    CHECK_RESULT(SDL_uclibc_cos(2000000.0), 0.7550090968757464);
    CHECK_RESULT(SDL_uclibc_tan(-2000000.0), 0.8684853179608544);
}

static void atan2_integers(void)
{
    CHECK_RESULT(SDL_uclibc_atan2(1.0, 1.0), 0.7853981633974483);
    CHECK_RESULT(SDL_uclibc_atan2(0.5, -0.5), 2.356194490192345);
    CHECK_RESULT(SDL_uclibc_atan2(1.0, JUST_ABOVE_ONE), 0.785397924978926);
    CHECK_RESULT(SDL_uclibc_atan2(JUST_ABOVE_ONE, 1.0), 0.7853984018159705);
}

static void fmod_integers(void)
{
    CHECK_RESULT(SDL_uclibc_fmod(5.5, 2.0), 1.5);
    CHECK_RESULT(SDL_uclibc_fmod(5.5, JUST_ABOVE_ONE), 0.5 - 5.0 / 2097152.0);
    CHECK_RESULT(SDL_uclibc_fmod(DoubleFromBits(5), DoubleFromBits(3)), DoubleFromBits(2));
    CHECK_RESULT(SDL_uclibc_fmod(-DoubleFromBits(5), DoubleFromBits(3)), -DoubleFromBits(2));
    CHECK_RESULT(SDL_uclibc_fmod(DoubleFromBits(SDL_UINT64_C(0x180000000)), DoubleFromBits(SDL_UINT64_C(0x100000000))), DoubleFromBits(0x80000000));
}

static void floor_integers(void)
{
    CHECK_RESULT(SDL_uclibc_floor(2097152.5), 2097152.0);
    CHECK_RESULT(SDL_uclibc_floor(-2097152.5), -2097153.0);
    CHECK_RESULT(SDL_uclibc_floor(-(8589938688.0 - 1.0 / 524288.0)), -8589938688.0); /* low half 0x7FFFFFFF */
    CHECK_RESULT(SDL_uclibc_floor(-(8589942784.0 - 1.0 / 524288.0)), -8589942784.0); /* low half 0xFFFFFFFF */
}

static void isinf_isnan_integers(void)
{
    const double not_a_number = DoubleFromBits(SDL_UINT64_C(0x7FF0000080000000));

    CHECK_INT(SDL_uclibc_isnan(JUST_ABOVE_ONE), 0);
    CHECK_INT(SDL_uclibc_isnan(INFINITY), 0);
    CHECK(SDL_uclibc_isnan(not_a_number) != 0);

    CHECK_INT(SDL_uclibc_isinf(JUST_ABOVE_ONE), 0);
    CHECK_INT(SDL_uclibc_isinf(not_a_number), 0);
    CHECK(SDL_uclibc_isinf(INFINITY) != 0);
    CHECK(SDL_uclibc_isinf(-INFINITY) != 0);
}

static const RegressionCase cases[] = {
    { "pow_result_below_one", pow_result_below_one },
    { "pow_huge_exponent", pow_huge_exponent },
    { "pow_huge_exponent_base_near_one", pow_huge_exponent_base_near_one },
    { "scalbn_huge_exponent", scalbn_huge_exponent },
    { "exp_integers", exp_integers },
    { "sqrt_integers", sqrt_integers },
    { "trigonometry_integers", trigonometry_integers },
    { "atan2_integers", atan2_integers },
    { "fmod_integers", fmod_integers },
    { "floor_integers", floor_integers },
    { "isinf_isnan_integers", isinf_isnan_integers },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
