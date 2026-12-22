/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Notifications of the public API, with a notification server or desktop portal that belongs to the test. */
#include "testbus.h"

#include "../../../src/notification/unix/SDL_dbusnotification.c"

#include "regression.h"

#include "dbustest.h"

/* What a service answers to the request for a notification */
typedef enum ReplyType
{
    REPLY_OK,
    REPLY_ERROR
} ReplyType;

static ReplyType reply_type; /* not changed during a request */

/* The last notification that a service got */
typedef struct Request
{
    int count;
    char id[64]; /* the ID that the portal got */
    char title[64];
    bool has_body;
    char body[64];
} Request;

static Request request;

static void copy_string(DBusMessageIter *iter, char *buffer, size_t size)
{
    const char *value;

    REQUIRE(dbus_message_iter_get_arg_type(iter) == DBUS_TYPE_STRING);
    dbus_message_iter_get_basic(iter, &value);
    SDL_strlcpy(buffer, value, size);
}

static DBusMessage *new_reply(DBusMessage *call)
{
    if (reply_type == REPLY_ERROR) {
        return dbus_message_new_error(call, "org.freedesktop.portal.Error.NotAllowed", "Notifications are disabled");
    }
    return dbus_message_new_method_return(call);
}

static bool handle_core_call(DBusConnection *service, DBusMessage *call)
{
    static const char *name = "test";
    static dbus_uint32_t last_id = 0;
    DBusMessageIter iter;
    DBusMessage *reply;

    if (dbus_message_is_method_call(call, NOTIFICATION_CORE_INTERFACE, "GetServerInformation")) {
        reply = dbus_message_new_method_return(call);
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(call, NOTIFICATION_CORE_INTERFACE, "Notify")) {
        dbus_uint32_t id;

        REQUIRE(SDL_strcmp(dbus_message_get_signature(call), "susssasa{sv}i") == 0);
        ++request.count;
        dbus_message_iter_init(call, &iter); /* the name of the application */
        dbus_message_iter_next(&iter);
        dbus_message_iter_get_basic(&iter, &id);
        dbus_message_iter_next(&iter); /* the icon */
        dbus_message_iter_next(&iter);
        copy_string(&iter, request.title, sizeof(request.title));
        dbus_message_iter_next(&iter);
        request.has_body = true;
        copy_string(&iter, request.body, sizeof(request.body));

        reply = new_reply(call);
        if (!id) {
            id = ++last_id;
        }
        dbus_message_append_args(reply, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
    } else {
        return false;
    }
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

static bool handle_portal_call(DBusConnection *service, DBusMessage *call)
{
    DBusMessageIter iter, value;
    DBusMessage *reply;

    if (dbus_message_is_method_call(call, DBUS_INTERFACE_PROPERTIES, "Get")) {
        const dbus_uint32_t version = 1;

        reply = dbus_message_new_method_return(call);
        dbus_message_iter_init_append(reply, &iter);
        dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "u", &value);
        dbus_message_iter_append_basic(&value, DBUS_TYPE_UINT32, &version);
        dbus_message_iter_close_container(&iter, &value);
    } else if (dbus_message_is_method_call(call, NOTIFICATION_PORTAL_INTERFACE, "AddNotification")) {
        REQUIRE(SDL_strcmp(dbus_message_get_signature(call), "sa{sv}") == 0);
        ++request.count;
        dbus_message_iter_init(call, &iter);
        copy_string(&iter, request.id, sizeof(request.id));
        dbus_message_iter_next(&iter);
        REQUIRE(FindDictValue(&iter, "title", &value));
        copy_string(&value, request.title, sizeof(request.title));
        request.has_body = FindDictValue(&iter, "body", &value);
        if (request.has_body) {
            copy_string(&value, request.body, sizeof(request.body));
        }
        reply = new_reply(call);
    } else {
        return false;
    }
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

static void start(const char *service_name, TestServiceHandler handler)
{
    REQUIRE(StartTestService(service_name, handler));
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    HookDBus();
}

static void stop(void)
{
    CHECK_INT(held_messages, 0);
    SDL_Quit();
    StopTestService();
}

/* The message is optional */
static void core_without_message(void)
{
    start(NOTIFICATION_CORE_NODE, handle_core_call);

    CHECK(SDL_ShowNotification("Title", "Message", NULL, NULL, 0) != 0);
    CHECK(SDL_strcmp(request.title, "Title") == 0);
    CHECK(SDL_strcmp(request.body, "Message") == 0);

    CHECK(SDL_ShowNotification("Only a title", NULL, NULL, NULL, 0) != 0);
    CHECK_INT(request.count, 2);
    CHECK(SDL_strcmp(request.title, "Only a title") == 0);
    CHECK(SDL_strcmp(request.body, "") == 0);

    stop();
}

static void portal_without_message(void)
{
    start(NOTIFICATION_PORTAL_NODE, handle_portal_call);

    CHECK(SDL_ShowNotification("Title", "Message", NULL, NULL, 0) != 0);
    CHECK(SDL_strcmp(request.title, "Title") == 0);
    CHECK(request.has_body);
    CHECK(SDL_strcmp(request.body, "Message") == 0);

    CHECK(SDL_ShowNotification("Only a title", NULL, NULL, NULL, 0) != 0);
    CHECK_INT(request.count, 2);
    CHECK(SDL_strcmp(request.title, "Only a title") == 0);
    CHECK(!request.has_body);

    stop();
}

static void portal_refuses(void)
{
    start(NOTIFICATION_PORTAL_NODE, handle_portal_call);

    reply_type = REPLY_ERROR;
    CHECK_INT(SDL_ShowNotification("Title", "Message", NULL, NULL, 0), 0);
    CHECK_INT(request.count, 1);
    CHECK(SDL_strstr(SDL_GetError(), "Notifications are disabled") != NULL);
    CHECK_INT(held_messages, 0);

    /* The next notification isn't affected */
    reply_type = REPLY_OK;
    CHECK(SDL_ShowNotification("Title", "Message", NULL, NULL, 0) != 0);
    CHECK_INT(request.count, 2);

    stop();
}

static const RegressionCase cases[] = {
    { "core_without_message", core_without_message },
    { "portal_without_message", portal_without_message },
    { "portal_refuses", portal_refuses },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
