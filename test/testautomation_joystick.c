/**
 * Joystick test suite
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "../src/joystick/usb_ids.h"
#include "../src/joystick/hidapi/SDL_hidapi_sinput.h"
#include "testautomation_memory.h"
#include "testautomation_suites.h"

/* ================= Test Case Implementation ================== */

/* Fixture */

/* Create a 32-bit writable surface for blitting tests */
static void SDLCALL joystickSetUp(void **arg)
{
    bool ret = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    SDLTest_AssertCheck(ret == true, "Check result from SDL_InitSubSystem(SDL_INIT_GAMEPAD)");
    if (!ret) {
        SDLTest_LogError("%s", SDL_GetError());
    }

    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
}

static void SDLCALL joystickTearDown(void *arg)
{
    SDL_ResetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);

    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}


/* Test case functions */

/**
 * Check virtual joystick creation
 *
 * \sa SDL_AttachVirtualJoystick
 */
static int SDLCALL joystick_testVirtual(void *arg)
{
    SDL_VirtualJoystickDesc desc;
    SDL_Joystick *joystick = NULL;
    SDL_Gamepad *gamepad = NULL;
    SDL_JoystickID device_id;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.vendor_id = USB_VENDOR_NVIDIA;
    desc.product_id = USB_PRODUCT_NVIDIA_SHIELD_CONTROLLER_V103;
    desc.name = "Virtual NVIDIA SHIELD Controller";
    device_id = SDL_AttachVirtualJoystick(&desc);
    SDLTest_AssertCheck(device_id > 0, "SDL_AttachVirtualJoystick() -> %" SDL_PRIu32 " (expected > 0)", device_id);
    SDLTest_AssertCheck(SDL_IsJoystickVirtual(device_id), "SDL_IsJoystickVirtual()");
    if (device_id > 0) {
        joystick = SDL_OpenJoystick(device_id);
        SDLTest_AssertCheck(joystick != NULL, "SDL_OpenJoystick()");
        if (joystick) {
            {
                const char *dname = SDL_GetJoystickName(joystick);
                SDLTest_AssertCheck(SDL_strcmp(dname, desc.name) == 0, "SDL_GetJoystickName() -> \"%s\" (expected \"%s\")", dname, desc.name);
            }
            {
                Uint16 vendor_id = SDL_GetJoystickVendor(joystick);
                SDLTest_AssertCheck(vendor_id == desc.vendor_id, "SDL_GetJoystickVendor() -> 0x%04x (expected 0x%04x)", vendor_id, desc.vendor_id);
            }
            {
                Uint16 product_id = SDL_GetJoystickProduct(joystick);
                SDLTest_AssertCheck(product_id == desc.product_id, "SDL_GetJoystickProduct() -> 0x%04x (expected 0x%04x)", product_id, desc.product_id);
            }
            {
                Uint16 product_version = SDL_GetJoystickProductVersion(joystick);
                SDLTest_AssertCheck(product_version == 0, "SDL_GetJoystickProductVersion() -> 0x%04x (expected 0x%04x)", product_version, 0u);
            }
            {
                Uint16 firmware_Version = SDL_GetJoystickFirmwareVersion(joystick);
                SDLTest_AssertCheck(firmware_Version == 0, "SDL_GetJoystickFirmwareVersion() -> 0x%04x (expected 0x%04x)", firmware_Version, 0u);
            }
            {
                const char *serial = SDL_GetJoystickSerial(joystick);
                SDLTest_AssertCheck(serial == NULL, "SDL_GetJoystickSerial() -> %s (expected %s)", serial, "(null)");
            }
            {
                SDL_JoystickType type = SDL_GetJoystickType(joystick);
                SDLTest_AssertCheck(type == desc.type, "SDL_GetJoystickType() -> %d (expected %d)", (int)type, (int)desc.type);
            }
            {
                Uint16 naxes = SDL_GetNumJoystickAxes(joystick);
                SDLTest_AssertCheck(naxes == desc.naxes, "SDL_GetNumJoystickAxes() -> 0x%04x (expected 0x%04x)", naxes, desc.naxes);
            }
            {
                int nballs = SDL_GetNumJoystickBalls(joystick);
                SDLTest_AssertCheck(nballs == 0, "SDL_GetNumJoystickBalls() -> %d (expected %d)", nballs, 0);
            }
            {
                int nhats = SDL_GetNumJoystickHats(joystick);
                SDLTest_AssertCheck(nhats == desc.nhats, "SDL_GetNumJoystickHats() -> %d (expected %d)", nhats, desc.nhats);
            }
            {
                int nbuttons = SDL_GetNumJoystickButtons(joystick);
                SDLTest_AssertCheck(nbuttons == desc.nbuttons, "SDL_GetNumJoystickButtons() -> %d (expected %d)", nbuttons, desc.nbuttons);
            }

            SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, true)");
            SDL_UpdateJoysticks();
            SDLTest_AssertCheck(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH) == true, "SDL_GetJoystickButton(SDL_GAMEPAD_BUTTON_SOUTH) == true");

            SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, false)");
            SDL_UpdateJoysticks();
            SDLTest_AssertCheck(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH) == false, "SDL_GetJoystickButton(SDL_GAMEPAD_BUTTON_SOUTH) == false");

            gamepad = SDL_OpenGamepad(SDL_GetJoystickID(joystick));
            SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad() succeeded");
            if (gamepad) {
                {
                    const char *name = SDL_GetGamepadName(gamepad);
                    SDLTest_AssertCheck(name && SDL_strcmp(name, desc.name) == 0, "SDL_GetGamepadName() -> \"%s\" (expected \"%s\")", name, desc.name);
                }
                {
                    Uint16 vendor_id = SDL_GetGamepadVendor(gamepad);
                    SDLTest_AssertCheck(vendor_id == desc.vendor_id, "SDL_GetGamepadVendor() -> 0x%04x (expected 0x%04x)", vendor_id, desc.vendor_id);
                }
                {
                    Uint16 product_id = SDL_GetGamepadProduct(gamepad);
                    SDLTest_AssertCheck(product_id == desc.product_id, "SDL_GetGamepadProduct() -> 0x%04x (expected 0x%04x)", product_id, desc.product_id);
                }

                /* Set an explicit mapping with a different name */
                SDL_SetGamepadMapping(SDL_GetJoystickID(joystick), "ff008316550900001072000000007601,Virtual Gamepad,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,paddle4:b19,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,");
                {
                    const char *name = SDL_GetGamepadName(gamepad);
                    SDLTest_AssertCheck(name && SDL_strcmp(name, "Virtual Gamepad") == 0, "SDL_GetGamepadName() ->\"%s\" (expected \"%s\")", name, "Virtual Gamepad");
                }
                {
                    SDL_GamepadButtonLabel label = SDL_GetGamepadButtonLabel(gamepad, SDL_GAMEPAD_BUTTON_SOUTH);
                    SDLTest_AssertCheck(label == SDL_GAMEPAD_BUTTON_LABEL_A, "SDL_GetGamepadButtonLabel(SDL_GAMEPAD_BUTTON_SOUTH) -> %d (expected %d [%s])",
                                        (int)label, SDL_GAMEPAD_BUTTON_LABEL_A, "SDL_GAMEPAD_BUTTON_LABEL_A");
                }
                SDLTest_AssertCheck(SDL_GetGamepadButtonLabel(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_A, "SDL_GetGamepadButtonLabel(SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_A");

                /* Set the south button and verify that the gamepad responds */
                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, true)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == true, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_SOUTH) == true");

                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, false)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == false, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_SOUTH) == false");

                /* Set an explicit mapping with legacy GameCube style buttons */
                SDL_SetGamepadMapping(SDL_GetJoystickID(joystick), "ff008316550900001072000000007601,Virtual Nintendo GameCube,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,paddle4:b19,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,hint:SDL_GAMECONTROLLER_USE_GAMECUBE_LABELS:=1,");
                {
                    const char *name = SDL_GetGamepadName(gamepad);
                    SDLTest_AssertCheck(name && SDL_strcmp(name, "Virtual Nintendo GameCube") == 0, "SDL_GetGamepadName() -> \"%s\" (expected \"%s\")", name, "Virtual Nintendo GameCube");
                }
                SDLTest_AssertCheck(SDL_GetGamepadButtonLabel(gamepad, SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_X, "SDL_GetGamepadButtonLabel(SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_X");

                /* Set the east button and verify that the gamepad responds, mapping "B" to the west button */
                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_EAST, true), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_EAST, true)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_WEST) == true, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_WEST) == true");

                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_EAST, false), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_EAST, false)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_WEST) == false, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_WEST) == false");

                /* Set an explicit mapping with legacy Nintendo style buttons */
                SDL_SetGamepadMapping(SDL_GetJoystickID(joystick), "ff008316550900001072000000007601,Virtual Nintendo Gamepad,a:b1,b:b0,x:b3,y:b2,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,paddle4:b19,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,hint:SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,");
                {
                    const char *name = SDL_GetGamepadName(gamepad);
                    SDLTest_AssertCheck(name && SDL_strcmp(name, "Virtual Nintendo Gamepad") == 0, "SDL_GetGamepadName() -> \"%s\" (expected \"%s\")", name, "Virtual Nintendo Gamepad");
                }
                SDLTest_AssertCheck(SDL_GetGamepadButtonLabel(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_B, "SDL_GetGamepadButtonLabel(SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_B");

                /* Set the south button and verify that the gamepad responds */
                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, true)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == true, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_SOUTH) == true");

                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, false)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == false, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_SOUTH) == false");

                /* Set an explicit mapping with PS4 style buttons */
                SDL_SetGamepadMapping(SDL_GetJoystickID(joystick), "ff008316550900001072000000007601,Virtual PS4 Gamepad,type:ps4,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,paddle4:b19,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,");
                {
                    const char *name = SDL_GetGamepadName(gamepad);
                    SDLTest_AssertCheck(SDL_strcmp(name, "Virtual PS4 Gamepad") == 0, "SDL_GetGamepadName() -> \"%s\" (expected \"%s\")", name, "Virtual PS4 Gamepad");
                }
                SDLTest_AssertCheck(SDL_GetGamepadButtonLabel(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_CROSS, "SDL_GetGamepadButtonLabel(SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_CROSS");

                /* Set the south button and verify that the gamepad responds */
                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, true)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == true, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_SOUTH) == true");

                SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "SDL_SetJoystickVirtualButton(SDL_GAMEPAD_BUTTON_SOUTH, false)");
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == false, "SDL_GetGamepadButton(SDL_GAMEPAD_BUTTON_SOUTH) == false");

                SDL_CloseGamepad(gamepad);
            }

            SDL_CloseJoystick(joystick);
        }
        SDLTest_AssertCheck(SDL_DetachVirtualJoystick(device_id), "SDL_DetachVirtualJoystick()");
    }
    SDLTest_AssertCheck(!SDL_IsJoystickVirtual(device_id), "!SDL_IsJoystickVirtual()");

    return TEST_COMPLETED;
}

/**
 * Check gamepad mappings
 */
