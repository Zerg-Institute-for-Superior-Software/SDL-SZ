/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Realtime threads from the desktop portal, which is a service of the test here */
#include "testbus.h"

#include "regression.h"

#include "dbustest.h"

#include <sched.h>

#define PORTAL_NAME        "org.freedesktop.portal.Desktop"
#define REALTIME_INTERFACE "org.freedesktop.portal.Realtime"

#define MAX_PRIORITY 20

/* The priority of the last request. SDL waits for the reply. */
static dbus_uint32_t requested_priority;

static void AppendVariant(DBusMessage *reply, int type, const void *value)
{
    const char signature[] = { (char)type, '\0' };
    DBusMessageIter iter, variant;

    dbus_message_iter_init_append(reply, &iter);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, signature, &variant);
    dbus_message_iter_append_basic(&variant, type, value);
    dbus_message_iter_close_container(&iter, &variant);
}

static bool HandleCall(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply = dbus_message_new_method_return(call);

    if (dbus_message_is_method_call(call, DBUS_INTERFACE_PROPERTIES, "Get")) {
        const dbus_int64_t max_time = 200000;
        const dbus_int32_t min_nice = -15;
        const dbus_int32_t max_priority = MAX_PRIORITY;
        const char *interface_name, *property;

        REQUIRE(dbus_message_get_args(call, NULL, DBUS_TYPE_STRING, &interface_name, DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID));
        REQUIRE(SDL_strcmp(interface_name, REALTIME_INTERFACE) == 0);
        if (SDL_strcmp(property, "RTTimeUSecMax") == 0) {
            AppendVariant(reply, DBUS_TYPE_INT64, &max_time);
        } else if (SDL_strcmp(property, "MinNiceLevel") == 0) {
            AppendVariant(reply, DBUS_TYPE_INT32, &min_nice);
        } else if (SDL_strcmp(property, "MaxRealtimePriority") == 0) {
            AppendVariant(reply, DBUS_TYPE_INT32, &max_priority);
        } else {
            REQUIRE(!"known property");
        }
    } else if (dbus_message_is_method_call(call, REALTIME_INTERFACE, "MakeThreadRealtimeWithPID")) {
        dbus_uint64_t process, thread;
        REQUIRE(dbus_message_get_args(call, NULL, DBUS_TYPE_UINT64, &process, DBUS_TYPE_UINT64, &thread, DBUS_TYPE_UINT32, &requested_priority, DBUS_TYPE_INVALID));
    } else {
        dbus_message_unref(reply);
        return false;
    }
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

static dbus_uint32_t RequestPriority(SDL_ThreadPriority priority)
{
    requested_priority = 0;
    CHECK(SDL_SetLinuxThreadPriorityAndPolicy((Sint64)SDL_GetCurrentThreadID(), priority, SCHED_RR));
    return requested_priority;
}

/* The priorities depend on the maximum of the portal, also the one that is requested before anything else */
static void priority_of_first_thread(void)
{
    REQUIRE(StartTestService(PORTAL_NAME, HandleCall));
    HookDBus();
    CHECK_INT(RequestPriority(SDL_THREAD_PRIORITY_NORMAL), MAX_PRIORITY / 2);
    CHECK_INT(RequestPriority(SDL_THREAD_PRIORITY_NORMAL), MAX_PRIORITY / 2);
    CHECK_INT(RequestPriority(SDL_THREAD_PRIORITY_LOW), 1);
    CHECK_INT(RequestPriority(SDL_THREAD_PRIORITY_HIGH), MAX_PRIORITY * 3 / 4);
    CHECK_INT(RequestPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL), MAX_PRIORITY);
    SDL_Quit();
    StopTestService();
}

static const RegressionCase cases[] = {
    { "priority_of_first_thread", priority_of_first_thread },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
