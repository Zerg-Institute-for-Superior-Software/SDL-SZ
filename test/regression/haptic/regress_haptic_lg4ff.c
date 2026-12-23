/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The force feedback driver for Logitech wheels with a fake wheel, see fakehid.h */
#include "SDL_internal.h"

/* Without the haptic devices of the machine */
#ifndef SDL_HAPTIC_DUMMY
#define SDL_HAPTIC_DUMMY 1
#endif
#include "haptic/dummy/SDL_syshaptic.c"

/* The driver is included to give it a clock that only the test moves */
static SDL_AtomicU32 fake_ticks;
static SDL_ThreadID main_thread;
static SDL_AtomicInt num_timer_runs;

static Uint64 GetFakeTicks(void)
{
    if (SDL_GetCurrentThreadID() != main_thread) {
        SDL_AddAtomicInt(&num_timer_runs, 1);
    }
    return SDL_GetAtomicU32(&fake_ticks);
}

#undef SDL_GetTicks
#define SDL_GetTicks GetFakeTicks
#include "haptic/hidapi/SDL_hidapihaptic_lg4ff.c"

#include "checkedmemory.h"
#include "fakehid.h"
#include "objecttable.h"
#include "regression.h"
#include "../../testautomation_memory.h"

static SDL_Joystick *joystick;
static SDL_Haptic *haptic;
static Uint32 effect_start;

/* What the wheel does */
static int wheel_force = 0x80;
static bool wheel_spring;

static SDL_Joystick *OpenJoystickWithPath(const char *wanted_path)
{
    SDL_JoystickID *joysticks;
    SDL_Joystick *result = NULL;
    int i, count = 0;

    joysticks = SDL_GetJoysticks(&count);
    for (i = 0; i < count; ++i) {
        const char *path = SDL_GetJoystickPathForID(joysticks[i]);
        if (path && SDL_strcmp(path, wanted_path) == 0) {
            result = SDL_OpenJoystick(joysticks[i]);
        }
    }
    SDL_free(joysticks);
    REQUIRE(result != NULL);
    return result;
}

static void OpenWheel(void)
{
    main_thread = SDL_GetCurrentThreadID();
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_LG4FF, "1");
    FakeHid_Plug(USB_VENDOR_ID_LOGITECH, USB_DEVICE_ID_LOGITECH_G29_WHEEL, 3, 0, 0);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC));

    joystick = OpenJoystickWithPath(FAKEHID_PATH);
    haptic = SDL_OpenHapticFromJoystick(joystick);
    REQUIRE(haptic != NULL);
}

static void CloseWheel(void)
{
    SDL_CloseHaptic(haptic);
    SDL_CloseJoystick(joystick);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
}

/* Waits until the driver's thread has played the effects as they are now */
static void WaitForTimer(void)
{
    const int runs = SDL_GetAtomicInt(&num_timer_runs);

    /* The next run may be the first one that sees everything, and it's complete when another one starts */
    while (SDL_GetAtomicInt(&num_timer_runs) - runs < 2) {
        SDL_DelayNS(100000);
    }
}

static void ReadWheelCommands(void)
{
    FakeHidWrite write;

    while (FakeHid_NextWrite(&write)) {
        const int slot = write.data[0] >> 4;
        const int op = write.data[0] & 0xf;

        if (slot == 1 && (op == 0x1 || op == 0xc) && write.data[1] == 0x00) {
            wheel_force = write.data[2];
        } else if (slot == 2) {
            wheel_spring = (op != 0x3);
        }
    }
}

/* The force of the wheel at this time after the start of the effect: 0x80 is none, 0x00 and 0xff are full force */
static int GetForceAt(Uint32 ms)
{
    SDL_SetAtomicU32(&fake_ticks, effect_start + ms);
    WaitForTimer();
    ReadWheelCommands();
    return wheel_force;
}

/* Compares the force with a level from -32768 to 32767, leaving room for rounding */
#define CHECK_FORCE_AT(ms, level)                                                            \
    do {                                                                                     \
        const int regression_f = GetForceAt(ms);                                             \
        const int regression_w = ((level) + 0x8000) / 256;                                   \
        if (SDL_abs(regression_f - regression_w) > 1) {                                      \
            ++regression_failures;                                                           \
            printf("%s:%d: force after %d ms is 0x%02x, expected 0x%02x\n",                  \
                   __FILE__, __LINE__, (int)(ms), regression_f, regression_w);               \
            fflush(stdout);                                                                  \
        }                                                                                    \
    } while (0)