static int SDLCALL joystick_testMappings(void *arg)
{
    SDL_VirtualJoystickDesc desc;
    SDL_Gamepad *gamepad = NULL;
    SDL_JoystickID device_id;

    /* Add a mapping for the virtual controller in advance */
    SDL_AddGamepadMapping("ff000000550900001472000000007601,Virtual Gamepad,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,paddle4:b19,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,");

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.vendor_id = USB_VENDOR_NVIDIA;
    desc.product_id = USB_PRODUCT_NVIDIA_SHIELD_CONTROLLER_V104;
    desc.name = "Virtual NVIDIA SHIELD Controller";
    device_id = SDL_AttachVirtualJoystick(&desc);
    SDLTest_AssertCheck(device_id > 0, "SDL_AttachVirtualJoystick() -> %" SDL_PRIu32 " (expected > 0)", device_id);
    SDLTest_AssertCheck(SDL_IsJoystickVirtual(device_id), "SDL_IsJoystickVirtual()");

    gamepad = SDL_OpenGamepad(device_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad() succeeded");
    if (gamepad) {
        /* Verify that the gamepad picked up the predefined mapping */
        {
            const char *name = SDL_GetGamepadName(gamepad);
            SDLTest_AssertCheck(name && SDL_strcmp(name, "Virtual Gamepad") == 0, "SDL_GetGamepadName() ->\"%s\" (expected \"%s\")", name, "Virtual Gamepad");
        }

        /* Verify that the gamepad picks up a new mapping with no CRC */
        SDL_AddGamepadMapping("ff000000550900001472000000007601,Virtual Gamepad V2,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,paddle4:b19,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,");
        {
            const char *name = SDL_GetGamepadName(gamepad);
            SDLTest_AssertCheck(name && SDL_strcmp(name, "Virtual Gamepad V2") == 0, "SDL_GetGamepadName() ->\"%s\" (expected \"%s\")", name, "Virtual Gamepad V2");
        }

        /* Verify that the gamepad picks up a new mapping with valid CRC */
        SDL_AddGamepadMapping("ff008316550900001472000000007601,Virtual Gamepad V3,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,paddle4:b19,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,");
        {
            const char *name = SDL_GetGamepadName(gamepad);
            SDLTest_AssertCheck(name && SDL_strcmp(name, "Virtual Gamepad V3") == 0, "SDL_GetGamepadName() ->\"%s\" (expected \"%s\")", name, "Virtual Gamepad V3");
        }

        SDL_CloseGamepad(gamepad);
    }
    SDLTest_AssertCheck(SDL_DetachVirtualJoystick(device_id), "SDL_DetachVirtualJoystick()");

    /* Try matching mappings with a new CRC */
    desc.name = "Virtual NVIDIA SHIELD Controller V2";
    device_id = SDL_AttachVirtualJoystick(&desc);
    SDLTest_AssertCheck(device_id > 0, "SDL_AttachVirtualJoystick() -> %" SDL_PRIu32 " (expected > 0)", device_id);
    SDLTest_AssertCheck(SDL_IsJoystickVirtual(device_id), "SDL_IsJoystickVirtual()");

    gamepad = SDL_OpenGamepad(device_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad() succeeded");
    if (gamepad) {
        {
            const char *name = SDL_GetGamepadName(gamepad);
            SDLTest_AssertCheck(name && SDL_strcmp(name, "Virtual Gamepad V2") == 0, "SDL_GetGamepadName() ->\"%s\" (expected \"%s\")", name, "Virtual Gamepad V2");
        }
        SDL_CloseGamepad(gamepad);
    }
    SDLTest_AssertCheck(SDL_DetachVirtualJoystick(device_id), "SDL_DetachVirtualJoystick()");

    return TEST_COMPLETED;
}

/* Pin behavior of GamepadType and button labels; mappings shouldn't drift except intentionally. */

/* Attach a fake joystick with the given VID/PID so that SDL itself parses the
 * mapping and we can query the result through the public gamepad API. */
static SDL_Gamepad *OpenVirtualGamepadWithMapping(Uint16 vendor, Uint16 product, const char *mapping, SDL_JoystickID *device_id)
{
    SDL_VirtualJoystickDesc desc;
    SDL_Gamepad *gamepad = NULL;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.nhats = 1;
    desc.vendor_id = vendor;
    desc.product_id = product;
    desc.name = "Test Gamepad";
    *device_id = SDL_AttachVirtualJoystick(&desc);
    if (*device_id > 0 && SDL_SetGamepadMapping(*device_id, mapping)) {
        gamepad = SDL_OpenGamepad(*device_id);
    }
    return gamepad;
}

static void CloseVirtualGamepad(SDL_Gamepad *gamepad, SDL_JoystickID device_id)
{
    if (gamepad) {
        SDL_CloseGamepad(gamepad);
    }
    if (device_id > 0) {
        SDL_DetachVirtualJoystick(device_id);
    }
}

/* Get the label of the gamepad button that `jbutton` maps to */
static bool GetLabelForJoystickButton(SDL_Gamepad *gamepad, int jbutton, SDL_GamepadButtonLabel *label)
{
    int i, count = 0;
    SDL_GamepadBinding **bindings = SDL_GetGamepadBindings(gamepad, &count);
    bool found = false;

    if (bindings) {
        for (i = 0; i < count; ++i) {
            if (bindings[i]->input_type == SDL_GAMEPAD_BINDTYPE_BUTTON &&
                bindings[i]->input.button == jbutton &&
                bindings[i]->output_type == SDL_GAMEPAD_BINDTYPE_BUTTON) {
                *label = SDL_GetGamepadButtonLabel(gamepad, bindings[i]->output.button);
                found = true;
                break;
            }
        }
        SDL_free(bindings);
    }
    return found;
}

/**
 * Test gamepad type detection from VID/PID/name
 */
static int SDLCALL joystick_testGamepadTypeForVIDPID(void *arg)
{
    static const struct {
        Uint16 vendor;
        Uint16 product;
        const char *name;
        SDL_GamepadType expected_type;
    } vectors[] = {
        /* (Some) official Xbox controllers */
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX360_XUSB_CONTROLLER, "Xbox 360 Controller", SDL_GAMEPAD_TYPE_XBOX360 },
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX360_WIRED_CONTROLLER, "Xbox 360 Controller", SDL_GAMEPAD_TYPE_XBOX360 },
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX360_WIRELESS_RECEIVER, "Xbox 360 Wireless Controller", SDL_GAMEPAD_TYPE_XBOX360 },
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX_ONE_ADAPTIVE_BLUETOOTH, "Xbox Adaptive Controller", SDL_GAMEPAD_TYPE_XBOXONE },
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX_ONE_ELITE_SERIES_1, "Xbox One Elite Controller", SDL_GAMEPAD_TYPE_XBOXONE },
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX_ONE_ELITE_SERIES_2_BLE, "Xbox One Elite 2 Controller", SDL_GAMEPAD_TYPE_XBOXONE },
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX_ONE_S, "Xbox One S Controller", SDL_GAMEPAD_TYPE_XBOXONE },
        { USB_VENDOR_MICROSOFT, USB_PRODUCT_XBOX_ONE_XBOXGIP_CONTROLLER, "Xbox One Controller", SDL_GAMEPAD_TYPE_XBOXONE },

        /* Official PlayStation controllers */
        { USB_VENDOR_SONY, USB_PRODUCT_SONY_DS3, "PS3 Controller", SDL_GAMEPAD_TYPE_PS3 },
        { USB_VENDOR_SONY, USB_PRODUCT_SONY_DS4, "PS4 Controller", SDL_GAMEPAD_TYPE_PS4 },
        { USB_VENDOR_SONY, USB_PRODUCT_SONY_DS4_DONGLE, "PS4 Controller", SDL_GAMEPAD_TYPE_PS4 },
        { USB_VENDOR_SONY, USB_PRODUCT_SONY_DS4_SLIM, "PS4 Controller", SDL_GAMEPAD_TYPE_PS4 },
        { USB_VENDOR_SONY, USB_PRODUCT_SONY_DS4_STRIKEPAD, "PS4 Controller", SDL_GAMEPAD_TYPE_PS4 },
        { USB_VENDOR_SONY, USB_PRODUCT_SONY_DS5, "DualSense Wireless Controller", SDL_GAMEPAD_TYPE_PS5 },
        { USB_VENDOR_SONY, USB_PRODUCT_SONY_DS5_EDGE, "DualSense Edge Wireless Controller", SDL_GAMEPAD_TYPE_PS5 },

        /* Official Nintendo controllers */
        /* TODO -- SNES, NES, Wii-U */
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_N64_CONTROLLER, "Nintendo N64 Controller", SDL_GAMEPAD_TYPE_N64 },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_GAMECUBE_ADAPTER, "Nintendo GameCube Adapter", SDL_GAMEPAD_TYPE_GAMECUBE },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_WII_REMOTE, "Wii Remote", SDL_GAMEPAD_TYPE_WII },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_WII_REMOTE2, "Wii Remote Plus", SDL_GAMEPAD_TYPE_WII },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_JOYCON_LEFT, "Joy-Con (L)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_JOYCON_RIGHT, "Joy-Con (R)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_JOYCON_PAIR, "Joy-Con (L/R)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_JOYCON_GRIP, "Joy-Con (L)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_JOYCON_GRIP, "Joy-Con L+R", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_JOYCON_GRIP, "Joy-Con (R)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_PRO, "Nintendo Switch Pro Controller", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SEGA_GENESIS_CONTROLLER, "Nintendo SEGA Genesis Controller", SDL_GAMEPAD_TYPE_SEGA_GENESIS },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_JOYCON_LEFT, "Joy-Con 2 (L)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_JOYCON_RIGHT, "Joy-Con 2 (R)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_JOYCON_PAIR, "Joy-Con 2 (L/R)", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_PRO, "Nintendo Switch 2 Pro Controller", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO },
        { USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_GAMECUBE_CONTROLLER, "Nintendo GameCube Controller", SDL_GAMEPAD_TYPE_GAMECUBE },

        /* Misc. */
        { 0, 0, "Nintendo Wireless Gamepad", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO },
        { USB_VENDOR_8BITDO, USB_PRODUCT_8BITDO_SF30_PRO, "8BitDo SF30 Pro", SDL_GAMEPAD_TYPE_STANDARD },
        { USB_VENDOR_8BITDO, 0x2002, "8BitDo Ultimate Wired Controller for Xbox", SDL_GAMEPAD_TYPE_XBOXONE },
        { 0x28de, 0x1205, "Steam Deck", SDL_GAMEPAD_TYPE_STEAM },
    };

    for (int i = 0; i < (int)SDL_arraysize(vectors); ++i) {
        SDL_VirtualJoystickDesc desc;
        SDL_JoystickID device_id;
        SDL_GamepadType real_type, type;

        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.vendor_id = vectors[i].vendor;
        desc.product_id = vectors[i].product;
        desc.name = vectors[i].name;
        device_id = SDL_AttachVirtualJoystick(&desc);
        SDLTest_AssertCheck(device_id > 0, "SDL_AttachVirtualJoystick() -> %" SDL_PRIu32 " (expected > 0)", device_id);
        if (device_id == 0) {
            continue;
        }

        real_type = SDL_GetRealGamepadTypeForID(device_id);
        SDLTest_AssertCheck(real_type == vectors[i].expected_type,
            "SDL_GetRealGamepadTypeForID() for %04x:%04x \"%s\" -> %d (expected %d)",
            vectors[i].vendor, vectors[i].product, vectors[i].name, (int)real_type, (int)vectors[i].expected_type);

        type = SDL_GetGamepadTypeForID(device_id);
        SDLTest_AssertCheck(type == vectors[i].expected_type,
            "SDL_GetGamepadTypeForID() for %04x:%04x \"%s\" -> %d (expected %d)",
            vectors[i].vendor, vectors[i].product, vectors[i].name, (int)type, (int)vectors[i].expected_type);

        SDL_DetachVirtualJoystick(device_id);
    }

    return TEST_COMPLETED;
}

#define SINPUT_TEST_VERSION SINPUT_PACK_VERSION( \
    SINPUT_MISCSTYLE_NONE,        \
    SINPUT_TOUCHSTYLE_NONE,       \
    SINPUT_METASTYLE_BACKGUIDE,   \
    SINPUT_PADDLESTYLE_NONE,      \
    SINPUT_TRIGGERSTYLE_ANALOG,   \
    SINPUT_BUMPERSTYLE_TWO,       \
    SINPUT_ANALOGSTYLE_LEFTRIGHT)

#define USB_VENDOR_RASPBERRYPI_TEST                0x2e8a
#define USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST 0x10c6

/**
 * Check gamepad types and button labels for various guids.
 */
