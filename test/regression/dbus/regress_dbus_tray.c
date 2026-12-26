/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Trays of the public API, and a panel in the same process that shows them. The panel is another program for the bus. */
#include "testbus.h"

#include "core/linux/SDL_dbus.h"
#include "tray/SDL_tray_utils.h"

#include "objecttable.h"
#include "regression.h"

#include "../../testautomation_memory.h"

#if defined(__SANITIZE_ADDRESS__)
#define HAVE_ASAN
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAVE_ASAN
#endif
#endif

#define WATCHER_NAME   "org.kde.StatusNotifierWatcher"
#define ITEM_PATH      "/StatusNotifierItem"
#define ITEM_INTERFACE "org.kde.StatusNotifierItem"
#define MENU_PATH      "/StatusNotifierItem/menu"
#define MENU_INTERFACE "com.canonical.dbusmenu"

/* Memory functions that fill new and freed blocks with a pattern that isn't a valid pointer. Freed blocks are not used
 * again, so using one fails without AddressSanitizer too. */
#define UNSET_BYTE 0xCD
#define FREED_BYTE 0xDD

typedef union BlockHeader
{
    size_t size;
    char align[16];
} BlockHeader;

static int allocated_blocks;

static void *SDLCALL test_malloc(size_t size)
{
    BlockHeader *block = (BlockHeader *)malloc(sizeof(*block) + size);

    if (!block) {
        return NULL;
    }
    ++allocated_blocks;
    block->size = size;
    memset(block + 1, UNSET_BYTE, size);
    return block + 1;
}

static void *SDLCALL test_calloc(size_t count, size_t size)
{
    void *mem = test_malloc(count * size);

    if (mem) {
        memset(mem, 0, count * size);
    }
    return mem;
}

static void SDLCALL test_free(void *mem)
{
    BlockHeader *block;

    if (!mem) {
        return;
    }
    --allocated_blocks;
    block = (BlockHeader *)mem - 1;
    memset(mem, FREED_BYTE, block->size);
#ifdef HAVE_ASAN
    free(block);
#endif
}

static void *SDLCALL test_realloc(void *mem, size_t size)
{
    void *new_mem = test_malloc(size);

    if (new_mem && mem) {
        memcpy(new_mem, mem, SDL_min(((BlockHeader *)mem - 1)->size, size));
        test_free(mem);
    }
    return new_mem;
}

/* The panel */

static DBusConnection *panel;
static char item_name[128]; /* the bus name of the tray that was created last */

/* What the panel knows about a menu item. The first one of a layout is the item that the panel asked for. */
typedef struct LayoutItem
{
    dbus_int32_t id;
    int parent; /* an index, or -1 */
    char label[32];
    char type[32];
    char children_display[32];
    dbus_bool_t enabled;
    dbus_int32_t toggle_state;
} LayoutItem;

typedef struct Layout
{
    dbus_uint32_t revision;
    int count;
    LayoutItem items[16];
} Layout;

/* The revisions of the LayoutUpdated signals */
static dbus_uint32_t layout_updates[32];
static int layout_update_count;

static void handle_panel_message(DBusMessage *msg)
{
    const char *name = NULL;
    dbus_uint32_t revision;
    dbus_int32_t parent;

    if (dbus_message_is_method_call(msg, WATCHER_NAME, "RegisterStatusNotifierItem")) {
        REQUIRE(dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID));
        SDL_strlcpy(item_name, name, sizeof(item_name));
    } else if (dbus_message_is_signal(msg, MENU_INTERFACE, "LayoutUpdated")) {
        REQUIRE(dbus_message_get_args(msg, NULL, DBUS_TYPE_UINT32, &revision, DBUS_TYPE_INT32, &parent, DBUS_TYPE_INVALID));
        REQUIRE(layout_update_count < (int)SDL_arraysize(layout_updates));
        layout_updates[layout_update_count++] = revision;
    }
}

/* Lets the trays and the panel handle their messages. Returns the reply to the call with this serial number, if it has arrived. */
static DBusMessage *run_panel(dbus_uint32_t serial)
{
    DBusMessage *msg;

    SDL_UpdateTrays();
    dbus_connection_read_write(panel, 1);
    while ((msg = dbus_connection_pop_message(panel)) != NULL) {
        if (serial && dbus_message_get_reply_serial(msg) == serial) {
            return msg;
        }
        handle_panel_message(msg);
        dbus_message_unref(msg);
    }
    return NULL;
}

static DBusMessage *new_call(const char *path, const char *interface_name, const char *method)
{
    DBusMessage *call = dbus_message_new_method_call(item_name, path, interface_name, method);
    REQUIRE(call != NULL);
    return call;
}

/* Sends a call to the tray and returns the reply, which can be an error */
static DBusMessage *send_call(DBusMessage *call)
{
    const Uint64 timeout = SDL_GetTicks() + 10000;
    DBusMessage *reply = NULL;
    dbus_uint32_t serial = 0;

    REQUIRE(dbus_connection_send(panel, call, &serial));
    dbus_connection_flush(panel);
    dbus_message_unref(call);
    while (!reply && SDL_GetTicks() < timeout) {
        reply = run_panel(serial);
    }
    REQUIRE(reply != NULL);
    return reply;
}

static bool is_error(DBusMessage *reply)
{
    return dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_ERROR;
}

static void read_string(DBusMessageIter *iter, char *buffer, size_t size)
{
    const char *value;

    REQUIRE(dbus_message_iter_get_arg_type(iter) == DBUS_TYPE_STRING);
    dbus_message_iter_get_basic(iter, &value);
    SDL_strlcpy(buffer, value, size);
}

static void read_property(DBusMessageIter *entry, LayoutItem *item)
{
    DBusMessageIter value;
    char name[32];

    read_string(entry, name, sizeof(name));
    dbus_message_iter_next(entry);
    dbus_message_iter_recurse(entry, &value);
    if (SDL_strcmp(name, "label") == 0) {
        read_string(&value, item->label, sizeof(item->label));
    } else if (SDL_strcmp(name, "type") == 0) {
        read_string(&value, item->type, sizeof(item->type));
    } else if (SDL_strcmp(name, "children-display") == 0) {
        read_string(&value, item->children_display, sizeof(item->children_display));
    } else if (SDL_strcmp(name, "enabled") == 0) {
        REQUIRE(dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_BOOLEAN);
        dbus_message_iter_get_basic(&value, &item->enabled);
    } else if (SDL_strcmp(name, "toggle-state") == 0) {
        REQUIRE(dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_INT32);
        dbus_message_iter_get_basic(&value, &item->toggle_state);
    }
}

