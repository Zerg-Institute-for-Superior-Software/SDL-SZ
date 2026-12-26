/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* File dialogs of the public API, with a desktop portal and a zenity program that belong to the test. */
#include "testbus.h"

#include "dialog/unix/SDL_zenitymessagebox.h"

#include "regression.h"

#include "dbustest.h"

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#define PORTAL_NAME    "org.freedesktop.portal.Desktop"
#define CHOOSER_NAME   "org.freedesktop.portal.FileChooser"
#define REQUEST_NAME   "org.freedesktop.portal.Request"
#define REQUEST_PREFIX "/org/freedesktop/portal/desktop/request/1_1/"

/* What the application got from the last dialog */
typedef struct DialogResult
{
    int count; /* the number of calls of the callback */
    bool failed;
    char error[256];
    int num_files;
    char files[8][256];
} DialogResult;

static DialogResult result;
static SDL_Semaphore *zenity_done; /* the callback is called by another thread for zenity */

static void SDLCALL dialog_callback(void *userdata, const char *const *files, int filter)
{
    (void)userdata;
    (void)filter;

    ++result.count;
    result.failed = !files;
    SDL_strlcpy(result.error, SDL_GetError(), sizeof(result.error));
    result.num_files = 0;
    while (files && files[result.num_files]) {
        REQUIRE(result.num_files < (int)SDL_arraysize(result.files));
        SDL_strlcpy(result.files[result.num_files], files[result.num_files], sizeof(result.files[0]));
        ++result.num_files;
    }
    if (zenity_done) {
        SDL_SignalSemaphore(zenity_done);
    }
}

/* What the portal answers to the request for a dialog */
typedef enum ReplyType
{
    REPLY_OK,
    REPLY_ERROR,
    REPLY_WITHOUT_PATH
} ReplyType;

static ReplyType reply_type; /* not changed during a request */

/* The last dialog that the portal opened */
static int portal_dialogs;
static char request_path[128];
static bool has_name;
static char suggested_name[128];
static char folder[128];
static char existing_file[1024];

static void copy_bytes(DBusMessageIter *iter, char *buffer, int size)
{
    DBusMessageIter bytes;
    const char *data;
    int length;

    REQUIRE(dbus_message_iter_get_arg_type(iter) == DBUS_TYPE_ARRAY);
    REQUIRE(dbus_message_iter_get_element_type(iter) == DBUS_TYPE_BYTE);
    dbus_message_iter_recurse(iter, &bytes);
    dbus_message_iter_get_fixed_array(&bytes, &data, &length);
    REQUIRE(length <= size);
    SDL_memcpy(buffer, data, length);
}

