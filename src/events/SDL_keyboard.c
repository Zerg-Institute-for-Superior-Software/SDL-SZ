/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

// General keyboard handling code for SDL

#include "SDL_events_c.h"
#include "SDL_keymap_c.h"
#include "../stdlib/SDL_sysstdlib.h"
#include "../video/SDL_sysvideo.h"

#if 0
#define DEBUG_KEYBOARD
#endif

// Global keyboard information

#define KEYBOARD_HARDWARE        0x01
#define KEYBOARD_VIRTUAL         0x02
#define KEYBOARD_AUTORELEASE     0x04
#define KEYBOARD_IGNOREMODIFIERS 0x08

#define KEYBOARD_SOURCE_MASK (KEYBOARD_HARDWARE | KEYBOARD_AUTORELEASE)

#define KEYCODE_OPTION_HIDE_NUMPAD      0x01
#define KEYCODE_OPTION_FRENCH_NUMBERS   0x02
#define KEYCODE_OPTION_LATIN_LETTERS    0x04
#define DEFAULT_KEYCODE_OPTIONS         (KEYCODE_OPTION_FRENCH_NUMBERS | KEYCODE_OPTION_LATIN_LETTERS)

#define SDL_KEYBOARD_BITSET_WORDS ((SDL_SCANCODE_COUNT + 63) / 64)
#define SDL_KEYBOARD_INLINE_DEVICES 4

typedef struct SDL_KeyboardDeviceState
{
    SDL_KeyboardID id;
    Uint64 pressed[SDL_KEYBOARD_BITSET_WORDS];
    Uint32 pressed_count;
} SDL_KeyboardDeviceState;

typedef struct SDL_Keyboard
{
    // Data common to all keyboards
    SDL_Window *focus;
    SDL_Keymod modstate;
    Uint8 keysource[SDL_SCANCODE_COUNT];
    bool keystate[SDL_SCANCODE_COUNT];
    SDL_KeyboardDeviceState inline_devices[SDL_KEYBOARD_INLINE_DEVICES];
    SDL_KeyboardDeviceState *overflow_devices;
    int num_overflow_devices;
    int max_overflow_devices;
    SDL_Keymap *keymap;
    bool non_latin_events;
    Uint32 keycode_options;
    bool autorelease_pending;
    Uint64 hardware_timestamp;
} SDL_Keyboard;

static SDL_Keyboard SDL_keyboard;
static int SDL_keyboard_count;
static SDL_KeyboardID *SDL_keyboards;
static SDL_HashTable *SDL_keyboard_names;
static bool SDL_keyboard_quitting;

static void SDLCALL SDL_KeycodeOptionsChanged(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    SDL_Keyboard *keyboard = (SDL_Keyboard *)userdata;

    if (hint && *hint) {
        keyboard->keycode_options = 0;
        if (!SDL_strstr(hint, "none")) {
            if (SDL_strstr(hint, "hide_numpad")) {
                keyboard->keycode_options |= KEYCODE_OPTION_HIDE_NUMPAD;
            }
            if (SDL_strstr(hint, "french_numbers")) {
                keyboard->keycode_options |= KEYCODE_OPTION_FRENCH_NUMBERS;
            }
            if (SDL_strstr(hint, "latin_letters")) {
                keyboard->keycode_options |= KEYCODE_OPTION_LATIN_LETTERS;
            }
        }
    } else {
        keyboard->keycode_options = DEFAULT_KEYCODE_OPTIONS;
    }
}

// Public functions
bool SDL_InitKeyboard(void)
{
    SDL_AddHintCallback(SDL_HINT_KEYCODE_OPTIONS,
                        SDL_KeycodeOptionsChanged, &SDL_keyboard);

    SDL_keyboard_names = SDL_CreateHashTable(0, true, SDL_HashID, SDL_KeyMatchID, SDL_DestroyHashValue, NULL);

#ifdef SDL_PLATFORM_MACOS
    // macOS has no Num Lock state, the keypad always generates numbers
    SDL_keyboard.modstate |= SDL_KMOD_NUM;
#endif

    return true;
}

bool SDL_IsKeyboard(Uint16 vendor, Uint16 product, int num_keys)
{
    const int REAL_KEYBOARD_KEY_COUNT = 50;
    if (num_keys > 0 && num_keys < REAL_KEYBOARD_KEY_COUNT) {
        return false;
    }

    // Eventually we'll have a blacklist of devices that enumerate as keyboards but aren't really
    return true;
}

static int SDL_GetKeyboardIndex(SDL_KeyboardID keyboardID)
{
    for (int i = 0; i < SDL_keyboard_count; ++i) {
        if (keyboardID == SDL_keyboards[i]) {
            return i;
        }
    }
    return -1;
}

void SDL_AddKeyboard(SDL_KeyboardID keyboardID, const char *name)
{
    int keyboard_index = SDL_GetKeyboardIndex(keyboardID);
    if (keyboard_index >= 0) {
        // We already know about this keyboard
        return;
    }

    SDL_assert(keyboardID != 0);

    SDL_KeyboardID *keyboards = (SDL_KeyboardID *)SDL_realloc(SDL_keyboards, (SDL_keyboard_count + 1) * sizeof(*keyboards));
    if (!keyboards) {
        return;
    }
    keyboards[SDL_keyboard_count] = keyboardID;
    SDL_keyboards = keyboards;
    ++SDL_keyboard_count;

    if (!name) {
        name = "Keyboard";
    }
    // There is no table for the names if the video subsystem isn't initialized
    if (SDL_keyboard_names) {
        char *name_copy = SDL_strdup(name);
        if (!SDL_InsertIntoHashTable(SDL_keyboard_names, (const void *)(uintptr_t)keyboardID, name_copy, true)) {
            SDL_free(name_copy);
        }
    }

    SDL_Event event;
    SDL_zero(event);
    event.type = SDL_EVENT_KEYBOARD_ADDED;
    event.kdevice.which = keyboardID;
    SDL_PushEvent(&event);
}