static void read_layout_item(DBusMessageIter *iter, Layout *layout, int parent)
{
    DBusMessageIter fields, entries, children;
    const int index = layout->count++;
    LayoutItem *item;

    REQUIRE(index < (int)SDL_arraysize(layout->items));
    item = &layout->items[index];
    item->parent = parent;

    REQUIRE(dbus_message_iter_get_arg_type(iter) == DBUS_TYPE_STRUCT);
    dbus_message_iter_recurse(iter, &fields);
    dbus_message_iter_get_basic(&fields, &item->id);
    dbus_message_iter_next(&fields);
    for (dbus_message_iter_recurse(&fields, &entries); dbus_message_iter_get_arg_type(&entries) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&entries)) {
        DBusMessageIter entry;
        dbus_message_iter_recurse(&entries, &entry);
        read_property(&entry, item);
    }
    dbus_message_iter_next(&fields);
    for (dbus_message_iter_recurse(&fields, &children); dbus_message_iter_get_arg_type(&children) == DBUS_TYPE_VARIANT; dbus_message_iter_next(&children)) {
        DBusMessageIter child;
        dbus_message_iter_recurse(&children, &child);
        read_layout_item(&child, layout, index);
    }
}

/* Asks for a menu item and so many levels of the items below it, or all of them if the depth is -1. The ID of the menu
 * itself is 0. */
static bool get_layout_to_depth(dbus_int32_t id, dbus_int32_t depth, Layout *layout)
{
    DBusMessage *call = new_call(MENU_PATH, MENU_INTERFACE, "GetLayout");
    DBusMessage *reply;
    DBusMessageIter iter;
    const char *names[1] = { NULL };
    const char **all_properties = names;

    SDL_zerop(layout);
    REQUIRE(dbus_message_append_args(call, DBUS_TYPE_INT32, &id, DBUS_TYPE_INT32, &depth, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &all_properties, 0, DBUS_TYPE_INVALID));
    reply = send_call(call);
    if (is_error(reply)) {
        dbus_message_unref(reply);
        return false;
    }
    REQUIRE(dbus_message_has_signature(reply, "u(ia{sv}av)"));
    dbus_message_iter_init(reply, &iter);
    dbus_message_iter_get_basic(&iter, &layout->revision);
    dbus_message_iter_next(&iter);
    read_layout_item(&iter, layout, -1);
    dbus_message_unref(reply);
    return true;
}

static bool get_layout(dbus_int32_t id, Layout *layout)
{
    return get_layout_to_depth(id, -1, layout);
}

/* Compares the items below one item, given as a list of labels with a space after each */
static void check_children(const Layout *layout, int parent, const char *expected)
{
    char labels[256] = "";
    int i;

    for (i = 0; i < layout->count; ++i) {
        if (layout->items[i].parent == parent) {
            SDL_strlcat(labels, layout->items[i].label, sizeof(labels));
            SDL_strlcat(labels, " ", sizeof(labels));
        }
    }
    CHECK(SDL_strcmp(labels, expected) == 0);
    if (SDL_strcmp(labels, expected) != 0) {
        printf("expected '%s', the panel shows '%s'\n", expected, labels);
    }
}

static int find_item(const Layout *layout, const char *label)
{
    int i;

    for (i = 0; i < layout->count; ++i) {
        if (SDL_strcmp(layout->items[i].label, label) == 0) {
            return i;
        }
    }
    printf("no item '%s'\n", label);
    REQUIRE(i < layout->count);
    return -1;
}

/* Appends the ID, name, data and time of an event */
static void append_click(DBusMessageIter *iter, dbus_int32_t id)
{
    const char *name = "clicked";
    const dbus_int32_t data = 0;
    const dbus_uint32_t timestamp = 0;
    DBusMessageIter variant;

    dbus_message_iter_append_basic(iter, DBUS_TYPE_INT32, &id);
    dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "i", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_INT32, &data);
    dbus_message_iter_close_container(iter, &variant);
    dbus_message_iter_append_basic(iter, DBUS_TYPE_UINT32, &timestamp);
}

/* The user selects a menu item */
static void click_item(dbus_int32_t id)
{
    DBusMessage *call = new_call(MENU_PATH, MENU_INTERFACE, "Event");
    DBusMessage *reply;
    DBusMessageIter iter;

    dbus_message_iter_init_append(call, &iter);
    append_click(&iter, id);
    reply = send_call(call);
    CHECK(!is_error(reply));
    dbus_message_unref(reply);
}

/* Some panels put events together, for example the clicks on several items */
static void click_items(const dbus_int32_t *ids, int count)
{
    DBusMessage *call = new_call(MENU_PATH, MENU_INTERFACE, "EventGroup");
    DBusMessage *reply;
    DBusMessageIter iter, events, event;
    int i;

    dbus_message_iter_init_append(call, &iter);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "(isvu)", &events);
    for (i = 0; i < count; ++i) {
        dbus_message_iter_open_container(&events, DBUS_TYPE_STRUCT, NULL, &event);
        append_click(&event, ids[i]);
        dbus_message_iter_close_container(&events, &event);
    }
    dbus_message_iter_close_container(&iter, &events);
    reply = send_call(call);
    CHECK(dbus_message_has_signature(reply, "ai"));
    dbus_message_unref(reply);
}

/* The application */

static SDL_Tray *create_tray(void)
{
    const Uint64 timeout = SDL_GetTicks() + 10000;
    SDL_Tray *tray;

    item_name[0] = '\0';
    tray = SDL_CreateTray(NULL, "Test");
    REQUIRE(tray != NULL);
    REQUIRE(SDL_CreateTrayMenu(tray) != NULL);
    while (!item_name[0] && SDL_GetTicks() < timeout) {
        run_panel(0);
    }
    REQUIRE(item_name[0] != '\0');
    return tray;
}

static void destroy_tray(SDL_Tray *tray)
{
    SDL_DestroyTray(tray);
    SDL_Quit();
}

static SDL_TrayEntry *add_entry(SDL_TrayMenu *menu, const char *label, SDL_TrayEntryFlags flags)
{
    SDL_TrayEntry *entry = SDL_InsertTrayEntryAt(menu, -1, label, flags);
    REQUIRE(entry != NULL);
    return entry;
}

static void SDLCALL count_click(void *userdata, SDL_TrayEntry *entry)
{
    (void)entry;
    ++*(int *)userdata;
}

