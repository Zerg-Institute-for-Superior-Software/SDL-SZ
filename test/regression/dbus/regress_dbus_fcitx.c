/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The input method Fcitx, which is a service of the test here */
#include "testbus.h"

#include "core/linux/SDL_dbus.h"
#include "core/linux/SDL_fcitx.h"
#include "events/SDL_keyboard_c.h"

#include "regression.h"

#include "dbustest.h"

#define SERVICE_NAME "org.freedesktop.portal.Fcitx"
#define IM_INTERFACE "org.fcitx.Fcitx.InputMethod1"
#define IC_INTERFACE "org.fcitx.Fcitx.InputContext1"
#define IC_PATH      "/org/freedesktop/portal/inputcontext/7"

static bool HandleCall(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply;

    if (HandleSendSignal(service, call)) {
        return true;
    }

    reply = dbus_message_new_method_return(call);
    if (dbus_message_is_method_call(call, IM_INTERFACE, "CreateInputContext")) {
        const char *path = IC_PATH;
        unsigned char uuid[16] = { 0 };
        const unsigned char *uuid_ptr = uuid;
        dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_ARRAY, DBUS_TYPE_BYTE, &uuid_ptr, (int)sizeof(uuid), DBUS_TYPE_INVALID);
    }
    if (!dbus_message_get_no_reply(call)) {
        dbus_connection_send(service, reply, NULL);
    }
    dbus_message_unref(reply);
    return true;
}

static void Start(void)
{
    SDL_Window *window;

    REQUIRE(StartTestService(SERVICE_NAME, HandleCall));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    HookDBus();
    REQUIRE(SDL_Fcitx_Init());

    window = SDL_CreateWindow("test", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetKeyboardFocus(window));
    REQUIRE(SDL_StartTextInput(window));
}

static void Stop(void)
{
    SDL_Fcitx_Quit();
    SDL_Quit();
    StopTestService();
}

/* Adds an argument if the type isn't DBUS_TYPE_INVALID */
static void SendCommitString(int type, const void *value)
{
    DBusMessage *signal = dbus_message_new_signal(IC_PATH, IC_INTERFACE, "CommitString");

    if (type != DBUS_TYPE_INVALID) {
        dbus_message_append_args(signal, type, value, DBUS_TYPE_INVALID);
    }
    SendSignalToSDL(SERVICE_NAME, signal);
    SDL_Fcitx_PumpEvents();
}

/* Checks the text of all SDL_EVENT_TEXT_INPUT since the last call */
static void CheckText(const char *expected)
{
    char text[64] = "";
    SDL_Event event;

    SDL_PumpEvents();
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_INPUT, SDL_EVENT_TEXT_INPUT) == 1) {
        SDL_strlcat(text, event.text.text, sizeof(text));
        SDL_strlcat(text, ";", sizeof(text));
    }
    if (SDL_strcmp(text, expected) != 0) {
        printf("text is \"%s\", expected \"%s\"\n", text, expected);
        CHECK(!"the text is wrong");
    }
}

static void commit_string_with_wrong_types(void)
{
    const char *text = "hello";
    const char *path = "/hello";
    const dbus_int32_t number = 5;

    Start();
    SendCommitString(DBUS_TYPE_STRING, &text);
    CheckText("hello;");

    SendCommitString(DBUS_TYPE_INVALID, NULL);
    CheckText("");
    SendCommitString(DBUS_TYPE_INT32, &number);
    CheckText("");
    SendCommitString(DBUS_TYPE_OBJECT_PATH, &path);
    CheckText("");

    SendCommitString(DBUS_TYPE_STRING, &text);
    CheckText("hello;");
    Stop();
}

static const RegressionCase cases[] = {
    { "commit_string_with_wrong_types", commit_string_with_wrong_types },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
