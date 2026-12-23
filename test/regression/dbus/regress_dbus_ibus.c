/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The input method IBus, which is a service of the test here */
#include "testbus.h"

#include "core/linux/SDL_ibus.c"

#include "regression.h"

#include "dbustest.h"

#include <sys/stat.h>

#define IC_PATH "/org/freedesktop/IBus/InputContext_7"

/* The arguments of the last ProcessKeyEvent. SDL waits for the reply. */
static struct
{
    int count;
    dbus_uint32_t keysym;
    dbus_uint32_t keycode;
    dbus_uint32_t state;
} key_event;

static bool HandleCall(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply;

    if (HandleSendSignal(service, call)) {
        return true;
    }

    reply = dbus_message_new_method_return(call);
    if (dbus_message_has_member(call, "CreateInputContext")) {
        const char *path = IC_PATH;
        dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(call, IBUS_INPUT_INTERFACE, "ProcessKeyEvent")) {
        const dbus_bool_t handled = TRUE;
        REQUIRE(dbus_message_has_path(call, IC_PATH));
        REQUIRE(dbus_message_get_args(call, NULL, DBUS_TYPE_UINT32, &key_event.keysym, DBUS_TYPE_UINT32, &key_event.keycode, DBUS_TYPE_UINT32, &key_event.state, DBUS_TYPE_INVALID));
        ++key_event.count;
        dbus_message_append_args(reply, DBUS_TYPE_BOOLEAN, &handled, DBUS_TYPE_INVALID);
    }
    if (!dbus_message_get_no_reply(call)) {
        dbus_connection_send(service, reply, NULL);
    }
    dbus_message_unref(reply);
    return true;
}

/* Connects to the service and sends a key */
static void CheckConnection(void)
{
    HookDBus();
    if (!SDL_IBus_Init()) {
        CHECK(!"there is no connection to IBus");
        return;
    }
    CHECK(!ibus_is_portal_interface);
    CHECK(SDL_IBus_ProcessKeyEvent('a', 38, true));
    CHECK_INT(key_event.count, 1);
    CHECK_INT(key_event.keysym, 'a');
    CHECK_INT(key_event.keycode, 30); /* KEY_A */
    CHECK_INT(key_event.state, 0);
    SDL_IBus_Quit();
}

static void address_from_environment(void)
{
    REQUIRE(StartTestService(IBUS_SERVICE, HandleCall));
    SDL_setenv_unsafe("IBUS_ADDRESS", getenv("DBUS_SESSION_BUS_ADDRESS"), 1);
    CheckConnection();
    SDL_Quit();
    StopTestService();
}

/* Without the variable, the address is in a file with the ID of the machine and the number of the display. These are
 * the directories above it and the file. */
static char address_paths[4][256] = { "/tmp/sdl-ibus-XXXXXX" };

static void WriteAddressFile(const char *address)
{
    FILE *file = fopen(address_paths[3], "w");

    REQUIRE(file != NULL);
    fprintf(file, "# a comment\nIBUS_ADDRESS=%s\nIBUS_DAEMON_PID=1\n", address);
    fclose(file);
}

static void CreateAddressFile(void)
{
    char *id = SDL_DBus_GetContext() ? SDL_DBus_GetLocalMachineId() : NULL;

    if (!id) {
        SKIP("the machine has no ID");
    }
    REQUIRE(mkdtemp(address_paths[0]) != NULL);
    SDL_snprintf(address_paths[1], sizeof(address_paths[1]), "%s/ibus", address_paths[0]);
    SDL_snprintf(address_paths[2], sizeof(address_paths[2]), "%s/ibus/bus", address_paths[0]);
    SDL_snprintf(address_paths[3], sizeof(address_paths[3]), "%s/ibus/bus/%s-unix-7", address_paths[0], id);
    dbus_free(id);
    REQUIRE(mkdir(address_paths[1], 0700) == 0);
    REQUIRE(mkdir(address_paths[2], 0700) == 0);
    WriteAddressFile(getenv("DBUS_SESSION_BUS_ADDRESS"));

    SDL_unsetenv_unsafe("IBUS_ADDRESS");
    SDL_setenv_unsafe("XDG_CONFIG_HOME", address_paths[0], 1);
    SDL_setenv_unsafe("XDG_SESSION_TYPE", "x11", 1);
    SDL_setenv_unsafe("DISPLAY", ":7.0", 1);
}