static SDL_HapticEffectID StartEffect(const SDL_HapticEffect *effect, Uint32 iterations)
{
    const SDL_HapticEffectID id = SDL_CreateHapticEffect(haptic, effect);
    REQUIRE(id >= 0);

    /* Not where the last effect ended */
    effect_start += 1000000;
    SDL_SetAtomicU32(&fake_ticks, effect_start);
    REQUIRE(SDL_RunHapticEffect(haptic, id, iterations));
    return id;
}

static void StopEffect(SDL_HapticEffectID id)
{
    SDL_DestroyHapticEffect(haptic, id);
    WaitForTimer();
    ReadWheelCommands();
    CHECK_INT(wheel_force, 0x80);
}

static void InitConstant(SDL_HapticEffect *effect, Sint16 level, Uint32 length)
{
    SDL_zerop(effect);
    effect->constant.type = SDL_HAPTIC_CONSTANT;
    effect->constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
    effect->constant.level = level;
    effect->constant.length = length;
}

/* The effect starts with half a period of its positive peak if it's a square wave */
static void InitPeriodic(SDL_HapticEffect *effect, SDL_HapticEffectType type, Sint16 magnitude, Uint16 period)
{
    SDL_zerop(effect);
    effect->periodic.type = type;
    effect->periodic.direction.type = SDL_HAPTIC_STEERING_AXIS;
    effect->periodic.magnitude = magnitude;
    effect->periodic.period = period;
    effect->periodic.length = 2000;
}

static void InitRamp(SDL_HapticEffect *effect, Sint16 start, Sint16 end, Uint32 length)
{
    SDL_zerop(effect);
    effect->ramp.type = SDL_HAPTIC_RAMP;
    effect->ramp.direction.type = SDL_HAPTIC_STEERING_AXIS;
    effect->ramp.start = start;
    effect->ramp.end = end;
    effect->ramp.length = length;
}

static void InitSpring(SDL_HapticEffect *effect)
{
    SDL_zerop(effect);
    effect->condition.type = SDL_HAPTIC_SPRING;
    effect->condition.direction.type = SDL_HAPTIC_STEERING_AXIS;
    effect->condition.length = SDL_HAPTIC_INFINITY;
    effect->condition.right_sat[0] = effect->condition.left_sat[0] = 0xFFFF;
    effect->condition.right_coeff[0] = effect->condition.left_coeff[0] = 0x4000;
}

static SDL_Semaphore *returned;

static int SDLCALL CallFunctionThread(void *userdata)
{
    void (*function)(void) = *(void (**)(void))userdata;

    function();
    SDL_SignalSemaphore(returned);
    return 0;
}

/* Calls a function that hangs if something is wrong */
static bool FunctionReturns(void (*function)(void))
{
    SDL_Thread *thread;

    returned = SDL_CreateSemaphore(0);
    REQUIRE(returned != NULL);
    thread = SDL_CreateThread(CallFunctionThread, "CallFunction", (void *)&function);
    REQUIRE(thread != NULL);
    if (!SDL_WaitSemaphoreTimeout(returned, 10000)) {
        return false;
    }
    SDL_WaitThread(thread, NULL);
    SDL_DestroySemaphore(returned);
    return true;
}

static void CloseHapticOnly(void)
{
    SDL_CloseHaptic(haptic);
}

static void QuitHaptic(void)
{
    SDL_QuitSubSystem(SDL_INIT_HAPTIC);
}

static void close_while_playing(void)
{
    SDL_HapticEffect effect;
    int i;

    for (i = 0; i < 2; ++i) {
        OpenWheel();
        InitSpring(&effect);
        StartEffect(&effect, 1);
        InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
        StartEffect(&effect, 1);
        CHECK_FORCE_AT(10, 0x4000);
        CHECK(wheel_spring);

        REQUIRE(FunctionReturns(i == 0 ? CloseHapticOnly : QuitHaptic));

        /* The wheel would keep its last force forever */
        ReadWheelCommands();
        CHECK_INT(wheel_force, 0x80);
        CHECK(!wheel_spring);

        SDL_CloseJoystick(joystick);
        SDL_QuitSubSystem(i == 0 ? (SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC) : SDL_INIT_JOYSTICK);
    }
}

