/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The code that uses GameInput, with a fake of the GameInput runtime. All of its objects are
 * static and count their references, which are zero when SDL has released everything. */
#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"
#include "core/windows/SDL_gameinput.h"
#include "video/windows/SDL_windowsvideo.h"
extern "C" {
#include "events/SDL_keyboard_c.h"
#include "joystick/usb_ids.h"
}

#include "regression.h"

#define UNEXPECTED                                   \
    {                                                \
        printf("unexpected call of %s\n", __func__); \
        fflush(stdout);                              \
        exit(1);                                     \
    }

#define FAKE_IUNKNOWN                                                     \
    LONG refs;                                                            \
    IFACEMETHOD(QueryInterface)(REFIID, void **) UNEXPECTED               \
    IFACEMETHOD_(ULONG, AddRef)() { return InterlockedIncrement(&refs); } \
    IFACEMETHOD_(ULONG, Release)() { return InterlockedDecrement(&refs); }

struct FakeReport : public IGameInputRawDeviceReport
{
    FAKE_IUNKNOWN
    size_t size;
    Uint8 data[40];

    IFACEMETHOD_(void, GetDevice)(IGameInputDevice **) UNEXPECTED
    IFACEMETHOD_(void, GetReportInfo)(GameInputRawDeviceReportInfo *) UNEXPECTED
    IFACEMETHOD_(size_t, GetRawDataSize)() { return size; }
    IFACEMETHOD_(size_t, GetRawData)(size_t buffer_size, void *buffer)
    {
        size_t length = SDL_min(size, buffer_size);
        SDL_memcpy(buffer, data, length);
        return length;
    }
    IFACEMETHOD_(bool, SetRawData)(size_t, const void *) UNEXPECTED
};

static FakeReport fake_report;

#define MAX_KEYS 6

static uint32_t fake_scancodes[MAX_KEYS];
static uint32_t fake_num_keys;

struct FakeReading : public IGameInputReading
{
    FAKE_IUNKNOWN

    IFACEMETHOD_(GameInputKind, GetInputKind)() UNEXPECTED
    IFACEMETHOD_(uint64_t, GetTimestamp)() { return SDL_NS_TO_US(SDL_GetTicksNS()); }
    IFACEMETHOD_(void, GetDevice)(IGameInputDevice **) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerAxisCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerAxisState)(uint32_t, float *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerButtonCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerButtonState)(uint32_t, bool *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerSwitchCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerSwitchState)(uint32_t, GameInputSwitchPosition *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetKeyCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetKeyState)(uint32_t count, GameInputKeyState *keys)
    {
        CHECK_INT(count, MAX_KEYS);
        for (uint32_t i = 0; i < count; ++i) {
            SDL_zero(keys[i]);
            keys[i].scanCode = (i < fake_num_keys) ? fake_scancodes[i] : 0xBAD;
        }
        return fake_num_keys;
    }
    IFACEMETHOD_(bool, GetMouseState)(GameInputMouseState *) UNEXPECTED
    IFACEMETHOD_(bool, GetSensorsState)(GameInputSensorsState *) UNEXPECTED
    IFACEMETHOD_(bool, GetArcadeStickState)(GameInputArcadeStickState *) UNEXPECTED
    IFACEMETHOD_(bool, GetFlightStickState)(GameInputFlightStickState *) UNEXPECTED
    IFACEMETHOD_(bool, GetGamepadState)(GameInputGamepadState *) UNEXPECTED
    IFACEMETHOD_(bool, GetRacingWheelState)(GameInputRacingWheelState *) UNEXPECTED
    IFACEMETHOD_(bool, GetRawReport)(IGameInputRawDeviceReport **report)
    {
        fake_report.AddRef();
        *report = &fake_report;
        return true;
    }
    IFACEMETHOD_(bool, GetSystemButtonState)(GameInputSystemButtons *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetTouchContactCount)(uint32_t) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetTouchSurfaceState)(uint32_t, uint32_t, GameInputTouchContact *) UNEXPECTED
};