static void remove_first_submenu_entry(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *parent, *first, *second, *third;
    SDL_TrayMenu *submenu;
    Layout layout;
    int index;

    add_entry(menu, "Open", SDL_TRAYENTRY_BUTTON);
    parent = add_entry(menu, "Recent", SDL_TRAYENTRY_SUBMENU);
    submenu = SDL_CreateTraySubmenu(parent);
    REQUIRE(submenu != NULL);
    first = add_entry(submenu, "First", SDL_TRAYENTRY_BUTTON);
    second = add_entry(submenu, "Second", SDL_TRAYENTRY_BUTTON);
    third = add_entry(submenu, "Third", SDL_TRAYENTRY_BUTTON);

    SDL_RemoveTrayEntry(first);
    REQUIRE(get_layout(0, &layout));
    check_children(&layout, 0, "Open Recent ");
    check_children(&layout, find_item(&layout, "Recent"), "Second Third ");

    SDL_RemoveTrayEntry(third);
    REQUIRE(get_layout(0, &layout));
    check_children(&layout, find_item(&layout, "Recent"), "Second ");

    /* Without entries it isn't a submenu any more */
    SDL_RemoveTrayEntry(second);
    REQUIRE(get_layout(0, &layout));
    check_children(&layout, 0, "Open Recent ");
    index = find_item(&layout, "Recent");
    check_children(&layout, index, "");
    CHECK(SDL_strcmp(layout.items[index].children_display, "") == 0);

    add_entry(submenu, "Fourth", SDL_TRAYENTRY_BUTTON);
    REQUIRE(get_layout(0, &layout));
    index = find_item(&layout, "Recent");
    check_children(&layout, index, "Fourth ");
    CHECK(SDL_strcmp(layout.items[index].children_display, "submenu") == 0);

    destroy_tray(tray);
}

/* The desktop's notification service. Every notification gets the same ID. */
#define NOTIFICATIONS_NAME "org.freedesktop.Notifications"
#define NOTIFICATIONS_PATH "/org/freedesktop/Notifications"
#define NOTIFICATION_ID    7

static bool handle_notification_call(DBusConnection *service, DBusMessage *call)
{
    const char *text = "test";
    const dbus_uint32_t id = NOTIFICATION_ID;
    DBusMessage *reply = dbus_message_new_method_return(call);
    bool handled = true;

    if (dbus_message_is_method_call(call, NOTIFICATIONS_NAME, "GetServerInformation")) {
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &text, DBUS_TYPE_STRING, &text, DBUS_TYPE_STRING, &text, DBUS_TYPE_STRING, &text, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(call, NOTIFICATIONS_NAME, "Notify")) {
        dbus_message_append_args(reply, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
    } else {
        handled = false;
    }
    if (handled) {
        dbus_connection_send(service, reply, NULL);
    }
    dbus_message_unref(reply);
    return handled;
}

static void click_notification(void)
{
    const dbus_uint32_t id = NOTIFICATION_ID;
    const char *action = "default";
    DBusMessage *signal = dbus_message_new_signal(NOTIFICATIONS_PATH, NOTIFICATIONS_NAME, "ActionInvoked");

    REQUIRE(signal != NULL);
    dbus_message_append_args(signal, DBUS_TYPE_UINT32, &id, DBUS_TYPE_STRING, &action, DBUS_TYPE_INVALID);
    SendTestServiceSignal(signal);
}

static bool wait_for_notification_event(void)
{
    const Uint64 timeout = SDL_GetTicks() + 5000;

    while (SDL_GetTicks() < timeout) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_NOTIFICATION_ACTION_INVOKED) {
                CHECK_INT(event.notification.which, NOTIFICATION_ID);
                return true;
            }
        }
        SDL_Delay(1);
    }
    return false;
}

static void notification_outlives_tray(void)
{
    int i;

    REQUIRE(StartTestService(NOTIFICATIONS_NAME, handle_notification_call));
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    for (i = 0; i < 2; ++i) {
        CHECK_INT(SDL_ShowNotification("Title", "Message", NULL, NULL, 0), NOTIFICATION_ID);
        if (i > 0) {
            SDL_DestroyTray(create_tray());
        }
        click_notification();
        CHECK(wait_for_notification_event());
    }
    SDL_Quit();
    StopTestService();
}

static void quit_with_tray_and_notification(void)
{
    REQUIRE(StartTestService(NOTIFICATIONS_NAME, handle_notification_call));
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    CHECK_INT(SDL_ShowNotification("Title", "Message", NULL, NULL, 0), NOTIFICATION_ID);
    create_tray();
    SDL_Quit();
    CHECK(SDL_WasInit(0) == 0);
    StopTestService();
}

/* Calls a method with an argument for each character of the signature. The integers are no valid pointers. */
static DBusMessage *call_with_signature(const char *path, const char *interface_name, const char *method, const char *signature, const char *text)
{
    const dbus_int32_t number = 1;
    const dbus_int64_t large_number = 1;
    DBusMessage *call = new_call(path, interface_name, method);

    for (; *signature; ++signature) {
        const void *value = (*signature == DBUS_TYPE_STRING) ? (const void *)&text : (*signature == DBUS_TYPE_INT64) ? (const void *)&large_number : (const void *)&number;
        REQUIRE(dbus_message_append_args(call, *signature, value, DBUS_TYPE_INVALID));
    }
    return send_call(call);
}

static void check_wrong_signatures(const char *path, const char *interface_name, const char *method, const char *text, const char *const *signatures)
{
    for (; *signatures; ++signatures) {
        DBusMessage *reply = call_with_signature(path, interface_name, method, *signatures, text);
        CHECK(is_error(reply));
        if (!is_error(reply)) {
            printf("%s accepted the signature '%s'\n", method, *signatures);
        }
        dbus_message_unref(reply);
    }
}

/* Every program on the bus can call these methods, and libdbus doesn't check the arguments of a call */
static void event_with_wrong_types(void)
{
    static const char *const signatures[] = { "", "i", "s", "ii", "si", "xs", "ix", NULL };
    SDL_Tray *tray = create_tray();
    SDL_TrayEntry *entry = add_entry(SDL_GetTrayMenu(tray), "Entry", SDL_TRAYENTRY_BUTTON);
    Layout layout;
    int clicks = 0;

    SDL_SetTrayEntryCallback(entry, count_click, &clicks);
    REQUIRE(get_layout(0, &layout));
    CHECK_INT(layout.items[1].id, 1);

    check_wrong_signatures(MENU_PATH, MENU_INTERFACE, "Event", "clicked", signatures);
    CHECK_INT(clicks, 0);
    click_item(1);
    CHECK_INT(clicks, 1);

    destroy_tray(tray);
}