static bool handle_portal_call(DBusConnection *service, DBusMessage *call)
{
    DBusMessage *reply;

    if (dbus_message_is_method_call(call, DBUS_INTERFACE_INTROSPECTABLE, "Introspect")) {
        const char *xml = "<node><interface name=\"" CHOOSER_NAME "\"/></node>";

        reply = dbus_message_new_method_return(call);
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(call, CHOOSER_NAME, "OpenFile") ||
               dbus_message_is_method_call(call, CHOOSER_NAME, "SaveFile")) {
        const char *path = request_path, *token;
        DBusMessageIter options, value;

        REQUIRE(SDL_strcmp(dbus_message_get_signature(call), "ssa{sv}") == 0);
        ++portal_dialogs;
        dbus_message_iter_init(call, &options); /* the parent window */
        dbus_message_iter_next(&options);       /* the title */
        dbus_message_iter_next(&options);
        REQUIRE(FindDictValue(&options, "handle_token", &value));
        dbus_message_iter_get_basic(&value, &token);
        SDL_snprintf(request_path, sizeof(request_path), REQUEST_PREFIX "%s", token);
        has_name = FindDictValue(&options, "current_name", &value);
        if (has_name) {
            const char *name;
            dbus_message_iter_get_basic(&value, &name);
            SDL_strlcpy(suggested_name, name, sizeof(suggested_name));
        }
        if (FindDictValue(&options, "current_folder", &value)) {
            copy_bytes(&value, folder, sizeof(folder));
        }
        existing_file[0] = '\0';
        if (FindDictValue(&options, "current_file", &value)) {
            copy_bytes(&value, existing_file, sizeof(existing_file));
        }

        if (reply_type == REPLY_ERROR) {
            reply = dbus_message_new_error(call, "org.freedesktop.portal.Error.Failed", "There is no file chooser");
        } else {
            reply = dbus_message_new_method_return(call);
            if (reply_type == REPLY_OK) {
                dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
            }
        }
    } else {
        return HandleSendSignal(service, call);
    }
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

/* The number of dialogs that SDL waits for */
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

/* The rules that tell the bus which signals SDL wants to get */
static char match_rules[8][256];
static int match_rule_count;
static bool refuse_match_rules;

static void add_match(DBusConnection *connection, const char *rule, DBusError *error)
{
    if (refuse_match_rules) {
        dbus_set_error_const(error, DBUS_ERROR_LIMITS_EXCEEDED, "There are too many match rules");
    } else {
        REQUIRE(match_rule_count < (int)SDL_arraysize(match_rules));
        SDL_strlcpy(match_rules[match_rule_count++], rule, sizeof(match_rules[0]));
        dbus_bus_add_match(connection, rule, error);
    }
}

static void remove_match(DBusConnection *connection, const char *rule, DBusError *error)
{
    int i;

    for (i = 0; i < match_rule_count && SDL_strcmp(match_rules[i], rule) != 0; ++i) {
    }
    REQUIRE(i < match_rule_count);
    --match_rule_count;
    SDL_memmove(match_rules[i], match_rules[match_rule_count], sizeof(match_rules[0]));
    dbus_bus_remove_match(connection, rule, error);
}

static void start(void)
{
    REQUIRE(StartTestService(PORTAL_NAME, handle_portal_call));
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "portal");
    HookDBus();
    test_dbus->connection_add_filter = count_added_filter;
    test_dbus->connection_remove_filter = count_removed_filter;
    test_dbus->bus_add_match = add_match;
    test_dbus->bus_remove_match = remove_match;
}

static void stop(void)
{
    CHECK_INT(held_messages, 0);
    SDL_Quit();
    StopTestService();
}

static void append_strings(DBusMessageIter *dict, const char *key, const char *const *strings)
{
    DBusMessageIter entry, value, array;

    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &value);
    dbus_message_iter_open_container(&value, DBUS_TYPE_ARRAY, "s", &array);
    for (; *strings; ++strings) {
        dbus_message_iter_append_basic(&array, DBUS_TYPE_STRING, strings);
    }
    dbus_message_iter_close_container(&value, &array);
    dbus_message_iter_close_container(&entry, &value);
    dbus_message_iter_close_container(dict, &entry);
}

static void append_string(DBusMessageIter *dict, const char *key, const char *string)
{
    DBusMessageIter entry, value;

    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &value);
    dbus_message_iter_append_basic(&value, DBUS_TYPE_STRING, &string);
    dbus_message_iter_close_container(&entry, &value);
    dbus_message_iter_close_container(dict, &entry);
}

/* What the portal sends when the user has closed the dialog */
typedef enum ResponseType
{
    RESPONSE_URIS,
    RESPONSE_URIS_LAST,
    RESPONSE_CANCELLED,
    /* These don't have what SDL needs */
    RESPONSE_WITHOUT_ARGUMENTS,
    RESPONSE_WITH_STRING,
    RESPONSE_WITHOUT_RESULTS,
    RESPONSE_WITH_STRING_RESULTS,
    RESPONSE_EMPTY_RESULTS,
    RESPONSE_OTHER_RESULTS,
    RESPONSE_STRING_AS_URIS,
    RESPONSE_COUNT
} ResponseType;

