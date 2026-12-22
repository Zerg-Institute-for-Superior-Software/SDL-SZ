/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Android haptic driver, with a fake vibrator. It takes the place of the driver of the host. */

#include "SDL_internal.h"

#undef SDL_HAPTIC_LINUX
#undef SDL_HAPTIC_DUMMY
#define SDL_HAPTIC_ANDROID 1
#define SDL_VIDEO_DISABLED 1

#include "../../../src/haptic/android/SDL_syshaptic.c"

#include "../regression.h"

#define VIBRATOR_ID 999999

static bool vibrating;
static int vibration_length;

void Android_JNI_DetectHapticDevices(void)
{
    if (SDL_SYS_NumHaptics() == 0) {
        Android_AddHaptic(VIBRATOR_ID, "VIBRATOR_SERVICE");
    }
}

void Android_JNI_HapticRun(int device_id, float intensity, int length)
{
    CHECK_INT(device_id, VIBRATOR_ID);
    vibrating = true;
    vibration_length = length;
}

void Android_JNI_HapticStop(int device_id)
{
    CHECK_INT(device_id, VIBRATOR_ID);
    vibrating = false;
}

static SDL_Haptic *open_vibrator(void)
{
    SDL_HapticID *haptics;
    SDL_Haptic *haptic;
    int count = 0;

    haptics = SDL_GetHaptics(&count);
    REQUIRE(haptics != NULL && count == 1);
    haptic = SDL_OpenHaptic(haptics[0]);
    SDL_free(haptics);
    return haptic;
}

static SDL_HapticEffectID create_effect(SDL_Haptic *haptic, Uint32 length)
{
    SDL_HapticEffect effect;

    SDL_zero(effect);
    effect.type = SDL_HAPTIC_LEFTRIGHT;
    effect.leftright.length = length;
    effect.leftright.large_magnitude = 0x4000;
    return SDL_CreateHapticEffect(haptic, &effect);
}

static void test_stop_all_effects(void)
{
    SDL_Haptic *haptic;
    SDL_HapticEffectID effect;

    REQUIRE(SDL_Init(SDL_INIT_HAPTIC));
    haptic = open_vibrator();
    REQUIRE(haptic != NULL);
    effect = create_effect(haptic, 10000);
    REQUIRE(effect >= 0);

    CHECK(SDL_RunHapticEffect(haptic, effect, 1));
    CHECK(vibrating);
    CHECK_INT(vibration_length, 10000);
    CHECK(SDL_StopHapticEffect(haptic, effect));
    CHECK(!vibrating);

    CHECK(SDL_RunHapticEffect(haptic, effect, 1));
    CHECK(vibrating);
    CHECK(SDL_StopHapticEffects(haptic));
    CHECK(!vibrating);

    SDL_CloseHaptic(haptic);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "stop_all_effects", test_stop_all_effects },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
