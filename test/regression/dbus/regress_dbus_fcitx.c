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
#include "core/unix/SDL_appid.h"
#include "events/SDL_keyboard_c.h"

#include "regression.h"

#include "dbustest.h"

#include <sys/mman.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>

#define SERVICE_NAME "org.freedesktop.portal.Fcitx"
#define IM_INTERFACE "org.fcitx.Fcitx.InputMethod1"
#define IC_INTERFACE "org.fcitx.Fcitx.InputContext1"
#define IC_PATH      "/org/freedesktop/portal/inputcontext/7"

/* The calls for the input context. SDL doesn't wait for them, so they are only complete after SendSignalToSDL(). */
static char ic_calls[256];

static char app_name[64];

static bool HandleCall(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply;

    if (HandleSendSignal(service, call)) {
        return true;
    }

    reply = dbus_message_new_method_return(call);
    if (dbus_message_has_interface(call, IC_INTERFACE)) {
        SDL_strlcat(ic_calls, dbus_message_get_path(call), sizeof(ic_calls));
        SDL_strlcat(ic_calls, " ", sizeof(ic_calls));
        SDL_strlcat(ic_calls, dbus_message_get_member(call), sizeof(ic_calls));
        SDL_strlcat(ic_calls, ";", sizeof(ic_calls));
    }
    if (dbus_message_is_method_call(call, IM_INTERFACE, "CreateInputContext")) {
        const char *path = IC_PATH;
        unsigned char uuid[16] = { 0 };
        const unsigned char *uuid_ptr = uuid;
        const char *name = "";
        DBusMessageIter iter, array, fields;

        /* The argument is [("program", name)] */
        REQUIRE(dbus_message_has_signature(call, "a(ss)"));
        dbus_message_iter_init(call, &iter);
        dbus_message_iter_recurse(&iter, &array);
        dbus_message_iter_recurse(&array, &fields);
        dbus_message_iter_next(&fields);
        dbus_message_iter_get_basic(&fields, &name);
        SDL_strlcpy(app_name, name, sizeof(app_name));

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

/* The strings in a message are gone when it is freed. libdbus keeps the memory for later messages, so make that visible. */
static void ClearMessage(DBusMessage *message)
{
    DBusMessageIter iter;
    int type;

    for (dbus_message_iter_init(message, &iter); (type = dbus_message_iter_get_arg_type(&iter)) != DBUS_TYPE_INVALID; dbus_message_iter_next(&iter)) {
        if (type == DBUS_TYPE_STRING || type == DBUS_TYPE_OBJECT_PATH) {
            char *text;
            dbus_message_iter_get_basic(&iter, &text);
            SDL_memset(text + 1, 'x', SDL_strlen(text + 1));
        }
    }
    dbus_message_unref(message);
}

static void input_context_path(void)
{
    REQUIRE(StartTestService(SERVICE_NAME, HandleCall));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    HookDBus();
    test_dbus->message_unref = ClearMessage;
    REQUIRE(SDL_Fcitx_Init());
    SDL_Fcitx_SetFocus(true);
    SDL_Fcitx_SetFocus(false);
    SDL_Fcitx_Quit();

    SendSignalToSDL(SERVICE_NAME, dbus_message_new_signal("/test", "test.Service", "Done"));
    if (SDL_strcmp(ic_calls, IC_PATH " SetCapability;" IC_PATH " FocusIn;" IC_PATH " FocusOut;" IC_PATH " DestroyIC;") != 0) {
        printf("calls are \"%s\"\n", ic_calls);
        CHECK(!"the calls are wrong");
    }
    SDL_Quit();
    StopTestService();
}

/* Runs this test case in a copy of the program with another name. The copy is only in memory, so no file is left. */
static int RunCaseAs(const char *name, const char *test_case)
{
#ifdef MFD_CLOEXEC
    int status = -1;
    pid_t pid;

    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        char *args[] = { (char *)"renamed", (char *)test_case, NULL };
        const int exe = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
        const int copy = memfd_create(name, MFD_CLOEXEC);
        struct stat st;

        if (exe >= 0 && copy >= 0 && fstat(exe, &st) == 0) {
            while (st.st_size > 0) {
                const ssize_t bytes = sendfile(copy, exe, NULL, (size_t)st.st_size);
                if (bytes <= 0) {
                    _exit(REGRESSION_SKIPPED);
                }
                st.st_size -= bytes;
            }
            setenv("SDL_REGRESSION_RENAMED", "1", 1);
            fexecve(copy, args, environ);
        }
        _exit(REGRESSION_SKIPPED);
    }
    REQUIRE(pid > 0);
    REQUIRE(waitpid(pid, &status, 0) == pid);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#else
    return REGRESSION_SKIPPED;
#endif
}

/* The name of a file can have any bytes, but D-Bus only accepts UTF-8. The last character here is above U+10FFFF. U+FFFD is valid,
 * although SDL also uses it for invalid bytes. */
static void exe_name_without_utf8(void)
{
    const char *expected = "memfd:caf\xC3\xA9 \xEF\xBF\xBD ? ???? (deleted)";

    if (!getenv("SDL_REGRESSION_RENAMED")) {
        const int result = RunCaseAs("caf\xC3\xA9 \xEF\xBF\xBD \xE9 \xF4\x90\x80\x80", "exe_name_without_utf8");
        if (result == REGRESSION_SKIPPED) {
            SKIP("a program can't be started from memory");
        }
        CHECK_INT(result, 0);
        return;
    }

    REQUIRE(SDL_strcmp(SDL_GetExeName(), "memfd:caf\xC3\xA9 \xEF\xBF\xBD \xE9 \xF4\x90\x80\x80 (deleted)") == 0);
    CHECK(SDL_strcmp(SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING), expected) == 0);
    CHECK(SDL_strcmp(SDL_GetAppID(), expected) == 0);
    Start();
    CHECK(SDL_strcmp(app_name, expected) == 0);
    Stop();
}

static const RegressionCase cases[] = {
    { "commit_string_with_wrong_types", commit_string_with_wrong_types },
    { "exe_name_without_utf8", exe_name_without_utf8 },
    { "input_context_path", input_context_path },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