static void RemoveAddressFile(void)
{
    int i;

    remove(address_paths[3]);
    for (i = 2; i >= 0; --i) {
        rmdir(address_paths[i]);
    }
    SDL_strlcpy(address_paths[0], "/tmp/sdl-ibus-XXXXXX", sizeof(address_paths[0]));
}

static void address_from_file(void)
{
    REQUIRE(StartTestService(IBUS_SERVICE, HandleCall));
    CreateAddressFile();
    CheckConnection();
    RemoveAddressFile();
    SDL_Quit();
    StopTestService();
}

/* The number of references to connections that SDL_ibus.c has */
static int held_connections;

static DBusConnection *CountOpenPrivate(const char *address, DBusError *error)
{
    DBusConnection *connection = dbus_connection_open_private(address, error);
    if (connection) {
        ++held_connections;
    }
    return connection;
}

static void CountConnectionRef(DBusConnection *connection)
{
    ++held_connections;
    dbus_connection_ref(connection);
}

static void CountConnectionUnref(DBusConnection *connection)
{
    --held_connections;
    dbus_connection_unref(connection);
}

static void CountConnections(void)
{
    HookDBus();
    test_dbus->connection_open_private = CountOpenPrivate;
    test_dbus->connection_ref = CountConnectionRef;
    test_dbus->connection_unref = CountConnectionUnref;
    held_connections = 0;
}

/* The portal is on the session bus, so SDL uses the connection that it already has */
static void release_portal_connection(void)
{
    REQUIRE(StartTestService(IBUS_PORTAL_SERVICE, HandleCall));
    SDL_setenv_unsafe("IBUS_ADDRESS", getenv("DBUS_SESSION_BUS_ADDRESS"), 1);
    CountConnections();
    REQUIRE(SDL_IBus_Init());
    CHECK(ibus_is_portal_interface);
    SDL_IBus_Quit();
    CHECK_INT(held_connections, 0);
    CHECK(dbus_connection_get_is_connected(test_dbus->session_conn));
    SDL_Quit();
    StopTestService();
}

/* SDL connects again when IBus is restarted and writes its new address to the file */
static void release_lost_connection(void)
{
    REQUIRE(StartTestService(IBUS_SERVICE, HandleCall));
    CreateAddressFile();
    CountConnections();
    REQUIRE(SDL_IBus_Init());
    CHECK_INT(held_connections, 1);

    dbus_connection_close(ibus_conn);
    CHECK(!SDL_IBus_ProcessKeyEvent('a', 38, true));
    WriteAddressFile(getenv("DBUS_SESSION_BUS_ADDRESS"));
    CHECK(SDL_IBus_ProcessKeyEvent('a', 38, true));
    CHECK_INT(held_connections, 1);

    SDL_IBus_Quit();
    CHECK_INT(held_connections, 0);
    RemoveAddressFile();
    SDL_Quit();
    StopTestService();
}

static dbus_bool_t RefuseRegister(DBusConnection *connection, DBusError *error)
{
    (void)connection;
    (void)error;
    return FALSE;
}

static void release_refused_connection(void)
{
    SDL_setenv_unsafe("IBUS_ADDRESS", getenv("DBUS_SESSION_BUS_ADDRESS"), 1);
    CountConnections();
    test_dbus->bus_register = RefuseRegister;
    CHECK(!SDL_IBus_Init());
    CHECK_INT(held_connections, 0);
    SDL_Quit();
}

/* Every call gets an error */
static bool RefuseCall(DBusConnection *service, DBusMessage *call)
{
    (void)service;
    (void)call;
    return false;
}

/* The connection is useless if IBus doesn't create an input context */
static void release_unused_connection(void)
{
    REQUIRE(StartTestService(IBUS_SERVICE, RefuseCall));
    SDL_setenv_unsafe("IBUS_ADDRESS", getenv("DBUS_SESSION_BUS_ADDRESS"), 1);
    CountConnections();
    CHECK(!SDL_IBus_Init());
    CHECK_INT(held_connections, 0);
    SDL_Quit();
    StopTestService();
}

