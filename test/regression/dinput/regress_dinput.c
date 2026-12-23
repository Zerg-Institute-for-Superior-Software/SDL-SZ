/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The DirectInput drivers for joysticks and haptic devices with fake devices, see fakedinput.h */
#include "SDL_internal.h"
#include "joystick/SDL_joystick_c.h"
#include "joystick/usb_ids.h"

#include "fakedinput.h"
#include "fakehid.h"
#include "regression.h"

#define PRODUCT_LOGITECH_G29 0xc24f

static void InitJoysticks(SDL_InitFlags flags)
{
    /* Only DirectInput and HIDAPI, which are fakes */
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_GAMEINPUT, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    REQUIRE(SDL_InitSubSystem(flags));
}

static SDL_Joystick *OpenJoystick(Uint16 vendor, Uint16 product)
{
    SDL_Joystick *joystick = NULL;
    SDL_JoystickID *joysticks;
    int i, count = 0;

    joysticks = SDL_GetJoysticks(&count);
    for (i = 0; i < count; ++i) {
        if (SDL_GetJoystickVendorForID(joysticks[i]) == vendor &&
            SDL_GetJoystickProductForID(joysticks[i]) == product) {
            joystick = SDL_OpenJoystick(joysticks[i]);
        }
    }
    SDL_free(joysticks);
    REQUIRE(joystick != NULL);
    return joystick;
}

static SDL_Joystick *OpenWheel(void)
{
    return OpenJoystick(FAKE_VENDOR, fake_wheel.product);
}

static void open_haptic_next_to_hidapi(void)
{
    int i;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_LG4FF, "1");
    FakeHid_Plug(USB_VENDOR_LOGITECH, PRODUCT_LOGITECH_G29, 3, 0, 0);
    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);

    /* The second device is compared with the open one, whose haptic belongs to the other driver */
    for (i = 0; i < 2; ++i) {
        SDL_Joystick *joysticks[2];
        SDL_Haptic *haptics[2];

        joysticks[i] = OpenJoystick(USB_VENDOR_LOGITECH, PRODUCT_LOGITECH_G29);
        joysticks[1 - i] = OpenWheel();
        haptics[0] = SDL_OpenHapticFromJoystick(joysticks[0]);
        REQUIRE(haptics[0] != NULL);
        haptics[1] = SDL_OpenHapticFromJoystick(joysticks[1]);
        REQUIRE(haptics[1] != NULL);
        CHECK(haptics[0] != haptics[1]);

        /* Each one is still found again */
        CHECK(SDL_OpenHapticFromJoystick(joysticks[0]) == haptics[0]);
        CHECK(SDL_OpenHapticFromJoystick(joysticks[1]) == haptics[1]);
        SDL_CloseHaptic(haptics[0]);
        SDL_CloseHaptic(haptics[1]);

        SDL_CloseHaptic(haptics[0]);
        SDL_CloseHaptic(haptics[1]);
        SDL_CloseJoystick(joysticks[0]);
        SDL_CloseJoystick(joysticks[1]);
    }
    SDL_Quit();
}

static void InitConstantEffect(SDL_HapticEffect *effect)
{
    SDL_zerop(effect);
    effect->type = SDL_HAPTIC_CONSTANT;
    effect->constant.direction.type = SDL_HAPTIC_CARTESIAN;
    effect->constant.direction.dir[0] = 1;
    effect->constant.level = 0x4000;
    effect->constant.length = 1000;
}

