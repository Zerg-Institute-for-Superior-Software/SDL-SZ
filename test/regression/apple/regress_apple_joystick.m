/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The joystick driver for iOS, tvOS and macOS, on a fake GameController framework */
#include "SDL_internal.h"

#include "events/SDL_events_c.h"
#include "joystick/SDL_gamepad_c.h"
#include "joystick/SDL_joystick_c.h"
#include "joystick/SDL_sysjoystick.h"
#include "joystick/hidapi/SDL_hidapijoystick_c.h"
#include "joystick/usb_ids.h"

/* The driver is built for tvOS, but SDL's own headers have to match the library */
#define SDL_JOYSTICK_MFI  1
#define SDL_PLATFORM_IOS  1
#define SDL_PLATFORM_TVOS 1
#include "joystick/apple/SDL_mfijoystick.m"
#undef SDL_PLATFORM_TVOS
#undef SDL_PLATFORM_IOS

#include "regression.h"

#include "fake_gamecontroller.h"
#include "objc_runtime.h"

static bool (*prepare_device)(SDL_JoystickDevice *device);

static void InitJoysticks(void)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ASYNC, "0");
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));
    REQUIRE(SDL_IOS_JoystickDriver.Init());
    if (SDL_IOS_JoystickDriver.PrepareDevice) {
        /* Devices that are added by hand have to be prepared by hand */
        prepare_device = SDL_IOS_JoystickDriver.PrepareDevice;
        SDL_IOS_JoystickDriver.PrepareDevice = NULL;
    }
}

static void QuitJoysticks(void)
{
    SDL_IOS_JoystickDriver.Quit();
    SDL_Quit();
}

/* The library doesn't know this driver, so the controllers that it finds are added by hand */
static SDL_JoystickID AddController(void)
{
    SDL_JoystickDevice *device;
    SDL_JoystickID id;

    SDL_LockJoysticks();
    device = SDL_IOS_JoystickDriver.QueryDevices();
    REQUIRE(device != NULL && !device->next);
    REQUIRE(prepare_device(device));
    id = SDL_AddJoystickDevice(device);
    SDL_UnlockJoysticks();
    REQUIRE(id != 0);
    return id;
}

static void RemoveController(GCController *controller, SDL_JoystickID id)
{
    FakeGC_Disconnect(controller);
    SDL_LockJoysticks();
    REQUIRE(SDL_IOS_JoystickDriver.QueryDevices() == NULL);
    SDL_RemoveJoystickDevice(id);
    SDL_UnlockJoysticks();
}

static void CheckSymbol(const char *symbol, const char *expected)
{
    if (SDL_strcmp(symbol ? symbol : "(none)", expected) != 0) {
        printf("the symbol is %s, expected %s\n", symbol ? symbol : "(none)", expected);
        CHECK(!"wrong symbol");
    }
}

/* An app may still draw the buttons of a gamepad that is gone, before it handles the event */
static void symbols_after_disconnect(void)
{
    GCController *controller;
    SDL_Gamepad *gamepad;
    SDL_JoystickID id;
    int i;

    InitJoysticks();
    controller = FakeGC_ConnectGamepad(NO);
    id = AddController();
    gamepad = SDL_OpenGamepad(id);
    REQUIRE(gamepad != NULL);
    CheckSymbol(IOS_GetAppleSFSymbolsNameForButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH), "a.circle");
    CheckSymbol(IOS_GetAppleSFSymbolsNameForButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP), "dpad.up.fill");
    CheckSymbol(IOS_GetAppleSFSymbolsNameForButton(gamepad, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1), "(none)");
    CheckSymbol(IOS_GetAppleSFSymbolsNameForAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX), "l.joystick");
    CheckSymbol(IOS_GetAppleSFSymbolsNameForAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), "rt.rectangle.roundedtop");

    RemoveController(controller, id);
    CHECK(!SDL_GamepadConnected(gamepad));
    for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i) {
        CheckSymbol(IOS_GetAppleSFSymbolsNameForAxis(gamepad, (SDL_GamepadAxis)i), "(none)");
    }
    for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i) {
        CheckSymbol(IOS_GetAppleSFSymbolsNameForButton(gamepad, (SDL_GamepadButton)i), "(none)");
    }
    SDL_CloseGamepad(gamepad);
    QuitJoysticks();
}