static bool SDL_KeyboardDeviceHasKey(const SDL_KeyboardDeviceState *ds, SDL_Scancode scancode)
{
    const Uint32 word = (Uint32)scancode / 64u;
    const Uint64 bit = SDL_UINT64_C(1) << ((Uint32)scancode % 64u);
    return (ds->pressed[word] & bit) != 0;
}

static void SDL_KeyboardDeviceSetKey(SDL_KeyboardDeviceState *ds, SDL_Scancode scancode, bool down)
{
    const Uint32 word = (Uint32)scancode / 64u;
    const Uint64 bit = SDL_UINT64_C(1) << ((Uint32)scancode % 64u);
    const bool was_down = (ds->pressed[word] & bit) != 0;
    if (down && !was_down) {
        ds->pressed[word] |= bit;
        ++ds->pressed_count;
    } else if (!down && was_down) {
        ds->pressed[word] &= ~bit;
        SDL_assert(ds->pressed_count > 0);
        --ds->pressed_count;
    }
}

static SDL_KeyboardDeviceState *SDL_FindKeyboardDeviceState(SDL_Keyboard *keyboard, SDL_KeyboardID keyboardID)
{
    for (int i = 0; i < SDL_KEYBOARD_INLINE_DEVICES; ++i) {
        if (keyboard->inline_devices[i].pressed_count > 0 && keyboard->inline_devices[i].id == keyboardID) {
            return &keyboard->inline_devices[i];
        }
    }
    for (int i = 0; i < keyboard->num_overflow_devices; ++i) {
        if (keyboard->overflow_devices[i].pressed_count > 0 && keyboard->overflow_devices[i].id == keyboardID) {
            return &keyboard->overflow_devices[i];
        }
    }
    return NULL;
}

static SDL_KeyboardDeviceState *SDL_GetOrCreateKeyboardDeviceState(SDL_Keyboard *keyboard, SDL_KeyboardID keyboardID)
{
    SDL_KeyboardDeviceState *existing = SDL_FindKeyboardDeviceState(keyboard, keyboardID);
    if (existing) {
        return existing;
    }
    for (int i = 0; i < SDL_KEYBOARD_INLINE_DEVICES; ++i) {
        if (keyboard->inline_devices[i].pressed_count == 0) {
            SDL_zero(keyboard->inline_devices[i]);
            keyboard->inline_devices[i].id = keyboardID;
            return &keyboard->inline_devices[i];
        }
    }
    for (int i = 0; i < keyboard->num_overflow_devices; ++i) {
        if (keyboard->overflow_devices[i].pressed_count == 0) {
            SDL_zero(keyboard->overflow_devices[i]);
            keyboard->overflow_devices[i].id = keyboardID;
            return &keyboard->overflow_devices[i];
        }
    }
    if (keyboard->num_overflow_devices == keyboard->max_overflow_devices) {
        int new_max = keyboard->max_overflow_devices ? (keyboard->max_overflow_devices * 2) : 4;
        SDL_KeyboardDeviceState *grown = (SDL_KeyboardDeviceState *)SDL_realloc(keyboard->overflow_devices, (size_t)new_max * sizeof(*grown));
        if (!grown) {
            return NULL;
        }
        keyboard->overflow_devices = grown;
        keyboard->max_overflow_devices = new_max;
    }
    SDL_KeyboardDeviceState *slot = &keyboard->overflow_devices[keyboard->num_overflow_devices++];
    SDL_zero(*slot);
    slot->id = keyboardID;
    return slot;
}

static bool SDL_AnyKeyboardDeviceHasKey(const SDL_Keyboard *keyboard, SDL_Scancode scancode)
{
    for (int i = 0; i < SDL_KEYBOARD_INLINE_DEVICES; ++i) {
        if (keyboard->inline_devices[i].pressed_count > 0 &&
            SDL_KeyboardDeviceHasKey(&keyboard->inline_devices[i], scancode)) {
            return true;
        }
    }
    for (int i = 0; i < keyboard->num_overflow_devices; ++i) {
        if (keyboard->overflow_devices[i].pressed_count > 0 &&
            SDL_KeyboardDeviceHasKey(&keyboard->overflow_devices[i], scancode)) {
            return true;
        }
    }
    return false;
}

static void SDL_ClearKeyAcrossAllKeyboardDevices(SDL_Keyboard *keyboard, SDL_Scancode scancode)
{
    for (int i = 0; i < SDL_KEYBOARD_INLINE_DEVICES; ++i) {
        if (keyboard->inline_devices[i].pressed_count > 0) {
            SDL_KeyboardDeviceSetKey(&keyboard->inline_devices[i], scancode, false);
        }
    }
    for (int i = 0; i < keyboard->num_overflow_devices; ++i) {
        if (keyboard->overflow_devices[i].pressed_count > 0) {
            SDL_KeyboardDeviceSetKey(&keyboard->overflow_devices[i], scancode, false);
        }
    }
}