static void effects_are_released(void)
{
    SDL_Joystick *joystick;
    SDL_Haptic *haptic;
    SDL_HapticEffect effect;
    SDL_HapticEffectID ids[2];

    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    joystick = OpenWheel();
    haptic = SDL_OpenHapticFromJoystick(joystick);
    REQUIRE(haptic != NULL);

    InitConstantEffect(&effect);
    ids[0] = SDL_CreateHapticEffect(haptic, &effect);
    ids[1] = SDL_CreateHapticEffect(haptic, &effect);
    REQUIRE(ids[0] >= 0 && ids[1] >= 0);
    CHECK_INT(fake_num_effects, 2);
    SDL_DestroyHapticEffect(haptic, ids[0]);
    CHECK_INT(fake_num_effects, 1);
    CHECK(SDL_RunHapticEffect(haptic, ids[1], 1));

    /* This destroys the other one */
    SDL_CloseHaptic(haptic);
    CHECK_INT(fake_num_effects, 0);

    CHECK(SDL_RumbleJoystick(joystick, 0x8000, 0x8000, 1000));
    CHECK_INT(fake_num_effects, 1);
    CHECK(SDL_RumbleJoystick(joystick, 0, 0, 0));
    CHECK_INT(fake_num_effects, 1);
    SDL_CloseJoystick(joystick);
    CHECK_INT(fake_num_effects, 0);
    CHECK_INT(fake_num_devices, 0);
    SDL_Quit();
}

static void CheckSliders(void)
{
    SDL_Joystick *joystick = OpenWheel();

    /* X, Y and the two sliders that DirectInput has room for */
    CHECK_INT(SDL_GetNumJoystickAxes(joystick), 4);
    CHECK_INT(SDL_GetNumJoystickHats(joystick), 1);
    CHECK_INT(SDL_GetNumJoystickButtons(joystick), fake_wheel.num_buttons);
    SDL_UpdateJoysticks();  /* The first update is always done without the buffered data */

    FakeDInput_SetValue(&fake_wheel, DIJOFS_SLIDER(0), 10000);
    FakeDInput_SetValue(&fake_wheel, DIJOFS_SLIDER(1), (DWORD)-20000);
    FakeDInput_SetValue(&fake_wheel, DIJOFS_POV(0), 9000);
    SDL_UpdateJoysticks();
    CHECK_INT(SDL_GetJoystickAxis(joystick, 0), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 1), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 2), 10000);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 3), -20000);
    CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_RIGHT);

    FakeDInput_SetValue(&fake_wheel, DIJOFS_SLIDER(0), 0);
    FakeDInput_SetValue(&fake_wheel, DIJOFS_SLIDER(1), 0);
    FakeDInput_SetValue(&fake_wheel, DIJOFS_POV(0), 0xFFFFFFFF);
    SDL_UpdateJoysticks();
    CHECK_INT(SDL_GetJoystickAxis(joystick, 2), 0);
    CHECK_INT(SDL_GetJoystickAxis(joystick, 3), 0);
    CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
    SDL_CloseJoystick(joystick);
}

/* DIJOYSTATE2 has two sliders, and the hats after them */
static void more_than_two_sliders(void)
{
    InitJoysticks(SDL_INIT_JOYSTICK);
    for (fake_wheel.num_sliders = 2; fake_wheel.num_sliders <= 4; ++fake_wheel.num_sliders) {
        fake_wheel.polled = false;
        CheckSliders();
        fake_wheel.polled = true;
        CheckSliders();
    }
    SDL_Quit();
}

static int CountPressedButtons(SDL_Joystick *joystick)
{
    int i, count = 0;

    for (i = 0; i < SDL_GetNumJoystickButtons(joystick); ++i) {
        if (SDL_GetJoystickButton(joystick, i)) {
            ++count;
        }
    }
    return count;
}

static void CheckButtons(int expected)
{
    SDL_Joystick *joystick = OpenWheel();

    CHECK_INT(SDL_GetNumJoystickButtons(joystick), expected);
    CHECK_INT(SDL_GetNumJoystickAxes(joystick), 2);
    SDL_UpdateJoysticks();  /* The first update is always done without the buffered data */
    CHECK_INT(CountPressedButtons(joystick), 0);

    FakeDInput_SetValue(&fake_wheel, DIJOFS_BUTTON(expected - 1), 0x80);
    FakeDInput_SetValue(&fake_wheel, FIELD_OFFSET(DIJOYSTATE2, lVX), 0x80);
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickButton(joystick, expected - 1));
    CHECK_INT(CountPressedButtons(joystick), 1);

    FakeDInput_SetValue(&fake_wheel, DIJOFS_BUTTON(expected - 1), 0);
    FakeDInput_SetValue(&fake_wheel, FIELD_OFFSET(DIJOYSTATE2, lVX), 0);
    SDL_UpdateJoysticks();
    CHECK_INT(CountPressedButtons(joystick), 0);
    SDL_CloseJoystick(joystick);
}