static FakeReading fake_reading;

struct FakeDevice : public IGameInputDevice
{
    FAKE_IUNKNOWN
    GameInputKind kind;
    Uint16 vendor;
    Uint16 product;
    bool connected;
    void (*on_supported_input)(void); /* called once */

    IFACEMETHOD_(uint16_t, GetVendorId)() { return vendor; }
    IFACEMETHOD_(uint16_t, GetProductId)() { return product; }
    IFACEMETHOD_(uint16_t, GetRevisionNumber)() UNEXPECTED
    IFACEMETHOD_(void, GetUsage)(GameInputUsage *) UNEXPECTED
    IFACEMETHOD_(void, GetHardwareVersion)(GameInputVersion *) UNEXPECTED
    IFACEMETHOD_(void, GetFirmwareVersion)(GameInputVersion *) UNEXPECTED
    IFACEMETHOD_(void, GetDeviceId)(APP_LOCAL_DEVICE_ID *id)
    {
        SDL_zerop(id);
        SDL_memcpy(id->value, &product, sizeof(product));
    }
    IFACEMETHOD_(void, GetDeviceRootId)(APP_LOCAL_DEVICE_ID *) UNEXPECTED
    IFACEMETHOD_(GameInputDeviceFamily, GetDeviceFamily)() UNEXPECTED
    IFACEMETHOD_(GameInputKind, GetSupportedInput)()
    {
        if (on_supported_input) {
            void (*callback)(void) = on_supported_input;
            on_supported_input = NULL;
            callback();
        }
        return kind;
    }
    IFACEMETHOD_(GameInputRumbleMotors, GetSupportedRumbleMotors)() { return (GameInputRumbleMotors)0; }
    IFACEMETHOD_(GameInputSystemButtons, GetSupportedSystemButtons)() { return (GameInputSystemButtons)0; }
    IFACEMETHOD_(GameInputLightingGroups, GetSupportedLightingGroups)() { return GameInputLightingGroupUnknown; }
    IFACEMETHOD_(uint32_t, GetSupportedLightingGroupSize)(GameInputLightingGroups) UNEXPECTED
    IFACEMETHOD_(void, GetContainerId)(GUID *id) { SDL_zerop(id); }
    IFACEMETHOD_(uint32_t, GetDisplayName)(uint32_t, char *) { return 0; }
    IFACEMETHOD_(uint32_t, GetPnpPath)(uint32_t size, char *path) { return (uint32_t)SDL_strlcpy(path, "fake", size) + 1; }
    IFACEMETHOD_(bool, GetXInputDeviceIndex)(uint32_t *) { return false; }
    IFACEMETHOD_(bool, GetKeyboardInfo)(GameInputKeyboardInfo *info)
    {
        SDL_zerop(info);
        info->maxSimultaneousKeys = MAX_KEYS;
        return true;
    }
    IFACEMETHOD_(bool, GetMouseInfo)(GameInputMouseInfo *) UNEXPECTED
    IFACEMETHOD_(bool, GetSensorsInfo)(GameInputSensorsInfo *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerAxisCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerAxisLabels)(uint32_t, GameInputLabel *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerButtonCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerButtonLabels)(uint32_t, GameInputLabel *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerSwitchCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetControllerSwitchInfo)(uint32_t, GameInputControllerSwitchInfo *) UNEXPECTED
    IFACEMETHOD_(bool, GetArcadeStickInfo)(GameInputArcadeStickInfo *) UNEXPECTED
    IFACEMETHOD_(bool, GetFlightStickInfo)(GameInputFlightStickInfo *) UNEXPECTED
    IFACEMETHOD_(bool, GetGamepadInfo)(GameInputGamepadInfo *) UNEXPECTED
    IFACEMETHOD_(bool, GetRacingWheelInfo)(GameInputRacingWheelInfo *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetForceFeedbackMotorCount)() { return 0; }
    IFACEMETHOD_(uint32_t, GetForceFeedbackMotorInfo)(uint32_t, GameInputForceFeedbackMotorInfo *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetInputReportCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetInputReportInfo)(uint32_t, GameInputRawDeviceReportInfo *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetOutputReportCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetOutputReportInfo)(uint32_t, GameInputRawDeviceReportInfo *) UNEXPECTED
    IFACEMETHOD_(uint32_t, GetFeatureReportCount)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetFeatureReportInfo)(uint32_t, GameInputRawDeviceReportInfo *) UNEXPECTED
    IFACEMETHOD(GetHapticInfo)(GameInputHapticInfo *) UNEXPECTED
    IFACEMETHOD_(bool, IsConnected)() { return connected; }
    IFACEMETHOD(CreateForceFeedbackEffect)(uint32_t, const GameInputForceFeedbackParams *, IGameInputForceFeedbackEffect **) UNEXPECTED
    IFACEMETHOD_(bool, IsForceFeedbackMotorPoweredOn)(uint32_t) UNEXPECTED
    IFACEMETHOD_(void, SetForceFeedbackMotorGain)(uint32_t, float) UNEXPECTED
    IFACEMETHOD_(void, SetRumbleState)(const GameInputRumbleParams *) UNEXPECTED
    IFACEMETHOD(DirectInputEscape)(uint32_t, const void *, uint32_t, void *, uint32_t, uint32_t *) UNEXPECTED
    IFACEMETHOD(CreateInputMapper)(IGameInputMapper **) UNEXPECTED
    IFACEMETHOD(GetExtraAxisCount)(GameInputKind, uint32_t *) UNEXPECTED
    IFACEMETHOD(GetExtraButtonCount)(GameInputKind, uint32_t *) UNEXPECTED
    IFACEMETHOD(GetExtraAxisIndexes)(GameInputKind, uint32_t, uint8_t *) UNEXPECTED
    IFACEMETHOD(GetExtraButtonIndexes)(GameInputKind, uint32_t, uint8_t *) UNEXPECTED
    IFACEMETHOD(CreateRawDeviceReport)(uint32_t, GameInputRawDeviceReportKind, IGameInputRawDeviceReport **) UNEXPECTED
    IFACEMETHOD(GetRawDeviceFeature)(uint32_t, IGameInputRawDeviceReport **) UNEXPECTED
    IFACEMETHOD(SetRawDeviceFeature)(IGameInputRawDeviceReport *) UNEXPECTED
    IFACEMETHOD(SendRawDeviceOutput)(IGameInputRawDeviceReport *) UNEXPECTED
    IFACEMETHOD_(void, SetLightingColor)(GameInputColor, GameInputLightingGroups, uint32_t) UNEXPECTED
    IFACEMETHOD_(void, ApplyLightingColors)() UNEXPECTED
    IFACEMETHOD_(void, ApplyLightingSystemDefault)() UNEXPECTED
    IFACEMETHOD_(uint32_t, GetTouchSurfaceCount)() UNEXPECTED
    IFACEMETHOD(GetTouchSurfaceInfo)(uint32_t, GameInputTouchSurfaceInfo *) UNEXPECTED
};