void SDL_RemoveKeyboard(SDL_KeyboardID keyboardID)
{
    int keyboard_index = SDL_GetKeyboardIndex(keyboardID);
    if (keyboard_index < 0) {
        // We don't know about this keyboard
        return;
    }

    // Unlink first: key-up event watchers can remove keyboards too.
    if (keyboard_index != SDL_keyboard_count - 1) {
        SDL_memmove(&SDL_keyboards[keyboard_index], &SDL_keyboards[keyboard_index + 1], (SDL_keyboard_count - keyboard_index - 1) * sizeof(SDL_keyboards[keyboard_index]));
    }
    --SDL_keyboard_count;

    if (!SDL_keyboard_quitting) {
        SDL_KeyboardDeviceState *ds = SDL_FindKeyboardDeviceState(&SDL_keyboard, keyboardID);
        if (ds && ds->pressed_count > 0) {
            for (int scancode = SDL_SCANCODE_UNKNOWN + 1; scancode < SDL_SCANCODE_COUNT; ++scancode) {
                ds = SDL_FindKeyboardDeviceState(&SDL_keyboard, keyboardID);
                if (!ds || ds->pressed_count == 0) {
                    break;
                }
                if (SDL_KeyboardDeviceHasKey(ds, (SDL_Scancode)scancode)) {
                    SDL_SendKeyboardKey(0, keyboardID, 0, (SDL_Scancode)scancode, false);
                }
            }
        }
    } else {
        SDL_KeyboardDeviceState *ds = SDL_FindKeyboardDeviceState(&SDL_keyboard, keyboardID);
        if (ds) {
            SDL_zerop(ds);
        }
    }

    if (!SDL_keyboard_quitting) {
        SDL_Event event;
        SDL_zero(event);
        event.type = SDL_EVENT_KEYBOARD_REMOVED;
        event.kdevice.which = keyboardID;
        SDL_PushEvent(&event);
    }
}

bool SDL_HasKeyboard(void)
{
    return (SDL_keyboard_count > 0);
}

SDL_KeyboardID *SDL_GetKeyboards(int *count)
{
    int i;
    SDL_KeyboardID *keyboards;

    keyboards = (SDL_KeyboardID *)SDL_malloc((SDL_keyboard_count + 1) * sizeof(*keyboards));
    if (keyboards) {
        if (count) {
            *count = SDL_keyboard_count;
        }

        for (i = 0; i < SDL_keyboard_count; ++i) {
            keyboards[i] = SDL_keyboards[i];
        }
        keyboards[i] = 0;
    } else {
        if (count) {
            *count = 0;
        }
    }

    return keyboards;
}

const char *SDL_GetKeyboardNameForID(SDL_KeyboardID instance_id)
{
    const char *name = NULL;

    switch (instance_id) {
    case SDL_GLOBAL_KEYBOARD_ID:
        name = "Keyboard";
        break;
    default:
        if (!SDL_FindInHashTable(SDL_keyboard_names, (const void *)(uintptr_t)instance_id, (const void **)&name)) {
            SDL_SetError("Keyboard %" SDL_PRIu32 " not found", instance_id);
            return NULL;
        }
        if (!name) {
            // SDL_strdup() failed during insert
            SDL_OutOfMemory();
            return NULL;
        }
        break;
    }
    return name;
}

void SDL_ResetKeyboard(void)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

#ifdef DEBUG_KEYBOARD
    SDL_Log("Resetting keyboard");
#endif
    for (int scancode = SDL_SCANCODE_UNKNOWN; scancode < SDL_SCANCODE_COUNT; ++scancode) {
        if (!keyboard->keystate[scancode]) {
            continue;
        }

        // Send a release for each device that pressed this key. A watcher can
        // change the device array, so fetch each slot again after dispatch.
        const int overflow_count = keyboard->num_overflow_devices;
        for (int i = 0; i < SDL_KEYBOARD_INLINE_DEVICES; ++i) {
            const SDL_KeyboardDeviceState *ds = &keyboard->inline_devices[i];
            if (ds->pressed_count && SDL_KeyboardDeviceHasKey(ds, (SDL_Scancode)scancode)) {
                SDL_SendKeyboardKey(0, ds->id, 0, (SDL_Scancode)scancode, false);
            }
        }
        for (int i = 0; i < overflow_count && i < keyboard->num_overflow_devices; ++i) {
            const SDL_KeyboardDeviceState *ds = &keyboard->overflow_devices[i];
            if (ds->pressed_count && SDL_KeyboardDeviceHasKey(ds, (SDL_Scancode)scancode)) {
                SDL_SendKeyboardKey(0, ds->id, 0, (SDL_Scancode)scancode, false);
            }
        }

        // Key state can still be set if device tracking ran out of memory.
        if (keyboard->keystate[scancode]) {
            SDL_SendKeyboardKey(0, SDL_GLOBAL_KEYBOARD_ID, 0, (SDL_Scancode)scancode, false);
        }
    }
}

SDL_Keymap *SDL_GetCurrentKeymap(bool ignore_options)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;
    SDL_Keymap *keymap = SDL_keyboard.keymap;

    if (keymap && !ignore_options) {
        const Uint32 keymap_flags = SDL_GetKeymapFlags(keymap);
        if (keymap_flags & SDL_KEYMAP_THAI_KEYBOARD) {
            // Thai keyboards are QWERTY plus Thai characters, use the default QWERTY keymap
            return NULL;
        }

        if ((keyboard->keycode_options & KEYCODE_OPTION_LATIN_LETTERS) &&
            !(keymap_flags & SDL_KEYMAP_LATIN_LETTERS)) {
            // We'll use the default QWERTY keymap
            return NULL;
        }
    }

    return keymap;
}

SDL_Keymod SDL_GetKeymapEventModifiers(SDL_Keymap *keymap, SDL_Scancode scancode)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if ((keyboard->keycode_options & KEYCODE_OPTION_FRENCH_NUMBERS) &&
        (SDL_GetKeymapFlags(keymap) & SDL_KEYMAP_FRENCH_NUMBERS) &&
        (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_0)) {
        // Add the shift state to generate a numeric keycode
        return SDL_KMOD_SHIFT;
    }

    // We won't be applying any modifiers by default
    return SDL_KMOD_NONE;
}

