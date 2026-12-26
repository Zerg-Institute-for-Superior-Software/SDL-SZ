/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Live D-Bus testbus regression tests for XDG Location portal (#282). */

#include "testbus.h"

#include "core/linux/SDL_dbus.h"

#include "regression.h"

#define PORTAL_NAME   "org.freedesktop.portal.Desktop"
#define LOCATION_IF   "org.freedesktop.portal.Location"
#define SESSION_IF    "org.freedesktop.portal.Session"
#define SESSION_PATH  "/org/freedesktop/portal/desktop/session/1_1/sdl_test"
#define OTHER_SESSION "/org/freedesktop/portal/desktop/session/1_1/other_app"
#define REQUEST_PATH  "/org/freedesktop/portal/desktop/request/1_1/sdl_test"

static bool fail_start_call = false;
static int create_session_calls = 0;
static int start_calls = 0;
static int close_calls = 0;
static bool start_parent_window_was_empty = false;
static bool emit_update_after_start = false;
static bool emit_closed_after_start = false;

static int filter_count = 0;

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

static void append_double_entry(DBusMessageIter *dict, const char *key, double val)
{
    DBusMessageIter entry, variant;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "d", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_DOUBLE, &val);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

static void append_string_entry(DBusMessageIter *dict, const char *key, const char *val)
{
    DBusMessageIter entry, variant;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &val);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

static void send_empty_location_signal(DBusConnection *service, const char *dest, const char *session_path)
{
    DBusMessage *sig = dbus_message_new_signal("/org/freedesktop/portal/desktop", LOCATION_IF, "LocationUpdated");
    DBusMessageIter iter, dict;
    REQUIRE(sig != NULL);
    dbus_message_set_destination(sig, dest);
    dbus_message_iter_init_append(sig, &iter);
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_OBJECT_PATH, &session_path);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    append_string_entry(&dict, "Accuracy", "high");
    dbus_message_iter_close_container(&iter, &dict);
    dbus_connection_send(service, sig, NULL);
    dbus_message_unref(sig);
}

static void send_location_signal(DBusConnection *service, const char *dest, const char *session_path, double lat, double lon, double alt, bool malformed)
{
    DBusMessage *sig = dbus_message_new_signal("/org/freedesktop/portal/desktop", LOCATION_IF, "LocationUpdated");
    REQUIRE(sig != NULL);
    dbus_message_set_destination(sig, dest);

    if (malformed) {
        /* Wrong argument type (string instead of object path) must be ignored cleanly */
        const char *bogus = "not_an_object_path";
        dbus_message_append_args(sig, DBUS_TYPE_STRING, &bogus, DBUS_TYPE_INVALID);
    } else {
        DBusMessageIter iter, dict;
        dbus_message_iter_init_append(sig, &iter);
        dbus_message_iter_append_basic(&iter, DBUS_TYPE_OBJECT_PATH, &session_path);
        dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
        append_double_entry(&dict, "Latitude", lat);
        append_double_entry(&dict, "Longitude", lon);
        append_double_entry(&dict, "Altitude", alt);
        /* Wrong variant type for an extra key must be skipped safely */
        append_string_entry(&dict, "Accuracy", "high");
        dbus_message_iter_close_container(&iter, &dict);
    }

    dbus_connection_send(service, sig, NULL);
    dbus_message_unref(sig);
}

static bool handle_location_portal_call(DBusConnection *service, DBusMessage *call)
{
    const char *sender = dbus_message_get_sender(call);

    if (dbus_message_is_method_call(call, LOCATION_IF, "CreateSession")) {
        DBusMessage *reply = dbus_message_new_method_return(call);
        const char *path = SESSION_PATH;
        ++create_session_calls;
        dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
        dbus_connection_send(service, reply, NULL);
        dbus_message_unref(reply);
        return true;
    }

    if (dbus_message_is_method_call(call, LOCATION_IF, "Start")) {
        DBusMessageIter iter;
        ++start_calls;

        if (dbus_message_iter_init(call, &iter) &&
            dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_OBJECT_PATH &&
            dbus_message_iter_next(&iter) &&
            dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_STRING) {
            const char *parent_window = NULL;
            dbus_message_iter_get_basic(&iter, &parent_window);
            start_parent_window_was_empty = (parent_window && parent_window[0] == '\0');
        }

        if (fail_start_call) {
            DBusMessage *err = dbus_message_new_error(call, "org.freedesktop.portal.Error.Failed", "start rejected");
            dbus_connection_send(service, err, NULL);
            dbus_message_unref(err);
            return true;
        }

        DBusMessage *reply = dbus_message_new_method_return(call);
        const char *req = REQUEST_PATH;
        dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &req, DBUS_TYPE_INVALID);
        dbus_connection_send(service, reply, NULL);
        dbus_message_unref(reply);

        if (emit_update_after_start) {
            const union { Uint64 bits; double val; } quiet_nan = { SDL_UINT64_C(0x7FF8000000000000) };
            /* 1) Malformed signal must be ignored safely */
            send_location_signal(service, sender, SESSION_PATH, 0.0, 0.0, 0.0, true);
            /* 1b) Missing Latitude/Longitude or NaN coordinates must NOT emit bogus (0,0) events */
            send_empty_location_signal(service, sender, SESSION_PATH);
            send_location_signal(service, sender, SESSION_PATH, quiet_nan.val, -122.4194, 0.0, false);
            /* 2) Different session signal must be ignored */
            send_location_signal(service, sender, OTHER_SESSION, 1.0, 2.0, 3.0, false);
            /* 3) Matching session signal must produce SDL_EVENT_LOCATION */
            send_location_signal(service, sender, SESSION_PATH, 37.7749, -122.4194, 15.5, false);
        }

        if (emit_closed_after_start) {
            DBusMessage *closed = dbus_message_new_signal(SESSION_PATH, SESSION_IF, "Closed");
            dbus_message_set_destination(closed, sender);
            dbus_connection_send(service, closed, NULL);
            dbus_message_unref(closed);
        }
        return true;
    }

    if (dbus_message_is_method_call(call, SESSION_IF, "Close")) {
        ++close_calls;
        if (!dbus_message_get_no_reply(call)) {
            DBusMessage *reply = dbus_message_new_method_return(call);
            dbus_connection_send(service, reply, NULL);
            dbus_message_unref(reply);
        }
        return true;
    }

    return false;
}

