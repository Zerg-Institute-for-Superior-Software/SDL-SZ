/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "SDL_internal.h"
#include "regression.h"

#include "events/SDL_events_c.h"

static void case_dummy_driver_and_validation(void)
{
    SDL_Color col = { 11, 22, 33, 44 };

    // Before SDL_Init: must not crash and must return safe defaults.
    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_REDUCED_MOTION));
    CHECK(!SDL_GetSystemAccentColor(NULL));
    CHECK(!SDL_GetSystemAccentColor(&col));
    CHECK_INT(col.r, 11);
    CHECK(SDL_GetSystemTextScale() == 1.0f);
    CHECK(SDL_GetSystemCursorScale() == 1.0f);

    // Explicitly initialize dummy video driver (vtable pointers are NULL).
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));

    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_REDUCED_MOTION));
    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_REDUCED_TRANSPARENCY));
    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST));
    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_COLORBLIND));
    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_PERSIST_SCROLLBARS));
    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_SCREEN_READER));

    // Invalid enum values must fail cleanly.
    CHECK(!SDL_GetSystemPreference((SDL_SystemPreference)-1));
    CHECK(!SDL_GetSystemPreference((SDL_SystemPreference)999));

    // NULL color pointer must return invalid param error.
    CHECK(!SDL_GetSystemAccentColor(NULL));
    CHECK(!SDL_GetSystemAccentColor(&col));
    CHECK_INT(col.r, 11);
    CHECK_INT(col.g, 22);
    CHECK_INT(col.b, 33);
    CHECK_INT(col.a, 44);

    CHECK(SDL_GetSystemTextScale() == 1.0f);
    CHECK(SDL_GetSystemCursorScale() == 1.0f);

    // Event emission and description coverage.
    SDL_SendSystemPreferenceChangedEvent(SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST);
    bool saw_pref_ev = false;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_SYSTEM_PREFERENCE_CHANGED) {
            CHECK_INT(ev.pref.pref, SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST);
            char desc[256];
            int n = SDL_GetEventDescription(&ev, desc, sizeof(desc));
            CHECK(n > 0);
            CHECK(SDL_strstr(desc, "SDL_EVENT_SYSTEM_PREFERENCE_CHANGED") != NULL);
            saw_pref_ev = true;
        }
    }
    CHECK(saw_pref_ev);

    const SDL_EventType app_ev_types[3] = {
        SDL_EVENT_SYSTEM_TEXT_SCALE_CHANGED,
        SDL_EVENT_SYSTEM_CURSOR_SCALE_CHANGED,
        SDL_EVENT_SYSTEM_ACCENT_COLOR_CHANGED
    };
    for (int i = 0; i < 3; ++i) {
        SDL_Event d;
        char desc[256];
        SDL_zero(d);
        d.type = app_ev_types[i];
        int n = SDL_GetEventDescription(&d, desc, sizeof(desc));
        CHECK(n > 0);
        CHECK(SDL_strstr(desc, "SDL_EVENT_SYSTEM_") != NULL);
    }

    SDL_Quit();
}

static void case_native_platform_queries(void)
{
#ifdef SDL_PLATFORM_WINDOWS
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
    REQUIRE(SDL_strcmp(SDL_GetCurrentVideoDriver(), "windows") == 0);

    // Exercise every native Win32 preference query.
    (void)SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_REDUCED_MOTION);
    (void)SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_REDUCED_TRANSPARENCY);
    (void)SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST);
    (void)SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_PERSIST_SCROLLBARS);
    (void)SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_SCREEN_READER);
    // Colorblind is unsupported on Windows and returns false cleanly.
    CHECK(!SDL_GetSystemPreference(SDL_SYSTEM_PREFERENCE_COLORBLIND));

    const float text_scale = SDL_GetSystemTextScale();
    const float cursor_scale = SDL_GetSystemCursorScale();
    CHECK(!SDL_isnanf(text_scale) && !SDL_isinff(text_scale) && text_scale > 0.0f && text_scale <= 20.0f);
    CHECK(!SDL_isnanf(cursor_scale) && !SDL_isinff(cursor_scale) && cursor_scale > 0.0f && cursor_scale <= 20.0f);

    CHECK(!SDL_GetSystemAccentColor(NULL));
    SDL_Color accent = { 0, 0, 0, 0 };
    if (SDL_GetSystemAccentColor(&accent)) {
        // AccentColor exists on desktop Windows; alpha or RGB should be populated.
        CHECK(accent.r != 0 || accent.g != 0 || accent.b != 0 || accent.a != 0);
    }

    SDL_Quit();
#else
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
    const float text_scale = SDL_GetSystemTextScale();
    const float cursor_scale = SDL_GetSystemCursorScale();
    CHECK(!SDL_isnanf(text_scale) && !SDL_isinff(text_scale) && text_scale > 0.0f);
    CHECK(!SDL_isnanf(cursor_scale) && !SDL_isinff(cursor_scale) && cursor_scale > 0.0f);
    SDL_Quit();
#endif
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "dummy_driver_and_validation", case_dummy_driver_and_validation },
        { "native_platform_queries", case_native_platform_queries },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