static int SDLCALL joystick_testGamepadMappingForCraftedGUID(void *arg)
{
    static const struct {
        const char *desc;
        Uint16 bus;
        Uint16 vendor;
        Uint16 product;
        Uint16 version;
        Uint8 driver_signature;
        Uint8 driver_data;
        SDL_GamepadType expected_type;
        int jbutton;
        SDL_GamepadButtonLabel expected_label;
    } vectors[] = {
        /* HIDAPI / Nintendo (see SDL_hidapi_nintendo.h) */
        { "GameCube adapter", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_GAMECUBE_ADAPTER, 0, 'h', 0, SDL_GAMEPAD_TYPE_GAMECUBE, 0, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "GameCube adapter", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_GAMECUBE_ADAPTER, 0, 'h', 0, SDL_GAMEPAD_TYPE_GAMECUBE, 2, SDL_GAMEPAD_BUTTON_LABEL_X },
        { "GameCube adapter", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_GAMECUBE_ADAPTER, 0, 'h', 0, SDL_GAMEPAD_TYPE_GAMECUBE, 1, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "Switch 2 GameCube", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_GAMECUBE_CONTROLLER, 0, 'h', 0, SDL_GAMEPAD_TYPE_GAMECUBE, 1, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "Switch 2 Pro", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_PRO, 0, 'h', 0, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 0, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "Switch 2 Joy-Con pair", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH2_JOYCON_PAIR, 0, 'h', 0, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR, 0, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "NSO N64", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_N64_CONTROLLER, 0, 'h', 12 /* N64 */, SDL_GAMEPAD_TYPE_N64, 0, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "NSO N64", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_N64_CONTROLLER, 0, 'h', 12 /* N64 */, SDL_GAMEPAD_TYPE_N64, 1, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "NSO SEGA Genesis", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SEGA_GENESIS_CONTROLLER, 0, 'h', 13 /* Genesis */, SDL_GAMEPAD_TYPE_SEGA_GENESIS, 0, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "Joy-Con (L) mini gamepad mode", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_JOYCON_LEFT, 0, 'h', 1 /* JoyConLeft */, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT, 0, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "Wii Remote", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_WII_REMOTE, 0, 'h', 128 /* WiiExtension None */, SDL_GAMEPAD_TYPE_WII, 0, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "Switch Pro", 0x03, USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_SWITCH_PRO, 0, 'h', 3 /* ProController */, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 0, SDL_GAMEPAD_BUTTON_LABEL_B },

        /* HIDAPI / Misc. */
        { "8BitDo SF30 Pro (USB)", 0x03, USB_VENDOR_8BITDO, USB_PRODUCT_8BITDO_SF30_PRO, 0, 'h', 0, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 1, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "8BitDo SF30 Pro (USB)", 0x03, USB_VENDOR_8BITDO, USB_PRODUCT_8BITDO_SF30_PRO, 0, 'h', 0, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 3, SDL_GAMEPAD_BUTTON_LABEL_Y },

        /* HIDAPI / Valve */
        { "Steam Deck", 0x03, 0x28de, 0x1205, 0, 'h', 0, SDL_GAMEPAD_TYPE_STEAM, 0, SDL_GAMEPAD_BUTTON_LABEL_A },

        /* HIDAPI / SInput */
        { "SInput abxy face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 1 << 5, SDL_GAMEPAD_TYPE_STANDARD, 0, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "SInput abxy face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 1 << 5, SDL_GAMEPAD_TYPE_STANDARD, 1, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "SInput abxy face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 1 << 5, SDL_GAMEPAD_TYPE_STANDARD, 2, SDL_GAMEPAD_BUTTON_LABEL_X },
        { "SInput abxy face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 1 << 5, SDL_GAMEPAD_TYPE_STANDARD, 3, SDL_GAMEPAD_BUTTON_LABEL_Y },
        { "SInput axby face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 2 << 5, SDL_GAMEPAD_TYPE_GAMECUBE, 0, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "SInput axby face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 2 << 5, SDL_GAMEPAD_TYPE_GAMECUBE, 1, SDL_GAMEPAD_BUTTON_LABEL_X },
        { "SInput axby face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 2 << 5, SDL_GAMEPAD_TYPE_GAMECUBE, 2, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "SInput axby face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 2 << 5, SDL_GAMEPAD_TYPE_GAMECUBE, 3, SDL_GAMEPAD_BUTTON_LABEL_Y },
        { "SInput bayx face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 3 << 5, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 0, SDL_GAMEPAD_BUTTON_LABEL_B },
        { "SInput bayx face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 3 << 5, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 1, SDL_GAMEPAD_BUTTON_LABEL_A },
        { "SInput bayx face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 3 << 5, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 2, SDL_GAMEPAD_BUTTON_LABEL_Y },
        { "SInput bayx face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 3 << 5, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 3, SDL_GAMEPAD_BUTTON_LABEL_X },
        { "SInput sony face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 4 << 5, SDL_GAMEPAD_TYPE_PS3, 0, SDL_GAMEPAD_BUTTON_LABEL_CROSS },
        { "SInput sony face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 4 << 5, SDL_GAMEPAD_TYPE_PS3, 1, SDL_GAMEPAD_BUTTON_LABEL_CIRCLE },
        { "SInput sony face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 4 << 5, SDL_GAMEPAD_TYPE_PS3, 2, SDL_GAMEPAD_BUTTON_LABEL_SQUARE },
        { "SInput sony face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 4 << 5, SDL_GAMEPAD_TYPE_PS3, 3, SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE },
        { "SInput dflt face style", 0x03, USB_VENDOR_RASPBERRYPI_TEST, USB_PRODUCT_HANDHELDLEGEND_SINPUT_GENERIC_TEST, SINPUT_TEST_VERSION, 'h', 0 << 5, SDL_GAMEPAD_TYPE_STANDARD, 0, SDL_GAMEPAD_BUTTON_LABEL_A },
    };

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_VERTICAL_JOY_CONS, "0");

    for (int i = 0; i < (int)SDL_arraysize(vectors); ++i) {
        /* Make a guid for the given test-case gamepad. (Carbon copy of what SDL_CreateJoystickGUID()
         * produces for a nonzero vendor, modulo some fields we don't care about.) */
        SDL_GUID guid;
        Uint16 *guid16 = (Uint16 *)guid.data;
        SDL_JoystickID device_id = 0;
        SDL_Gamepad *gamepad;

        SDL_zero(guid);
        /* Byteswap so devices get the same GUID on little/big endian platforms */
        *guid16++ = SDL_Swap16LE(vectors[i].bus);
        *guid16++ = 0; /* (the name CRC would go here) */
        *guid16++ = SDL_Swap16LE(vectors[i].vendor);
        *guid16++ = 0;
        *guid16++ = SDL_Swap16LE(vectors[i].product);
        *guid16++ = 0;
        *guid16++ = SDL_Swap16LE(vectors[i].version);
        guid.data[14] = vectors[i].driver_signature;
        guid.data[15] = vectors[i].driver_data;

        /* ...get its mapping... */
        char *mapping = SDL_GetGamepadMappingForGUID(guid);
        SDLTest_AssertCheck(mapping != NULL, "SDL_GetGamepadMappingForGUID() for %s", vectors[i].desc);
        if (!mapping) {
            continue;
        }

        /* ...make a fake gamepad with this mapping... */
        gamepad = OpenVirtualGamepadWithMapping(vectors[i].vendor, vectors[i].product, mapping, &device_id);
        SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with the mapping for %s", vectors[i].desc);
        if (gamepad) {
            SDL_GamepadType type = SDL_GetGamepadType(gamepad);
            SDL_GamepadButtonLabel label = SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
            bool found;

            /* ...does it end up with the right gamepad-type? */
            SDLTest_AssertCheck(type == vectors[i].expected_type,
                "SDL_GetGamepadType() for %s -> %d (expected %d)",
                vectors[i].desc, (int)type, (int)vectors[i].expected_type);

            found = GetLabelForJoystickButton(gamepad, vectors[i].jbutton, &label);

            /* ...is there a gamepad button for this joystick button at all? */
            SDLTest_AssertCheck(found, "Joystick button %d of %s is bound to a gamepad button", vectors[i].jbutton, vectors[i].desc);
            if (found) {
                /* ...and is it bound to the expected gamepad button? */
                SDLTest_AssertCheck(
                    label == vectors[i].expected_label,
                    "Label for joystick button %d of %s -> %d (expected %d)",
                    vectors[i].jbutton, vectors[i].desc, (int)label, (int)vectors[i].expected_label);
            }
        }
        CloseVirtualGamepad(gamepad, device_id);
        SDL_free(mapping);
    }

    SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI_VERTICAL_JOY_CONS);

    return TEST_COMPLETED;
}

/**
 * Missing joystick axes must not become half-pressed gamepad triggers.
 */
static int SDLCALL joystick_testMissingAxes(void *arg)
{
    SDL_VirtualJoystickDesc joystick_desc;
    SDL_JoystickID joystick_id = 0;
    SDL_Gamepad *gamepad = NULL;
    SDL_Joystick *joystick = NULL;
    char guid_string[33] = {0};
    char mapping_string[256] = {0};

    SDL_INIT_INTERFACE(&joystick_desc);
    joystick_desc.type = SDL_JOYSTICK_TYPE_FLIGHT_STICK;
    joystick_desc.naxes = 2;
    joystick_desc.nbuttons = 2;
    joystick_desc.name = "Virtual two-axis joystick";
    joystick_id = SDL_AttachVirtualJoystick(&joystick_desc);
    SDLTest_AssertCheck(joystick_id != 0, "SDL_AttachVirtualJoystick()");
    if (!joystick_id) {
        return TEST_ABORTED;
    }

    SDL_GUIDToString(SDL_GetJoystickGUIDForID(joystick_id), guid_string, sizeof(guid_string));
    /* Axis 2 is the first invalid index; axis 5 matches the DOS fallback mapping.
     * A second right-trigger binding checks that valid bindings are still read. */
    SDL_snprintf(mapping_string, sizeof(mapping_string),
                 "%s,Virtual two-axis joystick,leftx:a0,lefty:a1,a:b0,"
                 "lefttrigger:a2,righttrigger:a5,righttrigger:b1,", guid_string);
    SDLTest_AssertCheck(SDL_SetGamepadMapping(joystick_id, mapping_string), "SDL_SetGamepadMapping()");
    gamepad = SDL_OpenGamepad(joystick_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");
    if (gamepad) {
        joystick = SDL_GetGamepadJoystick(gamepad);
        SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) == 0,
                            "Missing left trigger is released");
        SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == 0,
                            "Missing right trigger is released");

        SDLTest_AssertCheck(SDL_SetJoystickVirtualAxis(joystick, 0, -16384), "Set X axis");
        SDLTest_AssertCheck(SDL_SetJoystickVirtualAxis(joystick, 1, 16384), "Set Y axis");
        SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, 0, true), "Press button 0");
        SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, 1, true), "Press button 1");
        SDL_UpdateJoysticks();
        SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX) == -16384, "X axis is unchanged");
        SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY) == 16384, "Y axis is unchanged");
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH), "Button 0 is pressed");
        SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == SDL_JOYSTICK_AXIS_MAX,
                            "Valid button binding works after a missing axis");
        SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) == 0,
                            "Missing left trigger stays released while other controls move");

        SDLTest_AssertCheck(SDL_SetJoystickVirtualButton(joystick, 1, false), "Release button 1");
        SDL_UpdateJoysticks();
        SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == 0,
                            "Right trigger returns to released");
        SDL_CloseGamepad(gamepad);
    }
    SDLTest_AssertCheck(SDL_DetachVirtualJoystick(joystick_id), "SDL_DetachVirtualJoystick()");
    return TEST_COMPLETED;
}

/**
 * Mappings with axis and button numbers that are too large.
 */
static int SDLCALL joystick_testMappingHugeNumbers(void *arg)
{
    static const SDL_GamepadButton ignored_buttons[] = {
        SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_GUIDE
    };
    SDL_JoystickID device_id = 0;
    SDL_Gamepad *gamepad;
    SDL_GamepadBinding **bindings;
    int i, count = 0;

    /* On most systems 4294967295 is -1 and 4294967296 is 0 when they are stored in an int */
    gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678,
                                            "*,Huge numbers,a:b0,b:b4294967295,x:a4294967295,y:b4294967296,back:b4294966296,guide:b99999999999999999999,"
                                            "start:b255,lefttrigger:a4294967295,righttrigger:a5,", &device_id);
    SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with huge numbers in the mapping");
    if (gamepad) {
        bindings = SDL_GetGamepadBindings(gamepad, &count);
        SDLTest_AssertCheck(bindings != NULL, "SDL_GetGamepadBindings()");
        for (i = 0; bindings && i < count; ++i) {
            const bool is_axis = (bindings[i]->input_type == SDL_GAMEPAD_BINDTYPE_AXIS);
            const int number = is_axis ? bindings[i]->input.axis.axis : bindings[i]->input.button;
            SDLTest_AssertCheck(number >= 0 && number <= 255, "Binding %d uses joystick %s %d (expected 0 to 255)", i, is_axis ? "axis" : "button", number);
        }
        SDL_free(bindings);

        for (i = 0; i < (int)SDL_arraysize(ignored_buttons); ++i) {
            const char *name = SDL_GetGamepadStringForButton(ignored_buttons[i]);
            SDLTest_AssertCheck(!SDL_GamepadHasButton(gamepad, ignored_buttons[i]), "Button \"%s\" should not be bound", name);
            SDLTest_AssertCheck(!SDL_GetGamepadButton(gamepad, ignored_buttons[i]), "Button \"%s\" should not be pressed", name);
        }
        SDLTest_AssertCheck(!SDL_GamepadHasAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER), "The left trigger should not be bound");

        SDLTest_AssertCheck(SDL_GamepadHasButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH), "Button \"a\" should be bound");
        SDLTest_AssertCheck(SDL_GamepadHasButton(gamepad, SDL_GAMEPAD_BUTTON_START), "Button \"start\" should be bound");
        SDLTest_AssertCheck(SDL_GamepadHasAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), "The right trigger should be bound");
    }
    CloseVirtualGamepad(gamepad, device_id);

    return TEST_COMPLETED;
}

/* Attach a joystick with 6 axes, 16 buttons and a hat. It is a gamepad if it has the type for that, or once there is a mapping for it. */
static SDL_JoystickID AttachVirtualDevice(SDL_JoystickType type)
{
    SDL_VirtualJoystickDesc desc;

    SDL_INIT_INTERFACE(&desc);
    desc.type = (Uint16)type;
    desc.naxes = 6;
    desc.nbuttons = 16;
    desc.nhats = 1;
    desc.vendor_id = 0x1234;
    desc.product_id = 0x5678;
    desc.name = "Test Device";
    return SDL_AttachVirtualJoystick(&desc);
}

/* Add a mapping to the database, `mapping` is the part after the GUID */
static int AddMappingForGUID(SDL_GUID guid, const char *mapping)
{
    char guid_string[33];
    char *string = NULL;
    int result = -1;

    SDL_GUIDToString(guid, guid_string, sizeof(guid_string));
    if (SDL_asprintf(&string, "%s,%s", guid_string, mapping) >= 0) {
        result = SDL_AddGamepadMapping(string);
        SDL_free(string);
    }
    return result;
}

/**
 * An open gamepad stays usable when the mapping database is reset.
 *
 * \sa SDL_ReloadGamepadMappings
 */
static int SDLCALL joystick_testReloadMappingsWithOpenGamepad(void *arg)
{
    int i;

    /* First with a mapping that SDL creates for the device, then with one that is gone after the reload */
    for (i = 0; i < 2; ++i) {
        const char *desc = (i == 0) ? "automatic mapping" : "added mapping";
        SDL_JoystickID device_id = AttachVirtualDevice((i == 0) ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_FLIGHT_STICK);
        SDL_Gamepad *gamepad;
        char *old_name = NULL, *old_mapping = NULL, *mapping;
        const char *name;

        SDLTest_AssertCheck(device_id != 0, "SDL_AttachVirtualJoystick()");
        if (i == 1) {
            /* Emscripten falls back to its built-in mapping when the custom one is removed. */
            if (SDL_IsGamepad(device_id)) {
                SDL_Gamepad *original = SDL_OpenGamepad(device_id);
                SDLTest_AssertCheck(original != NULL, "Open the device with its original mapping");
                if (original) {
                    name = SDL_GetGamepadName(original);
                    old_mapping = SDL_GetGamepadMapping(original);
                    SDLTest_AssertCheck(old_mapping != NULL, "Read the fallback mapping");
                    if (old_mapping) {
                        old_name = SDL_strdup(name ? name : "");
                    }
                    SDL_CloseGamepad(original);
                }
            }
            AddMappingForGUID(SDL_GetJoystickGUIDForID(device_id), "Custom Gamepad Name,a:b3,b:b1,start:b2,");
        }
        gamepad = SDL_OpenGamepad(device_id);
        SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad() with an %s", desc);
        if (gamepad) {
            if (!old_mapping) {
                name = SDL_GetGamepadName(gamepad);
                old_name = SDL_strdup(name ? name : "");
                old_mapping = SDL_GetGamepadMapping(gamepad);
            }

            SDLTest_AssertCheck(SDL_ReloadGamepadMappings(), "SDL_ReloadGamepadMappings()");
            SDLTest_AssertCheck(SDL_GamepadConnected(gamepad), "The gamepad should still be connected");

            name = SDL_GetGamepadName(gamepad);
            SDLTest_AssertCheck(name && old_name && SDL_strcmp(name, old_name) == 0, "Name with an %s -> \"%s\" (expected \"%s\")", desc, name, old_name);
            mapping = SDL_GetGamepadMapping(gamepad);
            SDLTest_AssertCheck(mapping && old_mapping && SDL_strcmp(mapping, old_mapping) == 0, "Mapping with an %s -> \"%s\" (expected \"%s\")", desc, mapping, old_mapping);
            SDL_free(mapping);
        }
        SDL_free(old_mapping);
        SDL_free(old_name);
        CloseVirtualGamepad(gamepad, device_id);
    }

    return TEST_COMPLETED;
}

/**
 * A gamepad that was unplugged stays usable until it is closed, even if its mapping changes.
 */