static void item_get_with_wrong_types(void)
{
    static const char *const signatures[] = { "", "s", "i", "si", "ii", "sx", NULL };
    SDL_Tray *tray = create_tray();
    DBusMessage *call, *reply;
    DBusMessageIter iter, value;
    const char *interface_name = ITEM_INTERFACE;
    const char *property = "Category";
    char category[32];

    check_wrong_signatures(ITEM_PATH, DBUS_INTERFACE_PROPERTIES, "Get", "Category", signatures);

    call = new_call(ITEM_PATH, DBUS_INTERFACE_PROPERTIES, "Get");
    dbus_message_append_args(call, DBUS_TYPE_STRING, &interface_name, DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID);
    reply = send_call(call);
    REQUIRE(dbus_message_has_signature(reply, "v"));
    dbus_message_iter_init(reply, &iter);
    dbus_message_iter_recurse(&iter, &value);
    read_string(&value, category, sizeof(category));
    CHECK(SDL_strcmp(category, "ApplicationStatus") == 0);
    dbus_message_unref(reply);

    destroy_tray(tray);
}

static void item_get_all_with_wrong_types(void)
{
    static const char *const signatures[] = { "", "i", "x", NULL };
    SDL_Tray *tray = create_tray();
    DBusMessage *reply;

    check_wrong_signatures(ITEM_PATH, DBUS_INTERFACE_PROPERTIES, "GetAll", ITEM_INTERFACE, signatures);

    reply = call_with_signature(ITEM_PATH, DBUS_INTERFACE_PROPERTIES, "GetAll", "s", ITEM_INTERFACE);
    CHECK(dbus_message_has_signature(reply, "a{sv}"));
    dbus_message_unref(reply);

    destroy_tray(tray);
}

static void event_group(void)
{
    static const dbus_int32_t ids[] = { 3, 100, 1, 2, 1 };
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *entries[3];
    int clicks[3] = { 0, 0, 0 };

    entries[0] = add_entry(menu, "Button", SDL_TRAYENTRY_BUTTON);
    entries[1] = add_entry(menu, "Without callback", SDL_TRAYENTRY_BUTTON);
    entries[2] = add_entry(menu, "Checkbox", SDL_TRAYENTRY_CHECKBOX);
    SDL_SetTrayEntryCallback(entries[0], count_click, &clicks[0]);
    SDL_SetTrayEntryCallback(entries[2], count_click, &clicks[2]);

    click_items(ids, SDL_arraysize(ids));
    CHECK_INT(clicks[0], 2);
    CHECK_INT(clicks[2], 1);
    CHECK_INT(SDL_GetTrayEntryChecked(entries[2]), true);

    destroy_tray(tray);
}

typedef struct RemoveData
{
    SDL_TrayEntry *entries[4];
    int count;
    int clicks;
} RemoveData;

static void SDLCALL remove_entries(void *userdata, SDL_TrayEntry *entry)
{
    RemoveData *data = (RemoveData *)userdata;
    int i;

    CHECK(entry == data->entries[0]);
    ++data->clicks;
    for (i = 0; i < data->count; ++i) {
        SDL_RemoveTrayEntry(data->entries[i]);
    }
}

static void event_group_removes_entries(void)
{
    static const dbus_int32_t ids[] = { 1, 2, 3, 4, 1 };
    int removed;

    /* The callback of the first entry removes that one and up to all of the others */
    for (removed = 1; removed <= 4; ++removed) {
        SDL_Tray *tray = create_tray();
        RemoveData data;
        int clicks[4] = { 0, 0, 0, 0 };
        int i;

        SDL_zero(data);
        data.count = removed;
        for (i = 0; i < (int)SDL_arraysize(data.entries); ++i) {
            data.entries[i] = add_entry(SDL_GetTrayMenu(tray), "Entry", SDL_TRAYENTRY_BUTTON);
            SDL_SetTrayEntryCallback(data.entries[i], count_click, &clicks[i]);
        }
        SDL_SetTrayEntryCallback(data.entries[0], remove_entries, &data);

        click_items(ids, SDL_arraysize(ids));
        CHECK_INT(data.clicks, 1);
        for (i = 1; i < (int)SDL_arraysize(clicks); ++i) {
            CHECK_INT(clicks[i], (i < removed) ? 0 : 1);
        }
        SDL_DestroyTray(tray);
    }
    SDL_Quit();
}

static void SDLCALL destroy_tray_on_click(void *userdata, SDL_TrayEntry *entry)
{
    SDL_Tray **tray = (SDL_Tray **)userdata;

    (void)entry;
    CHECK(*tray != NULL);
    SDL_DestroyTray(*tray);
    *tray = NULL;
}

static void event_group_destroys_tray(void)
{
    static const dbus_int32_t ids[] = { 1, 2, 1 };
    SDL_Tray *other_tray = create_tray();
    SDL_Tray *tray;
    int i;

    /* With another tray, and with the only one */
    for (i = 0; i < 2; ++i) {
        SDL_TrayEntry *quit, *other;
        int clicks = 0;

        tray = create_tray();
        quit = add_entry(SDL_GetTrayMenu(tray), "Quit", SDL_TRAYENTRY_BUTTON);
        other = add_entry(SDL_GetTrayMenu(tray), "Other", SDL_TRAYENTRY_BUTTON);
        SDL_SetTrayEntryCallback(quit, destroy_tray_on_click, &tray);
        SDL_SetTrayEntryCallback(other, count_click, &clicks);

        click_items(ids, SDL_arraysize(ids));
        CHECK(tray == NULL);
        CHECK_INT(clicks, 0);

        SDL_DestroyTray(other_tray);
        other_tray = NULL;
    }
    SDL_Quit();
}

static void SDLCALL quit_on_click(void *userdata, SDL_TrayEntry *entry)
{
    count_click(userdata, entry);
    SDL_Quit();
}

static void event_group_quits(void)
{
    static const dbus_int32_t ids[] = { 1, 2, 1 };
    SDL_Tray *tray = create_tray();
    int quit_clicks = 0, clicks = 0;

    SDL_SetTrayEntryCallback(add_entry(SDL_GetTrayMenu(tray), "Quit", SDL_TRAYENTRY_BUTTON), quit_on_click, &quit_clicks);
    SDL_SetTrayEntryCallback(add_entry(SDL_GetTrayMenu(tray), "Other", SDL_TRAYENTRY_BUTTON), count_click, &clicks);

    click_items(ids, SDL_arraysize(ids));
    CHECK_INT(quit_clicks, 1);
    CHECK_INT(clicks, 0);
}

