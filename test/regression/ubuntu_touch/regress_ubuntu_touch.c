/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The environment of an app on Ubuntu Touch, which SDL reads when the global properties are created */
#include "SDL_internal.h"

#include "regression.h"

static bool HasProperty(SDL_PropertiesID props, const char *name, const char *expected)
{
    return SDL_strcmp(SDL_GetStringProperty(props, name, ""), expected) == 0;
}

static void malformed_app_id(void)
{
    static const char *malformed[] = { "", "myapp.me", "myapp.me_myapp" };
    SDL_PropertiesID props;
    int i;

    SDL_setenv_unsafe("XDG_SESSION_DESKTOP", "ubuntu-touch", 1);
    for (i = 0; i < (int)SDL_arraysize(malformed); ++i) {
        SDL_setenv_unsafe("APP_ID", malformed[i], 1);
        SDL_ClearError();
        CHECK_INT(SDL_GetGlobalProperties(), 0);
        CHECK(SDL_strcmp(SDL_GetError(), "Malformed APP_ID") == 0);
    }

    SDL_setenv_unsafe("APP_ID", "myapp.me_myapp_1.0.0", 1);
    props = SDL_GetGlobalProperties();
    CHECK(props != 0);
    CHECK(HasProperty(props, SDL_PROP_GLOBAL_SYSTEM_UBUNTU_TOUCH_APPID_STRING, "myapp.me"));
    CHECK(HasProperty(props, SDL_PROP_GLOBAL_SYSTEM_UBUNTU_TOUCH_HOOK_STRING, "myapp"));
    CHECK(HasProperty(props, SDL_PROP_GLOBAL_SYSTEM_UBUNTU_TOUCH_APP_VERSION_STRING, "1.0.0"));
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "malformed_app_id", malformed_app_id },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