static int SDLCALL joystick_testChangeMappingOfUnpluggedGamepad(void *arg)
{
    SDL_JoystickID device_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_FLIGHT_STICK);
    const SDL_GUID guid = SDL_GetJoystickGUIDForID(device_id);
    SDL_Gamepad *gamepad;
    const char *name;
    char *mapping;

    SDLTest_AssertCheck(AddMappingForGUID(guid, "First Gamepad Name,a:b0,b:b1,") == 1, "Add a mapping");
    gamepad = SDL_OpenGamepad(device_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");
    SDLTest_AssertCheck(SDL_DetachVirtualJoystick(device_id), "SDL_DetachVirtualJoystick()");
    if (gamepad) {
        name = SDL_GetGamepadName(gamepad);
        SDLTest_AssertCheck(name && SDL_strcmp(name, "First Gamepad Name") == 0, "Name after unplugging -> \"%s\"", name);

        SDLTest_AssertCheck(AddMappingForGUID(guid, "Second Gamepad Name,a:b1,b:b0,") == 0, "Update the mapping");
        name = SDL_GetGamepadName(gamepad);
        SDLTest_AssertCheck(name && (SDL_strcmp(name, "First Gamepad Name") == 0 || SDL_strcmp(name, "Second Gamepad Name") == 0),
                            "Name after updating the mapping -> \"%s\" (expected the first or the second name)", name);

        SDLTest_AssertCheck(SDL_ReloadGamepadMappings(), "SDL_ReloadGamepadMappings()");
        name = SDL_GetGamepadName(gamepad);
        SDLTest_AssertCheck(name && (SDL_strcmp(name, "First Gamepad Name") == 0 || SDL_strcmp(name, "Second Gamepad Name") == 0),
                            "Name after reloading the mappings -> \"%s\" (expected the first or the second name)", name);
        mapping = SDL_GetGamepadMapping(gamepad);
        SDLTest_AssertCheck(mapping && SDL_strstr(mapping, " Gamepad Name,a:b") != NULL, "Mapping after reloading the mappings -> \"%s\"", mapping);
        SDL_free(mapping);

        SDL_CloseGamepad(gamepad);
    }

    return TEST_COMPLETED;
}

/**
 * A default mapping of the app is gone when the mapping database is reset.
 *
 * \sa SDL_ReloadGamepadMappings
 */
static int SDLCALL joystick_testReloadMappingsWithDefaultMapping(void *arg)
{
#ifdef SDL_PLATFORM_EMSCRIPTEN
    SDLTest_Log("The mapping database has a default mapping on this platform");
    return TEST_SKIPPED;
#else
    SDL_JoystickID device_id;
    char *mapping;

    SDLTest_AssertCheck(SDL_AddGamepadMapping("default,Default Gamepad Name,a:b0,b:b1,") == 1, "Add a default mapping");
    device_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_FLIGHT_STICK);
    SDLTest_AssertCheck(SDL_IsGamepad(device_id), "A joystick should be a gamepad with a default mapping");
    SDL_DetachVirtualJoystick(device_id);

    SDLTest_AssertCheck(SDL_ReloadGamepadMappings(), "SDL_ReloadGamepadMappings()");
    device_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_FLIGHT_STICK);
    SDLTest_AssertCheck(device_id != 0, "SDL_AttachVirtualJoystick()");
    SDLTest_AssertCheck(!SDL_IsGamepad(device_id), "A joystick should not be a gamepad without the default mapping");
    mapping = SDL_GetGamepadMappingForID(device_id);
    SDLTest_AssertCheck(mapping == NULL, "Mapping of the joystick -> \"%s\" (expected none)", mapping);
    SDL_free(mapping);
    SDL_DetachVirtualJoystick(device_id);

    return TEST_COMPLETED;
#endif
}

/**
 * Elements of a mapping can have up to 127 characters.
 */
static int SDLCALL joystick_testMappingLongElement(void *arg)
{
    int length;

    for (length = 126; length <= 129; ++length) {
        const bool valid = (length <= 127);
        SDL_JoystickID device_id = 0;
        SDL_Gamepad *gamepad;
        char mapping[256];
        size_t start;
        bool has_button;

        /* The number has leading zeros: a:b000[...]0001 */
        SDL_strlcpy(mapping, "*,Long element,a:b", sizeof(mapping));
        start = SDL_strlen(mapping);
        SDL_memset(&mapping[start], '0', length - 2);
        SDL_strlcpy(&mapping[start + length - 2], "1,", sizeof(mapping) - (start + length - 2));

        gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678, mapping, &device_id);
        SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with an element of %d characters in the mapping", length);
        if (gamepad) {
            has_button = SDL_GamepadHasButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH);
            SDLTest_AssertCheck(has_button == valid, "Button \"a\" with an element of %d characters is %s (expected %s)", length, has_button ? "bound" : "ignored", valid ? "bound" : "ignored");
        }
        CloseVirtualGamepad(gamepad, device_id);
    }

    return TEST_COMPLETED;
}

/**
 * Adding a mapping fails without a crash if there is no memory for it.
 */
static int SDLCALL joystick_testMappingAllocationFailure(void *arg)
{
    SDL_JoystickID device_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_FLIGHT_STICK);
    const SDL_GUID guid = SDL_GetJoystickGUIDForID(device_id);
    SDL_Gamepad *gamepad;
    bool failed = true;
    int i, num_failures = 0;

    AddMappingForGUID(guid, "Old Name,a:b0,b:b1,");
    gamepad = SDL_OpenGamepad(device_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");

    for (i = 0; failed && i < 1000; ++i) {
        char mapping[128];
        int added, updated;
        bool add_failed, update_failed;

        /* This is a new GUID every time */
        SDL_snprintf(mapping, sizeof(mapping), "0300000034120000%04x000011010000,New Name,a:b0,b:b1,", (unsigned int)(0x1000 + i));
        FailAllocation(i);
        added = SDL_AddGamepadMapping(mapping);
        add_failed = RestoreAllocations();
        SDLTest_AssertCheck(added == 1 || (add_failed && added == -1), "Add a mapping, allocation %d %s -> %d", i, add_failed ? "fails" : "is not needed", added);

        SDL_snprintf(mapping, sizeof(mapping), "*,Name %d,a:b0,b:b1,", i);
        FailAllocation(i);
        updated = SDL_SetGamepadMapping(device_id, mapping);
        update_failed = RestoreAllocations();
        SDLTest_AssertCheck(updated || update_failed, "Change a mapping, allocation %d %s -> %d", i, update_failed ? "fails" : "is not needed", updated);
        SDLTest_AssertCheck(SDL_GetGamepadName(gamepad) != NULL, "The gamepad should have a name");

        failed = add_failed || update_failed;
        num_failures += (added == -1) + !updated;
    }
    SDLTest_AssertCheck(num_failures > 0, "Failing allocations are reported by some calls, got %d", num_failures);
    CloseVirtualGamepad(gamepad, device_id);

    return TEST_COMPLETED;
}

/**
 * A gamepad can be connected without a crash if there is no memory for its automatic mapping.
 */
static int SDLCALL joystick_testAutomaticMappingAllocationFailure(void *arg)
{
    bool failed = true;
    int i;

    for (i = 0; failed && i < 1000; ++i) {
        SDL_VirtualJoystickDesc desc;
        SDL_JoystickID device_id;
        SDL_Gamepad *gamepad;

        /* Every device needs a new mapping */
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.vendor_id = 0x1234;
        desc.product_id = (Uint16)(0x1000 + i);
        desc.name = "Test Gamepad";
        FailAllocation(i);
        device_id = SDL_AttachVirtualJoystick(&desc);
        failed = RestoreAllocations();
        SDLTest_AssertCheck(device_id != 0 || failed, "Attach a gamepad, allocation %d %s -> %" SDL_PRIu32, i, failed ? "fails" : "is not needed", device_id);

        gamepad = SDL_OpenGamepad(device_id);
        if (gamepad) {
            const char *name = SDL_GetGamepadName(gamepad);
            SDLTest_AssertCheck(!name || SDL_strcmp(name, desc.name) == 0, "Name of the gamepad -> \"%s\" (expected \"%s\")", name, desc.name);
        }
        SDLTest_AssertCheck(gamepad || failed, "SDL_OpenGamepad()");
        CloseVirtualGamepad(gamepad, device_id);
    }
    SDLTest_AssertCheck(i > 1 && !failed, "Tried %d allocations", i);

    return TEST_COMPLETED;
}

typedef struct
{
    int added;
    int removed;
    int remapped;
    int down[SDL_GAMEPAD_BUTTON_COUNT];
    int up[SDL_GAMEPAD_BUTTON_COUNT];
    int buttons; /* All button events */
    int moved[SDL_GAMEPAD_AXIS_COUNT];
    Sint16 position[SDL_GAMEPAD_AXIS_COUNT]; /* The value in the last event */
} GamepadEvents;

/* Update the joysticks and take all gamepad events from the queue, only those of this device are counted */
static void GetGamepadEvents(SDL_JoystickID device_id, GamepadEvents *events)
{
    SDL_Event event;

    SDL_zerop(events);
    SDL_UpdateJoysticks();
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_GAMEPAD_AXIS_MOTION, SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED) == 1) {
        switch (event.type) {
        case SDL_EVENT_GAMEPAD_ADDED:
            events->added += (event.gdevice.which == device_id);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            events->removed += (event.gdevice.which == device_id);
            break;
        case SDL_EVENT_GAMEPAD_REMAPPED:
            events->remapped += (event.gdevice.which == device_id);
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event.gaxis.which == device_id && event.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) {
                ++events->moved[event.gaxis.axis];
                events->position[event.gaxis.axis] = event.gaxis.value;
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (event.gbutton.which == device_id && event.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
                ++events->buttons;
                if (event.gbutton.down) {
                    ++events->down[event.gbutton.button];
                } else {
                    ++events->up[event.gbutton.button];
                }
            }
            break;
        default:
            break;
        }
    }
}

/**
 * Resetting the mapping database only removes the gamepads that have no mapping afterwards.
 *
 * \sa SDL_ReloadGamepadMappings
 */
static int SDLCALL joystick_testReloadMappingsEvents(void *arg)
{
#ifdef SDL_PLATFORM_EMSCRIPTEN
    static const bool has_default_mapping = true;
#else
    static const bool has_default_mapping = false;
#endif
    static const struct
    {
        const char *desc;
        SDL_JoystickType type;
        const char *mapping;
        bool in_hint; /* The mapping comes from a hint, so it's loaded again */
        bool open;
        bool stays;
    } devices[] = {
        { "gamepad with an automatic mapping", SDL_JOYSTICK_TYPE_GAMEPAD, NULL, false, false, true },
        { "open gamepad with an automatic mapping", SDL_JOYSTICK_TYPE_GAMEPAD, NULL, false, true, true },
        { "gamepad with a mapping from a hint", SDL_JOYSTICK_TYPE_FLIGHT_STICK, "Hint,a:b0,b:b1,", true, false, true },
        { "open gamepad with a mapping from a hint", SDL_JOYSTICK_TYPE_FLIGHT_STICK, "Hint,a:b0,b:b1,", true, true, true },
        { "gamepad with an added mapping", SDL_JOYSTICK_TYPE_THROTTLE, "Added,a:b0,b:b1,", false, false, false },
        { "open gamepad with an added mapping", SDL_JOYSTICK_TYPE_THROTTLE, "Added,a:b0,b:b1,", false, true, false }
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(devices); ++i) {
        SDL_JoystickID device_id;
        SDL_Gamepad *gamepad = NULL;
        GamepadEvents events;
        const bool stays = devices[i].stays || has_default_mapping;

        if (devices[i].mapping) {
            char guid[33], mapping[128];

            device_id = AttachVirtualDevice(devices[i].type);
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(device_id), guid, sizeof(guid));
            SDL_DetachVirtualJoystick(device_id);
            SDL_snprintf(mapping, sizeof(mapping), "%s,%s", guid, devices[i].mapping);
            if (devices[i].in_hint) {
                SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG, mapping);
                SDL_ReloadGamepadMappings();
            } else {
                SDL_AddGamepadMapping(mapping);
            }
        }

        device_id = AttachVirtualDevice(devices[i].type);
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.added == 1, "Attaching a %s: %d SDL_EVENT_GAMEPAD_ADDED (expected 1)", devices[i].desc, events.added);
        if (devices[i].open) {
            gamepad = SDL_OpenGamepad(device_id);
            SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");
        }

        SDLTest_AssertCheck(SDL_ReloadGamepadMappings(), "SDL_ReloadGamepadMappings()");
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.removed == (stays ? 0 : 1), "Reloading the mappings with a %s: %d SDL_EVENT_GAMEPAD_REMOVED (expected %d)",
                            devices[i].desc, events.removed, stays ? 0 : 1);
        SDLTest_AssertCheck(events.added == 0, "Reloading the mappings with a %s: %d SDL_EVENT_GAMEPAD_ADDED (expected 0)", devices[i].desc, events.added);

        /* Don't ask if it is a gamepad before this, SDL has to know it already */
        SDL_DetachVirtualJoystick(device_id);
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.removed == (stays ? 1 : 0), "Detaching a %s: %d SDL_EVENT_GAMEPAD_REMOVED (expected %d)",
                            devices[i].desc, events.removed, stays ? 1 : 0);
        SDL_CloseGamepad(gamepad);
        SDL_ResetHint(SDL_HINT_GAMECONTROLLERCONFIG);
    }

    return TEST_COMPLETED;
}

/**
 * A new default mapping is used at once for the joysticks that are connected.
 */