static void append_response(DBusMessageIter *iter, ResponseType type, const char *const *uris)
{
    static const char *const other[] = { "x", NULL };
    const dbus_uint32_t response = (type == RESPONSE_CANCELLED) ? 1 : 0;
    const char *string = "0";
    DBusMessageIter dict;

    if (type == RESPONSE_WITHOUT_ARGUMENTS) {
        return;
    }
    if (type == RESPONSE_WITH_STRING) {
        dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &string);
    } else {
        dbus_message_iter_append_basic(iter, DBUS_TYPE_UINT32, &response);
    }
    if (type == RESPONSE_WITHOUT_RESULTS) {
        return;
    }
    if (type == RESPONSE_WITH_STRING_RESULTS) {
        dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &string);
        return;
    }
    dbus_message_iter_open_container(iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    if (type == RESPONSE_OTHER_RESULTS || type == RESPONSE_URIS_LAST) {
        append_strings(&dict, "choices", other);
        append_string(&dict, "other", "uris");
    }
    if (type == RESPONSE_URIS || type == RESPONSE_URIS_LAST) {
        append_strings(&dict, "uris", uris);
    } else if (type == RESPONSE_STRING_AS_URIS) {
        append_string(&dict, "uris", "file:///tmp/1");
    }
    dbus_message_iter_close_container(iter, &dict);
}

static void send_response(ResponseType type, const char *const *uris)
{
    DBusMessage *signal = dbus_message_new_signal(request_path, REQUEST_NAME, "Response");
    DBusMessageIter iter;

    dbus_message_iter_init_append(signal, &iter);
    append_response(&iter, type, uris);
    SendSignalToSDL(PORTAL_NAME, signal);
    SDL_PumpEvents();
}

/* The user closes the last dialog with these files. The list ends with NULL. */
static void choose_uris(const char *const *uris)
{
    send_response(RESPONSE_URIS, uris);
}

static void open_and_choose(const char *uri1, const char *uri2)
{
    const char *uris[3];

    uris[0] = uri1;
    uris[1] = uri2;
    uris[2] = NULL;
    SDL_zero(result);
    SDL_ClearError();
    SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, NULL, true);
    CHECK_INT(result.count, 0);
    choose_uris(uris);
    CHECK_INT(result.count, 1);
}

static void portal_uris(void)
{
    start();

    open_and_choose("file:///tmp/a%20b.txt", NULL);
    CHECK(!result.failed);
    REQUIRE(result.num_files == 1);
    CHECK(SDL_strcmp(result.files[0], "/tmp/a b.txt") == 0);

    open_and_choose("file:///tmp/1", "file://localhost/tmp/2");
    CHECK(!result.failed);
    REQUIRE(result.num_files == 2);
    CHECK(SDL_strcmp(result.files[0], "/tmp/1") == 0);
    CHECK(SDL_strcmp(result.files[1], "/tmp/2") == 0);

    /* These can't be opened as a file */
    open_and_choose("smb://server/share/file.txt", NULL);
    CHECK(result.failed);
    CHECK(SDL_strstr(result.error, "Unsupported protocol") != NULL);

    open_and_choose("file://host.invalid/tmp/file.txt", NULL);
    CHECK(result.failed);
    CHECK(SDL_strstr(result.error, "Unsupported protocol") != NULL);

    open_and_choose("file:///tmp/1", "smb://server/share/file.txt");
    CHECK(result.failed);
    CHECK(SDL_strstr(result.error, "Unsupported protocol") != NULL);

    CHECK_INT(portal_dialogs, 5);
    stop();
}