static FakeDevice fake_devices[3];
static int fake_num_devices;

struct FakeGameInput : public IGameInput
{
    FAKE_IUNKNOWN
    GameInputDeviceCallback device_callback;
    void *device_callback_context;
    Uint32 register_delay_ms;

    IFACEMETHOD_(uint64_t, GetCurrentTimestamp)() { return SDL_NS_TO_US(SDL_GetTicksNS()); }
    IFACEMETHOD(GetCurrentReading)(GameInputKind, IGameInputDevice *, IGameInputReading **reading)
    {
        fake_reading.AddRef();
        *reading = &fake_reading;
        return S_OK;
    }
    IFACEMETHOD(GetNextReading)(IGameInputReading *, GameInputKind, IGameInputDevice *, IGameInputReading **) UNEXPECTED
    IFACEMETHOD(GetPreviousReading)(IGameInputReading *, GameInputKind, IGameInputDevice *, IGameInputReading **) UNEXPECTED
    IFACEMETHOD(RegisterReadingCallback)(IGameInputDevice *, GameInputKind, void *, GameInputReadingCallback, GameInputCallbackToken *) UNEXPECTED
    IFACEMETHOD(RegisterDeviceCallback)(IGameInputDevice *, GameInputKind, void *context, GameInputDeviceCallback callback, GameInputCallbackToken *token)
    {
        if (register_delay_ms > 0) {
            SDL_Delay(register_delay_ms);
        }
        device_callback = callback;
        device_callback_context = context;
        *token = 1;
        for (int i = 0; i < fake_num_devices; ++i) {
            SetConnected(&fake_devices[i], true);
        }
        return S_OK;
    }
    IFACEMETHOD_(bool, UnregisterCallback)(GameInputCallbackToken) { return true; }
    IFACEMETHOD(CreateDispatcher)(IGameInputDispatcher **) UNEXPECTED
    IFACEMETHOD(FindDeviceFromId)(const APP_LOCAL_DEVICE_ID *, IGameInputDevice **) UNEXPECTED
    IFACEMETHOD(FindDeviceFromPlatformString)(LPCWSTR, IGameInputDevice **) UNEXPECTED
    IFACEMETHOD_(void, EnableBackgroundInput)(bool) {}
    IFACEMETHOD(CreateAggregateDevice)(GameInputKind, APP_LOCAL_DEVICE_ID *) UNEXPECTED
    IFACEMETHOD(DisableAggregateDevice)(const APP_LOCAL_DEVICE_ID *) UNEXPECTED