void SDL_SetKeymap(SDL_Keymap *keymap, bool send_event)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    // The other keymaps belong to the video driver
    const Uint32 old_keymap_flags = SDL_GetKeymapFlags(keyboard->keymap);
    if (keyboard->keymap != keymap && (old_keymap_flags & SDL_KEYMAP_AUTO_RELEASE)) {
        SDL_DestroyKeymap(keyboard->keymap);
    }

    keyboard->keymap = keymap;
    SDL_DetermineKeymapLayout(keymap);

    if (send_event) {
        SDL_SendKeymapChangedEvent();
    }
}

static SDL_Scancode GetNextReservedScancode(void)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if (!keyboard->keymap) {
        keyboard->keymap = SDL_CreateKeymap(true);
    }

    return SDL_GetKeymapNextReservedScancode(keyboard->keymap);
}

static void SetKeymapEntry(SDL_Scancode scancode, SDL_Keymod modstate, SDL_Keycode keycode)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if (!keyboard->keymap) {
        keyboard->keymap = SDL_CreateKeymap(true);
    }

    SDL_SetKeymapEntry(keyboard->keymap, scancode, modstate, keycode);
}

static bool IsNonLatinLetter(SDL_Keycode keycode)
{
    // The other blocks contain Latin letters, or symbols that are also on Latin keyboards
    return (keycode >= 0x370 && keycode < 0x1E00) ||
           (keycode >= 0x1F00 && keycode < 0x2000) ||
           keycode >= 0x2C80;
}

/* Some platforms don't provide a keymap, but the keycode of each key that is pressed.
 * We put these in a keymap, but it isn't complete, so SDL_DetermineKeymapLayout() can't be used for it.
 */
static void SetKeymapEntryFromEvent(SDL_Scancode scancode, SDL_Keymod modstate, SDL_Keycode keycode)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;
    const bool shifted = (modstate & (SDL_KMOD_SHIFT | SDL_KMOD_CAPS)) != 0;

    SetKeymapEntry(scancode, modstate, keycode);

    if (modstate & (SDL_KMOD_ALT | SDL_KMOD_MODE | SDL_KMOD_LEVEL5)) {
        return;
    }

    // The last letter tells us the kind of layout, because the user can switch to another one.
    // Shifted Latin letters don't, because they are also on Hebrew keyboards.
    if (IsNonLatinLetter(keycode)) {
        keyboard->non_latin_events = true;
    } else if (!shifted && SDL_isalpha((int)keycode)) {
        keyboard->non_latin_events = false;
    }

    // Key events contain the keycode without modifiers. If the first press of a letter has shift or
    // caps lock, we don't know that yet, but it's normally the lowercase letter.
    if (shifted) {
        Uint32 folded[3];

        if (SDL_GetKeymapKeycode(keyboard->keymap, scancode, SDL_KMOD_NONE) == SDL_GetKeymapKeycode(NULL, scancode, SDL_KMOD_NONE) &&
            SDL_CaseFoldUnicode(keycode, folded) == 1 && folded[0] != keycode) {
            SetKeymapEntry(scancode, SDL_KMOD_NONE, folded[0]);
        }
    }
}

SDL_Window *SDL_GetKeyboardFocus(void)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    return keyboard->focus;
}

bool SDL_SetKeyboardFocus(SDL_Window *window)
{
#if !defined(SDL_PLATFORM_IOS) && !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_OPENHARMONY)
    SDL_VideoDevice *video = SDL_GetVideoDevice();
#endif
    SDL_Keyboard *keyboard = &SDL_keyboard;
    SDL_Mouse *mouse = SDL_GetMouse();

    if (window) {
        if (!SDL_ObjectValid(window, SDL_OBJECT_TYPE_WINDOW) || window->is_destroying) {
            return SDL_SetError("Invalid window");
        }
    }

    if (keyboard->focus && !window) {
        // We won't get anymore keyboard messages, so reset keyboard state
        SDL_ResetKeyboard();
    }

    // See if the current window has lost focus
    if (keyboard->focus && keyboard->focus != window) {
        SDL_SendWindowEvent(keyboard->focus, SDL_EVENT_WINDOW_FOCUS_LOST, 0, 0);

#if !defined(SDL_PLATFORM_IOS) && !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_OPENHARMONY)
        // Ensures IME compositions are committed
        if (SDL_TextInputActive(keyboard->focus)) {
            if (video && video->StopTextInput) {
                video->StopTextInput(video, keyboard->focus);
            }
        }
#endif // !SDL_PLATFORM_IOS && !SDL_PLATFORM_ANDROID
    }

    if (keyboard->focus && !window) {
        // Also leave mouse relative mode
        if (mouse->relative_mode) {
            SDL_SetRelativeMouseMode(false);

            SDL_Window *focus = keyboard->focus;
            if ((focus->flags & SDL_WINDOW_MINIMIZED) != 0) {
                // We can't warp the mouse within minimized windows, so manually restore the position
                float x = focus->x + mouse->x;
                float y = focus->y + mouse->y;
                SDL_WarpMouseGlobal(x, y);
            }
        }
    }

    keyboard->focus = window;

    if (keyboard->focus) {
        SDL_SendWindowEvent(keyboard->focus, SDL_EVENT_WINDOW_FOCUS_GAINED, 0, 0);

#if !defined(SDL_PLATFORM_IOS) && !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_OPENHARMONY)
        if (SDL_TextInputActive(keyboard->focus)) {
            if (video && video->StartTextInput) {
                video->StartTextInput(video, keyboard->focus, keyboard->focus->text_input_props);
            }
        }
#endif // !SDL_PLATFORM_IOS && !SDL_PLATFORM_ANDROID
    }

    SDL_UpdateRelativeMouseMode();

    return true;
}