static void modifiers(void)
{
    static const struct
    {
        SDL_Keymod sdl;
        dbus_uint32_t ibus;
    } mods[] = {
        { SDL_KMOD_NONE, 0 },
        { SDL_KMOD_LSHIFT, IBUS_SHIFT_MASK },
        { SDL_KMOD_RSHIFT, IBUS_SHIFT_MASK },
        { SDL_KMOD_LCTRL, IBUS_CONTROL_MASK },
        { SDL_KMOD_RCTRL, IBUS_CONTROL_MASK },
        { SDL_KMOD_LALT, IBUS_MOD1_MASK },
        { SDL_KMOD_RALT, IBUS_MOD1_MASK },
        { SDL_KMOD_LGUI, IBUS_SUPER_MASK },
        { SDL_KMOD_RGUI, IBUS_META_MASK },
        { SDL_KMOD_CAPS, IBUS_LOCK_MASK },
        { SDL_KMOD_NUM, IBUS_MOD2_MASK },
        { SDL_KMOD_MODE, IBUS_MOD5_MASK },
        { SDL_KMOD_RSHIFT | SDL_KMOD_LCTRL | SDL_KMOD_RALT, IBUS_SHIFT_MASK | IBUS_CONTROL_MASK | IBUS_MOD1_MASK }
    };
    int i;

    REQUIRE(StartTestService(IBUS_SERVICE, HandleCall));
    SDL_setenv_unsafe("IBUS_ADDRESS", getenv("DBUS_SESSION_BUS_ADDRESS"), 1);
    HookDBus();
    REQUIRE(SDL_IBus_Init());
    for (i = 0; i < (int)SDL_arraysize(mods); ++i) {
        SDL_SetModState(mods[i].sdl);
        CHECK(SDL_IBus_ProcessKeyEvent('a', 38, true));
        CHECK_INT(key_event.state, mods[i].ibus);
        CHECK(SDL_IBus_ProcessKeyEvent('a', 38, false));
        CHECK_INT(key_event.state, mods[i].ibus | (1 << 30)); /* IBUS_RELEASE_MASK */
    }
    CHECK_INT(key_event.count, 2 * SDL_arraysize(mods));
    SDL_IBus_Quit();
    SDL_Quit();
    StopTestService();
}