static void click_entry(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *button = add_entry(menu, "Button", SDL_TRAYENTRY_BUTTON);
    SDL_TrayEntry *checkbox = add_entry(menu, "Checkbox", SDL_TRAYENTRY_CHECKBOX);
    SDL_TrayEntry *no_callback = add_entry(menu, "No callback", SDL_TRAYENTRY_CHECKBOX);
    SDL_TrayEntry *quit = add_entry(menu, "Quit", SDL_TRAYENTRY_BUTTON);
    Layout layout;
    int button_clicks = 0, checkbox_clicks = 0;

    SDL_SetTrayEntryCallback(button, count_click, &button_clicks);
    SDL_SetTrayEntryCallback(checkbox, count_click, &checkbox_clicks);
    SDL_SetTrayEntryCallback(quit, destroy_tray_on_click, &tray);

    SDL_ClickTrayEntry(button);
    CHECK_INT(button_clicks, 1);
    CHECK_INT(checkbox_clicks, 0);
    CHECK_INT(SDL_GetTrayEntryChecked(button), false);

    SDL_ClickTrayEntry(checkbox);
    CHECK_INT(checkbox_clicks, 1);
    CHECK_INT(SDL_GetTrayEntryChecked(checkbox), true);
    REQUIRE(get_layout(0, &layout));
    CHECK_INT(layout.items[find_item(&layout, "Checkbox")].toggle_state, 1);
    CHECK_INT(layout.items[find_item(&layout, "No callback")].toggle_state, 0);

    SDL_ClickTrayEntry(checkbox);
    CHECK_INT(checkbox_clicks, 2);
    CHECK_INT(SDL_GetTrayEntryChecked(checkbox), false);

    SDL_ClickTrayEntry(no_callback);
    CHECK_INT(SDL_GetTrayEntryChecked(no_callback), true);
    CHECK_INT(button_clicks, 1);
    CHECK_INT(checkbox_clicks, 2);

    SDL_ClickTrayEntry(quit);
    CHECK(tray == NULL);
    destroy_tray(tray);
}

static void initial_entry_state(void)
{
    static const struct
    {
        const char *label;
        SDL_TrayEntryFlags flags;
        bool enabled;
        bool checked;
    } tests[] = {
        { "Button", SDL_TRAYENTRY_BUTTON, true, false },
        { "Disabled button", SDL_TRAYENTRY_BUTTON | SDL_TRAYENTRY_DISABLED, false, false },
        { "Disabled submenu", SDL_TRAYENTRY_SUBMENU | SDL_TRAYENTRY_DISABLED, false, false },
        { "Checkbox", SDL_TRAYENTRY_CHECKBOX, true, false },
        { "Checked", SDL_TRAYENTRY_CHECKBOX | SDL_TRAYENTRY_CHECKED, true, true },
        { "Disabled", SDL_TRAYENTRY_CHECKBOX | SDL_TRAYENTRY_DISABLED, false, false },
        { "Disabled and checked", SDL_TRAYENTRY_CHECKBOX | SDL_TRAYENTRY_DISABLED | SDL_TRAYENTRY_CHECKED, false, true }
    };
    SDL_Tray *tray = create_tray();
    SDL_TrayEntry *entries[SDL_arraysize(tests)];
    Layout layout;
    int i, repeat;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        entries[i] = add_entry(SDL_GetTrayMenu(tray), tests[i].label, tests[i].flags);
    }

    /* The second time, set the opposite of everything */
    for (repeat = 0; repeat < 2; ++repeat) {
        REQUIRE(get_layout(0, &layout));
        for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
            const LayoutItem *item = &layout.items[find_item(&layout, tests[i].label)];
            const bool enabled = (tests[i].enabled != (repeat == 1));
            const bool checked = (tests[i].checked != (repeat == 1));

            printf("%s\n", tests[i].label);
            CHECK_INT(SDL_GetTrayEntryEnabled(entries[i]), enabled);
            CHECK_INT(item->enabled, enabled);
            if (tests[i].flags & SDL_TRAYENTRY_CHECKBOX) {
                CHECK_INT(SDL_GetTrayEntryChecked(entries[i]), checked);
                CHECK_INT(item->toggle_state, checked);
                SDL_SetTrayEntryChecked(entries[i], !checked);
            }
            SDL_SetTrayEntryEnabled(entries[i], !enabled);
        }
    }

    destroy_tray(tray);
}

/* Compares the entries of SDL_GetTrayEntries(), given as a list of labels with a space after each */
static const SDL_TrayEntry **check_entries(SDL_TrayMenu *menu, int expected_count, const char *expected)
{
    int count = -1;
    const SDL_TrayEntry **entries = SDL_GetTrayEntries(menu, &count);
    char labels[256] = "";
    int i;

    REQUIRE(entries != NULL);
    CHECK_INT(count, expected_count);
    for (i = 0; entries[i]; ++i) {
        SDL_strlcat(labels, SDL_GetTrayEntryLabel((SDL_TrayEntry *)entries[i]), sizeof(labels));
        SDL_strlcat(labels, " ", sizeof(labels));
    }
    CHECK_INT(i, expected_count);
    CHECK(SDL_strcmp(labels, expected) == 0);
    return entries;
}

static void entry_list_memory(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayMenu *submenu = SDL_CreateTraySubmenu(add_entry(menu, "Submenu", SDL_TRAYENTRY_SUBMENU));
    const SDL_TrayEntry **entries;
    SDL_TrayEntry *third = NULL;
    int i, blocks = 0;

    REQUIRE(submenu != NULL);
    check_entries(submenu, 0, "");
    add_entry(submenu, "First", SDL_TRAYENTRY_BUTTON);
    add_entry(submenu, "Second", SDL_TRAYENTRY_BUTTON);

    /* The application doesn't free the lists, so they must not pile up */
    for (i = 0; i < 10; ++i) {
        check_entries(menu, 1, "Submenu ");
        check_entries(submenu, 2, "First Second ");
        third = add_entry(submenu, "Third", SDL_TRAYENTRY_BUTTON);
        check_entries(submenu, 3, "First Second Third ");
        SDL_RemoveTrayEntry(third);
        check_entries(submenu, 2, "First Second ");
        if (i == 0) {
            blocks = allocated_blocks;
        }
        CHECK_INT(allocated_blocks, blocks);
    }

    /* A list stays valid until the menu changes, even if the application asks again */
    entries = check_entries(submenu, 2, "First Second ");
    check_entries(submenu, 2, "First Second ");
    check_entries(menu, 1, "Submenu ");
    CHECK(SDL_strcmp(SDL_GetTrayEntryLabel((SDL_TrayEntry *)entries[0]), "First") == 0);
    CHECK(SDL_strcmp(SDL_GetTrayEntryLabel((SDL_TrayEntry *)entries[1]), "Second") == 0);
    CHECK(entries[2] == NULL);

    destroy_tray(tray);
}

