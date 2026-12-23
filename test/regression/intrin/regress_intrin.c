/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* What an application that is built with MinGW-w64 gets from SDL_intrin.h.
 * include/ has fakes for the headers that this compiler may not have. */

#include <SDL3/SDL_stdinc.h>

#include "regression.h"

#ifndef __MINGW64_VERSION_MAJOR
#define __MINGW64_VERSION_MAJOR 14
#endif
#undef SDL_DISABLE_SVE2
#undef __ARM_FEATURE_SVE
#undef __ARM_NEON

/* Any CPU but ARM64 */
#undef __aarch64__
#include <SDL3/SDL_intrin.h>
#ifdef SDL_SVE2_INTRINSICS
static const bool other_cpu_has_sve2 = true;
#else
static const bool other_cpu_has_sve2 = false;
#endif

/* ARM64 */
#undef SDL_intrin_h_
#undef SDL_SVE2_INTRINSICS
#undef __x86_64__
#undef __i386__
#undef _M_X64
#undef _M_IX86
#define __aarch64__ 1
#include <SDL3/SDL_intrin.h>
#ifdef SDL_SVE2_INTRINSICS
static const bool arm64_has_sve2 = true;
#else
static const bool arm64_has_sve2 = false;
#endif
#ifdef FAKE_ARM_SVE_H
static const bool arm64_includes_arm_sve = true;
#else
static const bool arm64_includes_arm_sve = false;
#endif

/* ARM64, in a file that is compiled with SVE enabled */
#undef SDL_intrin_h_
#undef SDL_SVE2_INTRINSICS
#define __ARM_FEATURE_SVE 1
#include <SDL3/SDL_intrin.h>
#ifdef SDL_SVE2_INTRINSICS
static const bool sve_target_has_sve2 = true;
#else
static const bool sve_target_has_sve2 = false;
#endif
#ifdef FAKE_ARM_SVE_H
static const bool sve_target_includes_arm_sve = true;
#else
static const bool sve_target_includes_arm_sve = false;
#endif

/* ARM64, but the application doesn't want it */
#undef SDL_intrin_h_
#undef SDL_SVE2_INTRINSICS
#define SDL_DISABLE_SVE2 1
#include <SDL3/SDL_intrin.h>
#ifdef SDL_SVE2_INTRINSICS
static const bool disabled_has_sve2 = true;
#else
static const bool disabled_has_sve2 = false;
#endif

static void mingw_sve2(void)
{
    CHECK_INT(other_cpu_has_sve2, false);

    CHECK_INT(arm64_has_sve2, true);
    CHECK_INT(arm64_includes_arm_sve, false);

    CHECK_INT(sve_target_has_sve2, true);
    CHECK_INT(sve_target_includes_arm_sve, true);

    CHECK_INT(disabled_has_sve2, false);
}

static const RegressionCase cases[] = {
    { "mingw_sve2", mingw_sve2 },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