static SDL_HapticEffectID constant_id;
static SDL_HapticEffectID spring_id;

static void UseHapticWithLockedJoysticks(void)
{
    SDL_HapticEffect effect;

    SDL_LockJoysticks();
    InitConstant(&effect, 0x2000, SDL_HAPTIC_INFINITY);
    CHECK(SDL_UpdateHapticEffect(haptic, constant_id, &effect));
    WaitForTimer();
    CHECK(SDL_RunHapticEffect(haptic, spring_id, 1));
    WaitForTimer();
    CHECK(SDL_GetHapticEffectStatus(haptic, constant_id));
    SDL_UnlockJoysticks();
}

static void use_with_locked_joysticks(void)
{
    SDL_HapticEffect effect;
    FakeHidWrite write;
    int first_spring_command = 0;

    OpenWheel();
    InitSpring(&effect);
    spring_id = SDL_CreateHapticEffect(haptic, &effect);
    REQUIRE(spring_id >= 0);
    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    constant_id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x4000);

    REQUIRE(FunctionReturns(UseHapticWithLockedJoysticks));

    /* Everything arrives later, and the spring is played before it's changed */
    WaitForTimer();
    while (FakeHid_NextWrite(&write)) {
        if (write.data[0] == 0x1c) {
            wheel_force = write.data[2];
        } else if ((write.data[0] >> 4) == 2 && !first_spring_command) {
            first_spring_command = write.data[0];
        }
    }
    CHECK_INT(wheel_force, 0xa0);
    CHECK_INT(first_spring_command, 0x21);
    StopEffect(constant_id);
    CloseWheel();
}

static void CheckDirection(SDL_HapticDirectionType type, Sint32 x, Sint32 y, int percent)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;

    InitConstant(&effect, 0x1000, 1000);
    effect.constant.direction.type = type;
    effect.constant.direction.dir[0] = x;
    effect.constant.direction.dir[1] = y;
    id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x1000 * percent / 100);

    /* The direction is evaluated again if the effect changes */
    effect.constant.level = 0x4000;
    CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
    CHECK_FORCE_AT(20, 0x4000 * percent / 100);
    StopEffect(id);
}

static void direction_without_steering(void)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;

    OpenWheel();

    /* A wheel can't be pushed to the north or south, it gets the level of the effect then */
    CheckDirection(SDL_HAPTIC_POLAR, 0, 0, 100);
    CheckDirection(SDL_HAPTIC_POLAR, 18000, 0, 100);
    CheckDirection(SDL_HAPTIC_CARTESIAN, 0, -1, 100);
    CheckDirection(SDL_HAPTIC_CARTESIAN, 0, 1, 100);
    CheckDirection(SDL_HAPTIC_SPHERICAL, 9000, 0, 100);
    CheckDirection(SDL_HAPTIC_SPHERICAL, 27000, 0, 100);

    /* The others are the part of the force that turns the wheel */
    CheckDirection(SDL_HAPTIC_STEERING_AXIS, 0, 0, 100);
    CheckDirection(SDL_HAPTIC_POLAR, 9000, 0, 100);
    CheckDirection(SDL_HAPTIC_POLAR, 27000, 0, -100);
    CheckDirection(SDL_HAPTIC_POLAR, 3000, 0, 50);
    CheckDirection(SDL_HAPTIC_POLAR, 21000, 0, -50);

    InitPeriodic(&effect, SDL_HAPTIC_SQUARE, 0x1000, 1000);
    effect.periodic.direction.type = SDL_HAPTIC_POLAR;
    id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(250, 0x1000);
    CHECK_FORCE_AT(750, -0x1000);
    StopEffect(id);

    CloseWheel();
}

/* Goes from attack_level to the level in one second, as a constant effect and as the peak of a wave */
static void CheckAttack(int level, int attack_level)
{
    const int first_level = (level < 0) ? -attack_level : attack_level;
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    int i;

    for (i = 0; i < 2; ++i) {
        if (i == 0) {
            InitConstant(&effect, (Sint16)level, 2000);
            effect.constant.attack_level = (Uint16)attack_level;
            effect.constant.attack_length = 1000;
        } else {
            InitPeriodic(&effect, SDL_HAPTIC_SQUARE, (Sint16)level, 10000);
            effect.periodic.attack_level = (Uint16)attack_level;
            effect.periodic.attack_length = 1000;
        }
        id = StartEffect(&effect, 1);
        CHECK_FORCE_AT(0, first_level);
        CHECK_FORCE_AT(250, (first_level * 3 + level) / 4);
        CHECK_FORCE_AT(500, (first_level + level) / 2);
        CHECK_FORCE_AT(999, level);
        CHECK_FORCE_AT(1500, level);
        StopEffect(id);
    }
}