static int SDLCALL joystick_testAddDefaultMapping(void *arg)
{
#ifdef SDL_PLATFORM_EMSCRIPTEN
    SDLTest_Log("The mapping database has a default mapping on this platform");
    return TEST_SKIPPED;
#else
    SDL_JoystickID joystick_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_FLIGHT_STICK);
    SDL_JoystickID gamepad_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_GAMEPAD);
    SDL_Gamepad *gamepad;
    SDL_Joystick *joystick;
    GamepadEvents events;
    const char *name;

    SDLTest_AssertCheck(joystick_id && gamepad_id, "SDL_AttachVirtualJoystick()");
    SDLTest_AssertCheck(!SDL_IsGamepad(joystick_id), "The joystick should not be a gamepad without a default mapping");
    GetGamepadEvents(joystick_id, &events);

    SDLTest_AssertCheck(SDL_AddGamepadMapping("default,First Default Name,a:b0,b:b1,") == 1, "Add a default mapping");
    GetGamepadEvents(joystick_id, &events);
    SDLTest_AssertCheck(events.added == 1, "Adding a default mapping: %d SDL_EVENT_GAMEPAD_ADDED for the joystick (expected 1)", events.added);
    SDLTest_AssertCheck(SDL_IsGamepad(joystick_id), "The joystick should be a gamepad with a default mapping");

    gamepad = SDL_OpenGamepad(joystick_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");
    if (gamepad) {
        SDLTest_AssertCheck(SDL_AddGamepadMapping("default,Second Default Name,a:b1,b:b0,") >= 0, "Add another default mapping");
        GetGamepadEvents(joystick_id, &events);
        SDLTest_AssertCheck(events.remapped == 1, "Changing the default mapping: %d SDL_EVENT_GAMEPAD_REMAPPED for the joystick (expected 1)", events.remapped);
        name = SDL_GetGamepadName(gamepad);
        SDLTest_AssertCheck(name && SDL_strcmp(name, "Second Default Name") == 0, "SDL_GetGamepadName() -> \"%s\" (expected \"Second Default Name\")", name);

        joystick = SDL_GetGamepadJoystick(gamepad);
        SDL_SetJoystickVirtualButton(joystick, 1, true);
        SDL_UpdateJoysticks();
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH), "Joystick button 1 should press button \"a\"");
        SDLTest_AssertCheck(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_EAST), "Joystick button 1 should not press button \"b\"");
        SDL_CloseGamepad(gamepad);
    }

    /* This one has its own mapping */
    GetGamepadEvents(gamepad_id, &events);
    SDL_AddGamepadMapping("default,Third Default Name,a:b0,b:b1,");
    GetGamepadEvents(gamepad_id, &events);
    SDLTest_AssertCheck(events.added == 0 && events.remapped == 0 && events.removed == 0, "Changing the default mapping: no events for the gamepad");

    SDL_DetachVirtualJoystick(joystick_id);
    SDL_DetachVirtualJoystick(gamepad_id);
    SDL_ReloadGamepadMappings();

    return TEST_COMPLETED;
#endif
}

/**
 * Asking for an ID that isn't used yet doesn't change what the next joystick is.
 *
 * \sa SDL_IsGamepad
 */
static int SDLCALL joystick_testIsGamepadWithUnusedID(void *arg)
{
    SDL_JoystickID last_id, device_id, *gamepads;
    GamepadEvents events;
    bool is_gamepad, found = false;
    int i;

    last_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_GAMEPAD);
    SDLTest_AssertCheck(SDL_IsGamepad(last_id), "The virtual device should be a gamepad");
    SDL_DetachVirtualJoystick(last_id);

    for (i = 1; i <= 16; ++i) {
        if (SDL_IsGamepad(last_id + i)) {
            break;
        }
    }
    SDLTest_AssertCheck(i == 17, "IDs that aren't used should not be gamepads");

    device_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_GAMEPAD);
    SDLTest_AssertCheck(device_id > last_id && device_id <= last_id + 16, "The next device has ID %" SDL_PRIu32 " (last was %" SDL_PRIu32 ")", device_id, last_id);
    GetGamepadEvents(device_id, &events);
    SDLTest_AssertCheck(events.added == 1, "Attaching a gamepad: %d SDL_EVENT_GAMEPAD_ADDED (expected 1)", events.added);
    is_gamepad = SDL_IsGamepad(device_id);
    SDLTest_AssertCheck(is_gamepad, "SDL_IsGamepad() -> %d (expected 1)", is_gamepad);

    gamepads = SDL_GetGamepads(NULL);
    for (i = 0; gamepads && gamepads[i]; ++i) {
        found = found || (gamepads[i] == device_id);
    }
    SDL_free(gamepads);
    SDLTest_AssertCheck(found, "SDL_GetGamepads() should contain the gamepad");

    SDL_DetachVirtualJoystick(device_id);
    GetGamepadEvents(device_id, &events);
    SDLTest_AssertCheck(events.removed == 1, "Detaching a gamepad: %d SDL_EVENT_GAMEPAD_REMOVED (expected 1)", events.removed);

    return TEST_COMPLETED;
}

/* Move an axis to these positions one after another and check the events of a button */
static void CheckButtonFromAxis(SDL_Gamepad *gamepad, SDL_GamepadButton button, int axis, const Sint16 *values, int num_values, int down, int up)
{
    SDL_Joystick *joystick = SDL_GetGamepadJoystick(gamepad);
    int i, num_down = 0, num_up = 0;

    for (i = 0; i < num_values; ++i) {
        GamepadEvents events;

        SDL_SetJoystickVirtualAxis(joystick, axis, values[i]);
        GetGamepadEvents(SDL_GetGamepadID(gamepad), &events);
        num_down += events.down[button];
        num_up += events.up[button];
    }
    SDLTest_AssertCheck(num_down == down && num_up == up, "Moving axis %d in %d steps to %d: button \"%s\" has %d down and %d up events (expected %d and %d)",
                        axis, num_values, values[num_values - 1], SDL_GetGamepadStringForButton(button), num_down, num_up, down, up);
}

/**
 * Buttons that are bound to an axis only have events when they change.
 */
static int SDLCALL joystick_testButtonFromAxis(void *arg)
{
    static const Sint16 released[] = { -32768 };
    static const Sint16 below_threshold[] = { -30000, -20000, -10000, -1000, -10000, -1000 };
    static const Sint16 above_threshold[] = { 1000, 10000, 20000, 32767, 20000, 1000 };
    static const Sint16 around_center[] = { 200, -200, 3000, -3000, 0, 500, -500 };
    static const Sint16 swing_right[] = { 10000, 20000, 32767, 30000 };
    static const Sint16 swing_left[] = { -20000, -32768, -30000 };
    static const Sint16 center[] = { 0 };
    SDL_JoystickID device_id = 0;
    SDL_Joystick *joystick;
    SDL_Gamepad *gamepad;
    GamepadEvents events;

    gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678, "*,Axis buttons,a:b0,dpleft:-a0,dpright:+a0,leftshoulder:a3,rightshoulder:a4~,", &device_id);
    SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with buttons bound to axes");
    if (gamepad) {
        joystick = SDL_GetGamepadJoystick(gamepad);

        /* The first events after opening the gamepad can have the initial state */
        SDL_SetJoystickVirtualAxis(joystick, 0, 1000);
        SDL_SetJoystickVirtualAxis(joystick, 3, -32768);
        SDL_SetJoystickVirtualAxis(joystick, 4, 32767);
        SDL_UpdateJoysticks();
        SDL_SetJoystickVirtualAxis(joystick, 0, -1000);
        GetGamepadEvents(device_id, &events);

        /* The whole axis */
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 3, below_threshold, SDL_arraysize(below_threshold), 0, 0);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 3, above_threshold, SDL_arraysize(above_threshold), 1, 0);
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), "The button should be down");
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 3, below_threshold, SDL_arraysize(below_threshold), 0, 1);
        SDLTest_AssertCheck(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), "The button should be up");

        /* An inverted axis */
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 4, above_threshold, SDL_arraysize(above_threshold), 0, 0);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 4, below_threshold, SDL_arraysize(below_threshold), 1, 0);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 4, above_threshold, SDL_arraysize(above_threshold), 0, 1);

        /* Each half of an axis has its own button */
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0, around_center, SDL_arraysize(around_center), 0, 0);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0, around_center, SDL_arraysize(around_center), 0, 0);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0, swing_right, SDL_arraysize(swing_right), 1, 0);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0, swing_right, SDL_arraysize(swing_right), 0, 0);
        SDL_SetJoystickVirtualAxis(joystick, 0, -32768);
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.up[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] == 1 && events.down[SDL_GAMEPAD_BUTTON_DPAD_LEFT] == 1 && events.buttons == 2,
                            "Moving the axis from right to left: %d up events for \"dpright\", %d down events for \"dpleft\", %d in total (expected 1, 1 and 2)",
                            events.up[SDL_GAMEPAD_BUTTON_DPAD_RIGHT], events.down[SDL_GAMEPAD_BUTTON_DPAD_LEFT], events.buttons);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0, swing_left, SDL_arraysize(swing_left), 0, 0);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0, center, SDL_arraysize(center), 0, 1);
        SDL_CloseGamepad(gamepad);

        /* The release of a button that was already held when the gamepad was opened */
        joystick = SDL_OpenJoystick(device_id);
        SDL_SetJoystickVirtualAxis(joystick, 3, 32767);
        SDL_UpdateJoysticks();
        gamepad = SDL_OpenGamepad(device_id);
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), "The button should be down after opening the gamepad");
        GetGamepadEvents(device_id, &events);
        CheckButtonFromAxis(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 3, released, SDL_arraysize(released), 0, 1);
        SDL_CloseJoystick(joystick);
    }
    CloseVirtualGamepad(gamepad, device_id);

    return TEST_COMPLETED;
}

/**
 * The events of outputs that are bound to several directions of a hat match the state of the gamepad.
 */
static int SDLCALL joystick_testOutputsFromHat(void *arg)
{
    static const char *mappings[] = {
        "*,Hat,a:b0,x:h0.1,x:h0.2,-lefty:h0.1,+leftx:h0.2,+lefty:h0.4,-leftx:h0.8,",
        "*,Reversed hat,a:b0,-leftx:h0.8,+lefty:h0.4,+leftx:h0.2,-lefty:h0.1,x:h0.2,x:h0.1,"
    };
    static const Uint8 hats[] = {
        SDL_HAT_LEFT, SDL_HAT_RIGHT, SDL_HAT_LEFT, SDL_HAT_CENTERED,
        SDL_HAT_UP, SDL_HAT_RIGHTUP, SDL_HAT_RIGHT, SDL_HAT_RIGHTDOWN, SDL_HAT_DOWN, SDL_HAT_LEFTDOWN, SDL_HAT_LEFT, SDL_HAT_LEFTUP, SDL_HAT_CENTERED,
        SDL_HAT_LEFTUP, SDL_HAT_RIGHTDOWN, SDL_HAT_LEFTUP, SDL_HAT_CENTERED
    };
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(mappings); ++i) {
        SDL_JoystickID device_id = 0;
        SDL_Gamepad *gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678, mappings[i], &device_id);
        Sint16 leftx = 0, lefty = 0;
        bool pressed = false;

        SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with mapping %s", mappings[i]);
        for (j = 0; gamepad && j < (int)SDL_arraysize(hats); ++j) {
            const Sint16 expected_leftx = (hats[j] & SDL_HAT_RIGHT) ? 32767 : (hats[j] & SDL_HAT_LEFT) ? -32768 : 0;
            const Sint16 expected_lefty = (hats[j] & SDL_HAT_DOWN) ? 32767 : (hats[j] & SDL_HAT_UP) ? -32768 : 0;
            const bool expected_pressed = (hats[j] & (SDL_HAT_UP | SDL_HAT_RIGHT)) != 0;
            GamepadEvents events;

            SDL_SetJoystickVirtualHat(SDL_GetGamepadJoystick(gamepad), 0, hats[j]);
            GetGamepadEvents(device_id, &events);
            if (events.moved[SDL_GAMEPAD_AXIS_LEFTX]) {
                leftx = events.position[SDL_GAMEPAD_AXIS_LEFTX];
            }
            if (events.moved[SDL_GAMEPAD_AXIS_LEFTY]) {
                lefty = events.position[SDL_GAMEPAD_AXIS_LEFTY];
            }
            SDLTest_AssertCheck(leftx == expected_leftx && lefty == expected_lefty, "Hat 0x%x, last axis events: %d,%d (expected %d,%d)",
                                hats[j], leftx, lefty, expected_leftx, expected_lefty);
            SDLTest_AssertCheck(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX) == expected_leftx && SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY) == expected_lefty,
                                "Hat 0x%x, SDL_GetGamepadAxis() should have the same values", hats[j]);

            if (expected_pressed) {
                SDLTest_AssertCheck(events.up[SDL_GAMEPAD_BUTTON_WEST] == 0 && (pressed || events.down[SDL_GAMEPAD_BUTTON_WEST] == 1),
                                    "Hat 0x%x, button \"x\" is held: %d down and %d up events", hats[j], events.down[SDL_GAMEPAD_BUTTON_WEST], events.up[SDL_GAMEPAD_BUTTON_WEST]);
            } else {
                SDLTest_AssertCheck(events.down[SDL_GAMEPAD_BUTTON_WEST] == 0 && (!pressed || events.up[SDL_GAMEPAD_BUTTON_WEST] > 0),
                                    "Hat 0x%x, button \"x\" is not held: %d down and %d up events", hats[j], events.down[SDL_GAMEPAD_BUTTON_WEST], events.up[SDL_GAMEPAD_BUTTON_WEST]);
            }
            pressed = expected_pressed;
        }
        CloseVirtualGamepad(gamepad, device_id);
    }

    return TEST_COMPLETED;
}

/**
 * When two joystick buttons have the same output, releasing one doesn't release the other.
 */
static int SDLCALL joystick_testOutputsFromButtons(void *arg)
{
    /* Joystick button, whether it's pressed, value of "leftx", value of "lefttrigger", state of "a" */
    static const struct
    {
        int button;
        bool down;
        Sint16 leftx;
        Sint16 lefttrigger;
        bool a;
    } steps[] = {
        /* Press right while holding left, then release left */
        { 1, true, -32768, 0, false },
        { 2, true, 32767, 0, false },
        { 1, false, 32767, 0, false },
        { 2, false, 0, 0, false },
        /* Press right while holding left, then release right */
        { 1, true, -32768, 0, false },
        { 2, true, 32767, 0, false },
        { 2, false, -32768, 0, false },
        { 1, false, 0, 0, false },
        /* One button for a trigger */
        { 3, true, 0, 32767, false },
        { 3, false, 0, 0, false },
        /* Two buttons for a button */
        { 4, true, 0, 0, true },
        { 5, true, 0, 0, true },
        { 4, false, 0, 0, true },
        { 5, false, 0, 0, false }
    };
    SDL_JoystickID device_id = 0;
    SDL_Gamepad *gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678, "*,Buttons,-leftx:b1,+leftx:b2,lefttrigger:b3,a:b4,a:b5,", &device_id);
    Sint16 leftx = 0, lefttrigger = 0;
    bool a = false;
    int i;

    SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with buttons that have the same output");
    for (i = 0; gamepad && i < (int)SDL_arraysize(steps); ++i) {
        GamepadEvents events;

        SDL_SetJoystickVirtualButton(SDL_GetGamepadJoystick(gamepad), steps[i].button, steps[i].down);
        GetGamepadEvents(device_id, &events);
        if (events.moved[SDL_GAMEPAD_AXIS_LEFTX]) {
            leftx = events.position[SDL_GAMEPAD_AXIS_LEFTX];
        }
        if (events.moved[SDL_GAMEPAD_AXIS_LEFT_TRIGGER]) {
            lefttrigger = events.position[SDL_GAMEPAD_AXIS_LEFT_TRIGGER];
        }
        if (events.down[SDL_GAMEPAD_BUTTON_SOUTH] || events.up[SDL_GAMEPAD_BUTTON_SOUTH]) {
            a = (events.up[SDL_GAMEPAD_BUTTON_SOUTH] == 0);
        }
        SDLTest_AssertCheck(leftx == steps[i].leftx && lefttrigger == steps[i].lefttrigger && a == steps[i].a,
                            "Joystick button %d %s, last events: leftx %d, lefttrigger %d, a %d (expected %d, %d, %d)", steps[i].button, steps[i].down ? "down" : "up",
                            leftx, lefttrigger, a, steps[i].leftx, steps[i].lefttrigger, steps[i].a);
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) == steps[i].a, "SDL_GetGamepadButton() should have the same state");
    }
    CloseVirtualGamepad(gamepad, device_id);

    return TEST_COMPLETED;
}