/* The objects of IBus are structures in a variant. They start with the name of the class and a dictionary. */
static void OpenObject(DBusMessageIter *parent, const char *signature, const char *name, DBusMessageIter *variant, DBusMessageIter *fields)
{
    DBusMessageIter dict;

    dbus_message_iter_open_container(parent, DBUS_TYPE_VARIANT, signature, variant);
    dbus_message_iter_open_container(variant, DBUS_TYPE_STRUCT, NULL, fields);
    dbus_message_iter_append_basic(fields, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(fields, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dbus_message_iter_close_container(fields, &dict);
}

static void CloseObject(DBusMessageIter *parent, DBusMessageIter *variant, DBusMessageIter *fields)
{
    dbus_message_iter_close_container(variant, fields);
    dbus_message_iter_close_container(parent, variant);
}

/* The type of the first field of an attribute, and the number of fields */
typedef enum AttributeType
{
    ATTRIBUTE_NONE,
    ATTRIBUTE_UINT32,
    ATTRIBUTE_UINT64,
    ATTRIBUTE_STRING,
    ATTRIBUTE_EMPTY
} AttributeType;

/* Adds the attribute that is used for the selection, from 1 to 4 */
static void AppendAttribute(DBusMessageIter *list, AttributeType type)
{
    /* The first one is the type of the attribute, which is 3 for the background, and the second one is the color */
    const dbus_uint32_t values[] = { 3, 0, 1, 4 };
    /* The first half is 3 for any byte order */
    const dbus_uint64_t value64 = SDL_UINT64_C(0x0000000300000003);
    const char *text = "background";
    DBusMessageIter variant, fields;
    int i;

    switch (type) {
    case ATTRIBUTE_NONE:
        return;
    case ATTRIBUTE_UINT32:
        OpenObject(list, "(sa{sv}uuuu)", "IBusAttribute", &variant, &fields);
        dbus_message_iter_append_basic(&fields, DBUS_TYPE_UINT32, &values[0]);
        break;
    case ATTRIBUTE_UINT64:
        OpenObject(list, "(sa{sv}tuuu)", "IBusAttribute", &variant, &fields);
        dbus_message_iter_append_basic(&fields, DBUS_TYPE_UINT64, &value64);
        break;
    case ATTRIBUTE_STRING:
        OpenObject(list, "(sa{sv}suuu)", "IBusAttribute", &variant, &fields);
        dbus_message_iter_append_basic(&fields, DBUS_TYPE_STRING, &text);
        break;
    case ATTRIBUTE_EMPTY:
        OpenObject(list, "(sa{sv})", "IBusAttribute", &variant, &fields);
        break;
    }
    if (type != ATTRIBUTE_EMPTY) {
        for (i = 1; i < (int)SDL_arraysize(values); ++i) {
            dbus_message_iter_append_basic(&fields, DBUS_TYPE_UINT32, &values[i]);
        }
    }
    CloseObject(list, &variant, &fields);
}

/* Adds the text "hello" */
static void AppendText(DBusMessageIter *iter, const char *text_name, const char *list_name, AttributeType attribute)
{
    DBusMessageIter text_variant, text_fields, list_variant, list_fields, list;
    const char *text = "hello";

    OpenObject(iter, "(sa{sv}sv)", text_name, &text_variant, &text_fields);
    dbus_message_iter_append_basic(&text_fields, DBUS_TYPE_STRING, &text);
    OpenObject(&text_fields, "(sa{sv}av)", list_name, &list_variant, &list_fields);
    dbus_message_iter_open_container(&list_fields, DBUS_TYPE_ARRAY, "v", &list);
    AppendAttribute(&list, attribute);
    dbus_message_iter_close_container(&list_fields, &list);
    CloseObject(&text_fields, &list_variant, &list_fields);
    CloseObject(iter, &text_variant, &text_fields);
}

/* Connects to the portal, because then SDL uses the same connection as SendSignalToSDL() */
static void StartWithTextInput(void)
{
    SDL_Window *window;

    REQUIRE(StartTestService(IBUS_PORTAL_SERVICE, HandleCall));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_setenv_unsafe("IBUS_ADDRESS", getenv("DBUS_SESSION_BUS_ADDRESS"), 1);
    HookDBus();
    REQUIRE(SDL_IBus_Init());
    REQUIRE(ibus_is_portal_interface);

    window = SDL_CreateWindow("test", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetKeyboardFocus(window));
    REQUIRE(SDL_StartTextInput(window));
}

static void Stop(void)
{
    SDL_IBus_Quit();
    SDL_Quit();
    StopTestService();
}

/* Returns the text of the last SDL_EVENT_TEXT_INPUT, or "" */
static const char *CommitText(const char *struct_name)
{
    static char text[64];
    DBusMessage *signal = dbus_message_new_signal(IC_PATH, IBUS_INPUT_INTERFACE, "CommitText");
    DBusMessageIter iter;
    SDL_Event event;

    dbus_message_iter_init_append(signal, &iter);
    AppendText(&iter, struct_name, "IBusAttrList", ATTRIBUTE_NONE);
    SendSignalToSDL(IBUS_PORTAL_SERVICE, signal);
    SDL_PumpEvents(); /* handles the messages of the session bus */

    text[0] = '\0';
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_INPUT, SDL_EVENT_TEXT_INPUT) == 1) {
        SDL_strlcpy(text, event.text.text, sizeof(text));
    }
    return text;
}

/* Sends the text with the cursor at 2 and checks the position in the SDL_EVENT_TEXT_EDITING */
static void CheckPreedit(AttributeType attribute, int start, int length)
{
    DBusMessage *signal = dbus_message_new_signal(IC_PATH, IBUS_INPUT_INTERFACE, "UpdatePreeditText");
    const dbus_uint32_t cursor = 2;
    const dbus_bool_t visible = TRUE;
    DBusMessageIter iter;
    SDL_Event event;

    dbus_message_iter_init_append(signal, &iter);
    AppendText(&iter, "IBusText", "IBusAttrList", attribute);
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &cursor);
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_BOOLEAN, &visible);
    SendSignalToSDL(IBUS_PORTAL_SERVICE, signal);
    SDL_IBus_PumpEvents();

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_EDITING, SDL_EVENT_TEXT_EDITING) == 1);
    CHECK(SDL_strcmp(event.edit.text, "hello") == 0);
    CHECK_INT(event.edit.start, start);
    CHECK_INT(event.edit.length, length);
}