static void layout_of_one_item(void)
{
    static const struct
    {
        const char *label;
        const char *children;
        const char *children_display;
    } tests[] = {
        { "Open", "", "" },
        { "Recent", "First More ", "submenu" },
        { "First", "", "" },
        { "More", "Second ", "submenu" },
        { "Second", "", "" },
        { "Fullscreen", "", "" }
    };
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayMenu *submenu;
    Layout all, layout;
    int i;

    add_entry(menu, "Open", SDL_TRAYENTRY_BUTTON);
    submenu = SDL_CreateTraySubmenu(add_entry(menu, "Recent", SDL_TRAYENTRY_SUBMENU));
    REQUIRE(submenu != NULL);
    add_entry(submenu, "First", SDL_TRAYENTRY_BUTTON);
    submenu = SDL_CreateTraySubmenu(add_entry(submenu, "More", SDL_TRAYENTRY_SUBMENU));
    REQUIRE(submenu != NULL);
    add_entry(submenu, "Second", SDL_TRAYENTRY_BUTTON);
    SDL_SetTrayEntryChecked(add_entry(menu, "Fullscreen", SDL_TRAYENTRY_CHECKBOX), true);

    REQUIRE(get_layout(0, &all));
    CHECK_INT(all.items[0].id, 0);
    CHECK(SDL_strcmp(all.items[0].children_display, "submenu") == 0);
    check_children(&all, 0, "Open Recent Fullscreen ");

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        const LayoutItem *item = &all.items[find_item(&all, tests[i].label)];

        printf("%s\n", tests[i].label);
        REQUIRE(get_layout(item->id, &layout));
        CHECK_INT(layout.revision, all.revision);
        CHECK_INT(layout.items[0].id, item->id);
        CHECK(SDL_strcmp(layout.items[0].label, tests[i].label) == 0);
        CHECK(SDL_strcmp(layout.items[0].type, item->type) == 0);
        CHECK(SDL_strcmp(layout.items[0].children_display, tests[i].children_display) == 0);
        CHECK_INT(layout.items[0].enabled, item->enabled);
        CHECK_INT(layout.items[0].toggle_state, item->toggle_state);
        check_children(&layout, 0, tests[i].children);
    }

    /* An item that doesn't exist */
    CHECK(!get_layout(1000, &layout));

    destroy_tray(tray);
}

/* A panel can ask for a part of the menu, to load a submenu when the user opens it. */
static void layout_depth(void)
{
    /* The items on each level, one of them has a submenu with the next ones */
    static const char *const labels[] = { "a", "b", "c", "d" };
    static const int count = SDL_arraysize(labels);
    dbus_int32_t ids[SDL_arraysize(labels)];
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    Layout layout;
    int first, depth, i;

    for (i = 0; i < count; ++i) {
        SDL_TrayEntry *entry = add_entry(menu, labels[i], (i < count - 1) ? SDL_TRAYENTRY_SUBMENU : SDL_TRAYENTRY_BUTTON);

        add_entry(menu, "other", SDL_TRAYENTRY_BUTTON);
        if (i < count - 1) {
            menu = SDL_CreateTraySubmenu(entry);
            REQUIRE(menu != NULL);
        }
    }
    REQUIRE(get_layout(0, &layout));
    CHECK_INT(layout.count, 1 + 2 * count);
    for (i = 0; i < count; ++i) {
        ids[i] = layout.items[find_item(&layout, labels[i])].id;
    }

    /* The menu itself, and then the items with a submenu */
    for (first = 0; first < count; ++first) {
        for (depth = 0; depth <= count + 1; ++depth) {
            const int levels = SDL_min(depth, count - first);
            int parent = 0;

            REQUIRE(get_layout_to_depth((first == 0) ? 0 : ids[first - 1], depth, &layout));
            CHECK_INT(layout.count, 1 + 2 * levels);
            for (i = 0; i < levels && layout.count == 1 + 2 * levels; ++i) {
                char expected[32];

                SDL_snprintf(expected, sizeof(expected), "%s other ", labels[first + i]);
                check_children(&layout, parent, expected);
                parent = find_item(&layout, labels[first + i]);
                CHECK(SDL_strcmp(layout.items[parent].children_display, (first + i < count - 1) ? "submenu" : "") == 0);
            }
        }
    }
    destroy_tray(tray);
}

static void watch_layout_updates(void)
{
    DBusError error;

    dbus_error_init(&error);
    dbus_bus_add_match(panel, "type='signal',interface='" MENU_INTERFACE "',member='LayoutUpdated'", &error);
    REQUIRE(!dbus_error_is_set(&error));
    layout_update_count = 0;
}

/* Every change must give the layout a higher revision than before */
static void check_new_revision(const char *change, dbus_uint32_t *last_revision)
{
    Layout layout;
    const bool has_menu = get_layout(0, &layout);
    dbus_uint32_t revision = *last_revision;
    int i;

    for (i = 0; i < layout_update_count; ++i) {
        if (layout_updates[i] <= revision) {
            printf("%s: revision %u after %u\n", change, (unsigned int)layout_updates[i], (unsigned int)revision);
        }
        CHECK(layout_updates[i] > revision);
        revision = layout_updates[i];
    }
    if (has_menu) {
        if (layout_update_count == 0) {
            if (layout.revision <= revision) {
                printf("%s: the layout has revision %u after %u\n", change, (unsigned int)layout.revision, (unsigned int)revision);
            }
            CHECK(layout.revision > revision);
        } else {
            CHECK_INT(layout.revision, revision);
        }
        revision = layout.revision;
    }
    layout_update_count = 0;
    *last_revision = revision;
}

static void layout_revision(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *first, *second;
    Layout layout;
    dbus_uint32_t revision = 0;
    int i;

    watch_layout_updates();

    /* The second time, the menu has been empty before */
    for (i = 0; i < 2; ++i) {
        first = add_entry(menu, "First", SDL_TRAYENTRY_BUTTON);
        check_new_revision("first entry", &revision);
        second = add_entry(menu, "Second", SDL_TRAYENTRY_CHECKBOX);
        check_new_revision("second entry", &revision);
        SDL_SetTrayEntryChecked(second, true);
        check_new_revision("checked", &revision);
        SDL_SetTrayEntryLabel(first, "New label");
        check_new_revision("label", &revision);
        SDL_RemoveTrayEntry(first);
        check_new_revision("first entry removed", &revision);
        SDL_SetTrayEntryEnabled(second, false);
        check_new_revision("disabled", &revision);
        SDL_RemoveTrayEntry(second);
        CHECK(!get_layout(0, &layout));
        CHECK(layout_update_count > 0);
        check_new_revision("last entry removed", &revision);
    }

    destroy_tray(tray);
}