/**
 * A button that is bound to several inputs is only released when all of them are.
 */
static int SDLCALL joystick_testButtonFromSeveralInputs(void *arg)
{
    /* Joystick axis or button, its new value, number of events for "back" */
    static const struct
    {
        bool is_axis;
        int index;
        Sint16 value;
        int down;
        int up;
    } steps[] = {
        /* The button is held while the axis moves in both directions */
        { false, 6, 1, 1, 0 },
        { true, 1, -500, 0, 0 },
        { true, 1, 32767, 0, 0 },
        { true, 1, -32768, 0, 0 },
        { true, 1, 0, 0, 0 },
        { false, 6, 0, 0, 1 },
        /* The axis is held while the button is pressed */
        { true, 1, -32768, 1, 0 },
        { false, 6, 1, 0, 0 },
        { false, 6, 0, 0, 0 },
        { true, 1, 0, 0, 1 },
        /* The axis is pressed first and released first, then pressed again */
        { true, 1, -32768, 1, 0 },
        { false, 6, 1, 0, 0 },
        { true, 1, 0, 0, 0 },
        { false, 6, 0, 0, 1 },
        { true, 1, -32768, 1, 0 },
        /* Two axes */
        { true, 0, 32767, 0, 0 },
        { true, 1, 0, 0, 0 },
        { true, 0, -32768, 0, 1 }
    };
    SDL_JoystickID device_id = 0;
    SDL_Gamepad *gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678, "*,Several inputs,back:-a1,back:b6,x:+a1,back:+a0,", &device_id);
    GamepadEvents events;
    bool pressed = false;
    int i;

    SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with a button that is bound to several inputs");
    GetGamepadEvents(device_id, &events);
    for (i = 0; gamepad && i < (int)SDL_arraysize(steps); ++i) {
        SDL_Joystick *joystick = SDL_GetGamepadJoystick(gamepad);

        if (steps[i].is_axis) {
            SDL_SetJoystickVirtualAxis(joystick, steps[i].index, steps[i].value);
        } else {
            SDL_SetJoystickVirtualButton(joystick, steps[i].index, steps[i].value != 0);
        }
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.down[SDL_GAMEPAD_BUTTON_BACK] == steps[i].down && events.up[SDL_GAMEPAD_BUTTON_BACK] == steps[i].up,
                            "Step %d, joystick %s %d changes to %d: %d down and %d up events (expected %d and %d)", i, steps[i].is_axis ? "axis" : "button", steps[i].index, steps[i].value,
                            events.down[SDL_GAMEPAD_BUTTON_BACK], events.up[SDL_GAMEPAD_BUTTON_BACK], steps[i].down, steps[i].up);
        if (steps[i].down || steps[i].up) {
            pressed = (steps[i].down > 0);
        }
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_BACK) == pressed, "SDL_GetGamepadButton() should return %d", pressed);
    }
    CloseVirtualGamepad(gamepad, device_id);

    return TEST_COMPLETED;
}

/**
 * The last element of an added mapping works with and without a comma behind it.
 */
static int SDLCALL joystick_testMappingWithoutLastComma(void *arg)
{
    static const char *endings[] = { "start:b9,", "start:b9", "start:b9 \r\n", "start:b9, \r\n" };
    /* SDL changes the added mappings of the second one, it has the button labels of a GameCube controller */
    static const Uint16 devices[][2] = { { 0x1234, 0x5678 }, { 0x0e6f, 0x0185 } };
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(devices); ++i) {
        for (j = 0; j < (int)SDL_arraysize(endings); ++j) {
            /* The button with the label "B" of a GameCube controller is on the left */
            const SDL_GamepadButton expected_b = (i == 1) ? SDL_GAMEPAD_BUTTON_WEST : SDL_GAMEPAD_BUTTON_EAST;
            SDL_VirtualJoystickDesc desc;
            SDL_JoystickID device_id;
            SDL_Gamepad *gamepad;
            char mapping[128];

            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_FLIGHT_STICK;
            desc.nbuttons = 16;
            desc.vendor_id = devices[i][0];
            desc.product_id = devices[i][1];
            desc.name = "Test Device";
            device_id = SDL_AttachVirtualJoystick(&desc);

            SDL_snprintf(mapping, sizeof(mapping), "Name %d,a:b0,b:b1,x:b2,y:b3,%s", j, endings[j]);
            SDLTest_AssertCheck(AddMappingForGUID(SDL_GetJoystickGUIDForID(device_id), mapping) >= 0, "Add mapping %d for %04x:%04x", j, desc.vendor_id, desc.product_id);
            gamepad = SDL_OpenGamepad(device_id);
            SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");
            if (gamepad) {
                SDL_Joystick *joystick = SDL_GetGamepadJoystick(gamepad);

                SDL_SetJoystickVirtualButton(joystick, 1, true);
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, expected_b), "Joystick button 1 should press button \"%s\"", SDL_GetGamepadStringForButton(expected_b));
                SDLTest_AssertCheck(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_START), "Joystick button 1 should not press button \"start\"");
                SDL_SetJoystickVirtualButton(joystick, 9, true);
                SDL_UpdateJoysticks();
                SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_START), "Joystick button 9 should press button \"start\"");
            }
            CloseVirtualGamepad(gamepad, device_id);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Buttons that are bound to an axis that the joystick doesn't have are not pressed.
 */
static int SDLCALL joystick_testButtonFromMissingAxis(void *arg)
{
    static const SDL_GamepadButton missing[] = {
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_BACK
    };
    SDL_VirtualJoystickDesc desc;
    SDL_JoystickID device_id;
    SDL_Gamepad *gamepad;
    int i;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_FLIGHT_STICK;
    desc.naxes = 2;
    desc.nbuttons = 2;
    desc.name = "Virtual two-axis joystick";
    device_id = SDL_AttachVirtualJoystick(&desc);
    SDLTest_AssertCheck(device_id != 0, "SDL_AttachVirtualJoystick()");

    /* "start" is bound to an axis that exists, "back" to a missing axis and a button */
    AddMappingForGUID(SDL_GetJoystickGUIDForID(device_id), "Missing axes,a:b0,leftshoulder:a2,rightshoulder:a5~,dpleft:-a2,back:a5,back:b1,start:a1,");
    gamepad = SDL_OpenGamepad(device_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");
    if (gamepad) {
        SDL_Joystick *joystick = SDL_GetGamepadJoystick(gamepad);

        for (i = 0; i < (int)SDL_arraysize(missing); ++i) {
            SDLTest_AssertCheck(!SDL_GetGamepadButton(gamepad, missing[i]), "Button \"%s\" should not be pressed", SDL_GetGamepadStringForButton(missing[i]));
        }

        SDL_SetJoystickVirtualAxis(joystick, 1, 32767);
        SDL_SetJoystickVirtualButton(joystick, 1, true);
        SDL_UpdateJoysticks();
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_START), "Axis 1 should press button \"start\"");
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_BACK), "Joystick button 1 should press button \"back\"");

        SDL_SetJoystickVirtualAxis(joystick, 1, -32768);
        SDL_SetJoystickVirtualButton(joystick, 1, false);
        SDL_UpdateJoysticks();
        SDLTest_AssertCheck(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_START), "Axis 1 should release button \"start\"");
        SDLTest_AssertCheck(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_BACK), "Joystick button 1 should release button \"back\"");
    }
    CloseVirtualGamepad(gamepad, device_id);

    return TEST_COMPLETED;
}

/**
 * The position of the hint for button labels in a mapping doesn't matter.
 *
 * \sa SDL_SetGamepadMapping
 */
static int SDLCALL joystick_testMappingLabelHintPosition(void *arg)
{
    static const SDL_GamepadButtonLabel labels[] = {
        SDL_GAMEPAD_BUTTON_LABEL_A, SDL_GAMEPAD_BUTTON_LABEL_B, SDL_GAMEPAD_BUTTON_LABEL_X, SDL_GAMEPAD_BUTTON_LABEL_Y
    };
    /* The buttons of a positional mapping have the labels of the button at the same place */
    static const SDL_GamepadButtonLabel swapped_labels[] = {
        SDL_GAMEPAD_BUTTON_LABEL_B, SDL_GAMEPAD_BUTTON_LABEL_A, SDL_GAMEPAD_BUTTON_LABEL_Y, SDL_GAMEPAD_BUTTON_LABEL_X
    };
    static const struct
    {
        const char *mapping;
        const SDL_GamepadButtonLabel *labels;
    } mappings[] = {
        { "*,Name,hint:SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,a:b0,b:b1,x:b2,y:b3,", labels },
        { "*,Name,a:b0,b:b1,hint:SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,x:b2,y:b3,", labels },
        { "*,Name,a:b0,b:b1,x:b2,y:b3,hint:SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,", labels },
        { "*,Name,hint:SDL_GAMECONTROLLER_USE_GAMECUBE_LABELS:=1,a:b0,b:b1,x:b2,y:b3,", labels },
        { "*,Name,a:b0,b:b1,x:b2,y:b3,hint:SDL_GAMECONTROLLER_USE_GAMECUBE_LABELS:=1,", labels },
        { "*,Name,hint:!SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,a:b0,b:b1,x:b2,y:b3,", swapped_labels },
        { "*,Name,a:b0,b:b1,x:b2,y:b3,hint:!SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,", swapped_labels }
    };
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(mappings); ++i) {
        SDL_JoystickID device_id = 0;
        SDL_Gamepad *gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678, mappings[i].mapping, &device_id);

        SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with mapping %s", mappings[i].mapping);
        for (j = 0; gamepad && j < (int)SDL_arraysize(labels); ++j) {
            SDL_GamepadButtonLabel label = SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;

            GetLabelForJoystickButton(gamepad, j, &label);
            SDLTest_AssertCheck(label == mappings[i].labels[j], "Joystick button %d has label %d (expected %d)", j, (int)label, (int)mappings[i].labels[j]);
        }
        CloseVirtualGamepad(gamepad, device_id);
    }

    return TEST_COMPLETED;
}

static size_t SDLCALL FailMappingRead(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    *status = SDL_IO_STATUS_ERROR;
    SDL_SetError("Mapping stream read failed");
    return 0;
}

/**
 * The platform can be the last element of a mapping in a file, with or without a comma.
 *
 * \sa SDL_AddGamepadMappingsFromIO
 */
static int SDLCALL joystick_testMappingFilePlatform(void *arg)
{
    static const char *endings[] = { ",\n", ",\r\n", ",", "\n", "\r\n", "", ",type:standard\n" };
    const char *no_platform = "03000000341200000040000011010000,File,a:b0,platform:\r\n";
    SDL_IOStreamInterface iface;
    SDL_IOStream *stream;
    int i, result;

    for (i = 0; i < (int)SDL_arraysize(endings); ++i) {
        char guid[33], file[256];
        char *mapping;

        /* This is a new GUID every time */
        SDL_snprintf(guid, sizeof(guid), "0300000034120000%02x20000011010000", (unsigned int)i);
        SDL_snprintf(file, sizeof(file), "%s,File %d,a:b0,b:b1,platform:%s%s", guid, i, SDL_GetPlatform(), endings[i]);
        result = SDL_AddGamepadMappingsFromIO(SDL_IOFromConstMem(file, SDL_strlen(file)), true);
        SDLTest_AssertCheck(result == 1, "SDL_AddGamepadMappingsFromIO() with this platform, ending %d -> %d (expected 1)", i, result);
        mapping = SDL_GetGamepadMappingForGUID(SDL_StringToGUID(guid));
        SDLTest_AssertCheck(mapping != NULL && SDL_strstr(mapping, "a:b0,b:b1,") != NULL, "SDL_GetGamepadMappingForGUID() -> %s", mapping);
        SDL_free(mapping);

        SDL_snprintf(guid, sizeof(guid), "0300000034120000%02x30000011010000", (unsigned int)i);
        SDL_snprintf(file, sizeof(file), "%s,File %d,a:b0,b:b1,platform:Other%s", guid, i, endings[i]);
        result = SDL_AddGamepadMappingsFromIO(SDL_IOFromConstMem(file, SDL_strlen(file)), true);
        SDLTest_AssertCheck(result == 0, "SDL_AddGamepadMappingsFromIO() with another platform, ending %d -> %d (expected 0)", i, result);
    }

    result = SDL_AddGamepadMappingsFromIO(SDL_IOFromConstMem(no_platform, SDL_strlen(no_platform)), true);
    SDLTest_AssertCheck(result == 0, "SDL_AddGamepadMappingsFromIO() without the name of the platform -> %d (expected 0)", result);

    SDL_INIT_INTERFACE(&iface);
    iface.read = FailMappingRead;
    stream = SDL_OpenIO(&iface, NULL);
    SDLTest_AssertCheck(stream != NULL, "Open a mapping stream that fails on read");
    if (!stream) {
        return TEST_ABORTED;
    }
    result = SDL_AddGamepadMappingsFromIO(stream, true);
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), "Mapping stream read failed") == 0, "Preserve the mapping stream's read error");
    SDLTest_AssertCheck(result == -1, "Report a failed mapping load, got %d", result);

    return TEST_COMPLETED;
}

