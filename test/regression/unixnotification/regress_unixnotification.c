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

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* SDL doesn't look into the file with a sound, so this can be any file */
#define SOUND_FILE TEST_DIR "/testbus.conf"

/* The only other file that exists for SDL */
static const char *desktop_file;

static int test_stat(const char *path, struct stat *st)
{
    if (SDL_strcmp(path, SOUND_FILE) == 0) {
        return stat(path, st);
    }
    if (!desktop_file || SDL_strcmp(path, desktop_file) != 0) {
        errno = ENOENT;
        return -1;
    }
    SDL_zerop(st);
    return 0;
}

#define stat(path, st) test_stat(path, st)
#include "../../../src/notification/unix/SDL_dbusnotification.c"
#undef stat

#include "regression.h"

#include "dbustest.h"

/* What a service answers to the request for a notification */
typedef enum ReplyType
{
    REPLY_OK,
    REPLY_ERROR,
    REPLY_WITHOUT_ID,
    REPLY_WITH_STRING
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
    char target[64]; /* the portal has to send this back */
    char desktop_entry[64];
    char sound[1024]; /* the content of the file that the portal got */
    ssize_t sound_size;
} Request;

static Request request;

static void copy_string(DBusMessageIter *iter, char *buffer, size_t size)
{
    const char *value;

    REQUIRE(dbus_message_iter_get_arg_type(iter) == DBUS_TYPE_STRING);
    dbus_message_iter_get_basic(iter, &value);
    SDL_strlcpy(buffer, value, size);
}