static SDL_Keycode SDL_ConvertNumpadKeycode(SDL_Keycode keycode, bool numlock)
{
    switch (keycode) {
    case SDLK_KP_DIVIDE:
        return SDLK_SLASH;
    case SDLK_KP_MULTIPLY:
        return SDLK_ASTERISK;
    case SDLK_KP_MINUS:
        return SDLK_MINUS;
    case SDLK_KP_PLUS:
        return SDLK_PLUS;
    case SDLK_KP_ENTER:
        return SDLK_RETURN;
    case SDLK_KP_1:
        return numlock ? SDLK_1 : SDLK_END;
    case SDLK_KP_2:
        return numlock ? SDLK_2 : SDLK_DOWN;
    case SDLK_KP_3:
        return numlock ? SDLK_3 : SDLK_PAGEDOWN;
    case SDLK_KP_4:
        return numlock ? SDLK_4 : SDLK_LEFT;
    case SDLK_KP_5:
        return numlock ? SDLK_5 : SDLK_CLEAR;
    case SDLK_KP_6:
        return numlock ? SDLK_6 : SDLK_RIGHT;
    case SDLK_KP_7:
        return numlock ? SDLK_7 : SDLK_HOME;
    case SDLK_KP_8:
        return numlock ? SDLK_8 : SDLK_UP;
    case SDLK_KP_9:
        return numlock ? SDLK_9 : SDLK_PAGEUP;
    case SDLK_KP_0:
        return numlock ? SDLK_0 : SDLK_INSERT;
    case SDLK_KP_PERIOD:
        return numlock ? SDLK_PERIOD : SDLK_DELETE;
    case SDLK_KP_EQUALS:
        return SDLK_EQUALS;
    case SDLK_KP_COMMA:
        return SDLK_COMMA;
    case SDLK_KP_EQUALSAS400:
        return SDLK_EQUALS;
    case SDLK_KP_LEFTPAREN:
        return SDLK_LEFTPAREN;
    case SDLK_KP_RIGHTPAREN:
        return SDLK_RIGHTPAREN;
    case SDLK_KP_LEFTBRACE:
        return SDLK_LEFTBRACE;
    case SDLK_KP_RIGHTBRACE:
        return SDLK_RIGHTBRACE;
    case SDLK_KP_TAB:
        return SDLK_TAB;
    case SDLK_KP_BACKSPACE:
        return SDLK_BACKSPACE;
    case SDLK_KP_A:
        return SDLK_A;
    case SDLK_KP_B:
        return SDLK_B;
    case SDLK_KP_C:
        return SDLK_C;
    case SDLK_KP_D:
        return SDLK_D;
    case SDLK_KP_E:
        return SDLK_E;
    case SDLK_KP_F:
        return SDLK_F;
    case SDLK_KP_PERCENT:
        return SDLK_PERCENT;
    case SDLK_KP_LESS:
        return SDLK_LESS;
    case SDLK_KP_GREATER:
        return SDLK_GREATER;
    case SDLK_KP_AMPERSAND:
        return SDLK_AMPERSAND;
    case SDLK_KP_COLON:
        return SDLK_COLON;
    case SDLK_KP_HASH:
        return SDLK_HASH;
    case SDLK_KP_SPACE:
        return SDLK_SPACE;
    case SDLK_KP_AT:
        return SDLK_AT;
    case SDLK_KP_EXCLAM:
        return SDLK_EXCLAIM;
    case SDLK_KP_PLUSMINUS:
        return SDLK_PLUSMINUS;
    default:
        return keycode;
    }
}

SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode scancode, SDL_Keymod modstate, bool key_event)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if (key_event) {
        SDL_Keymap *keymap = SDL_GetCurrentKeymap(false);
        const bool numlock = (modstate & SDL_KMOD_NUM) != 0;

        if (keyboard->keymap && !(SDL_GetKeymapFlags(keyboard->keymap) & SDL_KEYMAP_LAYOUT_DETERMINED)) {
            // This keymap has the keycodes that we got with key events, so use them unless an option replaces them
            keymap = keyboard->keymap;
            if ((keyboard->keycode_options & KEYCODE_OPTION_LATIN_LETTERS) && keyboard->non_latin_events) {
                // We'll use the default QWERTY keymap
                keymap = NULL;
            } else if ((keyboard->keycode_options & KEYCODE_OPTION_FRENCH_NUMBERS) &&
                       (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_0) &&
                       !SDL_isdigit((int)SDL_GetKeymapKeycode(keymap, scancode, SDL_KMOD_NONE))) {
                // The default keymap has the numbers in this row
                keymap = NULL;
            }
        }

        SDL_Keycode keycode = SDL_GetKeymapKeycode(keymap, scancode, SDL_GetKeymapEventModifiers(keymap, scancode));

        if (keyboard->keycode_options & KEYCODE_OPTION_HIDE_NUMPAD) {
            keycode = SDL_ConvertNumpadKeycode(keycode, numlock);
        }
        return keycode;
    }

    return SDL_GetKeymapKeycode(keyboard->keymap, scancode, modstate);
}

SDL_Scancode SDL_GetScancodeFromKey(SDL_Keycode key, SDL_Keymod *modstate)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    return SDL_GetKeymapScancode(keyboard->keymap, key, modstate);
}

static bool SDL_SendKeyboardKeyInternal(Uint64 timestamp, Uint32 flags, SDL_KeyboardID keyboardID, int rawcode, SDL_Scancode scancode, bool down)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;
    bool posted = false;
    SDL_Keycode keycode = SDLK_UNKNOWN;
    Uint32 type;
    bool repeat = false;
    const Uint8 source = flags & KEYBOARD_SOURCE_MASK;

#ifdef DEBUG_KEYBOARD
    SDL_Log("The '%s' key has been %s", SDL_GetScancodeName(scancode), down ? "pressed" : "released");