    void SetConnected(FakeDevice *device, bool connected)
    {
        device->connected = connected;
        device_callback(1, device_callback_context, connected ? GameInputDeviceEventConnected : GameInputDeviceEventDisconnected, device);
    }
};

static FakeGameInput fake_gameinput;

STDAPI GameInputInitialize(REFIID, LPVOID *ppv)
{
    fake_gameinput.AddRef();
    *ppv = static_cast<IGameInput *>(&fake_gameinput);
    return S_OK;
}

static void AddDevice(GameInputKind kind, Uint16 vendor, Uint16 product)
{
    FakeDevice *device = &fake_devices[fake_num_devices++];
    device->kind = kind;
    device->vendor = vendor;
    device->product = product;
}

static void CheckAllReleased(void)
{
    for (int i = 0; i < fake_num_devices; ++i) {
        CHECK_INT(fake_devices[i].refs, 0);
    }
    CHECK_INT(fake_report.refs, 0);
    CHECK_INT(fake_reading.refs, 0);
    CHECK_INT(fake_gameinput.refs, 0);
}

static SDL_Joystick *OpenInstrument(Uint16 product)
{
    SDL_JoystickID *joysticks;
    SDL_Joystick *joystick = NULL;

    AddDevice(GameInputKindRawDeviceReport, USB_VENDOR_MADCATZ, product);
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_JOYSTICK));
    for (int tries = 0; tries < 100 && !joystick; ++tries) {
        SDL_UpdateJoysticks();
        joysticks = SDL_GetJoysticks(NULL);
        if (joysticks && joysticks[0]) {
            joystick = SDL_OpenJoystick(joysticks[0]);
        }
        SDL_free(joysticks);
        if (!joystick) {
            SDL_Delay(10);
        }
    }
    REQUIRE(joystick != NULL);
    CHECK_INT(SDL_GetJoystickProduct(joystick), product);
    return joystick;
}