static void attack_envelope(void)
{
    OpenWheel();
    CheckAttack(0x4000, 0);
    CheckAttack(-0x4000, 0);
    CheckAttack(0x1000, 0x7000);
    CheckAttack(-0x1000, 0x7000);
    CheckAttack(0x7fff, 0x7fff);
    CheckAttack(-0x7fff, 0x1000);
    CloseWheel();
}

static void fade_envelope(void)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    int i;

    OpenWheel();
    for (i = 0; i < 2; ++i) {
        /* The structures begin with the same members, so constant.length is the length of both */
        if (i == 0) {
            InitConstant(&effect, 0x4000, 0);
            effect.constant.fade_length = 1000;
            effect.constant.fade_level = 0x1000;
        } else {
            InitPeriodic(&effect, SDL_HAPTIC_SQUARE, 0x4000, 32000);
            effect.periodic.fade_length = 1000;
            effect.periodic.fade_level = 0x1000;
        }

        /* The last second is the fade */
        effect.constant.length = 3000;
        id = StartEffect(&effect, 1);
        CHECK_FORCE_AT(1, 0x4000);
        CHECK_FORCE_AT(1999, 0x4000);
        CHECK_FORCE_AT(2500, 0x2800);
        CHECK_FORCE_AT(2999, 0x1000);
        StopEffect(id);

        /* An effect that never ends doesn't fade */
        effect.constant.length = SDL_HAPTIC_INFINITY;
        id = StartEffect(&effect, 1);
        CHECK_FORCE_AT(1, 0x4000);
        CHECK_FORCE_AT(500, 0x4000);
        CHECK_FORCE_AT(1000, 0x4000);
        CHECK_FORCE_AT(5000, 0x4000);
        CHECK_FORCE_AT(320000, 0x4000);
        StopEffect(id);

        /* This one takes a month */
        effect.constant.length = 2592000000u;
        id = StartEffect(&effect, 1);
        CHECK_FORCE_AT(1, 0x4000);
        CHECK_FORCE_AT(5000, 0x4000);
        StopEffect(id);
    }
    CloseWheel();
}

static void CheckRamp(int start, int end, Uint32 length)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    int i;

    InitRamp(&effect, (Sint16)start, (Sint16)end, length);
    id = StartEffect(&effect, 1);
    for (i = 0; i < 10; ++i) {
        CHECK_FORCE_AT(length / 10 * i, start + (end - start) * i / 10);
    }
    CHECK_FORCE_AT(length - 1, end - (end - start) / (int)length);
    StopEffect(id);
}

static void ramp(void)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;

    OpenWheel();
    CheckRamp(0, 0x6000, 2000);
    CheckRamp(0x6000, 0, 2000);
    CheckRamp(0, -0x6000, 2000);
    CheckRamp(-0x7000, 0x7000, 2000);
    CheckRamp(0x7fff, -0x8000, 2000);
    CheckRamp(-0x8000, 0x7fff, 10);
    CheckRamp(0x4000, -0x4000, 600000);

    /* The middle stays where it is if attack and fade have the same length */
    InitRamp(&effect, 0x6000, -0x2000, 3000);
    effect.ramp.attack_length = effect.ramp.fade_length = 1000;
    effect.ramp.attack_level = effect.ramp.fade_level = 0x1000;
    id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(1500, 0x2000);
    StopEffect(id);

    CloseWheel();
}