#endif

    // Figure out what type of event this is
    if (down) {
        type = SDL_EVENT_KEY_DOWN;
    } else {
        type = SDL_EVENT_KEY_UP;
    }

    bool update_modifiers = true;

    if (scancode > SDL_SCANCODE_UNKNOWN && scancode < SDL_SCANCODE_COUNT) {
        // Drop events that don't change state, tracking pressed keys per keyboard ID
        // so releasing the same key simultaneously on two keyboards delivers both KEY_UP events.
        if (down) {
            SDL_KeyboardDeviceState *ds = SDL_FindKeyboardDeviceState(keyboard, keyboardID);
            const bool device_was_down = ds ? SDL_KeyboardDeviceHasKey(ds, scancode) : false;
            if (device_was_down) {
                if (!(keyboard->keysource[scancode] & source)) {
                    keyboard->keysource[scancode] |= source;
                    return false;
                }
                repeat = true;
            } else if (keyboard->keystate[scancode] &&
                       keyboardID == SDL_GLOBAL_KEYBOARD_ID &&
                       !(keyboard->keysource[scancode] & source)) {
                keyboard->keysource[scancode] |= source;
                return false;
            } else {
                ds = SDL_GetOrCreateKeyboardDeviceState(keyboard, keyboardID);
                if (ds) {
                    SDL_KeyboardDeviceSetKey(ds, scancode, true);
                }
            }
            keyboard->keysource[scancode] |= source;
            keyboard->keystate[scancode] = true;
        } else {
            SDL_KeyboardDeviceState *ds = SDL_FindKeyboardDeviceState(keyboard, keyboardID);
            const bool device_was_down = ds ? SDL_KeyboardDeviceHasKey(ds, scancode) : false;
            if (device_was_down) {
                SDL_KeyboardDeviceSetKey(ds, scancode, false);
                const bool still_held = SDL_AnyKeyboardDeviceHasKey(keyboard, scancode);
                keyboard->keystate[scancode] = still_held;
                if (!still_held) {
                    keyboard->keysource[scancode] = 0;
                } else {
                    update_modifiers = false;
                }
            } else if (keyboard->keystate[scancode]) {
                if (keyboardID == SDL_GLOBAL_KEYBOARD_ID) {
                    SDL_ClearKeyAcrossAllKeyboardDevices(keyboard, scancode);
                    keyboard->keystate[scancode] = false;
                    keyboard->keysource[scancode] = 0;
                } else {
                    SDL_KeyboardDeviceState *global_ds = SDL_FindKeyboardDeviceState(keyboard, SDL_GLOBAL_KEYBOARD_ID);
                    if (global_ds && SDL_KeyboardDeviceHasKey(global_ds, scancode)) {
                        SDL_KeyboardDeviceSetKey(global_ds, scancode, false);
                        const bool still_held = SDL_AnyKeyboardDeviceHasKey(keyboard, scancode);
                        keyboard->keystate[scancode] = still_held;
                        if (!still_held) {
                            keyboard->keysource[scancode] = 0;
                        } else {
                            update_modifiers = false;
                        }
                    } else {
                        return false;
                    }
                }
            } else {
                return false;
            }
        }

        keycode = SDL_GetKeyFromScancode(scancode, keyboard->modstate, true);

    } else if (rawcode == 0) {
        // Nothing to do!
        return false;
    }

    if (source == KEYBOARD_HARDWARE) {
        keyboard->hardware_timestamp = SDL_GetTicks();
    } else if (source == KEYBOARD_AUTORELEASE) {
        keyboard->autorelease_pending = true;
    }

    // Update modifiers state if applicable
    if (!(flags & KEYBOARD_IGNOREMODIFIERS) && !repeat && update_modifiers) {
        SDL_Keymod modifier;

        switch (keycode) {
        case SDLK_LCTRL:
            modifier = SDL_KMOD_LCTRL;
            break;
        case SDLK_RCTRL:
            modifier = SDL_KMOD_RCTRL;
            break;
        case SDLK_LSHIFT:
            modifier = SDL_KMOD_LSHIFT;
            break;
        case SDLK_RSHIFT:
            modifier = SDL_KMOD_RSHIFT;
            break;
        case SDLK_LALT:
            modifier = SDL_KMOD_LALT;
            break;
        case SDLK_RALT:
            modifier = SDL_KMOD_RALT;
            break;
        case SDLK_LGUI:
            modifier = SDL_KMOD_LGUI;
            break;
        case SDLK_RGUI:
            modifier = SDL_KMOD_RGUI;
            break;
        case SDLK_MODE:
            modifier = SDL_KMOD_MODE;
            break;
        default:
            modifier = SDL_KMOD_NONE;
            break;
        }
        if (SDL_EVENT_KEY_DOWN == type) {
            switch (keycode) {
            case SDLK_NUMLOCKCLEAR:
#ifdef SDL_PLATFORM_MACOS
                // On macOS this is the Clear key and Num Lock is always on
#else
                keyboard->modstate ^= SDL_KMOD_NUM;
#endif
                break;
            case SDLK_CAPSLOCK:
                keyboard->modstate ^= SDL_KMOD_CAPS;
                break;
            case SDLK_SCROLLLOCK:
                keyboard->modstate ^= SDL_KMOD_SCROLL;
                break;
            default:
                keyboard->modstate |= modifier;
                break;
            }
        } else {
            keyboard->modstate &= ~modifier;
        }
    }

    // Post the event, if desired
    if (SDL_EventEnabled(type)) {
        SDL_Event event;
        event.type = type;
        event.common.timestamp = timestamp;
        event.key.scancode = scancode;
        event.key.key = keycode;
        event.key.mod = keyboard->modstate;
        event.key.raw = (Uint16)rawcode;
        event.key.down = down;
        event.key.repeat = repeat;
        event.key.windowID = keyboard->focus ? keyboard->focus->id : 0;
        event.key.which = keyboardID;
        posted = SDL_PushEvent(&event);
    }

    /* If the keyboard is grabbed and the grabbed window is in full-screen,
       minimize the window when we receive Alt+Tab, unless the application
       has explicitly opted out of this behavior. */
    if (keycode == SDLK_TAB && down &&
        (keyboard->modstate & SDL_KMOD_ALT) &&
        keyboard->focus &&
        (keyboard->focus->flags & SDL_WINDOW_KEYBOARD_GRABBED) &&
        (keyboard->focus->flags & SDL_WINDOW_FULLSCREEN) &&
        SDL_GetHintBoolean(SDL_HINT_ALLOW_ALT_TAB_WHILE_GRABBED, true)) {
        /* We will temporarily forfeit our grab by minimizing our window,
           allowing the user to escape the application */
        SDL_MinimizeWindow(keyboard->focus);
    }

    return posted;
}