/* Checks what the motors do now, in percent */
static void CheckMotors(int left_handle, int right_handle, int left_trigger, int right_trigger)
{
    CHECK_INT(SDL_lroundf(fake_motors[FAKE_MOTOR_LEFT_HANDLE] * 100.0f), left_handle);
    CHECK_INT(SDL_lroundf(fake_motors[FAKE_MOTOR_RIGHT_HANDLE] * 100.0f), right_handle);
    CHECK_INT(SDL_lroundf(fake_motors[FAKE_MOTOR_LEFT_TRIGGER] * 100.0f), left_trigger);
    CHECK_INT(SDL_lroundf(fake_motors[FAKE_MOTOR_RIGHT_TRIGGER] * 100.0f), right_trigger);
}

static void WaitForMotors(void)
{
    const Uint64 end = SDL_GetTicks() + 2000;

    do {
        SDL_Delay(5);
        SDL_UpdateJoysticks();
    } while ((fake_motors[FAKE_MOTOR_LEFT_HANDLE] > 0.0f || fake_motors[FAKE_MOTOR_LEFT_TRIGGER] > 0.0f) && SDL_GetTicks() < end);
}

static void trigger_rumble(void)
{
    GCController *controller;
    SDL_Joystick *joystick;
    SDL_JoystickID id;

    InitJoysticks();
    controller = FakeGC_ConnectGamepad(YES);
    id = AddController();
    joystick = SDL_OpenJoystick(id);
    REQUIRE(joystick != NULL);
    CHECK(SDL_GetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_TRIGGER_RUMBLE_BOOLEAN, false));

    /* The rumble ends after its time, first for the handles and then for the triggers */
    CHECK(SDL_RumbleJoystick(joystick, 0x4000, 0x8000, 50));
    CheckMotors(25, 50, 0, 0);
    WaitForMotors();
    CheckMotors(0, 0, 0, 0);
    CHECK(SDL_RumbleJoystickTriggers(joystick, 0xFFFF, 0x8000, 50));
    CheckMotors(0, 0, 100, 50);
    WaitForMotors();
    CheckMotors(0, 0, 0, 0);

    /* The app can also end it */
    CHECK(SDL_RumbleJoystickTriggers(joystick, 0x4000, 0xFFFF, 60000));
    CheckMotors(0, 0, 25, 100);
    CHECK(SDL_RumbleJoystickTriggers(joystick, 0, 0, 0));
    CheckMotors(0, 0, 0, 0);
    SDL_CloseJoystick(joystick);
    RemoveController(controller, id);

    /* Not every controller has motors in the triggers */
    controller = FakeGC_ConnectGamepad(NO);
    id = AddController();
    joystick = SDL_OpenJoystick(id);
    REQUIRE(joystick != NULL);
    CHECK(!SDL_GetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_TRIGGER_RUMBLE_BOOLEAN, false));
    CHECK(!SDL_RumbleJoystickTriggers(joystick, 0xFFFF, 0xFFFF, 50));
    CHECK(SDL_RumbleJoystick(joystick, 0xFFFF, 0xFFFF, 50));
    CheckMotors(100, 100, 0, 0);
    SDL_CloseJoystick(joystick);
    CheckMotors(0, 0, 0, 0);
    RemoveController(controller, id);
    QuitJoysticks();
}