static void portal_response_without_uris(void)
{
    static const char *const uris[] = { "file:///tmp/1", NULL };
    int i;

    start();

    for (i = 0; i < RESPONSE_COUNT; ++i) {
        printf("response %d\n", i);
        fflush(stdout);
        SDL_zero(result);
        SDL_ClearError();
        SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, NULL, false);
        CHECK_INT(filter_count, 1);
        send_response((ResponseType)i, uris);
        CHECK_INT(filter_count, 0);
        CHECK_INT(result.count, 1);
        if (i == RESPONSE_URIS || i == RESPONSE_URIS_LAST) {
            CHECK(!result.failed);
            CHECK_INT(result.num_files, 1);
            CHECK(SDL_strcmp(result.files[0], "/tmp/1") == 0);
        } else if (i == RESPONSE_CANCELLED) {
            CHECK(!result.failed);
            CHECK_INT(result.num_files, 0);
        } else {
            CHECK(result.failed);
            CHECK(result.error[0] != '\0');
        }
    }

    stop();
}

static void check_dialog_fails(const char *error)
{
    SDL_zero(result);
    SDL_ClearError();
    SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, "/tmp/", false);
    CHECK_INT(result.count, 1);
    CHECK(result.failed);
    CHECK(SDL_strstr(result.error, error) != NULL);
    CHECK_INT(filter_count, 0);
    CHECK_INT(held_messages, 0);
}

static void portal_request_fails(void)
{
    start();

    reply_type = REPLY_ERROR;
    check_dialog_fails("There is no file chooser");
    reply_type = REPLY_WITHOUT_PATH;
    check_dialog_fails("Invalid response");
    reply_type = REPLY_OK;
    refuse_match_rules = true;
    check_dialog_fails("There are too many match rules");
    refuse_match_rules = false;

    /* The next dialog isn't affected */
    open_and_choose("file:///tmp/1", NULL);
    CHECK_INT(result.num_files, 1);
    CHECK_INT(portal_dialogs, 4);

    stop();
}

/* The bus has a limit for the number of rules, and checks all of them for every signal */
static void portal_match_rules(void)
{
    static const char *const uris[] = { "file:///tmp/1", NULL };
    char first_request[sizeof(request_path)];

    start();

    SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, NULL, false);
    CHECK_INT(match_rule_count, 1);
    SDL_strlcpy(first_request, request_path, sizeof(first_request));
    SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, NULL, false);
    CHECK_INT(match_rule_count, 2);

    /* SDL still gets the response of the first dialog when the second one is closed */
    choose_uris(uris);
    CHECK_INT(result.count, 1);
    CHECK_INT(match_rule_count, 1);
    SDL_strlcpy(request_path, first_request, sizeof(request_path));
    choose_uris(uris);
    CHECK_INT(result.count, 2);
    CHECK_INT(match_rule_count, 0);

    stop();
}