/* DIJOYSTATE2 has 128 buttons, and the velocity of the axes after them */
static void more_than_128_buttons(void)
{
    InitJoysticks(SDL_INIT_JOYSTICK);
    for (fake_wheel.num_buttons = 127; fake_wheel.num_buttons <= 129; ++fake_wheel.num_buttons) {
        const int expected = SDL_min(fake_wheel.num_buttons, 128);

        fake_wheel.polled = false;
        CheckButtons(expected);
        fake_wheel.polled = true;
        CheckButtons(expected);
    }
    SDL_Quit();
}

/* Creates an effect of each type with these times, the parameters for DirectInput have to be the expected ones */
static void CheckTimes(SDL_Haptic *haptic, Uint32 length, Uint16 delay, Uint16 interval, DWORD expected_duration, DWORD expected_delay, DWORD expected_interval)
{
    static Uint16 custom_data[2] = { 0x1000, 0x2000 };
    static const Uint16 types[] = { SDL_HAPTIC_CONSTANT, SDL_HAPTIC_SINE, SDL_HAPTIC_SPRING, SDL_HAPTIC_RAMP, SDL_HAPTIC_CUSTOM };
    size_t i;

    for (i = 0; i < SDL_arraysize(types); ++i) {
        SDL_HapticEffect effect;
        SDL_HapticEffectID id;

        SDL_zero(effect);
        effect.type = types[i];
        effect.constant.direction.type = SDL_HAPTIC_CARTESIAN;
        effect.constant.direction.dir[0] = 1;
#define SET_TIMES(member)           \
    effect.member.length = length;  \
    effect.member.delay = delay;    \
    effect.member.interval = interval
        switch (types[i]) {
        case SDL_HAPTIC_CONSTANT:
            SET_TIMES(constant);
            break;
        case SDL_HAPTIC_SINE:
            SET_TIMES(periodic);
            break;
        case SDL_HAPTIC_SPRING:
            SET_TIMES(condition);
            break;
        case SDL_HAPTIC_RAMP:
            SET_TIMES(ramp);
            break;
        default:
            SET_TIMES(custom);
            effect.custom.channels = 1;
            effect.custom.samples = SDL_arraysize(custom_data);
            effect.custom.data = custom_data;
            break;
        }
#undef SET_TIMES
        SDL_zero(fake_last_effect);
        id = SDL_CreateHapticEffect(haptic, &effect);
        REQUIRE(id >= 0);
        if (fake_last_effect.dwDuration != expected_duration || fake_last_effect.dwStartDelay != expected_delay ||
            fake_last_effect.dwTriggerRepeatInterval != expected_interval) {
            printf("effect type 0x%x, length %u: duration %u instead of %u, start delay %u instead of %u, interval %u instead of %u\n",
                   types[i], (unsigned int)length,
                   (unsigned int)fake_last_effect.dwDuration, (unsigned int)expected_duration,
                   (unsigned int)fake_last_effect.dwStartDelay, (unsigned int)expected_delay,
                   (unsigned int)fake_last_effect.dwTriggerRepeatInterval, (unsigned int)expected_interval);
            CHECK(!"the times of the effect are right");
        }
        SDL_DestroyHapticEffect(haptic, id);
    }
}