/* The ramp stays at one level, only the envelope changes it */
static void CheckRampEnvelope(int level, int envelope_level)
{
    const int outer_level = (level < 0) ? -envelope_level : envelope_level;
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;

    InitRamp(&effect, (Sint16)level, (Sint16)level, 4000);
    effect.ramp.attack_length = effect.ramp.fade_length = 1000;
    effect.ramp.attack_level = effect.ramp.fade_level = (Uint16)envelope_level;
    id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(0, outer_level);
    CHECK_FORCE_AT(250, (outer_level * 3 + level) / 4);
    CHECK_FORCE_AT(500, (outer_level + level) / 2);
    CHECK_FORCE_AT(999, level);
    CHECK_FORCE_AT(2000, level);
    CHECK_FORCE_AT(3001, level);
    CHECK_FORCE_AT(3500, (outer_level + level) / 2);
    CHECK_FORCE_AT(3750, (outer_level * 3 + level) / 4);
    CHECK_FORCE_AT(3999, outer_level);
    StopEffect(id);

    /* The effect is so short that it has only half of the fade */
    effect.ramp.attack_length = 0;
    effect.ramp.length = 500;
    id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(0, (outer_level + level) / 2);
    CHECK_FORCE_AT(250, (outer_level * 3 + level) / 4);
    CHECK_FORCE_AT(499, outer_level);
    StopEffect(id);
}

static void ramp_envelope(void)
{
    OpenWheel();
    CheckRampEnvelope(0x4000, 0);
    CheckRampEnvelope(-0x4000, 0);
    CheckRampEnvelope(0x1000, 0x7000);
    CheckRampEnvelope(-0x1000, 0x7000);
    CloseWheel();
}

static const SDL_HapticEffectType waves[] = {
    SDL_HAPTIC_SINE, SDL_HAPTIC_SQUARE, SDL_HAPTIC_TRIANGLE, SDL_HAPTIC_SAWTOOTHUP, SDL_HAPTIC_SAWTOOTHDOWN
};

/* Measures a wave with a period of a second at 8 times that aren't close to a jump */
static void GetWave(SDL_HapticEffectType type, Sint16 magnitude, Uint16 phase, int wave[8])
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    int i;

    InitPeriodic(&effect, type, magnitude, 1000);
    effect.periodic.phase = phase;
    id = StartEffect(&effect, 1);
    for (i = 0; i < 8; ++i) {
        wave[i] = GetForceAt(50 + i * 125);
    }
    StopEffect(id);
}

static void phase_shift(void)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    int wave[8], shifted_wave[8];
    int i, j, eighths;

    OpenWheel();

    /* 9000 displaces a wave by 25% of its period */
    for (i = 0; i < SDL_arraysize(waves); ++i) {
        GetWave(waves[i], 0x4000, 0, wave);
        for (eighths = 1; eighths <= 8; eighths *= 2) {
            GetWave(waves[i], 0x4000, (Uint16)(eighths * 4500), shifted_wave);
            for (j = 0; j < 8; ++j) {
                CHECK_INT(shifted_wave[j], wave[(j + eighths) % 8]);
            }
        }
    }

    InitPeriodic(&effect, SDL_HAPTIC_SINE, 0x4000, 800);
    effect.periodic.phase = 9000;
    id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(0, 0x4000);
    CHECK_FORCE_AT(200, 0);
    CHECK_FORCE_AT(400, -0x4000);
    CHECK_FORCE_AT(600, 0);

    /* The wave goes on where it is if the effect changes */
    effect.periodic.magnitude = 0x2000;
    CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
    CHECK_FORCE_AT(800, 0x2000);
    CHECK_FORCE_AT(1000, 0);
    CHECK_FORCE_AT(1200, -0x2000);
    StopEffect(id);

    CloseWheel();
}

static void negative_magnitude(void)
{
    int wave[8], negative_wave[8];
    int i, j;

    OpenWheel();

    /* It's equivalent to a shift of the wave by half of its period */
    for (i = 0; i < SDL_arraysize(waves); ++i) {
        GetWave(waves[i], 0x4000, 0, wave);
        GetWave(waves[i], -0x4000, 0, negative_wave);
        for (j = 0; j < 8; ++j) {
            CHECK(wave[j] >= 0x40 && wave[j] <= 0xc0);
            CHECK_INT(negative_wave[j], wave[(j + 4) % 8]);
        }
        GetWave(waves[i], -0x4000, 18000, negative_wave);
        for (j = 0; j < 8; ++j) {
            CHECK_INT(negative_wave[j], wave[j]);
        }
    }

    CloseWheel();
}