/* File names can have any bytes, but strings of D-Bus have to be UTF-8 */
static void portal_save_name(void)
{
    static const char *const valid[] = {
        "new.txt",
        "caf\xC3\xA9.txt",
        "\xE2\x82\xAC \xEF\xBF\xBD \xF0\x9F\x98\x80",
        "\xF4\x8F\xBF\xBF"
    };
    static const char *const invalid[] = {
        "caf\xE9.txt",
        "caf\xE9",
        "\xE9\x80",
        "\x80",
        "\xC0\xAF",
        "\xED\xA0\x80",
        "\xF4\x90\x80\x80"
    };
    static const char *const uris[] = { "file:///nowhere/chosen", NULL };
    char location[1024];
    char *directory;
    int i;

    start();

    /* Save a file under a new name that was opened before */
    open_and_choose("file:///nowhere/caf%E9.txt", NULL);
    REQUIRE(result.num_files == 1);
    CHECK(SDL_strcmp(result.files[0], "/nowhere/caf\xE9.txt") == 0);
    SDL_strlcpy(location, result.files[0], sizeof(location));
    SDL_zero(result);
    SDL_ShowSaveFileDialog(dialog_callback, NULL, NULL, NULL, 0, location);
    choose_uris(uris);
    CHECK_INT(result.count, 1);
    CHECK_INT(result.num_files, 1);
    CHECK(!has_name);
    CHECK(SDL_strcmp(folder, "/nowhere") == 0);

    for (i = 0; i < (int)SDL_arraysize(invalid); ++i) {
        SDL_snprintf(location, sizeof(location), "/nowhere/%s", invalid[i]);
        SDL_zero(result);
        SDL_ShowSaveFileDialog(dialog_callback, NULL, NULL, NULL, 0, location);
        choose_uris(uris);
        CHECK_INT(result.num_files, 1);
        CHECK(!has_name);
    }

    for (i = 0; i < (int)SDL_arraysize(valid); ++i) {
        SDL_snprintf(location, sizeof(location), "/no\xE9where/%s", valid[i]);
        SDL_zero(result);
        SDL_ShowSaveFileDialog(dialog_callback, NULL, NULL, NULL, 0, location);
        choose_uris(uris);
        CHECK_INT(result.num_files, 1);
        CHECK(has_name);
        CHECK(SDL_strcmp(suggested_name, valid[i]) == 0);
        CHECK(SDL_strcmp(folder, "/no\xE9where") == 0);
    }

    CHECK_INT(portal_dialogs, 2 + SDL_arraysize(invalid) + SDL_arraysize(valid));

    /* An existing file is still selected, because the portal gets its path as bytes */
    directory = SDL_GetCurrentDirectory();
    SDL_snprintf(location, sizeof(location), "%sregress_\xE9.txt", directory);
    if (SDL_SaveFile(location, "x", 1)) {
        SDL_zero(result);
        SDL_ShowSaveFileDialog(dialog_callback, NULL, NULL, NULL, 0, location);
        SDL_RemovePath(location);
        choose_uris(uris);
        CHECK_INT(result.num_files, 1);
        CHECK(!has_name);
        CHECK(SDL_strcmp(existing_file, location) == 0);
    }
    SDL_free(directory);
    stop();
}

/* The session bus is gone when SDL is started again */
static void portal_bus_ends(void)
{
    const char *bus_name = DBUS_SERVICE_DBUS;
    dbus_uint32_t pid = 0;
    DBusMessage *call, *reply;

    start();
    open_and_choose("file:///tmp/1", NULL);
    CHECK_INT(result.num_files, 1);

    call = dbus_message_new_method_call(DBUS_SERVICE_DBUS, DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS, "GetConnectionUnixProcessID");
    dbus_message_append_args(call, DBUS_TYPE_STRING, &bus_name, DBUS_TYPE_INVALID);
    reply = dbus_connection_send_with_reply_and_block(test_dbus->session_conn, call, 10000, NULL);
    REQUIRE(reply && dbus_message_get_args(reply, NULL, DBUS_TYPE_UINT32, &pid, DBUS_TYPE_INVALID));
    dbus_message_unref(reply);
    dbus_message_unref(call);
    stop();
    REQUIRE(pid > 1 && waitpid((pid_t)pid, NULL, WNOHANG) == 0); /* it's the child process that StartTestBus() made */
    REQUIRE(kill((pid_t)pid, SIGTERM) == 0);
    REQUIRE(waitpid((pid_t)pid, NULL, 0) == (pid_t)pid);

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "portal");
    SDL_zero(result);
    SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, NULL, false);
    CHECK_INT(result.count, 1);
    CHECK(result.failed);
    CHECK(SDL_strstr(result.error, "Failed to connect to DBus") != NULL);
    SDL_Quit();
}

/* The number of memory blocks that SDL uses */
static SDL_AtomicInt num_blocks;

static void *count_block(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_blocks, 1);
    }
    return mem;
}

static void *SDLCALL counting_malloc(size_t size)
{
    return count_block(malloc(size));
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    return count_block(calloc(count, size));
}

static void *SDLCALL counting_realloc(void *mem, size_t size)
{
    return mem ? realloc(mem, size) : counting_malloc(size);
}

static void SDLCALL counting_free(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_blocks, -1);
    }
    free(mem);
}