static void CheckReports(Uint16 product)
{
    SDL_Joystick *joystick = OpenInstrument(product);

    /* The green button */
    fake_report.size = 12;
    fake_report.data[0] = 0x10;
    SDL_UpdateJoysticks();
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK_INT(fake_report.refs, 0);

    fake_report.data[0] = 0;
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK_INT(fake_report.refs, 0);

    /* A report that is too short is ignored */
    fake_report.size = 2;
    fake_report.data[0] = 0x10;
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK_INT(fake_report.refs, 0);

    SDL_CloseJoystick(joystick);
    SDL_Quit();
    CheckAllReleased();
    fake_num_devices = 0;
}

static void raw_reports_are_released(void)
{
    CheckReports(USB_PRODUCT_MADCATZ_XB1_STRATOCASTER_GUITAR);
    CheckReports(USB_PRODUCT_MADCATZ_XB1_DRUM_KIT);
}

static void guitar_pickup_selector(void)
{
    static const Sint16 positions[] = { -26880, -13568, -1792, 11008, 24576 };
    SDL_Joystick *joystick = OpenInstrument(USB_PRODUCT_MADCATZ_XB1_STRATOCASTER_GUITAR);

    fake_report.size = 12;
    for (size_t i = 0; i < SDL_arraysize(positions); ++i) {
        fake_report.data[4] = (Uint8)(i << 4);
        SDL_UpdateJoysticks();
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), positions[i]);

        /* The report has room for more positions than there are */
        for (size_t invalid = SDL_arraysize(positions); invalid < 16; ++invalid) {
            fake_report.data[4] = (Uint8)(invalid << 4);
            SDL_UpdateJoysticks();
            CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), positions[i]);
        }
    }

    SDL_CloseJoystick(joystick);
    SDL_Quit();
}

/* The parts of the Windows video driver that its GameInput code uses. The real driver is the
 * dummy one, so there is no window on the desktop. */
static SDL_VideoData video_data;
static SDL_VideoDevice video;

static void InitRawInput(void)
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    video.internal = &video_data;
    REQUIRE(WIN_InitGameInput(&video));
    CHECK(WIN_UpdateGameInputEnabled(&video));
}

static SDL_Thread *unplug_thread;
static SDL_Semaphore *unplug_done;
static bool unplug_done_early;

static int SDLCALL UnplugThread(void *device)
{
    fake_gameinput.SetConnected((FakeDevice *)device, false);
    SDL_SignalSemaphore(unplug_done);
    return 0;
}

static void UnplugSecondDevice(void)
{
    unplug_thread = SDL_CreateThread(UnplugThread, "unplug", &fake_devices[1]);
    REQUIRE(unplug_thread != NULL);
    unplug_done_early = SDL_WaitSemaphoreTimeout(unplug_done, 200);
}

static void unplug_while_removing(void)
{
    unplug_done = SDL_CreateSemaphore(0);
    REQUIRE(unplug_done != NULL);
    for (Uint16 i = 0; i < 3; ++i) {
        AddDevice(GameInputKindKeyboard, 0x1234, i);
    }
    InitRawInput();
    WIN_UpdateGameInput(&video);
    for (int i = 0; i < 3; ++i) {
        CHECK_INT(fake_devices[i].refs, 1);
    }

    /* While the first device is taken out of the list, GameInput's thread reports that the second
     * one is gone too. It has to wait for the list. */
    fake_gameinput.SetConnected(&fake_devices[0], false);
    fake_devices[0].on_supported_input = UnplugSecondDevice;
    WIN_UpdateGameInput(&video);
    REQUIRE(unplug_thread != NULL);
    SDL_WaitThread(unplug_thread, NULL);
    CHECK(!unplug_done_early);
    CHECK_INT(fake_devices[0].refs, 0);
    CHECK_INT(fake_devices[1].refs, 1);
    CHECK_INT(fake_devices[2].refs, 1);

    WIN_UpdateGameInput(&video);
    CHECK_INT(fake_devices[1].refs, 0);
    CHECK_INT(fake_devices[2].refs, 1);

    WIN_QuitGameInput(&video);
    CheckAllReleased();
    SDL_DestroySemaphore(unplug_done);
    SDL_Quit();
}