static void effect_duration(void)
{
    SDL_Joystick *joystick;
    SDL_Haptic *haptic;

    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    joystick = OpenWheel();
    haptic = SDL_OpenHapticFromJoystick(joystick);
    REQUIRE(haptic != NULL);

    /* DirectInput has microseconds */
    CheckTimes(haptic, 0, 0, 0, 0, 0, 0);
    CheckTimes(haptic, 1000, 50, 0, 1000000, 50000, 0);
    CheckTimes(haptic, 4294967, 0xFFFF, 0, 4294967000u, 65535000, 0);
    CheckTimes(haptic, SDL_HAPTIC_INFINITY, 0, 0, INFINITE, 0, 0);

    /* These don't fit, and get the longest duration there is */
    CheckTimes(haptic, 4294968, 0, 0, 4294967000u, 0, 0);
    CheckTimes(haptic, SDL_HAPTIC_INFINITY - 1, 0, 0, 4294967000u, 0, 0);

    SDL_CloseHaptic(haptic);
    SDL_CloseJoystick(joystick);
    SDL_Quit();
}

static void effect_repeat_interval(void)
{
    SDL_Joystick *joystick;
    SDL_Haptic *haptic;

    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    joystick = OpenWheel();
    haptic = SDL_OpenHapticFromJoystick(joystick);
    REQUIRE(haptic != NULL);

    CheckTimes(haptic, 1000, 50, 1, 1000000, 50000, 1000);
    CheckTimes(haptic, 1000, 50, 250, 1000000, 50000, 250000);
    CheckTimes(haptic, 1000, 50, 0xFFFF, 1000000, 50000, 65535000);

    SDL_CloseHaptic(haptic);
    SDL_CloseJoystick(joystick);
    SDL_Quit();
}

/* An effect has values for up to three axes, even if SDL_HINT_JOYSTICK_HAPTIC_AXES asks for more */
static void CheckEffectAxes(const char *hint, int expected)
{
    SDL_Joystick *joystick;
    SDL_Haptic *haptic;
    SDL_HapticEffect effect;
    int i;

    SDL_SetHint(SDL_HINT_JOYSTICK_HAPTIC_AXES, hint);
    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    joystick = OpenWheel();
    CHECK_INT(SDL_GetNumJoystickAxes(joystick), 4);
    haptic = SDL_OpenHapticFromJoystick(joystick);
    REQUIRE(haptic != NULL);

    SDL_zero(effect);
    effect.type = SDL_HAPTIC_SPRING;
    effect.condition.direction.type = SDL_HAPTIC_CARTESIAN;
    effect.condition.length = 1000;
    for (i = 0; i < 3; ++i) {
        effect.condition.center[i] = (Sint16)(0x1000 * (i + 1));
    }
    SDL_zero(fake_last_effect);
    REQUIRE(SDL_CreateHapticEffect(haptic, &effect) >= 0);
    CHECK_INT(fake_last_effect.cAxes, expected);
    CHECK_INT(fake_last_effect.cbTypeSpecificParams, expected * (int)sizeof(DICONDITION));
    CHECK_INT(fake_last_effect.rgdwAxes[0], DIJOFS_X);
    if (expected > 1) {
        CHECK_INT(fake_last_effect.rgdwAxes[1], DIJOFS_Y);
    }
    for (i = 0; i < SDL_min(expected, 3); ++i) {
        const DICONDITION *conditions = (const DICONDITION *)fake_last_effect.lpvTypeSpecificParams;
        CHECK_INT(conditions[i].lOffset, 0x1000 * (i + 1) * 10000 / 0x7FFF);
    }

    SDL_CloseHaptic(haptic);
    SDL_CloseJoystick(joystick);
    SDL_Quit();
}