/**
 * SDL delays the release of the guide button after a short press, that has to stop when it's pressed again.
 */
static int SDLCALL joystick_testGuideButtonPressedAgain(void *arg)
{
    const int delay_ms = 300; /* More than the 250 ms that a press has at least */
    SDL_JoystickID device_id = 0;
    SDL_Gamepad *gamepad = OpenVirtualGamepadWithMapping(0x1234, 0x5678, "*,Guide,a:b0,guide:b1,", &device_id);
    GamepadEvents events;

    SDLTest_AssertCheck(gamepad != NULL, "Open a virtual gamepad with a guide button");
    if (gamepad) {
        SDL_Joystick *joystick = SDL_GetGamepadJoystick(gamepad);

        /* A short press */
        SDL_SetJoystickVirtualButton(joystick, 1, true);
        SDL_UpdateJoysticks();
        SDL_SetJoystickVirtualButton(joystick, 1, false);
        SDL_UpdateJoysticks();
        SDL_Delay(delay_ms);
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.down[SDL_GAMEPAD_BUTTON_GUIDE] == 1 && events.up[SDL_GAMEPAD_BUTTON_GUIDE] == 1, "Short press: %d down and %d up events (expected 1 and 1)",
                            events.down[SDL_GAMEPAD_BUTTON_GUIDE], events.up[SDL_GAMEPAD_BUTTON_GUIDE]);

        /* Two presses, and the button stays down after the second one */
        SDL_SetJoystickVirtualButton(joystick, 1, true);
        SDL_UpdateJoysticks();
        SDL_SetJoystickVirtualButton(joystick, 1, false);
        SDL_UpdateJoysticks();
        SDL_SetJoystickVirtualButton(joystick, 1, true);
        GetGamepadEvents(device_id, &events);
        SDL_Delay(delay_ms);
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.up[SDL_GAMEPAD_BUTTON_GUIDE] == 0, "The button is held: %d up events (expected 0)", events.up[SDL_GAMEPAD_BUTTON_GUIDE]);
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_GUIDE), "SDL_GetGamepadButton() should return true");

        SDL_SetJoystickVirtualButton(joystick, 1, false);
        GetGamepadEvents(device_id, &events);
        SDLTest_AssertCheck(events.down[SDL_GAMEPAD_BUTTON_GUIDE] == 0 && events.up[SDL_GAMEPAD_BUTTON_GUIDE] == 1, "The button is released: %d down and %d up events (expected 0 and 1)",
                            events.down[SDL_GAMEPAD_BUTTON_GUIDE], events.up[SDL_GAMEPAD_BUTTON_GUIDE]);
    }
    CloseVirtualGamepad(gamepad, device_id);

    return TEST_COMPLETED;
}

/**
 * An open gamepad that lost its mapping is a gamepad again when there is a new one.
 */
static int SDLCALL joystick_testRestoreMappingOfOpenGamepad(void *arg)
{
    SDL_JoystickID device_id = AttachVirtualDevice(SDL_JOYSTICK_TYPE_FLIGHT_STICK);
    const SDL_GUID guid = SDL_GetJoystickGUIDForID(device_id);
    const bool has_default_mapping = SDL_IsGamepad(device_id);
    SDL_Gamepad *gamepad;
    GamepadEvents events;
    const char *name;

    AddMappingForGUID(guid, "Old Name,a:b0,b:b1,");
    gamepad = SDL_OpenGamepad(device_id);
    SDLTest_AssertCheck(gamepad != NULL, "SDL_OpenGamepad()");
    GetGamepadEvents(device_id, &events);

    SDL_ReloadGamepadMappings();
    GetGamepadEvents(device_id, &events);
    SDLTest_AssertCheck(events.removed == !has_default_mapping && events.remapped == has_default_mapping,
                        "Reloading mappings: %d removed, %d remapped", events.removed, events.remapped);
    SDLTest_AssertCheck(SDL_IsGamepad(device_id) == has_default_mapping, "Restore the device's original mapping state");

    SDL_AddGamepadMapping("03000000341200000050000011010000,Another Gamepad,a:b0,b:b1,");
    GetGamepadEvents(device_id, &events);
    SDLTest_AssertCheck(events.removed == 0 && events.added == 0 && events.remapped == 0, "Adding a mapping for another device: %d removed, %d added, %d remapped events (expected 0, 0, 0)",
                        events.removed, events.added, events.remapped);

    AddMappingForGUID(guid, "New Name,a:b1,b:b0,");
    GetGamepadEvents(device_id, &events);
    SDLTest_AssertCheck(events.removed == 0 && events.added == !has_default_mapping && events.remapped == has_default_mapping,
                        "Adding a mapping for the device: %d removed, %d added, %d remapped", events.removed, events.added, events.remapped);
    SDLTest_AssertCheck(SDL_IsGamepad(device_id), "The device should be a gamepad with the new mapping");
    if (gamepad) {
        name = SDL_GetGamepadName(gamepad);
        SDLTest_AssertCheck(name && SDL_strcmp(name, "New Name") == 0, "SDL_GetGamepadName() -> \"%s\" (expected \"New Name\")", name);
        SDL_SetJoystickVirtualButton(SDL_GetGamepadJoystick(gamepad), 1, true);
        SDL_UpdateJoysticks();
        SDLTest_AssertCheck(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH), "Joystick button 1 should press button \"a\"");
    }

    AddMappingForGUID(guid, "Newer Name,a:b0,b:b1,");
    GetGamepadEvents(device_id, &events);
    SDLTest_AssertCheck(events.removed == 0 && events.added == 0 && events.remapped == 1, "Changing the mapping of the device: %d removed, %d added, %d remapped events (expected 0, 0, 1)",
                        events.removed, events.added, events.remapped);

    SDL_DetachVirtualJoystick(device_id);
    GetGamepadEvents(device_id, &events);
    SDLTest_AssertCheck(events.removed == 1, "Detaching the device: %d SDL_EVENT_GAMEPAD_REMOVED (expected 1)", events.removed);
    SDL_CloseGamepad(gamepad);

    return TEST_COMPLETED;
}

/**
 * Check the trackballs of virtual joysticks.
 *
 * \sa SDL_SetJoystickVirtualBall
 * \sa SDL_GetJoystickBall
 */
static int SDLCALL joystick_testVirtualBalls(void *arg)
{
    SDL_VirtualJoystickDesc desc;
    SDL_JoystickID device_id;
    SDL_Joystick *joystick;
    SDL_Event event;
    int i, dx, dy, count;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
    desc.nballs = 2;
    desc.name = "Virtual Trackballs";
    device_id = SDL_AttachVirtualJoystick(&desc);
    SDLTest_AssertCheck(device_id != 0, "SDL_AttachVirtualJoystick()");
    joystick = SDL_OpenJoystick(device_id);
    SDLTest_AssertCheck(joystick != NULL, "SDL_OpenJoystick()");
    if (joystick) {
        count = SDL_GetNumJoystickBalls(joystick);
        SDLTest_AssertCheck(count == 2, "SDL_GetNumJoystickBalls() -> %d (expected 2)", count);

        /* The motion is added up until the next update */
        SDLTest_AssertCheck(SDL_SetJoystickVirtualBall(joystick, 1, 7, -9), "SDL_SetJoystickVirtualBall(1, 7, -9)");
        SDLTest_AssertCheck(SDL_SetJoystickVirtualBall(joystick, 1, 3, 4), "SDL_SetJoystickVirtualBall(1, 3, 4)");
        SDLTest_AssertCheck(!SDL_SetJoystickVirtualBall(joystick, 2, 1, 1), "SDL_SetJoystickVirtualBall(2, 1, 1) should fail");
        SDL_FlushEvent(SDL_EVENT_JOYSTICK_BALL_MOTION);
        SDL_UpdateJoysticks();

        count = 0;
        while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_JOYSTICK_BALL_MOTION, SDL_EVENT_JOYSTICK_BALL_MOTION) == 1) {
            if (event.jball.which == device_id) {
                ++count;
                SDLTest_AssertCheck(event.jball.ball == 1 && event.jball.xrel == 10 && event.jball.yrel == -5, "Event for ball %d with motion %d,%d (expected ball 1 with 10,-5)",
                                    event.jball.ball, event.jball.xrel, event.jball.yrel);
            }
        }
        SDLTest_AssertCheck(count == 1, "Number of SDL_EVENT_JOYSTICK_BALL_MOTION events: %d (expected 1)", count);

        /* Reading a ball resets its motion */
        for (i = 0; i < 3; ++i) {
            const int ball = (i == 0) ? 0 : 1;
            const int expected_dx = (i == 1) ? 10 : 0;
            const int expected_dy = (i == 1) ? -5 : 0;
            bool result;

            dx = dy = 1234;
            result = SDL_GetJoystickBall(joystick, ball, &dx, &dy);
            SDLTest_AssertCheck(result && dx == expected_dx && dy == expected_dy, "SDL_GetJoystickBall(%d) -> %d with %d,%d (expected 1 with %d,%d)",
                                ball, result, dx, dy, expected_dx, expected_dy);
        }
        SDL_CloseJoystick(joystick);
    }
    SDL_DetachVirtualJoystick(device_id);

    return TEST_COMPLETED;
}

/**
 * Check that a letter of the joystick name in a GUID isn't taken for a driver.
 *
 * \sa SDL_GetGamepadMappingForGUID
 */
static int SDLCALL joystick_testMappingForNameGUID(void *arg)
{
    /* Bluetooth devices without a vendor ID called "Arcade Figh" and "Arcade Figz", the former isn't from HIDAPI */
    char *mapping = SDL_GetGamepadMappingForGUID(SDL_StringToGUID("05000000417263616465204669676800"));
    char *expected = SDL_GetGamepadMappingForGUID(SDL_StringToGUID("05000000417263616465204669677a00"));

    SDLTest_AssertCheck((mapping != NULL) == (expected != NULL), "The mapping for \"Arcade Figh\" is %s (expected %s)",
                        mapping ? mapping : "NULL", expected ? expected : "NULL");
    SDL_free(mapping);
    SDL_free(expected);

    /* This is a HIDAPI device */
    mapping = SDL_GetGamepadMappingForGUID(SDL_StringToGUID("03000000341200007856000000006800"));
    SDLTest_AssertCheck(mapping != NULL, "The mapping for a HIDAPI device is %s (expected a mapping)", mapping ? mapping : "NULL");
    SDL_free(mapping);

    return TEST_COMPLETED;
}

/**
 * Check that a disconnected joystick doesn't take a player index.
 *
 * \sa SDL_SetJoystickPlayerIndex
 */
static int SDLCALL joystick_testPlayerIndexAfterRemoval(void *arg)
{
    SDL_JoystickID device_ids[2];
    SDL_Joystick *joystick;
    int player_index, index;
    bool result;

    device_ids[0] = AttachVirtualDevice(SDL_JOYSTICK_TYPE_GAMEPAD);
    SDLTest_AssertCheck(device_ids[0] != 0, "SDL_AttachVirtualJoystick()");
    player_index = SDL_GetJoystickPlayerIndexForID(device_ids[0]);
    SDLTest_AssertCheck(player_index >= 0, "The gamepad has the player index %d (expected >= 0)", player_index);
    joystick = SDL_OpenJoystick(device_ids[0]);
    SDLTest_AssertCheck(joystick != NULL, "SDL_OpenJoystick()");
    if (!joystick) {
        SDL_DetachVirtualJoystick(device_ids[0]);
        return TEST_ABORTED;
    }

    /* The player index can be changed while the joystick is connected */
    result = SDL_SetJoystickPlayerIndex(joystick, player_index + 1);
    index = SDL_GetJoystickPlayerIndex(joystick);
    SDLTest_AssertCheck(result && index == player_index + 1, "SDL_SetJoystickPlayerIndex(%d) -> %d, player index is %d", player_index + 1, result, index);

    SDL_DetachVirtualJoystick(device_ids[0]);
    index = SDL_GetJoystickPlayerIndex(joystick);
    SDLTest_AssertCheck(index == -1, "Player index of the disconnected joystick: %d (expected -1)", index);
    result = SDL_SetJoystickPlayerIndex(joystick, player_index);
    SDLTest_AssertCheck(!result, "SDL_SetJoystickPlayerIndex(%d) of the disconnected joystick -> %d (expected 0)", player_index, result);
    result = SDL_SetJoystickPlayerIndex(joystick, -1);
    SDLTest_AssertCheck(result, "SDL_SetJoystickPlayerIndex(-1) of the disconnected joystick -> %d (expected 1)", result);
    index = SDL_GetJoystickPlayerIndex(joystick);
    SDLTest_AssertCheck(index == -1, "Player index of the disconnected joystick: %d (expected -1)", index);
    SDL_CloseJoystick(joystick);

    /* The next gamepad gets the first index that is free */
    device_ids[1] = AttachVirtualDevice(SDL_JOYSTICK_TYPE_GAMEPAD);
    SDLTest_AssertCheck(device_ids[1] != 0, "SDL_AttachVirtualJoystick()");
    index = SDL_GetJoystickPlayerIndexForID(device_ids[1]);
    SDLTest_AssertCheck(index == player_index, "The next gamepad has the player index %d (expected %d)", index, player_index);
    index = SDL_GetJoystickPlayerIndexForID(device_ids[0]);
    SDLTest_AssertCheck(index == -1, "The gamepad that was removed has the player index %d (expected -1)", index);
    SDL_DetachVirtualJoystick(device_ids[1]);

    return TEST_COMPLETED;
}

/**
 * Check that an invalid joystick ID has no player index, even if there is a free one.
 *
 * \sa SDL_GetJoystickPlayerIndexForID
 * \sa SDL_GetGamepadPlayerIndexForID
 */
