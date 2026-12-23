/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for gamepad mappings that need a device of a certain driver */

#include "SDL_internal.h"
#include "joystick/SDL_sysjoystick.h"
#include "joystick/SDL_joystick_c.h"

#include "regression.h"

/* Attaches a virtual joystick and gives it the GUID that the HIDAPI driver would use */
static SDL_JoystickID AttachHIDAPIJoystick(void)
{
    SDL_VirtualJoystickDesc desc;
    SDL_JoystickID instance_id;
    SDL_JoystickDevice *device;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_FLIGHT_STICK;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = 20;
    desc.nhats = 1;
    desc.vendor_id = 0x1234;
    desc.product_id = 0x5678;
    desc.name = "Test Device";
    instance_id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(instance_id != 0);

    SDL_LockJoysticks();
    for (device = SDL_GetJoystickDevices(); device; device = device->next) {
        if (device->instance_id == instance_id) {
            device->guid.data[14] = 'h';
            device->guid.data[15] = 0;
        }
    }
    SDL_UnlockJoysticks();
    REQUIRE(SDL_IsJoystickHIDAPI(SDL_GetJoystickGUIDForID(instance_id)));
    return instance_id;
}

/* Checks what an output is bound to, `expected` is a list of outputs and inputs like in a mapping */
static void CheckBindings(SDL_JoystickID instance_id, const char *mapping, const char *expected)
{
    SDL_Gamepad *gamepad;
    SDL_GamepadBinding **bindings;
    char actual[256] = "";

    CHECK(SDL_SetGamepadMapping(instance_id, mapping));
    gamepad = SDL_OpenGamepad(instance_id);
    REQUIRE(gamepad != NULL);
    bindings = SDL_GetGamepadBindings(gamepad, NULL);
    REQUIRE(bindings != NULL);

    for (int i = 0; bindings[i]; ++i) {
        const SDL_GamepadBinding *binding = bindings[i];
        const char *output = (binding->output_type == SDL_GAMEPAD_BINDTYPE_AXIS) ? SDL_GetGamepadStringForAxis(binding->output.axis.axis) : SDL_GetGamepadStringForButton(binding->output.button);
        char element[64];

        if (binding->input_type == SDL_GAMEPAD_BINDTYPE_HAT) {
            SDL_snprintf(element, sizeof(element), "%s:h%d.%d,", output, binding->input.hat.hat, binding->input.hat.hat_mask);
        } else {
            CHECK(binding->input_type == SDL_GAMEPAD_BINDTYPE_BUTTON);
            SDL_snprintf(element, sizeof(element), "%s:b%d,", output, binding->input.button);
        }
        SDL_strlcat(actual, element, sizeof(actual));
    }
    if (SDL_strcmp(actual, expected) != 0) {
        printf("mapping:  %s\nactual:   %s\nexpected: %s\n", mapping, actual, expected);
    }
    CHECK(SDL_strcmp(actual, expected) == 0);

    /* None of the inputs is active */
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i) {
        CHECK(!SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)i));
    }

    SDL_free(bindings);
    SDL_CloseGamepad(gamepad);
}

/* In SDL2 the d-pad was button 11 to 14 of HIDAPI joysticks. In SDL3 it is a hat, and the buttons after it have new numbers. */
static void hidapi_sdl2_mapping(void)
{
    SDL_JoystickID instance_id;

    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));
    instance_id = AttachHIDAPIJoystick();

    /* Every gamepad button is bound to the joystick button with the same number */
    CheckBindings(instance_id,
                  "*,SDL2,a:b0,back:b4,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle4:b19,",
                  "a:b0,back:b4,rightshoulder:b10,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,misc1:b11,paddle1:b12,paddle4:b15,");

    /* Some gamepad buttons are bound to other joystick buttons, the first two of these would be the buttons -2 and 1 if only the output counted */
    CheckBindings(instance_id,
                  "*,SDL2,dpdown:b12,misc1:b2,paddle1:b5,dpup:b1,dpleft:b10,a:b11,b:b13,x:b14,y:b15,lefttrigger:b16,righttrigger:b9,",
                  "dpdown:h0.4,misc1:b2,paddle1:b5,dpup:b1,dpleft:b10,a:h0.1,b:h0.8,x:h0.2,y:b11,lefttrigger:b12,righttrigger:b9,");

    /* SDL3 mappings are not changed */
    CheckBindings(instance_id,
                  "*,SDL3,a:b0,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,misc1:b11,paddle1:b15,y:b16,",
                  "a:b0,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,misc1:b11,paddle1:b15,y:b16,");

    SDL_DetachVirtualJoystick(instance_id);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "hidapi_sdl2_mapping", hidapi_sdl2_mapping },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