static SDL_InternalMenuItem *create_menu_item(const char *label)
{
    SDL_InternalMenuItem *item = SDL_DBus_CreateMenuItem();

    REQUIRE(item != NULL);
    item->utf8 = label;
    item->type = SDL_MENU_ITEM_TYPE_NORMAL;
    item->flags = SDL_MENU_ITEM_FLAGS_NONE;
    item->cb_data = NULL;
    item->cb = NULL;
    item->sub_menu = NULL;
    return item;
}

static void layout_revision_with_new_first_item(void)
{
    SDL_Tray *tray = create_tray();
    SDL_DBusContext *ctx = SDL_DBus_GetContext();
    DBusConnection *connection = ConnectToTestBus();
    SDL_InternalMenuItem *items[3];
    SDL_ListNode *menu = NULL;
    const char *path;
    dbus_uint32_t last_revision = 0;
    int i;

    REQUIRE(ctx != NULL);
    REQUIRE(connection != NULL);
    watch_layout_updates();

    items[0] = create_menu_item("First");
    items[1] = create_menu_item("Second");
    items[2] = create_menu_item("Third");

    /* SDL_ListAdd() puts the item at the front */
    REQUIRE(SDL_ListAdd(&menu, items[0]));
    path = SDL_DBus_ExportMenu(ctx, connection, menu);
    REQUIRE(path != NULL);
    for (i = 1; i < (int)SDL_arraysize(items); ++i) {
        SDL_DBus_UpdateMenu(ctx, connection, menu, path, NULL, NULL, 0);
        SDL_DBus_UpdateMenu(ctx, connection, menu, path, NULL, NULL, 0);
        REQUIRE(SDL_ListAdd(&menu, items[i]));
        SDL_DBus_UpdateMenu(ctx, connection, menu, path, NULL, NULL, 0);
    }
    for (i = 0; i < 1000 && layout_update_count < 6; ++i) {
        run_panel(0);
    }
    CHECK_INT(layout_update_count, 6);
    for (i = 0; i < layout_update_count; ++i) {
        printf("revision %u\n", (unsigned int)layout_updates[i]);
        CHECK(layout_updates[i] > last_revision);
        last_revision = layout_updates[i];
    }

    dbus_connection_close(connection);
    dbus_connection_unref(connection);
    SDL_ListClear(&menu);
    for (i = 0; i < (int)SDL_arraysize(items); ++i) {
        SDL_free(items[i]);
    }
    destroy_tray(tray);
}

static void entries_without_count(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *first = add_entry(menu, "First", SDL_TRAYENTRY_BUTTON);
    SDL_TrayEntry *second = add_entry(menu, "Second", SDL_TRAYENTRY_BUTTON);
    const SDL_TrayEntry **entries = SDL_GetTrayEntries(menu, NULL);

    REQUIRE(entries != NULL);
    CHECK(entries[0] == first);
    CHECK(entries[1] == second);
    CHECK(entries[2] == NULL);
    check_entries(menu, 2, "First Second ");

    destroy_tray(tray);
}

static void check_position_error(SDL_TrayMenu *menu, int pos)
{
    SDL_ClearError();
    CHECK(SDL_InsertTrayEntryAt(menu, pos, "Wrong", SDL_TRAYENTRY_BUTTON) == NULL);
    CHECK(SDL_strstr(SDL_GetError(), "pos") != NULL);
}

static void insert_position_out_of_bounds(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayMenu *submenu;
    Layout layout;

    check_position_error(menu, 1);
    check_position_error(menu, -2);
    check_entries(menu, 0, "");

    add_entry(menu, "First", SDL_TRAYENTRY_BUTTON);
    check_position_error(menu, 2);
    check_position_error(menu, SDL_MAX_SINT32);
    check_position_error(menu, -2);
    check_position_error(menu, SDL_MIN_SINT32);
    check_entries(menu, 1, "First ");

    /* The end of the menu, and a position in it */
    CHECK(SDL_InsertTrayEntryAt(menu, 1, "Third", SDL_TRAYENTRY_SUBMENU) != NULL);
    check_entries(menu, 2, "First Third ");
    CHECK(SDL_InsertTrayEntryAt(menu, 1, "Second", SDL_TRAYENTRY_BUTTON) != NULL);
    check_position_error(menu, 4);
    submenu = SDL_CreateTraySubmenu((SDL_TrayEntry *)check_entries(menu, 3, "First Second Third ")[2]);
    REQUIRE(submenu != NULL);
    check_position_error(submenu, 1);

    REQUIRE(get_layout(0, &layout));
    check_children(&layout, 0, "First Second Third ");

    destroy_tray(tray);
}

static void parent_of_menu(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *entry = add_entry(menu, "Submenu", SDL_TRAYENTRY_SUBMENU);
    SDL_TrayMenu *submenu = SDL_CreateTraySubmenu(entry);
    Layout layout;

    REQUIRE(submenu != NULL);
    CHECK(SDL_GetTrayMenuParentTray(menu) == tray);
    CHECK(SDL_GetTrayMenuParentEntry(menu) == NULL);
    CHECK(SDL_GetTrayMenuParentTray(submenu) == NULL);
    CHECK(SDL_GetTrayMenuParentEntry(submenu) == entry);

    /* The submenu still works */
    entry = add_entry(submenu, "Entry", SDL_TRAYENTRY_BUTTON);
    CHECK(SDL_GetTrayEntryParent(entry) == submenu);
    REQUIRE(get_layout(0, &layout));
    check_children(&layout, find_item(&layout, "Submenu"), "Entry ");

    destroy_tray(tray);
}

static void check_label(SDL_TrayEntry *entry, const char *expected)
{
    const char *label = SDL_GetTrayEntryLabel(entry);

    CHECK(label != NULL && SDL_strcmp(label, expected) == 0);
}

