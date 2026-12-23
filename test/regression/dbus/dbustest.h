/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Helpers for tests of code that talks to a service on the message bus. Include this after testbus.h and regression.h. */
#ifndef dbustest_h_
#define dbustest_h_

#include "core/linux/SDL_dbus.h"

/* SDL's D-Bus functions, with some of them replaced by the functions below */
static SDL_DBusContext *test_dbus;

/* The number of messages that SDL has a reference to */
static int held_messages;

static DBusMessage *CountNewMethodCall(const char *name, const char *path, const char *interface_name, const char *method)
{
    ++held_messages;
    return dbus_message_new_method_call(name, path, interface_name, method);
}

static DBusMessage *CountReply(DBusConnection *connection, DBusMessage *call, int timeout, DBusError *error)
{
    /* SDL waits only 300 ms for some replies, which can be too short on a busy machine */
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(connection, call, (timeout >= 0) ? SDL_max(timeout, 10000) : timeout, error);
    if (reply) {
        ++held_messages;
    }
    return reply;
}

static void CountMessageUnref(DBusMessage *message)
{
    --held_messages;
    dbus_message_unref(message);
}

/* Call this after SDL_Init(), which loads the functions. */
static void HookDBus(void)
{
    test_dbus = SDL_DBus_GetContext();
    REQUIRE(test_dbus != NULL);
    held_messages = 0;
    test_dbus->message_new_method_call = CountNewMethodCall;
    test_dbus->connection_send_with_reply_and_block = CountReply;
    test_dbus->message_unref = CountMessageUnref;
}

static DBusMessage *signal_to_send;

/* Lets the service send a signal. SDL has received it when this returns, and handles it in the next SDL_PumpEvents().
 * This takes over the reference to the message. */
static inline void SendSignalToSDL(const char *service_name, DBusMessage *signal)
{
    DBusMessage *call = dbus_message_new_method_call(service_name, "/test", "test.Service", "SendSignal");
    DBusMessage *reply;

    signal_to_send = signal;
    reply = dbus_connection_send_with_reply_and_block(test_dbus->session_conn, call, 10000, NULL);
    REQUIRE(reply != NULL);
    dbus_message_unref(reply);
    dbus_message_unref(call);
}

/* The handler of the service calls this for calls that it doesn't know. */
static inline bool HandleSendSignal(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply;

    if (!dbus_message_is_method_call(call, "test.Service", "SendSignal")) {
        return false;
    }
    /* The bus keeps the order of the messages, so the signal arrives before the reply */
    dbus_connection_send(service, signal_to_send, NULL);
    dbus_message_unref(signal_to_send);
    reply = dbus_message_new_method_return(call);
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

/* Looks for an entry of a dictionary with the type a{sv} and enters its value. */
static inline bool FindDictValue(DBusMessageIter *dict, const char *key, DBusMessageIter *value)
{
    DBusMessageIter entries, entry;
    const char *name;

    REQUIRE(dbus_message_iter_get_arg_type(dict) == DBUS_TYPE_ARRAY);
    for (dbus_message_iter_recurse(dict, &entries); dbus_message_iter_get_arg_type(&entries) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&entries)) {
        dbus_message_iter_recurse(&entries, &entry);
        dbus_message_iter_get_basic(&entry, &name);
        if (SDL_strcmp(name, key) == 0) {
            dbus_message_iter_next(&entry);
            dbus_message_iter_recurse(&entry, value);
            return true;
        }
    }
    return false;
}

#endif /* dbustest_h_ */
