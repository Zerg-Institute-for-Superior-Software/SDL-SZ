/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Requests to the desktop portal, which is a service of the test here */
#include "testbus.h"

#include "core/linux/SDL_dbus.h"

#include "regression.h"

#include <unistd.h>

#define PORTAL_NAME  "org.freedesktop.portal.Desktop"
#define CAMERA_NAME  "org.freedesktop.portal.Camera"
#define REQUEST_NAME "org.freedesktop.portal.Request"
#define REQUEST_PATH "/org/freedesktop/portal/desktop/request/1_1/test"

/* The arguments of the portal's response */
typedef enum ResponseType
{
    RESPONSE_GRANTED,
    RESPONSE_DENIED,
    RESPONSE_FAILED,
    RESPONSE_WITH_STRING,
    RESPONSE_WITHOUT_ARGUMENTS
} ResponseType;

static ResponseType response_type; /* not changed during a request */

static void append_response(DBusMessage *signal)
{
    const char *text = "0";
    dbus_uint32_t result = 0;
    DBusMessageIter iter, dict;

    dbus_message_iter_init_append(signal, &iter);
    switch (response_type) {
    case RESPONSE_WITHOUT_ARGUMENTS:
        return;
    case RESPONSE_WITH_STRING:
        dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &text);
        break;
    case RESPONSE_FAILED:
        ++result;
        SDL_FALLTHROUGH;
    case RESPONSE_DENIED:
        ++result;
        SDL_FALLTHROUGH;
    case RESPONSE_GRANTED:
        dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &result);
        break;
    }
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dbus_message_iter_close_container(&iter, &dict);
}

static bool handle_portal_call(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply = dbus_message_new_method_return(call);
    DBusMessage *signal = NULL;
    const char *path = REQUEST_PATH;
    bool handled = true;

    if (dbus_message_is_method_call(call, CAMERA_NAME, "AccessCamera")) {
        dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
        signal = dbus_message_new_signal(REQUEST_PATH, REQUEST_NAME, "Response");
        dbus_message_set_destination(signal, dbus_message_get_sender(call));
        append_response(signal);
    } else if (dbus_message_is_method_call(call, CAMERA_NAME, "OpenPipeWireRemote")) {
        int fds[2];
        REQUIRE(pipe(fds) == 0);
        REQUIRE(write(fds[1], "x", 1) == 1);
        dbus_message_append_args(reply, DBUS_TYPE_UNIX_FD, &fds[0], DBUS_TYPE_INVALID);
        close(fds[0]);
        close(fds[1]);
    } else {
        handled = false;
    }
    if (handled) {
        dbus_connection_send(service, reply, NULL);
    }
    if (signal) {
        dbus_connection_send(service, signal, NULL);
        dbus_message_unref(signal);
    }
    dbus_message_unref(reply);
    return handled;
}

static int request_camera(ResponseType type)
{
    response_type = type;
    SDL_ClearError();
    return SDL_DBus_CameraPortalRequestAccess();
}

static void check_camera_granted(void)
{
    char byte = '\0';
    int fd = request_camera(RESPONSE_GRANTED);

    REQUIRE(fd >= 0);
    CHECK(read(fd, &byte, 1) == 1);
    CHECK_INT(byte, 'x');
    close(fd);
}

/* Count the message filters of SDL's connection. The filter of a request has a pointer to its stack. */
static int filter_count;

static dbus_bool_t count_added_filter(DBusConnection *connection, DBusHandleMessageFunction function, void *data, DBusFreeFunction free_data)
{
    ++filter_count;
    return dbus_connection_add_filter(connection, function, data, free_data);
}

static dbus_bool_t count_removed_filter(DBusConnection *connection, DBusHandleMessageFunction function, void *data)
{
    --filter_count;
    dbus_connection_remove_filter(connection, function, data);
    return TRUE;
}

static void camera_access(void)
{
    REQUIRE(StartTestService(PORTAL_NAME, handle_portal_call));
    check_camera_granted();
    CHECK_INT(request_camera(RESPONSE_DENIED), -2);
    CHECK_INT(request_camera(RESPONSE_FAILED), -2);
    check_camera_granted();
    StopTestService();
    SDL_Quit();
}

static void camera_malformed_response(void)
{
    static const ResponseType types[] = { RESPONSE_WITH_STRING, RESPONSE_WITHOUT_ARGUMENTS };
    SDL_DBusContext *ctx = SDL_DBus_GetContext();
    int i;

    REQUIRE(ctx != NULL);
    ctx->connection_add_filter = count_added_filter;
    ctx->connection_remove_filter = count_removed_filter;

    REQUIRE(StartTestService(PORTAL_NAME, handle_portal_call));
    for (i = 0; i < (int)SDL_arraysize(types); ++i) {
        CHECK_INT(request_camera(types[i]), -1);
        CHECK(SDL_strstr(SDL_GetError(), DBUS_ERROR_INVALID_ARGS) != NULL);
        CHECK_INT(filter_count, 0);

        /* The next request isn't affected */
        check_camera_granted();
        CHECK_INT(filter_count, 0);
    }
    CHECK_INT(request_camera(RESPONSE_DENIED), -2);
    StopTestService();
    SDL_Quit();
}

/* Count the errors that SDL got from the bus and hasn't freed. */
static int error_count;

static DBusMessage *count_error(DBusConnection *connection, DBusMessage *call, int timeout, DBusError *error)
{
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(connection, call, timeout, error);

    if (dbus_error_is_set(error)) {
        ++error_count;
    }
    return reply;
}

static void count_freed_error(DBusError *error)
{
    if (dbus_error_is_set(error)) {
        --error_count;
    }
    dbus_error_free(error);
}

static bool refuse_portal_call(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply = dbus_message_new_error(call, "org.freedesktop.portal.Error.Failed", "There is no camera");

    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

/* PipeWire can be used without the portal if there is none, for example in a container. */
static void camera_without_portal(void)
{
    SDL_DBusContext *ctx = SDL_DBus_GetContext();

    REQUIRE(ctx != NULL);
    ctx->connection_send_with_reply_and_block = count_error;
    ctx->error_free = count_freed_error;

    CHECK_INT(request_camera(RESPONSE_GRANTED), -2);
    CHECK_INT(error_count, 0);

    REQUIRE(StartTestService(PORTAL_NAME, handle_portal_call));
    check_camera_granted();
    StopTestService();
    CHECK_INT(request_camera(RESPONSE_GRANTED), -2);
    CHECK_INT(error_count, 0);

    /* This isn't a missing portal */
    REQUIRE(StartTestService(PORTAL_NAME, refuse_portal_call));
    CHECK_INT(request_camera(RESPONSE_GRANTED), -1);
    CHECK(SDL_strstr(SDL_GetError(), "There is no camera") != NULL);
    CHECK_INT(error_count, 0);
    StopTestService();
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "camera_access", camera_access },
    { "camera_malformed_response", camera_malformed_response },
    { "camera_without_portal", camera_without_portal },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    /* SDL asks the portal only in a sandbox */
    setenv("SNAP", "/snap/test/1", 1);
    setenv("SNAP_NAME", "test", 1);
    setenv("SNAP_REVISION", "1", 1);

    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