/* The application quits while the user looks at a dialog */
static void portal_quit_with_open_dialog(void)
{
    int blocks = 0;
    int dialogs;

    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));
    /* The first time shows what SDL keeps until the process ends */
    for (dialogs = -1; dialogs < 3; ++dialogs) {
        int i;

        start();
        open_and_choose("file:///tmp/1", NULL);
        SDL_zero(result);
        for (i = 0; i < dialogs; ++i) {
            SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, NULL, false);
        }
        stop();
        match_rule_count = 0;
        CHECK_INT(result.count, 0);
        if (dialogs < 0) {
            blocks = SDL_GetAtomicInt(&num_blocks);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_blocks), blocks);
    }
}

static void SDLCALL quit_callback(void *userdata, const char *const *files, int filter)
{
    dialog_callback(userdata, files, filter);
    SDL_Quit();
    if (*(bool *)userdata) {
        CHECK(SDL_Init(SDL_INIT_EVENTS));
        HookDBus();
    }
}

/* The application quits because the user has closed the dialog, and can be started again in the same process. */
static void portal_callback_quits(void)
{
    static const char *const uris[] = { "file:///tmp/1", "file:///tmp/2", NULL };
    int i;

    for (i = 0; i < 6; ++i) {
        static const ResponseType types[] = { RESPONSE_URIS, RESPONSE_CANCELLED, RESPONSE_WITHOUT_ARGUMENTS };
        const ResponseType type = types[i / 2];
        bool restart = (i % 2 != 0);

        start();
        SDL_zero(result);
        SDL_ShowOpenFileDialog(quit_callback, &restart, NULL, NULL, 0, NULL, true);
        send_response(type, uris);
        match_rule_count = 0;
        CHECK_INT(result.count, 1);
        CHECK(result.failed == (type == RESPONSE_WITHOUT_ARGUMENTS));
        CHECK_INT(result.num_files, (type == RESPONSE_URIS) ? 2 : 0);

        /* SDL still works */
        if (!restart) {
            CHECK(!SDL_WasInit(0));
            REQUIRE(SDL_Init(SDL_INIT_EVENTS));
            HookDBus();
        }
        SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "portal");
        open_and_choose("file:///tmp/1", NULL);
        CHECK_INT(result.num_files, 1);
        stop();
    }
}

static void check_driver_unsupported(void)
{
    const int dialogs = portal_dialogs;

    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "unsupported");
    SDL_zero(result);
    SDL_ClearError();
    SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, NULL, 0, NULL, false);
    CHECK_INT(result.count, 1);
    CHECK(result.failed);
    CHECK(SDL_strstr(result.error, "File dialog driver unsupported") != NULL);
    CHECK_INT(portal_dialogs, dialogs);
}

/* The hint can be set at any time */
static void driver_hint(void)
{
    start();

    check_driver_unsupported();
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "portal");
    open_and_choose("file:///tmp/1", NULL);
    CHECK_INT(portal_dialogs, 1);
    check_driver_unsupported();
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "portal");
    open_and_choose("file:///tmp/1", NULL);
    CHECK_INT(portal_dialogs, 2);

    SDL_Quit();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    HookDBus();
    check_driver_unsupported();
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "portal");
    open_and_choose("file:///tmp/1", NULL);
    CHECK_INT(portal_dialogs, 3);

    stop();
}

static void start_zenity(void)
{
    if (access(TEST_BIN_DIR "/zenity", X_OK) != 0) {
        SKIP("the zenity program of the test isn't executable");
    }
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "zenity");
    zenity_done = SDL_CreateSemaphore(0);
    REQUIRE(zenity_done != NULL);
}

/* Opens a dialog. The files of the result are the arguments that zenity got. */
static void show_zenity(const SDL_DialogFileFilter *filters, int nfilters)
{
    SDL_zero(result);
    SDL_ShowOpenFileDialog(dialog_callback, NULL, NULL, filters, nfilters, NULL, false);
    REQUIRE(SDL_WaitSemaphoreTimeout(zenity_done, 10000));
    CHECK_INT(result.count, 1);
}