/* The value is the name of a sound, or a structure with a type and the file */
static void read_sound(DBusMessageIter *value)
{
    DBusMessageIter fields, variant;
    const char *type;
    int fd;

    request.sound_size = 0;
    if (dbus_message_iter_get_arg_type(value) != DBUS_TYPE_STRUCT) {
        return;
    }
    dbus_message_iter_recurse(value, &fields);
    REQUIRE(dbus_message_iter_get_arg_type(&fields) == DBUS_TYPE_STRING);
    dbus_message_iter_get_basic(&fields, &type);
    REQUIRE(SDL_strcmp(type, "file-descriptor") == 0);
    dbus_message_iter_next(&fields);
    REQUIRE(dbus_message_iter_get_arg_type(&fields) == DBUS_TYPE_VARIANT);
    dbus_message_iter_recurse(&fields, &variant);
    REQUIRE(dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_UNIX_FD);
    dbus_message_iter_get_basic(&variant, &fd);
    request.sound_size = pread(fd, request.sound, sizeof(request.sound), 0);
    close(fd);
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
    DBusMessageIter iter, value;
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
        dbus_message_iter_next(&iter); /* the actions */
        dbus_message_iter_next(&iter);
        request.desktop_entry[0] = '\0';
        if (FindDictValue(&iter, "desktop-entry", &value)) {
            copy_string(&value, request.desktop_entry, sizeof(request.desktop_entry));
        }

        reply = new_reply(call);
        if (reply_type == REPLY_WITH_STRING) {
            dbus_message_append_args(reply, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
        } else if (reply_type == REPLY_OK) {
            if (!id) {
                id = ++last_id;
            }
            dbus_message_append_args(reply, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
        }
    } else {
        return HandleSendSignal(service, call);
    }
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

static bool handle_portal_call(DBusConnection *service, DBusMessage *call)
{
    DBusMessageIter iter, value, target;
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
        REQUIRE(FindDictValue(&iter, "default-action-target", &value));
        REQUIRE(dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_VARIANT);
        dbus_message_iter_recurse(&value, &target);
        copy_string(&target, request.target, sizeof(request.target));
        REQUIRE(FindDictValue(&iter, "sound", &value));
        read_sound(&value);
        reply = new_reply(call);
    } else {
        return HandleSendSignal(service, call);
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

/* Shows a notification that has this ID, or a new one if it is 0. */
static SDL_NotificationID show_with_id(SDL_NotificationID id)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_NotificationID result;

    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_TITLE_STRING, "Title");
    SDL_SetNumberProperty(props, SDL_PROP_NOTIFICATION_REPLACES_NUMBER, id);
    result = SDL_ShowNotificationWithProperties(props);
    SDL_DestroyProperties(props);
    return result;
}

/* What the portal tells about the click, in addition to the action */
typedef enum PlatformData
{
    PLATFORM_DATA_NONE,
    PLATFORM_DATA_STRING, /* not a dictionary */
    PLATFORM_DATA_OTHER,
    PLATFORM_DATA_NUMBER_AS_TOKEN,
    PLATFORM_DATA_TOKEN
} PlatformData;

static void append_dict_entry(DBusMessageIter *dict, const char *key, int type, const char *signature, const void *value)
{
    DBusMessageIter entry, variant;

    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, signature, &variant);
    dbus_message_iter_append_basic(&variant, type, value);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

static void append_platform_data(DBusMessageIter *parameters, PlatformData platform_data)
{
    const char *token = "token";
    const dbus_uint32_t number = 5;
    DBusMessageIter parameter, dict;

    if (platform_data == PLATFORM_DATA_STRING) {
        dbus_message_iter_open_container(parameters, DBUS_TYPE_VARIANT, "s", &parameter);
        dbus_message_iter_append_basic(&parameter, DBUS_TYPE_STRING, &token);
    } else {
        dbus_message_iter_open_container(parameters, DBUS_TYPE_VARIANT, "a{sv}", &parameter);
        dbus_message_iter_open_container(&parameter, DBUS_TYPE_ARRAY, "{sv}", &dict);
        append_dict_entry(&dict, "other", DBUS_TYPE_UINT32, "u", &number);
        if (platform_data == PLATFORM_DATA_NUMBER_AS_TOKEN) {
            append_dict_entry(&dict, "activation-token", DBUS_TYPE_UINT32, "u", &number);
        } else if (platform_data == PLATFORM_DATA_TOKEN) {
            append_dict_entry(&dict, "activation-token", DBUS_TYPE_STRING, "s", &token);
        }
        append_dict_entry(&dict, "last", DBUS_TYPE_UINT32, "u", &number);
        dbus_message_iter_close_container(&parameter, &dict);
    }
    dbus_message_iter_close_container(parameters, &parameter);
}

/* The user clicks on the notification that the portal got last */
static void invoke_portal_action(const char *action, PlatformData platform_data)
{
    DBusMessage *signal = dbus_message_new_signal(NOTIFICATION_PORTAL_PATH, NOTIFICATION_PORTAL_INTERFACE, "ActionInvoked");
    DBusMessageIter iter, parameters, parameter, target;
    const char *string = request.id;

    dbus_message_iter_init_append(signal, &iter);
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &string);
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &action);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "v", &parameters);

    dbus_message_iter_open_container(&parameters, DBUS_TYPE_VARIANT, "v", &parameter);
    dbus_message_iter_open_container(&parameter, DBUS_TYPE_VARIANT, "s", &target);
    string = request.target;
    dbus_message_iter_append_basic(&target, DBUS_TYPE_STRING, &string);
    dbus_message_iter_close_container(&parameter, &target);
    dbus_message_iter_close_container(&parameters, &parameter);

    if (platform_data != PLATFORM_DATA_NONE) {
        append_platform_data(&parameters, platform_data);
    }
    dbus_message_iter_close_container(&iter, &parameters);
    SendSignalToSDL(NOTIFICATION_PORTAL_NODE, signal);
}

/* The user clicks on this notification of the notification server */
static void invoke_core_action(SDL_NotificationID id, const char *action)
{
    DBusMessage *signal = dbus_message_new_signal(NOTIFICATION_CORE_PATH, NOTIFICATION_CORE_INTERFACE, "ActionInvoked");

    dbus_message_append_args(signal, DBUS_TYPE_UINT32, &id, DBUS_TYPE_STRING, &action, DBUS_TYPE_INVALID);
    SendSignalToSDL(NOTIFICATION_CORE_NODE, signal);
}

typedef struct ActionEvents
{
    int count;
    SDL_NotificationID which; /* of the last event */
    char action[64];
} ActionEvents;

static ActionEvents get_action_events(void)
{
    ActionEvents events;
    SDL_Event event;

    SDL_zero(events);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_NOTIFICATION_ACTION_INVOKED) {
            ++events.count;
            events.which = event.notification.which;
            SDL_strlcpy(events.action, event.notification.action_id, sizeof(events.action));
        }
    }
    return events;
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