static void infinite_iterations(void)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    int i;

    OpenWheel();
    InitConstant(&effect, 0x4000, 500);

    id = StartEffect(&effect, 2);
    CHECK_FORCE_AT(499, 0x4000);
    CHECK_FORCE_AT(999, 0x4000);
    CHECK(SDL_GetHapticEffectStatus(haptic, id));
    CHECK_FORCE_AT(1000, 0);
    CHECK(!SDL_GetHapticEffectStatus(haptic, id));
    StopEffect(id);

    id = StartEffect(&effect, SDL_HAPTIC_INFINITY);
    for (i = 0; i < 10; ++i) {
        CHECK_FORCE_AT(i * 500 + 250, 0x4000);
        CHECK(SDL_GetHapticEffectStatus(haptic, id));
    }
    CHECK(SDL_StopHapticEffect(haptic, id));
    CHECK_FORCE_AT(5250, 0);
    CHECK(!SDL_GetHapticEffectStatus(haptic, id));
    StopEffect(id);

    /* An effect that plays already */
    id = StartEffect(&effect, 1);
    CHECK_FORCE_AT(250, 0x4000);
    CHECK(SDL_RunHapticEffect(haptic, id, SDL_HAPTIC_INFINITY));
    CHECK_FORCE_AT(500, 0x4000);
    CHECK_FORCE_AT(1000, 0x4000);
    StopEffect(id);

    CloseWheel();
}

static void spherical_direction(void)
{
    OpenWheel();
    CheckDirection(SDL_HAPTIC_SPHERICAL, 0, 0, 100);
    CheckDirection(SDL_HAPTIC_SPHERICAL, 18000, 0, -100);
    CheckDirection(SDL_HAPTIC_SPHERICAL, -18000, 0, -100);
    CheckDirection(SDL_HAPTIC_SPHERICAL, -12000, 0, -50);
    CheckDirection(SDL_HAPTIC_SPHERICAL, -6000, 0, 50);
    CheckDirection(SDL_HAPTIC_SPHERICAL, -36000, 0, 100);
    CheckDirection(SDL_HAPTIC_SPHERICAL, -3618000, 0, -100);
    CloseWheel();
}

static int SDLCALL SetAutocenterThread(void *userdata)
{
    CHECK(SDL_SetHapticAutocenter(haptic, 50));
    return 0;
}

static void UseHapticDuringSetAutocenter(void)
{
    SDL_Thread *thread;

    SDL_LockJoysticks();
    thread = SDL_CreateThread(SetAutocenterThread, "SetAutocenter", NULL);
    REQUIRE(thread != NULL);
    SDL_Delay(50);
    CHECK(SDL_RunHapticEffect(haptic, constant_id, 1));
    SDL_UnlockJoysticks();
    SDL_WaitThread(thread, NULL);
}

static void set_autocenter_with_locked_joysticks(void)
{
    SDL_HapticEffect effect;
    FakeHidWrite write;
    bool autocenter = false;

    OpenWheel();
    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    constant_id = SDL_CreateHapticEffect(haptic, &effect);
    REQUIRE(constant_id >= 0);
    ReadWheelCommands();

    REQUIRE(FunctionReturns(UseHapticDuringSetAutocenter));

    WaitForTimer();
    while (FakeHid_NextWrite(&write)) {
        if (write.data[0] == 0x1c) {
            wheel_force = write.data[2];
        } else if (write.data[0] == 0x14) {
            autocenter = true;
        }
    }
    CHECK_INT(wheel_force, 0xc0);
    CHECK(autocenter);
    StopEffect(constant_id);
    CloseWheel();
}

static void quit_while_playing(void)
{
    SDL_HapticEffect effect;

    OpenWheel();
    InitSpring(&effect);
    StartEffect(&effect, 1);
    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x4000);
    CHECK(wheel_spring);

    /* This closes everything at once */
    SDL_Quit();
    ReadWheelCommands();
    CHECK_INT(wheel_force, 0x80);
    CHECK(!wheel_spring);

    /* The same for some subsystems */
    OpenWheel();
    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x4000);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    ReadWheelCommands();
    CHECK_INT(wheel_force, 0x80);
}

static void leftover_effects(void)
{
    SDL_HapticEffect effect;
    FakeHidWrite write;
    int stopped_slots = 0;

    /* Another program has crashed while the wheel had a force */
    OpenWheel();
    WaitForTimer();
    while (FakeHid_NextWrite(&write)) {
        const int slot = write.data[0] >> 4;
        const int op = write.data[0] & 0xf;

        if (op == 0x3 || (slot == 1 && op == 0x1 && write.data[2] == 0x80)) {
            stopped_slots |= slot;
        }
    }
    CHECK_INT(stopped_slots, 0xf);

    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x4000);
    CloseWheel();
}

