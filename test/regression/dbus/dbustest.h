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

#endif /* dbustest_h_ */