static void core_malformed_reply(void)
{
    static const ReplyType types[] = { REPLY_ERROR, REPLY_WITHOUT_ID, REPLY_WITH_STRING };
    int i;

    start(NOTIFICATION_CORE_NODE, handle_core_call);

    for (i = 0; i < (int)SDL_arraysize(types); ++i) {
        reply_type = types[i];
        SDL_ClearError();
        CHECK_INT(SDL_ShowNotification("Title", "Message", NULL, NULL, 0), 0);
        CHECK(*SDL_GetError() != '\0');
        CHECK_INT(held_messages, 0);
    }

    /* The next notification isn't affected */
    reply_type = REPLY_OK;
    CHECK(SDL_ShowNotification("Title", "Message", NULL, NULL, 0) != 0);
    CHECK_INT(request.count, 4);

    stop();
}

/* Updating one notification, for example to show progress, must not disable the others */
static void core_many_updates(void)
{
    SDL_NotificationID first, second;
    ActionEvents events;
    int i;

    start(NOTIFICATION_CORE_NODE, handle_core_call);

    first = show_with_id(0);
    second = show_with_id(0);
    CHECK(first != 0 && second != 0 && first != second);
    for (i = 0; i < 100; ++i) {
        CHECK_INT(show_with_id(second), second);
    }

    invoke_core_action(first, "default");
    events = get_action_events();
    CHECK_INT(events.count, 1);
    CHECK_INT(events.which, first);

    invoke_core_action(second, "default");
    events = get_action_events();
    CHECK_INT(events.count, 1);
    CHECK_INT(events.which, second);

    /* This is a notification of another program */
    invoke_core_action(1000, "default");
    CHECK_INT(get_action_events().count, 0);

    stop();
}

/* The server gets the name of the .desktop file if there is one in the default data directories */
static void core_desktop_file(void)
{
    start(NOTIFICATION_CORE_NODE, handle_core_call);
    REQUIRE(SDL_SetAppMetadata("Test", "1.0", "org.example.Test"));

    CHECK(SDL_ShowNotification("Title", "Message", NULL, NULL, 0) != 0);
    CHECK(SDL_strcmp(request.desktop_entry, "") == 0);

    desktop_file = "/usr/share/applications/org.example.Test.desktop";
    CHECK(SDL_ShowNotification("Title", "Message", NULL, NULL, 0) != 0);
    CHECK(SDL_strcmp(request.desktop_entry, "org.example.Test") == 0);

    desktop_file = "/usr/local/share/applications/org.example.Test.desktop";
    CHECK(SDL_ShowNotification("Title", "Message", NULL, NULL, 0) != 0);
    CHECK(SDL_strcmp(request.desktop_entry, "org.example.Test") == 0);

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

static void portal_action(void)
{
    static const SDL_NotificationID ids[] = { 7, 42, 1000, 1234567890, 4294967295u, 0 };
    ActionEvents events;
    int i;

    start(NOTIFICATION_PORTAL_NODE, handle_portal_call);

    for (i = 0; i < (int)SDL_arraysize(ids); ++i) {
        const SDL_NotificationID id = show_with_id(ids[i]);
        CHECK(id != 0);
        if (ids[i]) {
            CHECK_INT(id, ids[i]);
        }
        invoke_portal_action("reply", PLATFORM_DATA_NONE);
        events = get_action_events();
        CHECK_INT(events.count, 1);
        CHECK_INT(events.which, id);
        CHECK(SDL_strcmp(events.action, "reply") == 0);
    }

    /* This isn't an ID of SDL */
    SDL_strlcpy(request.id, SDL_NOTIFICATION_PREAMBLE, sizeof(request.id));
    invoke_portal_action("reply", PLATFORM_DATA_NONE);
    CHECK_INT(get_action_events().count, 0);

    stop();
}

/* A window on Wayland can only be raised with the token that comes with the click */
static void portal_activation_token(void)
{
    int i;

    start(NOTIFICATION_PORTAL_NODE, handle_portal_call);
    CHECK_INT(show_with_id(7), 7);

    for (i = PLATFORM_DATA_NONE; i < PLATFORM_DATA_TOKEN; ++i) {
        invoke_portal_action("default", (PlatformData)i);
        CHECK_INT(get_action_events().count, 1);
        CHECK(activation_token == NULL);
    }

    invoke_portal_action("default", PLATFORM_DATA_TOKEN);
    CHECK_INT(get_action_events().count, 1);
    CHECK(activation_token && SDL_strcmp(activation_token, "token") == 0);

    stop();
}

static int fallocate_error;
static int leftover_errno;

/* This takes the place of the function in the C library, which returns the error. It isn't in errno, where some
 * older one can be. EOPNOTSUPP means that the file system can't do this, and some C libraries leave it to the caller. */
int posix_fallocate(int fd, off_t offset, off_t size)
{
    if (fallocate_error) {
        errno = leftover_errno;
        return fallocate_error;
    }
#ifdef SDL_PLATFORM_LINUX
    return fallocate(fd, 0, offset, size) == 0 ? 0 : errno;
#else
    struct stat st;
    if (fstat(fd, &st) != 0) {
        return errno;
    }
    if (offset + size > st.st_size) {
        return ftruncate(fd, offset + size) == 0 ? 0 : errno;
    }
    return 0;
#endif
}

static SDL_NotificationID show_with_sound(const char *sound)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_NotificationID result;

    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_TITLE_STRING, "Title");
    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_SOUND_STRING, sound);
    result = SDL_ShowNotificationWithProperties(props);
    SDL_DestroyProperties(props);
    return result;
}