static void more_than_three_axes(void)
{
    fake_wheel.num_sliders = 2;
    CheckEffectAxes("", 2);
    CheckEffectAxes("0x1209/0x0101/1", 1);
    CheckEffectAxes("0x1209/0x0101/3", 3);
    CheckEffectAxes("0x1209/0x0101/4", 3);
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt num_allocations;
static size_t failing_size;  /* There is no memory for allocations of this size */

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = (size == failing_size) ? NULL : real_malloc(size);

    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = real_calloc(nmemb, size);

    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *old_mem, size_t size)
{
    void *mem = real_realloc(old_mem, size);

    if (mem && !old_mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    real_free(mem);
}

static int CountHaptics(void)
{
    int count = -1;

    SDL_free(SDL_GetHaptics(&count));
    return count;
}

static void PlugWheel(bool attached)
{
    FakeDInput_Attach(&fake_wheel, attached);
    SDL_RequestJoystickDeviceUpdate(true);
    SDL_UpdateJoysticks();
    CHECK_INT(CountHaptics(), attached ? 1 : 0);
}

/* SDL keeps the names of all joysticks until it quits, so nothing can be said about the allocations before that */
static int CountAllocationsAfterQuit(int times_plugged_in)
{
    int i;

    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    CHECK_INT(CountHaptics(), 1);
    for (i = 0; i < times_plugged_in; ++i) {
        PlugWheel(false);
        PlugWheel(true);
    }
    SDL_Quit();
    return SDL_GetAtomicInt(&num_allocations);
}

static void unplug_frees_haptic(void)
{
    int expected;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
    CountAllocationsAfterQuit(1);  /* The first time, SDL also allocates things that it keeps */
    expected = CountAllocationsAfterQuit(0);
    CHECK_INT(CountAllocationsAfterQuit(5), expected);
    CHECK(SDL_SetMemoryFunctions(real_malloc, real_calloc, real_realloc, real_free));
}

static void custom_effect_without_memory(void)
{
    static Uint16 data[1003];
    SDL_Joystick *joystick;
    SDL_Haptic *haptic;
    SDL_HapticEffect effect;
    int allocations;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    joystick = OpenWheel();
    haptic = SDL_OpenHapticFromJoystick(joystick);
    REQUIRE(haptic != NULL);

    SDL_zero(effect);
    effect.type = SDL_HAPTIC_CUSTOM;
    effect.custom.direction.type = SDL_HAPTIC_CARTESIAN;
    effect.custom.direction.dir[0] = 1;
    effect.custom.length = 1000;
    effect.custom.channels = 1;
    effect.custom.samples = SDL_arraysize(data);
    effect.custom.data = data;

    SDL_ClearError();  /* This allocates the error buffer of the thread */
    allocations = SDL_GetAtomicInt(&num_allocations);
    failing_size = SDL_arraysize(data) * sizeof(LONG);
    CHECK_INT(SDL_CreateHapticEffect(haptic, &effect), -1);
    failing_size = 0;
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    CHECK_INT(fake_num_effects, 0);
    CHECK(SDL_CreateHapticEffect(haptic, &effect) >= 0);

    SDL_CloseHaptic(haptic);
    SDL_CloseJoystick(joystick);
    SDL_Quit();
    CHECK(SDL_SetMemoryFunctions(real_malloc, real_calloc, real_realloc, real_free));
}

static void haptic_mouse(void)
{
    SDL_Haptic *haptic;

    /* A wheel isn't a mouse */
    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    CHECK_INT(CountHaptics(), 1);
    CHECK(!SDL_IsMouseHaptic());
    CHECK(SDL_OpenHapticFromMouse() == NULL);
    SDL_Quit();

    FakeDInput_Attach(&fake_mouse, true);
    InitJoysticks(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC);
    CHECK_INT(CountHaptics(), 2);
    CHECK(SDL_IsMouseHaptic());
    haptic = SDL_OpenHapticFromMouse();
    REQUIRE(haptic != NULL);
    CHECK(SDL_strcmp(SDL_GetHapticName(haptic), "Fake Mouse") == 0);
    SDL_CloseHaptic(haptic);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "open_haptic_next_to_hidapi", open_haptic_next_to_hidapi },
    { "effects_are_released", effects_are_released },
    { "more_than_two_sliders", more_than_two_sliders },
    { "more_than_128_buttons", more_than_128_buttons },
    { "effect_duration", effect_duration },
    { "effect_repeat_interval", effect_repeat_interval },
    { "more_than_three_axes", more_than_three_axes },
    { "unplug_frees_haptic", unplug_frees_haptic },
    { "custom_effect_without_memory", custom_effect_without_memory },
    { "haptic_mouse", haptic_mouse },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