static void label_of_separator(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *button = add_entry(menu, "Button", SDL_TRAYENTRY_BUTTON);
    SDL_TrayEntry *separator = add_entry(menu, NULL, SDL_TRAYENTRY_BUTTON);
    SDL_TrayEntry *checkbox = add_entry(menu, "", SDL_TRAYENTRY_CHECKBOX);
    Layout layout;

    /* An entry can't change between a separator and an ordinary entry */
    SDL_SetTrayEntryLabel(separator, "Text");
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);
    SDL_SetTrayEntryLabel(separator, "");
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);
    SDL_SetTrayEntryLabel(separator, NULL);
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);
    SDL_SetTrayEntryLabel(button, NULL);
    check_label(button, "Button");
    SDL_SetTrayEntryLabel(checkbox, NULL);
    check_label(checkbox, "");

    REQUIRE(get_layout(0, &layout));
    check_children(&layout, 0, "Button   ");
    CHECK(SDL_strcmp(layout.items[1].type, "standard") == 0);
    CHECK(SDL_strcmp(layout.items[2].type, "separator") == 0);
    CHECK(SDL_strcmp(layout.items[3].type, "standard") == 0);

    /* An empty text isn't a separator */
    SDL_SetTrayEntryLabel(checkbox, "Checkbox");
    check_label(checkbox, "Checkbox");
    SDL_SetTrayEntryLabel(button, "");
    check_label(button, "");
    REQUIRE(get_layout(0, &layout));
    check_children(&layout, 0, "  Checkbox ");
    CHECK(SDL_strcmp(layout.items[1].type, "standard") == 0);
    SDL_SetTrayEntryLabel(button, "New");
    check_label(button, "New");

    destroy_tray(tray);
}

static void label_from_old_label(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayEntry *entry = add_entry(SDL_GetTrayMenu(tray), "* Unsaved", SDL_TRAYENTRY_BUTTON);
    Layout layout;

    SDL_SetTrayEntryLabel(entry, SDL_GetTrayEntryLabel(entry));
    check_label(entry, "* Unsaved");
    SDL_SetTrayEntryLabel(entry, SDL_GetTrayEntryLabel(entry) + 2);
    check_label(entry, "Unsaved");
    REQUIRE(get_layout(0, &layout));
    check_children(&layout, 0, "Unsaved ");

    destroy_tray(tray);
}

/* SDL keeps the memory of its last two error messages. Let it have that before the blocks are counted. */
static void allocate_error_messages(void)
{
    int i;

    for (i = 0; i < 2; ++i) {
        SDL_SetError("%0200d", i);
    }
}

/* Lets each allocation fail in turn. The entry must be inserted completely or not at all. */
static void insert_entry_out_of_memory(void)
{
    static const int positions[] = { -1, 1, 2 };
    static const char *const labels[] = { "New", NULL };
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    int i, position, label;

    add_entry(menu, "First", SDL_TRAYENTRY_BUTTON);
    add_entry(menu, "Second", SDL_TRAYENTRY_BUTTON);

    allocate_error_messages();
    for (position = 0; position < (int)SDL_arraysize(positions); ++position) {
        for (label = 0; label < (int)SDL_arraysize(labels); ++label) {
            bool failed = true;

            check_entries(menu, 2, "First Second ");
            for (i = 0; failed; ++i) {
                const int blocks = allocated_blocks;
                SDL_TrayEntry *entry;

                FailAllocation(i);
                entry = SDL_InsertTrayEntryAt(menu, positions[position], labels[label], SDL_TRAYENTRY_BUTTON);
                failed = RestoreAllocations();

                CHECK_INT(entry != NULL, !failed);
                if (entry) {
                    CHECK_INT(SDL_GetTrayEntryLabel(entry) != NULL, labels[label] != NULL);
                    SDL_RemoveTrayEntry(entry);
                }
                check_entries(menu, 2, "First Second ");
                CHECK_INT(allocated_blocks, blocks);
            }
            CHECK(i > 1);
        }
    }

    destroy_tray(tray);
}

static void create_tray_out_of_memory(void)
{
    SDL_Tray *other_tray = create_tray();
    bool failed = true;
    int i;

    allocate_error_messages();
    for (i = 0; failed; ++i) {
        const int blocks = allocated_blocks;
        SDL_Tray *tray;

        FailAllocation(i);
        tray = SDL_CreateTray(NULL, "Test");
        failed = RestoreAllocations();

        /* A tray without its tooltip is fine, but there must be one if nothing failed */
        CHECK(tray || failed);
        SDL_DestroyTray(tray);
        CHECK_INT(allocated_blocks, blocks);
    }
    CHECK(i > 1);

    destroy_tray(other_tray);
}

static void *create_test_tray(void)
{
    return SDL_CreateTray(NULL, "Test");
}

/* See ../objects */
static void create_tray_with_full_object_table(void)
{
    SDL_Event event;

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    FillObjectTable(0);
    CheckCreateFails(create_test_tray);
    CHECK_INT(SDL_GetActiveTrayCount(), 0);
    EmptyObjectTable();

    /* The app has to quit when its last tray is gone, but these never existed */
    CHECK_INT(SDL_PeepEvents(&event, 1, SDL_PEEKEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT), 0);

    destroy_tray(create_tray());
}

static const RegressionCase cases[] = {
    { "remove_first_submenu_entry", remove_first_submenu_entry },
    { "notification_outlives_tray", notification_outlives_tray },
    { "quit_with_tray_and_notification", quit_with_tray_and_notification },
    { "event_with_wrong_types", event_with_wrong_types },
    { "item_get_with_wrong_types", item_get_with_wrong_types },
    { "item_get_all_with_wrong_types", item_get_all_with_wrong_types },
    { "event_group", event_group },
    { "event_group_removes_entries", event_group_removes_entries },
    { "event_group_destroys_tray", event_group_destroys_tray },
    { "event_group_quits", event_group_quits },
    { "click_entry", click_entry },
    { "initial_entry_state", initial_entry_state },
    { "entry_list_memory", entry_list_memory },
    { "layout_of_one_item", layout_of_one_item },
    { "layout_depth", layout_depth },
    { "layout_revision", layout_revision },
    { "layout_revision_with_new_first_item", layout_revision_with_new_first_item },
    { "entries_without_count", entries_without_count },
    { "insert_position_out_of_bounds", insert_position_out_of_bounds },
    { "parent_of_menu", parent_of_menu },
    { "label_of_separator", label_of_separator },
    { "label_from_old_label", label_from_old_label },
    { "insert_entry_out_of_memory", insert_entry_out_of_memory },
    { "create_tray_out_of_memory", create_tray_out_of_memory },
    { "create_tray_with_full_object_table", create_tray_with_full_object_table },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    REQUIRE(SDL_SetMemoryFunctions(test_malloc, test_calloc, test_realloc, test_free));

    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    panel = ConnectToTestBus();
    REQUIRE(panel != NULL);
    REQUIRE(dbus_bus_request_name(panel, WATCHER_NAME, 0, NULL) == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);

    return RunRegressionCases(argc, argv, cases);
}