/* Refuses huge sizes, no matter how much memory the machine has */
static void *SDLCALL limited_malloc(size_t size)
{
    return (size <= 1024 * 1024) ? malloc(size) : NULL;
}

/* The number of filters doesn't matter if there is no list of filters */
static void zenity_ignored_filter_count(void)
{
    static const SDL_DialogFileFilter filter = { "Images", "png" };
    static const int counts[] = { 0, 1, -1, SDL_MAX_SINT32, SDL_MIN_SINT32, -20 };
    int num_arguments = 0;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(limited_malloc, calloc, realloc, free));
    start_zenity();

    for (i = 0; i < (int)SDL_arraysize(counts); ++i) {
        show_zenity(NULL, counts[i]);
        REQUIRE(!result.failed);
        CHECK(SDL_strcmp(result.files[0], "--file-selection") == 0);
        if (i == 0) {
            num_arguments = result.num_files;
        }
        CHECK_INT(result.num_files, num_arguments);
    }

    show_zenity(&filter, 1);
    REQUIRE(!result.failed);
    CHECK_INT(result.num_files, num_arguments + 1);
    /* Non-NULL filters with negative nfilters must be rejected cleanly via error callback. */
    show_zenity(&filter, -20);
    CHECK(result.failed);
    CHECK_INT(result.num_files, 0);
    CHECK(result.error[0] != '\0');
}

/* "*" stands for all files, also for those without a dot in the name */
static void zenity_all_files(void)
{
    static const SDL_DialogFileFilter filters[] = {
        { "Images", "png;jpg" },
        { "All files", "*" },
        { "Archives", "7z" }
    };

    start_zenity();

    show_zenity(filters, SDL_arraysize(filters));
    REQUIRE(result.num_files > 3);
    CHECK(SDL_strcmp(result.files[result.num_files - 3], "--file-filter=Images | *.[pP][nN][gG] *.[jJ][pP][gG]") == 0);
    CHECK(SDL_strcmp(result.files[result.num_files - 2], "--file-filter=All files | *") == 0);
    CHECK(SDL_strcmp(result.files[result.num_files - 1], "--file-filter=Archives | *.7[zZ]") == 0);
}

static int show_message_box(const char *clicked)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        { 0, 5, "Yes" },
        { 0, 6, "No" }
    };
    SDL_MessageBoxData data;
    int button = 1234;

    SDL_zero(data);
    data.title = "Title";
    data.message = "Message";
    data.numbuttons = SDL_arraysize(buttons);
    data.buttons = buttons;
    REQUIRE(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "TEST_ZENITY_BUTTON", clicked, true));
    CHECK(SDL_Zenity_ShowMessageBox(&data, &button));
    return button;
}

/* The caller of SDL_ShowMessageBox() has to know that none of the buttons was clicked */
static void zenity_message_box_closed(void)
{
    start_zenity();

    CHECK_INT(show_message_box("Yes"), 5);
    CHECK_INT(show_message_box("No"), 6);
    CHECK_INT(show_message_box(""), -1);
}

static const RegressionCase cases[] = {
    { "portal_uris", portal_uris },
    { "portal_response_without_uris", portal_response_without_uris },
    { "portal_request_fails", portal_request_fails },
    { "portal_match_rules", portal_match_rules },
    { "portal_save_name", portal_save_name },
    { "portal_bus_ends", portal_bus_ends },
    { "portal_quit_with_open_dialog", portal_quit_with_open_dialog },
    { "portal_callback_quits", portal_callback_quits },
    { "driver_hint", driver_hint },
    { "zenity_ignored_filter_count", zenity_ignored_filter_count },
    { "zenity_all_files", zenity_all_files },
    { "zenity_message_box_closed", zenity_message_box_closed },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    char path[4096];

    SDL_snprintf(path, sizeof(path), "%s:%s", TEST_BIN_DIR, getenv("PATH"));
    setenv("PATH", path, 1);
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    return RunRegressionCases(argc, argv, cases);
}