static void start_with_sounds(void)
{
#if !defined(HAVE_MEMFD_CREATE) || !defined(HAVE_POSIX_FALLOCATE)
    SKIP("SDL was built without memfd_create() or posix_fallocate()");
#endif
    start(NOTIFICATION_PORTAL_NODE, handle_portal_call);
}

/* The portal gets a copy of the sound in memory. That also works if the memory can't be reserved, but not if there
 * isn't enough. */
static void portal_sound_without_fallocate(void)
{
    static const struct
    {
        int error;
        int leftover_errno;
        bool shown;
    } tests[] = {
        { 0, 0, true },
        { EINVAL, 0, true },
        { EOPNOTSUPP, 0, true },
        { EOPNOTSUPP, ENOENT, true },
        { EOPNOTSUPP, EOPNOTSUPP, true },
        { ENOSPC, 0, false },
        { ENOSPC, EOPNOTSUPP, false },
        { ENOSPC, EINVAL, false }
    };
    size_t size;
    void *sound = SDL_LoadFile(SOUND_FILE, &size);
    int i;

    REQUIRE(sound != NULL && size > 0 && size < sizeof(request.sound));
    start_with_sounds();
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        const int count = request.count;
        SDL_NotificationID id;

        printf("posix_fallocate() returns %d, errno is %d\n", tests[i].error, tests[i].leftover_errno);
        fallocate_error = tests[i].error;
        leftover_errno = tests[i].leftover_errno;
        id = show_with_sound(SOUND_FILE);
        fallocate_error = 0;
        CHECK((id != 0) == tests[i].shown);
        CHECK_INT(request.count, tests[i].shown ? count + 1 : count);
        if (id != 0) {
            CHECK_INT(request.sound_size, size);
            CHECK(SDL_memcmp(request.sound, sound, size) == 0);
        }
    }
    CHECK(show_with_sound("default") != 0);
    CHECK_INT(request.sound_size, 0);
    stop();
    SDL_free(sound);
}

static int count_open_files(void)
{
    int fd, count = 0;

    for (fd = 0; fd < 1024; ++fd) {
        if (fcntl(fd, F_GETFD) != -1) {
            ++count;
        }
    }
    return count;
}

/* The sound and its copy are closed, no matter whether the portal gets the notification */
static void portal_sound_files_closed(void)
{
    int files, i;

    start_with_sounds();
    CHECK(show_with_sound("default") != 0);
    files = count_open_files();

    fallocate_error = ENOSPC;
    for (i = 0; i < 5; ++i) {
        CHECK_INT(show_with_sound(SOUND_FILE), 0);
    }
    fallocate_error = 0;
    CHECK_INT(request.count, 1);
    CHECK_INT(count_open_files(), files);

    /* The service has closed the file of a call when it answers the next one */
    CHECK(show_with_sound(SOUND_FILE) != 0);
    CHECK(request.sound_size > 0);
    CHECK(show_with_sound("default") != 0);
    CHECK_INT(count_open_files(), files);
    stop();
}

static const RegressionCase cases[] = {
    { "core_without_message", core_without_message },
    { "core_malformed_reply", core_malformed_reply },
    { "core_many_updates", core_many_updates },
    { "core_desktop_file", core_desktop_file },
    { "portal_without_message", portal_without_message },
    { "portal_refuses", portal_refuses },
    { "portal_action", portal_action },
    { "portal_activation_token", portal_activation_token },
    { "portal_sound_without_fallocate", portal_sound_without_fallocate },
    { "portal_sound_files_closed", portal_sound_files_closed },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