static void raw_scancode_of_released_keys(void)
{
    static const struct
    {
        int raw;
        SDL_Scancode scancode;
        int up;
        int down;
    } keys[] = {
        { 0x1e, SDL_SCANCODE_A, 1, 0 },
        { 0x1c, SDL_SCANCODE_RETURN, 1, 0 },
        { 0xe01d, SDL_SCANCODE_RCTRL, 1, 0 },
        { 0xe05c, SDL_SCANCODE_RGUI, 1, 0 },
        { 0, SDL_SCANCODE_KP_00, 1, 0 }, /* Windows has no scancode for this one */
        { 0x2a, SDL_SCANCODE_LSHIFT, 0, 1 },
        { 0xe04d, SDL_SCANCODE_RIGHT, 0, 1 }
    };
    int up[SDL_arraysize(keys)] = { 0 };
    int down[SDL_arraysize(keys)] = { 0 };
    SDL_Window *window;
    SDL_Event event;
    size_t i;

    AddDevice(GameInputKindKeyboard, 0x1234, 1);
    video_data.raw_keyboard_enabled = true;
    InitRawInput();
    window = SDL_CreateWindow("test", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetKeyboardFocus(window));

    /* These were pressed before GameInput took over, and only two are in its first reading */
    for (i = 0; i < SDL_arraysize(keys); ++i) {
        CHECK(SDL_SendKeyboardKey(0, SDL_GLOBAL_KEYBOARD_ID, keys[i].raw, keys[i].scancode, true));
    }
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    fake_scancodes[0] = 0x2a;
    fake_scancodes[1] = 0xe04d;
    fake_num_keys = 2;
    WIN_UpdateGameInput(&video);

    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) == 1) {
        for (i = 0; i < SDL_arraysize(keys); ++i) {
            if (event.key.scancode == keys[i].scancode) {
                CHECK_INT(event.key.raw, keys[i].raw);
                if (event.key.down) {
                    ++down[i];
                } else {
                    ++up[i];
                }
            }
        }
    }
    for (i = 0; i < SDL_arraysize(keys); ++i) {
        CHECK_INT(up[i], keys[i].up);
        CHECK_INT(down[i], keys[i].down);
    }

    WIN_QuitGameInput(&video);
    CheckAllReleased();
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void slow_register_callback_does_not_block_init(void)
{
    Uint64 start, elapsed_ms;
    SDL_JoystickID *joysticks = NULL;
    int count = 0;
    int tries;

    fake_num_devices = 0;
    AddDevice(GameInputKindRawDeviceReport, USB_VENDOR_MADCATZ, USB_PRODUCT_MADCATZ_XB1_STRATOCASTER_GUITAR);
    fake_gameinput.register_delay_ms = 500;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

    start = SDL_GetTicks();
    REQUIRE(SDL_InitSubSystem(SDL_INIT_JOYSTICK));
    elapsed_ms = SDL_GetTicks() - start;
    /* Init must return quickly instead of stalling for the full 500ms GameInput RPC */
    CHECK(elapsed_ms < 350);

    /* Wait for background registration to deliver the device via hotplug update */
    for (tries = 0; tries < 100; ++tries) {
        SDL_UpdateJoysticks();
        joysticks = SDL_GetJoysticks(&count);
        if (count > 0) {
            break;
        }
        SDL_free(joysticks);
        joysticks = NULL;
        SDL_Delay(10);
    }
    REQUIRE(count == 1);
    SDL_free(joysticks);

    fake_gameinput.register_delay_ms = 0;
    SDL_Quit();
    CheckAllReleased();
    fake_num_devices = 0;
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "raw_reports_are_released", raw_reports_are_released },
        { "guitar_pickup_selector", guitar_pickup_selector },
        { "unplug_while_removing", unplug_while_removing },
        { "raw_scancode_of_released_keys", raw_scancode_of_released_keys },
        { "slow_register_callback_does_not_block_init", slow_register_callback_does_not_block_init },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