/* A rumble without a duration only ends when the joystick is closed */
static void close_during_rumble(void)
{
    GCController *controller;
    SDL_Joystick *joystick;
    SDL_JoystickID id;

    InitJoysticks();
    controller = FakeGC_ConnectGamepad(YES);
    id = AddController();
    joystick = SDL_OpenJoystick(id);
    REQUIRE(joystick != NULL);
    CHECK(SDL_RumbleJoystick(joystick, 0xFFFF, 0xFFFF, 0));
    CHECK(SDL_RumbleJoystickTriggers(joystick, 0xFFFF, 0xFFFF, 0));
    CheckMotors(100, 100, 100, 100);
    CHECK_INT(fake_running_engines, NUM_FAKE_MOTORS);
    SDL_CloseJoystick(joystick);
    CheckMotors(0, 0, 0, 0);
    CHECK_INT(fake_running_engines, 0);
    RemoveController(controller, id);
    QuitJoysticks();
}

static void CheckNoRumble(void)
{
    CheckMotors(0, 0, 0, 0);
    CHECK_INT(fake_running_engines, 0);
    CHECK_INT(FakeObjC_CountObjects("CHHapticEngine"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDL3_RumbleContext"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDL3_RumbleMotor"), 0);
}

/* The controller goes away before the app closes the joystick, or after that */
static void disconnect_during_rumble(void)
{
    int close_first;

    InitJoysticks();
    for (close_first = 1; close_first >= 0; --close_first) {
        printf("%s\n", close_first ? "closed first" : "disconnected first");
        @autoreleasepool {
            GCController *controller = FakeGC_ConnectGamepad(YES);
            const SDL_JoystickID id = AddController();
            SDL_Joystick *joystick = SDL_OpenJoystick(id);

            REQUIRE(joystick != NULL);
            CHECK(SDL_RumbleJoystick(joystick, 0xFFFF, 0xFFFF, 60000));
            CHECK(SDL_RumbleJoystickTriggers(joystick, 0xFFFF, 0xFFFF, 60000));
            CheckMotors(100, 100, 100, 100);
            if (close_first) {
                SDL_CloseJoystick(joystick);
                RemoveController(controller, id);
            } else {
                RemoveController(controller, id);
                CHECK(!SDL_JoystickConnected(joystick));
                CHECK(!SDL_RumbleJoystick(joystick, 0, 0, 0));
                SDL_CloseJoystick(joystick);
            }
            /* The menu button works in the system again */
            CHECK_INT(controller.physicalInputProfile.buttons[GCInputButtonMenu].preferredSystemGestureState, GCSystemGestureStateEnabled);
        }
        CheckNoRumble();
        CHECK_INT(FakeObjC_CountObjects("GCController"), 0);
    }
    QuitJoysticks();
}

/* The remote is a keyboard for the app while it isn't opened as a joystick */
static void disconnect_siri_remote(void)
{
    GCController *controller;
    SDL_Joystick *joystick;
    SDL_JoystickID id;

    InitJoysticks();
    controller = FakeGC_ConnectSiriRemote();
    id = AddController();
    CHECK_INT(SDL_AppleTVRemoteOpenedAsJoystick, 0);
    joystick = SDL_OpenJoystick(id);
    REQUIRE(joystick != NULL);
    CHECK_INT(SDL_AppleTVRemoteOpenedAsJoystick, 1);
    SDL_CloseJoystick(joystick);
    CHECK_INT(SDL_AppleTVRemoteOpenedAsJoystick, 0);

    joystick = SDL_OpenJoystick(id);
    REQUIRE(joystick != NULL);
    CHECK_INT(SDL_AppleTVRemoteOpenedAsJoystick, 1);
    RemoveController(controller, id);
    CHECK_INT(SDL_AppleTVRemoteOpenedAsJoystick, 0);
    SDL_CloseJoystick(joystick);
    CHECK_INT(SDL_AppleTVRemoteOpenedAsJoystick, 0);
    QuitJoysticks();
}

static const RegressionCase cases[] = {
    { "symbols_after_disconnect", symbols_after_disconnect },
    { "trigger_rumble", trigger_rumble },
    { "close_during_rumble", close_during_rumble },
    { "disconnect_during_rumble", disconnect_during_rumble },
    { "disconnect_siri_remote", disconnect_siri_remote },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