static void update_after_start(void)
{
    SDL_HapticEffect effect;
    SDL_HapticEffectID id;
    lg4ff_device *device;
    int i;

    OpenWheel();
    device = (lg4ff_device *)((SDL_HIDAPI_HapticDevice *)haptic->hwdata)->ctx;

    /* The wave begins at its peak */
    InitPeriodic(&effect, SDL_HAPTIC_SINE, 0x4000, 800);
    effect.periodic.phase = 9000;
    id = SDL_CreateHapticEffect(haptic, &effect);
    REQUIRE(id >= 0);

    for (i = 0; i < 2; ++i) {
        effect_start += 1000000;
        SDL_SetAtomicU32(&fake_ticks, effect_start);

        /* Without a run of the timer in between */
        SDL_LockMutex(device->mutex);
        effect.periodic.magnitude = 0x4000;
        CHECK(SDL_RunHapticEffect(haptic, id, 1));
        CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
        SDL_UnlockMutex(device->mutex);
        CHECK_FORCE_AT(0, 0x4000);
        CHECK_FORCE_AT(200, 0);

        /* It goes on here if it's updated later */
        effect.periodic.magnitude = 0x2000;
        CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
        CHECK_FORCE_AT(400, -0x2000);
        CHECK_FORCE_AT(500, -0x2000 * 7071 / 10000);
        CHECK(SDL_StopHapticEffect(haptic, id));
        WaitForTimer();
    }

    /* The delay isn't over when it's updated */
    effect.periodic.magnitude = 0x4000;
    effect.periodic.delay = 100;
    CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
    effect_start += 1000000;
    SDL_SetAtomicU32(&fake_ticks, effect_start);
    CHECK(SDL_RunHapticEffect(haptic, id, 1));
    CHECK_FORCE_AT(50, 0);
    effect.periodic.delay = 0;
    CHECK(SDL_UpdateHapticEffect(haptic, id, &effect));
    CHECK_FORCE_AT(50, 0x4000);

    StopEffect(id);
    CloseWheel();
}

/* Two wheels are connected. The ID of a haptic device belongs to it as long as it's connected, and is never used again. */
static void instance_ids(void)
{
    SDL_HapticID old_id = 0, old_other_id = 0;
    int i;

    FakeHid_SetNumDevices(2);
    for (i = 0; i < 2; ++i) {
        SDL_Joystick *other_joystick;
        SDL_Haptic *other;
        SDL_HapticID id, other_id;

        OpenWheel();
        other_joystick = OpenJoystickWithPath(FAKEHID_PATH "-2");
        other = SDL_OpenHapticFromJoystick(other_joystick);
        REQUIRE(other != NULL && other != haptic);

        id = SDL_GetHapticID(haptic);
        other_id = SDL_GetHapticID(other);
        printf("IDs: %u %u\n", (unsigned int)id, (unsigned int)other_id);
        CHECK(id != 0 && other_id != 0 && id != other_id);
        CHECK(SDL_GetHapticFromID(id) == haptic);
        CHECK(SDL_GetHapticFromID(other_id) == other);

        SDL_CloseHaptic(haptic);
        CHECK(SDL_GetHapticFromID(id) == NULL);
        CHECK(SDL_GetHapticFromID(other_id) == other);
        haptic = SDL_OpenHapticFromJoystick(joystick);
        REQUIRE(haptic != NULL);
        CHECK_INT(SDL_GetHapticID(haptic), id);

        /* The wheels are connected again */
        CHECK(id != old_id && id != old_other_id);
        CHECK(other_id != old_id && other_id != old_other_id);
        old_id = id;
        old_other_id = other_id;

        SDL_CloseHaptic(other);
        SDL_CloseJoystick(other_joystick);
        CloseWheel();
    }
    FakeHid_SetNumDevices(1);
}

static void *OpenHapticOnly(void)
{
    return SDL_OpenHapticFromJoystick(joystick);
}