static void reset_counters(void)
{
    fail_start_call = false;
    create_session_calls = 0;
    start_calls = 0;
    close_calls = 0;
    start_parent_window_was_empty = false;
    emit_update_after_start = false;
    emit_closed_after_start = false;
    filter_count = 0;
}

static void location_portal_lifecycle(void)
{
    SDL_DBusContext *ctx;
    SDL_Event ev;
    int location_events = 0;
    int tries;
    char desc[256];

    reset_counters();
    emit_update_after_start = true;

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_DBus_Init();
    ctx = SDL_DBus_GetContext();
    REQUIRE(ctx != NULL);
    ctx->connection_add_filter = count_added_filter;
    ctx->connection_remove_filter = count_removed_filter;

    REQUIRE(StartTestService(PORTAL_NAME, handle_location_portal_call));

    REQUIRE(SDL_StartLocation());
    CHECK_INT(create_session_calls, 1);
    CHECK_INT(start_calls, 1);
    CHECK(start_parent_window_was_empty);
    CHECK_INT(filter_count, 1);

    /* Calling StartLocation a second time while active is an idempotent no-op */
    CHECK(SDL_StartLocation());
    CHECK_INT(create_session_calls, 1);
    CHECK_INT(start_calls, 1);
    CHECK_INT(filter_count, 1);

    for (tries = 0; tries < 50 && location_events == 0; ++tries) {
        SDL_DBus_PumpEvents();
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_LOCATION) {
                ++location_events;
                CHECK(ev.location.timestamp > 0);
                CHECK(SDL_fabs(ev.location.latitude - 37.7749) < 1e-6);
                CHECK(SDL_fabs(ev.location.longitude - (-122.4194)) < 1e-6);
                CHECK(SDL_fabs(ev.location.altitude - 15.5) < 1e-6);
                CHECK(SDL_GetEventDescription(&ev, desc, sizeof(desc)) > 0);
                CHECK(SDL_strstr(desc, "SDL_EVENT_LOCATION") != NULL);
            }
        }
        SDL_Delay(5);
    }
    CHECK_INT(location_events, 1);

    SDL_StopLocation();
    CHECK_INT(filter_count, 0);

    /* Second StopLocation is a safe no-op */
    SDL_StopLocation();
    CHECK_INT(filter_count, 0);

    /* Give testbus thread a moment to receive Session.Close */
    for (tries = 0; tries < 20 && close_calls == 0; ++tries) {
        SDL_Delay(5);
    }
    CHECK_INT(close_calls, 1);

    StopTestService();
    SDL_DBus_Quit();
    SDL_Quit();
}

static void location_session_closed_and_error_cleanup(void)
{
    SDL_DBusContext *ctx;
    int tries;

    reset_counters();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_DBus_Init();
    ctx = SDL_DBus_GetContext();
    REQUIRE(ctx != NULL);
    ctx->connection_add_filter = count_added_filter;
    ctx->connection_remove_filter = count_removed_filter;

    REQUIRE(StartTestService(PORTAL_NAME, handle_location_portal_call));

    /* Case 1: Start() fails -> must remove filter, preserve error, and close created session cleanly */
    fail_start_call = true;
    CHECK(!SDL_StartLocation());
    CHECK(SDL_strstr(SDL_GetError(), "Location portal Start failed") != NULL);
    CHECK_INT(filter_count, 0);
    for (tries = 0; tries < 20 && close_calls == 0; ++tries) {
        SDL_Delay(5);
    }
    CHECK_INT(close_calls, 1);

    /* Case 2: Portal emits Session.Closed -> filter must uninstall itself automatically */
    fail_start_call = false;
    emit_closed_after_start = true;
    REQUIRE(SDL_StartLocation());
    CHECK_INT(filter_count, 1);
    for (tries = 0; tries < 50 && filter_count > 0; ++tries) {
        SDL_DBus_PumpEvents();
        SDL_Delay(5);
    }
    CHECK_INT(filter_count, 0);

    StopTestService();
    SDL_DBus_Quit();
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "location_portal_lifecycle", location_portal_lifecycle },
    { "location_session_closed_and_error_cleanup", location_session_closed_and_error_cleanup },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