static void preedit_attribute_with_wrong_types(void)
{
    StartWithTextInput();
    CheckPreedit(ATTRIBUTE_NONE, 2, -1);
    CheckPreedit(ATTRIBUTE_UINT32, 1, 3);
    CheckPreedit(ATTRIBUTE_UINT64, 2, -1);
    CheckPreedit(ATTRIBUTE_STRING, 2, -1);
    CheckPreedit(ATTRIBUTE_EMPTY, 2, -1);
    CheckPreedit(ATTRIBUTE_UINT32, 1, 3);
    Stop();
}

static void text_with_wrong_struct_name(void)
{
    StartWithTextInput();
    CHECK(SDL_strcmp(CommitText("IBusText"), "hello") == 0);
    CHECK(SDL_strcmp(CommitText("IBusProperty"), "") == 0);
    CHECK(SDL_strcmp(CommitText("IBusTex"), "") == 0);
    CHECK(SDL_strcmp(CommitText("IBusTextbox"), "") == 0);
    CHECK(SDL_strcmp(CommitText(""), "") == 0);
    CHECK(SDL_strcmp(CommitText("IBusText"), "hello") == 0);
    Stop();
}

/* The connection to the session bus is still used for other things then */
static void signal_after_quit(void)
{
    StartWithTextInput();
    CHECK(SDL_strcmp(CommitText("IBusText"), "hello") == 0);
    SDL_IBus_Quit();
    CHECK(SDL_strcmp(CommitText("IBusText"), "") == 0);
    REQUIRE(SDL_IBus_Init());
    CHECK(SDL_strcmp(CommitText("IBusText"), "hello") == 0);
    Stop();
}

static dbus_bool_t CloseAfterRead(DBusConnection *connection, int timeout)
{
    dbus_connection_read_write(connection, timeout);
    dbus_connection_close(connection);
    return FALSE;
}

/* IBus answers a key with a text and is restarted. SDL notices this when it handles the text, but can't connect to the
 * new address yet. */
static void lose_connection_while_handling_text(void)
{
    DBusMessage *signal = dbus_message_new_signal(IC_PATH, IBUS_INPUT_INTERFACE, "UpdatePreeditText");
    DBusMessageIter iter;
    SDL_Window *window;
    SDL_Event event;

    REQUIRE(StartTestService(IBUS_SERVICE, HandleCall));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateAddressFile();
    CountConnections();
    REQUIRE(SDL_IBus_Init());
    window = SDL_CreateWindow("test", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetKeyboardFocus(window));
    REQUIRE(SDL_StartTextInput(window));

    dbus_message_iter_init_append(signal, &iter);
    AppendText(&iter, "IBusText", "IBusAttrList", ATTRIBUTE_UINT32);
    SendSignalToSDL(IBUS_SERVICE, signal);
    CHECK(SDL_IBus_ProcessKeyEvent('a', 38, true)); /* the signal arrives before the reply */

    WriteAddressFile("unix:path=/nonexistent/ibus");
    test_dbus->connection_read_write = CloseAfterRead;
    SDL_IBus_PumpEvents();
    test_dbus->connection_read_write = dbus_connection_read_write;
    CHECK(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_EDITING, SDL_EVENT_TEXT_EDITING) == 1);
    CHECK_INT(held_connections, 0);
    CHECK(!SDL_IBus_ProcessKeyEvent('a', 38, true));

    WriteAddressFile(getenv("DBUS_SESSION_BUS_ADDRESS"));
    CHECK(SDL_IBus_ProcessKeyEvent('a', 38, true));
    CHECK_INT(held_connections, 1);
    SDL_IBus_PumpEvents();
    CHECK_INT(held_connections, 1);

    SDL_IBus_Quit();
    CHECK_INT(held_connections, 0);
    RemoveAddressFile();
    SDL_Quit();
    StopTestService();
}

static const RegressionCase cases[] = {
    { "address_from_environment", address_from_environment },
    { "address_from_file", address_from_file },
    { "lose_connection_while_handling_text", lose_connection_while_handling_text },
    { "modifiers", modifiers },
    { "preedit_attribute_with_wrong_types", preedit_attribute_with_wrong_types },
    { "release_lost_connection", release_lost_connection },
    { "release_portal_connection", release_portal_connection },
    { "release_refused_connection", release_refused_connection },
    { "release_unused_connection", release_unused_connection },
    { "signal_after_quit", signal_after_quit },
    { "text_with_wrong_struct_name", text_with_wrong_struct_name },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
