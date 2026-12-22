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
static int num_stops;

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
    ++num_stops;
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

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int num_blocks;
static bool fail_effects;

static void *SDLCALL counting_malloc(size_t size)
{
    ++num_blocks;
    return original_malloc(size);
}

static void *SDLCALL counting_calloc(size_t nmemb, size_t size)
{
    if (fail_effects && size == sizeof(struct haptic_effect)) {
        return NULL;
    }
    ++num_blocks;
    return original_calloc(nmemb, size);
}

static void *SDLCALL counting_realloc(void *mem, size_t size)
{
    if (!mem) {
        ++num_blocks;
    }
    return original_realloc(mem, size);
}

static void SDLCALL counting_free(void *mem)
{
    if (mem) {
        --num_blocks;
    }
    original_free(mem);
}

static void test_close_frees_memory(void)
{
    SDL_Haptic *haptic;
    int blocks_before = 0;
    int i;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));
    REQUIRE(SDL_Init(SDL_INIT_HAPTIC));

    /* The first round is only for what SDL allocates once */
    for (i = 0; i < 4; ++i) {
        haptic = open_vibrator();
        REQUIRE(haptic != NULL);
        CHECK_INT(create_effect(haptic, 100), 0);
        SDL_CloseHaptic(haptic);
        if (i == 0) {
            blocks_before = num_blocks;
        }
    }
    CHECK_INT(num_blocks, blocks_before);

    SDL_Quit();
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
}

static void test_open_after_failure(void)
{
    SDL_Haptic *haptic;
    int blocks_before;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));
    REQUIRE(SDL_Init(SDL_INIT_HAPTIC));

    /* This is for what SDL allocates once */
    haptic = open_vibrator();
    REQUIRE(haptic != NULL);
    SDL_CloseHaptic(haptic);
    blocks_before = num_blocks;

    fail_effects = true;
    CHECK(open_vibrator() == NULL);
    fail_effects = false;
    CHECK_INT(num_blocks, blocks_before);

    haptic = open_vibrator();
    CHECK(haptic != NULL);
    SDL_CloseHaptic(haptic);

    SDL_Quit();
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
}

static void test_create_second_effect(void)
{
    SDL_Haptic *haptic;
    SDL_HapticEffectID effect;

    REQUIRE(SDL_Init(SDL_INIT_HAPTIC));
    haptic = open_vibrator();
    REQUIRE(haptic != NULL);
    CHECK_INT(SDL_GetMaxHapticEffects(haptic), 1);
    effect = create_effect(haptic, 1000);
    CHECK_INT(effect, 0);

    CHECK_INT(create_effect(haptic, 2000), -1);
    CHECK(SDL_RunHapticEffect(haptic, effect, 1));
    CHECK_INT(vibration_length, 1000);

    SDL_DestroyHapticEffect(haptic, effect);
    effect = create_effect(haptic, 2000);
    CHECK_INT(effect, 0);
    CHECK(SDL_RunHapticEffect(haptic, effect, 1));
    CHECK_INT(vibration_length, 2000);

    SDL_CloseHaptic(haptic);
    SDL_Quit();
}

static void test_destroy_running_effect(void)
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

    SDL_DestroyHapticEffect(haptic, effect);
    CHECK(!vibrating);
    CHECK(!SDL_RunHapticEffect(haptic, effect, 1));
    CHECK(!vibrating);

    effect = create_effect(haptic, 10000);
    REQUIRE(effect >= 0);
    CHECK(SDL_RunHapticEffect(haptic, effect, 1));
    CHECK(vibrating);

    SDL_CloseHaptic(haptic);
    CHECK(!vibrating);

    /* An effect that didn't run isn't stopped. The vibrator can be busy with something else that the app does. */
    num_stops = 0;
    haptic = open_vibrator();
    REQUIRE(haptic != NULL);
    CHECK_INT(create_effect(haptic, 10000), 0);
    SDL_CloseHaptic(haptic);
    CHECK_INT(num_stops, 0);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "close_frees_memory", test_close_frees_memory },
    { "create_second_effect", test_create_second_effect },
    { "destroy_running_effect", test_destroy_running_effect },
    { "open_after_failure", test_open_after_failure },
    { "stop_all_effects", test_stop_all_effects },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