void SDL_SendKeyboardUnicodeKey(Uint64 timestamp, Uint32 ch)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;
    SDL_Keymod modstate = SDL_KMOD_NONE;
    SDL_Scancode scancode;

    if (ch == '\n') {
        ch = SDLK_RETURN;
    }
    scancode = SDL_GetKeymapScancode(keyboard->keymap, ch, &modstate);

    // Make sure we have this keycode in our keymap
    if (scancode == SDL_SCANCODE_UNKNOWN && ch < SDLK_SCANCODE_MASK) {
        scancode = GetNextReservedScancode();
        SetKeymapEntry(scancode, modstate, ch);
    }

    if (modstate & SDL_KMOD_SHIFT) {
        // If the character uses shift, press shift down
        SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_VIRTUAL, SDL_GLOBAL_KEYBOARD_ID, 0, SDL_SCANCODE_LSHIFT, true);
    }

    // Send a keydown and keyup for the character
    SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_VIRTUAL, SDL_GLOBAL_KEYBOARD_ID, 0, scancode, true);
    SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_VIRTUAL, SDL_GLOBAL_KEYBOARD_ID, 0, scancode, false);

    if (modstate & SDL_KMOD_SHIFT) {
        // If the character uses shift, release shift
        SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_VIRTUAL, SDL_GLOBAL_KEYBOARD_ID, 0, SDL_SCANCODE_LSHIFT, false);
    }
}

bool SDL_SendKeyboardKey(Uint64 timestamp, SDL_KeyboardID keyboardID, int rawcode, SDL_Scancode scancode, bool down)
{
    return SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_HARDWARE, keyboardID, rawcode, scancode, down);
}

bool SDL_SendKeyboardKeyAndKeycode(Uint64 timestamp, SDL_KeyboardID keyboardID, int rawcode, SDL_Scancode scancode, SDL_Keycode keycode, bool down)
{
    if (down) {
        // Make sure we have this keycode in our keymap
        SetKeymapEntryFromEvent(scancode, SDL_GetModState(), keycode);
    }

    return SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_HARDWARE, keyboardID, rawcode, scancode, down);
}

bool SDL_SendKeyboardKeyIgnoreModifiers(Uint64 timestamp, SDL_KeyboardID keyboardID, int rawcode, SDL_Scancode scancode, bool down)
{
    return SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_HARDWARE | KEYBOARD_IGNOREMODIFIERS, keyboardID, rawcode, scancode, down);
}

bool SDL_SendKeyboardKeyAutoRelease(Uint64 timestamp, SDL_Scancode scancode)
{
    return SDL_SendKeyboardKeyInternal(timestamp, KEYBOARD_AUTORELEASE, SDL_GLOBAL_KEYBOARD_ID, 0, scancode, true);
}

void SDL_ReleaseAutoReleaseKeys(void)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;
    int scancode;

    if (keyboard->autorelease_pending) {
        for (scancode = SDL_SCANCODE_UNKNOWN; scancode < SDL_SCANCODE_COUNT; ++scancode) {
            if (keyboard->keysource[scancode] == KEYBOARD_AUTORELEASE) {
                SDL_SendKeyboardKeyInternal(0, KEYBOARD_AUTORELEASE, SDL_GLOBAL_KEYBOARD_ID, 0, (SDL_Scancode)scancode, false);
            }
        }
        keyboard->autorelease_pending = false;
    }

    if (keyboard->hardware_timestamp) {
        // Keep hardware keyboard "active" for 250 ms
        if (SDL_GetTicks() >= keyboard->hardware_timestamp + 250) {
            keyboard->hardware_timestamp = 0;
        }
    }
}

bool SDL_HardwareKeyboardKeyPressed(void)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;
    int scancode;

    for (scancode = SDL_SCANCODE_UNKNOWN; scancode < SDL_SCANCODE_COUNT; ++scancode) {
        if (keyboard->keysource[scancode] & KEYBOARD_HARDWARE) {
            return true;
        }
    }

    return keyboard->hardware_timestamp ? true : false;
}

void SDL_SendKeyboardText(const char *text)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if (!keyboard->focus || !SDL_TextInputActive(keyboard->focus)) {
        return;
    }

    if (!text || !*text) {
        return;
    }

    // Don't post text events for unprintable characters
    if (SDL_iscntrl((unsigned char)*text)) {
        return;
    }

    // Post the event, if desired
    if (SDL_EventEnabled(SDL_EVENT_TEXT_INPUT)) {
        SDL_Event event;
        event.type = SDL_EVENT_TEXT_INPUT;
        event.common.timestamp = 0;
        event.text.windowID = keyboard->focus ? keyboard->focus->id : 0;

        if (SDL_GetHintBoolean("SDL2_COMPAT", false)) {
            size_t pos = 0, advance, length = SDL_strlen(text);

            // Limit SDL_EVENT_TEXT_INPUT events to 32 bytes for SDL2 compatibility
            while (pos < length) {
                char trimmed_text[32];

                advance = SDL_utf8strlcpy(trimmed_text, text + pos, SDL_arraysize(trimmed_text));
                if (!advance) {
                    break;
                }
                pos += advance;

                event.text.text = SDL_CreateTemporaryString(trimmed_text);
                if (!event.text.text) {
                    return;
                }
                SDL_PushEvent(&event);
            }
        } else {
            event.text.text = SDL_CreateTemporaryString(text);
            if (!event.text.text) {
                return;
            }
            SDL_PushEvent(&event);
        }
    }
}