static int SDLCALL joystick_testPlayerIndexForInvalidID(void *arg)
{
    SDL_JoystickID device_ids[2];
    int i, index;

    for (i = 0; i < SDL_arraysize(device_ids); ++i) {
        device_ids[i] = AttachVirtualDevice(SDL_JOYSTICK_TYPE_GAMEPAD);
        SDLTest_AssertCheck(device_ids[i] != 0, "SDL_AttachVirtualJoystick()");
        index = SDL_GetJoystickPlayerIndexForID(device_ids[i]);
        SDLTest_AssertCheck(index >= 0, "Gamepad %d has the player index %d (expected >= 0)", i, index);
    }

    /* The index of the first gamepad is free after this */
    SDL_DetachVirtualJoystick(device_ids[0]);
    index = SDL_GetJoystickPlayerIndexForID(device_ids[0]);
    SDLTest_AssertCheck(index == -1, "SDL_GetJoystickPlayerIndexForID() of the removed gamepad -> %d (expected -1)", index);
    index = SDL_GetJoystickPlayerIndexForID(0);
    SDLTest_AssertCheck(index == -1, "SDL_GetJoystickPlayerIndexForID(0) -> %d (expected -1)", index);
    index = SDL_GetGamepadPlayerIndexForID(0);
    SDLTest_AssertCheck(index == -1, "SDL_GetGamepadPlayerIndexForID(0) -> %d (expected -1)", index);
    SDL_DetachVirtualJoystick(device_ids[1]);

    return TEST_COMPLETED;
}

/**
 * Check that reading a control that doesn't exist is an error.
 *
 * \sa SDL_GetJoystickAxis
 * \sa SDL_GetJoystickAxisInitialState
 * \sa SDL_GetJoystickHat
 * \sa SDL_GetJoystickButton
 * \sa SDL_GetJoystickBall
 */
static int SDLCALL joystick_testInvalidControlIndex(void *arg)
{
    static const int indices[] = { 2, -1, SDL_MAX_SINT32, SDL_MIN_SINT32 };
    SDL_VirtualJoystickDesc desc;
    SDL_JoystickID device_id;
    SDL_Joystick *joystick;
    int i;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
    desc.naxes = 2;
    desc.nballs = 2;
    desc.nbuttons = 2;
    desc.nhats = 2;
    desc.name = "Test Device";
    device_id = SDL_AttachVirtualJoystick(&desc);
    SDLTest_AssertCheck(device_id != 0, "SDL_AttachVirtualJoystick()");
    joystick = SDL_OpenJoystick(device_id);
    SDLTest_AssertCheck(joystick != NULL, "SDL_OpenJoystick()");
    if (joystick) {
        /* A bad read may return the right value by chance, but it doesn't set an error */
        for (i = 0; i < SDL_arraysize(indices); ++i) {
            const int index = indices[i];
            int value;

            SDL_ClearError();
            value = SDL_GetJoystickAxis(joystick, index);
            SDLTest_AssertCheck(value == 0 && SDL_strcmp(SDL_GetError(), "Joystick only has 2 axes") == 0,
                                "SDL_GetJoystickAxis(%d) -> %d with error '%s'", index, value, SDL_GetError());

            SDL_ClearError();
            value = SDL_GetJoystickAxisInitialState(joystick, index, NULL);
            SDLTest_AssertCheck(value == 0 && SDL_strcmp(SDL_GetError(), "Joystick only has 2 axes") == 0,
                                "SDL_GetJoystickAxisInitialState(%d) -> %d with error '%s'", index, value, SDL_GetError());

            SDL_ClearError();
            value = SDL_GetJoystickHat(joystick, index);
            SDLTest_AssertCheck(value == 0 && SDL_strcmp(SDL_GetError(), "Joystick only has 2 hats") == 0,
                                "SDL_GetJoystickHat(%d) -> %d with error '%s'", index, value, SDL_GetError());

            SDL_ClearError();
            value = SDL_GetJoystickButton(joystick, index);
            SDLTest_AssertCheck(value == 0 && SDL_strcmp(SDL_GetError(), "Joystick only has 2 buttons") == 0,
                                "SDL_GetJoystickButton(%d) -> %d with error '%s'", index, value, SDL_GetError());

            SDL_ClearError();
            value = SDL_GetJoystickBall(joystick, index, NULL, NULL);
            SDLTest_AssertCheck(value == 0 && SDL_strcmp(SDL_GetError(), "Joystick only has 2 balls") == 0,
                                "SDL_GetJoystickBall(%d) -> %d with error '%s'", index, value, SDL_GetError());
        }
        SDL_CloseJoystick(joystick);
    }
    SDL_DetachVirtualJoystick(device_id);
    SDL_ClearError();

    return TEST_COMPLETED;
}

static int SDLCALL joystick_testGUIDFields(void *arg)
{
    const SDL_GUID guid = { { 0x03, 0x00, 0xcd, 0xab, 0x34, 0x12, 0, 0,
                              0x78, 0x56, 0, 0, 0xbc, 0x9a, 'h', 1 } };
    Uint16 vendor, product, version, crc;

    SDL_GetJoystickGUIDInfo(guid, &vendor, &product, &version, &crc);
    SDLTest_AssertCheck(vendor == 0x1234 && product == 0x5678, "Read little-endian vendor and product IDs");
    SDLTest_AssertCheck(version == 0x9abc && crc == 0xabcd, "Read the version and CRC independently of the driver bytes");
    return TEST_COMPLETED;
}

/**
 * Check that the name in a GUID isn't taken for a vendor ID.
 *
 * \sa SDL_GetJoystickVendorForID
 * \sa SDL_GetJoystickGUIDInfo
 */
static int SDLCALL joystick_testVendorOfShortName(void *arg)
{
    static const struct
    {
        const char *name;
        Uint16 vendor;
        Uint16 product;
    } devices[] = {
        { "X", 0, 0 },
        { "P1", 0, 0 },
        { "Pad", 0, 0 },
        { "Arcade Fightstick", 0, 0 },
        { "P1", 0x1234, 0 },
        { "P1", 0x0058, 0 },
        { "X", 0x1234, 0x5678 },
        { NULL, 0x1234, 0 },
    };
    int i;

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        SDL_VirtualJoystickDesc desc;
        SDL_JoystickID device_id;
        Uint16 vendor, product;

        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_THROTTLE;
        desc.naxes = 1;
        desc.name = devices[i].name;
        desc.vendor_id = devices[i].vendor;
        desc.product_id = devices[i].product;
        device_id = SDL_AttachVirtualJoystick(&desc);
        SDLTest_AssertCheck(device_id != 0, "SDL_AttachVirtualJoystick() with the name '%s'", desc.name ? desc.name : "NULL");

        vendor = SDL_GetJoystickVendorForID(device_id);
        product = SDL_GetJoystickProductForID(device_id);
        SDLTest_AssertCheck(vendor == devices[i].vendor && product == devices[i].product, "Vendor and product: 0x%.4x/0x%.4x (expected 0x%.4x/0x%.4x)",
                            vendor, product, devices[i].vendor, devices[i].product);
        SDL_DetachVirtualJoystick(device_id);
    }
    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Joystick routine test cases */
static const SDLTest_TestCaseReference joystickTest1 = {
    joystick_testVirtual, "joystick_testVirtual", "Test virtual joystick functionality", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTest2 = {
    joystick_testMappings, "joystick_testMappings", "Test gamepad mapping functionality", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTest3 = {
    joystick_testMissingAxes, "joystick_testMissingAxes", "Test mappings with missing joystick axes", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTest4 = {
    joystick_testGamepadTypeForVIDPID, "joystick_testGamepadTypeForVIDPID", "Test gamepad type detection from vendor/product/name", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTest5 = {
    joystick_testGamepadMappingForCraftedGUID, "joystick_testGamepadMappingForCraftedGUID", "Test gamepad types and button labels in generated driver mappings", TEST_ENABLED
};

static const SDLTest_TestCaseReference joystickTestMappingHugeNumbers = {
    joystick_testMappingHugeNumbers, "joystick_testMappingHugeNumbers", "Test mappings with axis and button numbers that are too large", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestReloadMappingsWithOpenGamepad = {
    joystick_testReloadMappingsWithOpenGamepad, "joystick_testReloadMappingsWithOpenGamepad", "Test resetting the mappings while a gamepad is open", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestChangeMappingOfUnpluggedGamepad = {
    joystick_testChangeMappingOfUnpluggedGamepad, "joystick_testChangeMappingOfUnpluggedGamepad", "Test changing the mapping of a gamepad that is open but unplugged", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestReloadMappingsWithDefaultMapping = {
    joystick_testReloadMappingsWithDefaultMapping, "joystick_testReloadMappingsWithDefaultMapping", "Test resetting the mappings after adding a default mapping", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestMappingLongElement = {
    joystick_testMappingLongElement, "joystick_testMappingLongElement", "Test mappings with elements that are too long", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestMappingAllocationFailure = {
    joystick_testMappingAllocationFailure, "joystick_testMappingAllocationFailure", "Test adding and changing mappings without enough memory", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestAutomaticMappingAllocationFailure = {
    joystick_testAutomaticMappingAllocationFailure, "joystick_testAutomaticMappingAllocationFailure", "Test connecting gamepads without enough memory", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestReloadMappingsEvents = {
    joystick_testReloadMappingsEvents, "joystick_testReloadMappingsEvents", "Test the gamepad events after resetting the mappings", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestAddDefaultMapping = {
    joystick_testAddDefaultMapping, "joystick_testAddDefaultMapping", "Test adding a default mapping while joysticks are connected", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestIsGamepadWithUnusedID = {
    joystick_testIsGamepadWithUnusedID, "joystick_testIsGamepadWithUnusedID", "Test SDL_IsGamepad() with IDs that aren't used yet", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestButtonFromAxis = {
    joystick_testButtonFromAxis, "joystick_testButtonFromAxis", "Test the events of gamepad buttons that are bound to an axis", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestOutputsFromHat = {
    joystick_testOutputsFromHat, "joystick_testOutputsFromHat", "Test the events of gamepad axes and buttons that are bound to a hat", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestOutputsFromButtons = {
    joystick_testOutputsFromButtons, "joystick_testOutputsFromButtons", "Test the events of gamepad axes and buttons that are bound to two buttons", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestButtonFromSeveralInputs = {
    joystick_testButtonFromSeveralInputs, "joystick_testButtonFromSeveralInputs", "Test the events of a gamepad button that is bound to axes and a button", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestMappingWithoutLastComma = {
    joystick_testMappingWithoutLastComma, "joystick_testMappingWithoutLastComma", "Test adding mappings that don't end with a comma", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestButtonFromMissingAxis = {
    joystick_testButtonFromMissingAxis, "joystick_testButtonFromMissingAxis", "Test gamepad buttons that are bound to a missing axis", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestMappingLabelHintPosition = {
    joystick_testMappingLabelHintPosition, "joystick_testMappingLabelHintPosition", "Test mappings with the hint for button labels at different positions", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestMappingFilePlatform = {
    joystick_testMappingFilePlatform, "joystick_testMappingFilePlatform", "Test mapping files with the platform as the last element", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestGuideButtonPressedAgain = {
    joystick_testGuideButtonPressedAgain, "joystick_testGuideButtonPressedAgain", "Test pressing the guide button twice in a short time", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestRestoreMappingOfOpenGamepad = {
    joystick_testRestoreMappingOfOpenGamepad, "joystick_testRestoreMappingOfOpenGamepad", "Test adding a mapping for an open gamepad that lost its mapping", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestVirtualBalls = {
    joystick_testVirtualBalls, "joystick_testVirtualBalls", "Test the trackballs of virtual joysticks", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestMappingForNameGUID = {
    joystick_testMappingForNameGUID, "joystick_testMappingForNameGUID", "Test that the name in a GUID does not select a driver", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestPlayerIndexAfterRemoval = {
    joystick_testPlayerIndexAfterRemoval, "joystick_testPlayerIndexAfterRemoval", "Test setting the player index of a disconnected joystick", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestPlayerIndexForInvalidID = {
    joystick_testPlayerIndexForInvalidID, "joystick_testPlayerIndexForInvalidID", "Test the player index of an invalid joystick ID", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestInvalidControlIndex = {
    joystick_testInvalidControlIndex, "joystick_testInvalidControlIndex", "Test reading joystick controls that do not exist", TEST_ENABLED
};
static const SDLTest_TestCaseReference joystickTestGUIDFields = {
    joystick_testGUIDFields, "joystick_testGUIDFields", "Read the packed fields of a joystick GUID", TEST_ENABLED
};

static const SDLTest_TestCaseReference joystickTestVendorOfShortName = {
    joystick_testVendorOfShortName, "joystick_testVendorOfShortName", "Test the vendor ID of joysticks with a short name", TEST_ENABLED
};

/* Sequence of Joystick routine test cases */
static const SDLTest_TestCaseReference *joystickTests[] = {
    &joystickTest1,
    &joystickTest2,
    &joystickTest3,
    &joystickTest4,
    &joystickTest5,
    &joystickTestMappingHugeNumbers,
    &joystickTestReloadMappingsWithOpenGamepad,
    &joystickTestChangeMappingOfUnpluggedGamepad,
    &joystickTestReloadMappingsWithDefaultMapping,
    &joystickTestMappingLongElement,
    &joystickTestMappingAllocationFailure,
    &joystickTestAutomaticMappingAllocationFailure,
    &joystickTestReloadMappingsEvents,
    &joystickTestAddDefaultMapping,
    &joystickTestIsGamepadWithUnusedID,
    &joystickTestButtonFromAxis,
    &joystickTestOutputsFromHat,
    &joystickTestOutputsFromButtons,
    &joystickTestButtonFromSeveralInputs,
    &joystickTestMappingWithoutLastComma,
    &joystickTestButtonFromMissingAxis,
    &joystickTestMappingLabelHintPosition,
    &joystickTestMappingFilePlatform,
    &joystickTestGuideButtonPressedAgain,
    &joystickTestRestoreMappingOfOpenGamepad,
    &joystickTestVirtualBalls,
    &joystickTestMappingForNameGUID,
    &joystickTestPlayerIndexAfterRemoval,
    &joystickTestPlayerIndexForInvalidID,
    &joystickTestInvalidControlIndex,
    &joystickTestGUIDFields,
    &joystickTestVendorOfShortName,
    NULL
};

/* Joystick routine test suite (global) */
SDLTest_TestSuiteReference joystickTestSuite = {
    "Joystick",
    joystickSetUp,
    joystickTests,
    joystickTearDown
};