/* See ../objects */
static void full_object_table(void)
{
    SDL_HapticEffect effect;

    OpenWheel();
    SDL_CloseHaptic(haptic);

    FillObjectTable(0);
    CheckCreateFails(OpenHapticOnly);
    EmptyObjectTable();

    haptic = OpenHapticOnly();
    REQUIRE(haptic != NULL);
    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x4000);
    CloseWheel();
}

/* The haptic device can be registered, but not the driver's thread, which sends all forces to the wheel */
static void no_thread(void)
{
    SDL_HapticEffect effect;
    int allocations = 0;
    int i;

    OpenWheel();
    SDL_CloseHaptic(haptic);

    FillObjectTable(1);
    for (i = 0; i < 3; ++i) {
        object_table.num_failures = 0;
        SDL_ClearError();
        REQUIRE(OpenHapticOnly() == NULL);
        CHECK(*SDL_GetError() != '\0');
        CHECK_INT(object_table.num_failures, 1);
        if (i == 0) {
            allocations = object_table.num_allocations;
        }
        CHECK_INT(object_table.num_allocations, allocations);
    }
    EmptyObjectTable();

    haptic = OpenHapticOnly();
    REQUIRE(haptic != NULL);
    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x4000);
    CloseWheel();
}

/* A block that is still used after this doesn't work any more */
static void SDLCALL OverwriteAndFree(void *mem)
{
    if (mem) {
        const CheckedBlock *block = (const CheckedBlock *)((const Uint8 *)mem - CHECKED_BLOCK_HEADER_SIZE);

        if (block->in_use) {
            SDL_memset(mem, 0xDD, block->size);
        }
    }
    CheckedFree(mem);
}

/* Each allocation fails once. Nothing is left of a device that isn't opened. */
static void open_out_of_memory(void)
{
    SDL_HapticEffect effect;
    SDL_JoystickID joystick_id;
    bool failed = true;
    int num_blocks, i;

    REQUIRE(InstallCheckedMemory());
    REQUIRE(SDL_SetMemoryFunctions(CheckedMalloc, CheckedCalloc, CheckedRealloc, OverwriteAndFree));
    OpenWheel();
    joystick_id = SDL_GetJoystickID(joystick);
    SDL_CloseHaptic(haptic);
    num_blocks = GetNumCheckedBlocks();

    for (i = 0; failed; ++i) {
        SDL_ClearError();
        FailAllocation(i);
        haptic = OpenHapticOnly();
        failed = RestoreAllocations();
        printf("allocation %d: %s\n", i, haptic ? "opened" : "not opened");
        fflush(stdout);
        if (haptic) {
            SDL_CloseHaptic(haptic);
        } else {
            CHECK(failed);
            CHECK(*SDL_GetError() != '\0');
        }
        CHECK_INT(GetNumCheckedBlocks(), num_blocks);
        num_blocks = GetNumCheckedBlocks();
    }
    CHECK(i > 5); /* there were allocations that could fail */

    haptic = OpenHapticOnly();
    REQUIRE(haptic != NULL);
    InitConstant(&effect, 0x4000, SDL_HAPTIC_INFINITY);
    StartEffect(&effect, 1);
    CHECK_FORCE_AT(10, 0x4000);
    SDL_CloseHaptic(haptic);

    /* That was the last reference to the joystick */
    SDL_CloseJoystick(joystick);
    CHECK(SDL_GetJoystickFromID(joystick_id) == NULL);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    CHECK_INT(checked_memory.num_double_frees, 0);
}

static const RegressionCase cases[] = {
    { "close_while_playing", close_while_playing },
    { "use_with_locked_joysticks", use_with_locked_joysticks },
    { "direction_without_steering", direction_without_steering },
    { "attack_envelope", attack_envelope },
    { "fade_envelope", fade_envelope },
    { "ramp", ramp },
    { "ramp_envelope", ramp_envelope },
    { "phase_shift", phase_shift },
    { "negative_magnitude", negative_magnitude },
    { "infinite_iterations", infinite_iterations },
    { "spherical_direction", spherical_direction },
    { "set_autocenter_with_locked_joysticks", set_autocenter_with_locked_joysticks },
    { "quit_while_playing", quit_while_playing },
    { "leftover_effects", leftover_effects },
    { "update_after_start", update_after_start },
    { "instance_ids", instance_ids },
    { "full_object_table", full_object_table },
    { "no_thread", no_thread },
    { "open_out_of_memory", open_out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