void SDL_SendEditingText(const char *text, int start, int length)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if (!keyboard->focus || !SDL_TextInputActive(keyboard->focus)) {
        return;
    }

    if (!text) {
        return;
    }

    // Post the event, if desired
    if (SDL_EventEnabled(SDL_EVENT_TEXT_EDITING)) {
        SDL_Event event;

        event.type = SDL_EVENT_TEXT_EDITING;
        event.common.timestamp = 0;
        event.edit.windowID = keyboard->focus ? keyboard->focus->id : 0;
        event.edit.start = start;
        event.edit.length = length;
        event.edit.text = SDL_CreateTemporaryString(text);
        if (!event.edit.text) {
            return;
        }
        SDL_PushEvent(&event);
    }
}

static const char * const *CreateCandidatesForEvent(char **candidates, int num_candidates)
{
    const char **event_candidates;
    int i;
    char *ptr;
    size_t total_length = (num_candidates + 1) * sizeof(*event_candidates);

    for (i = 0; i < num_candidates; ++i) {
        size_t length = SDL_strlen(candidates[i]) + 1;

        total_length += length;
    }

    event_candidates = (const char **)SDL_AllocateTemporaryMemory(total_length);
    if (!event_candidates) {
        return NULL;
    }
    ptr = (char *)(event_candidates + (num_candidates + 1));

    for (i = 0; i < num_candidates; ++i) {
        size_t length = SDL_strlen(candidates[i]) + 1;

        event_candidates[i] = ptr;
        SDL_memcpy(ptr, candidates[i], length);
        ptr += length;
    }
    event_candidates[i] = NULL;

    return event_candidates;
}

void SDL_SendEditingTextCandidates(char **candidates, int num_candidates, int selected_candidate, bool horizontal)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if (!keyboard->focus || !SDL_TextInputActive(keyboard->focus)) {
        return;
    }

    // Post the event, if desired
    if (SDL_EventEnabled(SDL_EVENT_TEXT_EDITING_CANDIDATES)) {
        SDL_Event event;

        event.type = SDL_EVENT_TEXT_EDITING_CANDIDATES;
        event.common.timestamp = 0;
        event.edit.windowID = keyboard->focus ? keyboard->focus->id : 0;
        if (num_candidates > 0) {
            const char * const *event_candidates = CreateCandidatesForEvent(candidates, num_candidates);
            if (!event_candidates) {
                return;
            }
            event.edit_candidates.candidates = event_candidates;
            event.edit_candidates.num_candidates = num_candidates;
            event.edit_candidates.selected_candidate = selected_candidate;
            event.edit_candidates.horizontal = horizontal;
        } else {
            event.edit_candidates.candidates = NULL;
            event.edit_candidates.num_candidates = 0;
            event.edit_candidates.selected_candidate = -1;
            event.edit_candidates.horizontal = false;
        }
        SDL_PushEvent(&event);
    }
}

void SDL_QuitKeyboard(void)
{
    SDL_keyboard_quitting = true;

    for (int i = SDL_keyboard_count; i--;) {
        SDL_RemoveKeyboard(SDL_keyboards[i]);
    }
    SDL_free(SDL_keyboards);
    SDL_keyboards = NULL;

    SDL_zeroa(SDL_keyboard.inline_devices);
    SDL_free(SDL_keyboard.overflow_devices);
    SDL_keyboard.overflow_devices = NULL;
    SDL_keyboard.num_overflow_devices = 0;
    SDL_keyboard.max_overflow_devices = 0;
    SDL_zeroa(SDL_keyboard.keystate);
    SDL_zeroa(SDL_keyboard.keysource);

    SDL_DestroyHashTable(SDL_keyboard_names);
    SDL_keyboard_names = NULL;

    const Uint32 keymap_flags = SDL_GetKeymapFlags(SDL_keyboard.keymap);
    if (keymap_flags & SDL_KEYMAP_AUTO_RELEASE) {
        SDL_DestroyKeymap(SDL_keyboard.keymap);
        SDL_keyboard.keymap = NULL;
    }
    SDL_keyboard.non_latin_events = false;

    SDL_RemoveHintCallback(SDL_HINT_KEYCODE_OPTIONS,
                        SDL_KeycodeOptionsChanged, &SDL_keyboard);

    SDL_keyboard_quitting = false;
}

const bool *SDL_GetKeyboardState(int *numkeys)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    if (numkeys) {
        *numkeys = SDL_SCANCODE_COUNT;
    }
    return keyboard->keystate;
}

SDL_Keymod SDL_GetModState(void)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    return keyboard->modstate;
}

void SDL_SetModState(SDL_Keymod modstate)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;

    keyboard->modstate = modstate;
}

// Note that SDL_ToggleModState() is not a public API. SDL_SetModState() is.
void SDL_ToggleModState(SDL_Keymod modstate, bool toggle)
{
    SDL_Keyboard *keyboard = &SDL_keyboard;
    if (toggle) {
        keyboard->modstate |= modstate;
    } else {
        keyboard->modstate &= ~modstate;
    }
}

