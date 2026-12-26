/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#include "SDL_system_preferences.h"

#ifdef SDL_USE_LIBDBUS

#include "../../events/SDL_events_c.h"

typedef enum SystemPrefValueKind
{
    PREF_VAL_UINT32,
    PREF_VAL_DOUBLE,
    PREF_VAL_ACCENT_RGB
} SystemPrefValueKind;

typedef struct SystemPrefData
{
    Uint32 contrast;
    Uint32 animations;
    Uint32 shapes;
    Uint32 hide_scrollbars;
    Uint32 cursor_size;
    Uint32 screen_reader;
    double text_scale;
    SDL_Color accent_color;
    bool has_accent_color;
} SystemPrefData;

static SystemPrefData system_pref_data;
static int system_pref_refcount = 0;

typedef struct SystemPrefProperty
{
    const char *destination;
    const char *path;
    const char *interface;
    const char *method;
    const char *ns;
    const char *key;

    const char *signal_interface;
    const char *signal_name;
    const char *signal_args[3];

    SDL_EventType event_type;
    SDL_SystemPreference event_pref;
    SystemPrefValueKind value_kind;
    void *setting;
} SystemPrefProperty;

static const SystemPrefProperty pref_props[] = {
    {
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "ReadOne",
        "org.freedesktop.appearance",
        "contrast",
        "org.freedesktop.portal.Settings",
        "SettingChanged",
        { "org.freedesktop.appearance", "contrast", NULL },
        SDL_EVENT_SYSTEM_PREFERENCE_CHANGED,
        SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST,
        PREF_VAL_UINT32,
        &system_pref_data.contrast,
    },
    {
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "ReadOne",
        "org.freedesktop.appearance",
        "accent-color",
        "org.freedesktop.portal.Settings",
        "SettingChanged",
        { "org.freedesktop.appearance", "accent-color", NULL },
        SDL_EVENT_SYSTEM_ACCENT_COLOR_CHANGED,
        (SDL_SystemPreference)0,
        PREF_VAL_ACCENT_RGB,
        &system_pref_data.accent_color,
    },
    {
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "ReadOne",
        "org.gnome.desktop.interface",
        "enable-animations",
        "org.freedesktop.portal.Settings",
        "SettingChanged",
        { "org.gnome.desktop.interface", "enable-animations", NULL },
        SDL_EVENT_SYSTEM_PREFERENCE_CHANGED,
        SDL_SYSTEM_PREFERENCE_REDUCED_MOTION,
        PREF_VAL_UINT32,
        &system_pref_data.animations,
    },
    {
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "ReadOne",
        "org.gnome.desktop.a11y.interface",
        "show-status-shapes",
        "org.freedesktop.portal.Settings",
        "SettingChanged",
        { "org.gnome.desktop.a11y.interface", "show-status-shapes", NULL },
        SDL_EVENT_SYSTEM_PREFERENCE_CHANGED,
        SDL_SYSTEM_PREFERENCE_COLORBLIND,
        PREF_VAL_UINT32,
        &system_pref_data.shapes,
    },
    {
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "ReadOne",
        "org.gnome.desktop.interface",
        "overlay-scrolling",
        "org.freedesktop.portal.Settings",
        "SettingChanged",
        { "org.gnome.desktop.interface", "overlay-scrolling", NULL },
        SDL_EVENT_SYSTEM_PREFERENCE_CHANGED,
        SDL_SYSTEM_PREFERENCE_PERSIST_SCROLLBARS,
        PREF_VAL_UINT32,
        &system_pref_data.hide_scrollbars,
    },
    {
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "ReadOne",
        "org.gnome.desktop.interface",
        "cursor-size",
        "org.freedesktop.portal.Settings",
        "SettingChanged",
        { "org.gnome.desktop.interface", "cursor-size", NULL },
        SDL_EVENT_SYSTEM_CURSOR_SCALE_CHANGED,
        (SDL_SystemPreference)0,
        PREF_VAL_UINT32,
        &system_pref_data.cursor_size,
    },
    {
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "ReadOne",
        "org.gnome.desktop.interface",
        "text-scaling-factor",
        "org.freedesktop.portal.Settings",
        "SettingChanged",
        { "org.gnome.desktop.interface", "text-scaling-factor", NULL },
        SDL_EVENT_SYSTEM_TEXT_SCALE_CHANGED,
        (SDL_SystemPreference)0,
        PREF_VAL_DOUBLE,
        &system_pref_data.text_scale,
    },
    {
        "org.a11y.Bus",
        "/org/a11y/bus",
        "org.freedesktop.DBus.Properties",
        "Get",
        "org.a11y.Status",
        "ScreenReaderEnabled",
        "org.freedesktop.DBus.Properties",
        "PropertiesChanged",
        { "org.a11y.Status", NULL, NULL },
        SDL_EVENT_SYSTEM_PREFERENCE_CHANGED,
        SDL_SYSTEM_PREFERENCE_SCREEN_READER,
        PREF_VAL_UINT32,
        &system_pref_data.screen_reader,
    },
};

static bool DBus_ExtractPref(SDL_DBusContext *dbus, DBusMessageIter *iter, SystemPrefValueKind expected_kind, void *setting)
{
    if (!dbus || !iter || !setting) {
        return false;
    }

    // Safely unwrap up to 2 nested DBUS_TYPE_VARIANT containers.
    DBusMessageIter unwrapped[2];
    DBusMessageIter *data_iter = iter;
    for (int depth = 0; depth < 2; ++depth) {
        if (dbus->message_iter_get_arg_type(data_iter) != DBUS_TYPE_VARIANT) {
            break;
        }
        dbus->message_iter_recurse(data_iter, &unwrapped[depth]);
        data_iter = &unwrapped[depth];
    }

    const int arg_type = dbus->message_iter_get_arg_type(data_iter);

    switch (expected_kind) {
    case PREF_VAL_UINT32:
        if (arg_type == DBUS_TYPE_UINT32) {
            dbus_uint32_t v = 0;
            dbus->message_iter_get_basic(data_iter, &v);
            *(Uint32 *)setting = (Uint32)v;
            return true;
        } else if (arg_type == DBUS_TYPE_INT32) {
            dbus_int32_t v = 0;
            dbus->message_iter_get_basic(data_iter, &v);
            *(Uint32 *)setting = (v > 0) ? (Uint32)v : 0u;
            return true;
        } else if (arg_type == DBUS_TYPE_BOOLEAN) {
            dbus_bool_t v = 0;
            dbus->message_iter_get_basic(data_iter, &v);
            *(Uint32 *)setting = v ? 1u : 0u;
            return true;
        }
        return false;

    case PREF_VAL_DOUBLE:
        if (arg_type == DBUS_TYPE_DOUBLE) {
            double v = 0.0;
            dbus->message_iter_get_basic(data_iter, &v);
            if (SDL_isnan(v) || SDL_isinf(v)) {
                return false;
            }
            *(double *)setting = v;
            return true;
        }
        return false;

    case PREF_VAL_ACCENT_RGB:
        if (arg_type == DBUS_TYPE_STRUCT) {
            DBusMessageIter struct_iter;
            double rgb[3] = { 0.0, 0.0, 0.0 };
            dbus->message_iter_recurse(data_iter, &struct_iter);
            for (int c = 0; c < 3; ++c) {
                if (dbus->message_iter_get_arg_type(&struct_iter) != DBUS_TYPE_DOUBLE) {
                    return false;
                }
                dbus->message_iter_get_basic(&struct_iter, &rgb[c]);
                if (SDL_isnan(rgb[c]) || SDL_isinf(rgb[c]) || rgb[c] < 0.0 || rgb[c] > 1.0) {
                    return false;
                }
                if (c < 2 && !dbus->message_iter_next(&struct_iter)) {
                    return false;
                }
            }
            SDL_Color *col = (SDL_Color *)setting;
            col->r = (Uint8)(rgb[0] * 255.0 + 0.5);
            col->g = (Uint8)(rgb[1] * 255.0 + 0.5);
            col->b = (Uint8)(rgb[2] * 255.0 + 0.5);
            col->a = SDL_ALPHA_OPAQUE;
            system_pref_data.has_accent_color = true;
            return true;
        }
        return false;
    }

    return false;
}

static DBusHandlerResult DBus_SystemPrefMessageFilter(DBusConnection *conn, DBusMessage *msg, void *data)
{
    SDL_DBusContext *dbus = (SDL_DBusContext *)data;
    (void)conn;

    if (!dbus || !msg) {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    for (size_t i = 0; i < SDL_arraysize(pref_props); ++i) {
        const SystemPrefProperty *prop = &pref_props[i];
        if (!dbus->message_is_signal(msg, prop->signal_interface, prop->signal_name)) {
            continue;
        }

        DBusMessageIter signal_iter;
        const char *ns = NULL;
        const char *key = NULL;

        if (!dbus->message_iter_init(msg, &signal_iter)) {
            continue;
        }
        if (dbus->message_iter_get_arg_type(&signal_iter) != DBUS_TYPE_STRING) {
            continue;
        }
        dbus->message_iter_get_basic(&signal_iter, &ns);
        if (!ns || SDL_strcmp(prop->ns, ns) != 0) {
            continue;
        }

        if (!dbus->message_iter_next(&signal_iter)) {
            continue;
        }

        const int second_type = dbus->message_iter_get_arg_type(&signal_iter);
        if (second_type == DBUS_TYPE_STRING) {
            dbus->message_iter_get_basic(&signal_iter, &key);
            if (!key || SDL_strcmp(prop->key, key) != 0) {
                continue;
            }
            if (!dbus->message_iter_next(&signal_iter)) {
                continue;
            }
            if (!DBus_ExtractPref(dbus, &signal_iter, prop->value_kind, prop->setting)) {
                return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
            }

            if (prop->event_type == SDL_EVENT_SYSTEM_PREFERENCE_CHANGED) {
                SDL_SendSystemPreferenceChangedEvent(prop->event_pref);
            } else {
                SDL_SendAppEvent(prop->event_type);
            }
            /* Return NOT_YET_HANDLED for broadcast signals so downstream D-Bus filters
             * (e.g. Wayland's cursor-size handler) still observe the same signal. */
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        } else if (second_type == DBUS_TYPE_ARRAY) {
            // org.freedesktop.DBus.Properties.PropertiesChanged (s a{sv} as)
            DBusMessageIter array_iter;
            dbus->message_iter_recurse(&signal_iter, &array_iter);

            while (dbus->message_iter_get_arg_type(&array_iter) == DBUS_TYPE_DICT_ENTRY) {
                DBusMessageIter dict_entry_iter;
                dbus->message_iter_recurse(&array_iter, &dict_entry_iter);

                if (dbus->message_iter_get_arg_type(&dict_entry_iter) == DBUS_TYPE_STRING) {
                    key = NULL;
                    dbus->message_iter_get_basic(&dict_entry_iter, &key);
                    if (key && SDL_strcmp(key, prop->key) == 0 &&
                        dbus->message_iter_next(&dict_entry_iter) &&
                        dbus->message_iter_get_arg_type(&dict_entry_iter) == DBUS_TYPE_VARIANT) {
                        if (!DBus_ExtractPref(dbus, &dict_entry_iter, prop->value_kind, prop->setting)) {
                            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
                        }
                        if (prop->event_type == SDL_EVENT_SYSTEM_PREFERENCE_CHANGED) {
                            SDL_SendSystemPreferenceChangedEvent(prop->event_pref);
                        } else {
                            SDL_SendAppEvent(prop->event_type);
                        }
                        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
                    }
                }
                if (!dbus->message_iter_next(&array_iter)) {
                    break;
                }
            }
        }
    }

    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static bool FormatSystemPrefMatchRule(const SystemPrefProperty *prop, char *buffer, size_t bufsize)
{
    int written = SDL_snprintf(buffer, bufsize, "type='signal',interface='%s',member='%s'",
                               prop->signal_interface, prop->signal_name);
    if (written < 0 || (size_t)written >= bufsize) {
        return false;
    }

    for (size_t j = 0; j < SDL_arraysize(prop->signal_args) && prop->signal_args[j]; ++j) {
        int added = SDL_snprintf(buffer + written, bufsize - (size_t)written,
                                 ",arg%u='%s'", (unsigned int)j, prop->signal_args[j]);
        if (added < 0 || (size_t)added >= bufsize - (size_t)written) {
            return false;
        }
        written += added;
    }
    return true;
}

static void ResetSystemPrefDefaults(void)
{
    SDL_zero(system_pref_data);
    system_pref_data.contrast = 0;
    system_pref_data.animations = 1;
    system_pref_data.shapes = 0;
    system_pref_data.hide_scrollbars = 1;
    system_pref_data.screen_reader = 0;
    system_pref_data.cursor_size = 24;
    system_pref_data.text_scale = 1.0;
    system_pref_data.has_accent_color = false;
}

bool Unix_SystemPref_Init(void)
{
    if (system_pref_refcount > 0) {
        ++system_pref_refcount;
        return true;
    }

    ResetSystemPrefDefaults();

    SDL_DBusContext *dbus = SDL_DBus_GetContext();
    if (!dbus || !dbus->session_conn || !dbus->connection_add_filter) {
        return false;
    }

    for (size_t i = 0; i < SDL_arraysize(pref_props); ++i) {
        const SystemPrefProperty *prop = &pref_props[i];
        if (dbus->message_new_method_call && dbus->message_append_args && dbus->connection_send_with_reply_and_block) {
            DBusMessage *msg = dbus->message_new_method_call(prop->destination, prop->path, prop->interface, prop->method);
            if (msg) {
                if (dbus->message_append_args(msg, DBUS_TYPE_STRING, &prop->ns, DBUS_TYPE_STRING, &prop->key, DBUS_TYPE_INVALID)) {
                    DBusMessage *reply = dbus->connection_send_with_reply_and_block(dbus->session_conn, msg, 300, NULL);
                    if (reply) {
                        DBusMessageIter reply_iter;
                        if (dbus->message_iter_init(reply, &reply_iter) &&
                            dbus->message_iter_get_arg_type(&reply_iter) == DBUS_TYPE_VARIANT) {
                            (void)DBus_ExtractPref(dbus, &reply_iter, prop->value_kind, prop->setting);
                        }
                        dbus->message_unref(reply);
                    }
                }
                dbus->message_unref(msg);
            }
        }

        if (dbus->bus_add_match) {
            char rule[512];
            if (FormatSystemPrefMatchRule(prop, rule, sizeof(rule))) {
                dbus->bus_add_match(dbus->session_conn, rule, NULL);
            }
        }
    }

    if (!dbus->connection_add_filter(dbus->session_conn, &DBus_SystemPrefMessageFilter, dbus, NULL)) {
        if (dbus->bus_remove_match) {
            for (size_t i = 0; i < SDL_arraysize(pref_props); ++i) {
                char rule[512];
                if (FormatSystemPrefMatchRule(&pref_props[i], rule, sizeof(rule))) {
                    dbus->bus_remove_match(dbus->session_conn, rule, NULL);
                }
            }
        }
        ResetSystemPrefDefaults();
        return false;
    }
    if (dbus->connection_flush) {
        dbus->connection_flush(dbus->session_conn);
    }

    system_pref_refcount = 1;
    return true;
}

void Unix_SystemPref_Quit(void)
{
    if (system_pref_refcount <= 0) {
        return;
    }
    --system_pref_refcount;
    if (system_pref_refcount > 0) {
        return;
    }

    SDL_DBusContext *dbus = SDL_DBus_GetContext();
    if (dbus && dbus->session_conn) {
        if (dbus->connection_remove_filter) {
            dbus->connection_remove_filter(dbus->session_conn, &DBus_SystemPrefMessageFilter, dbus);
        }
        if (dbus->bus_remove_match) {
            for (size_t i = 0; i < SDL_arraysize(pref_props); ++i) {
                char rule[512];
                if (FormatSystemPrefMatchRule(&pref_props[i], rule, sizeof(rule))) {
                    dbus->bus_remove_match(dbus->session_conn, rule, NULL);
                }
            }
        }
        if (dbus->connection_flush) {
            dbus->connection_flush(dbus->session_conn);
        }
    }

    ResetSystemPrefDefaults();
}

bool Unix_GetSystemPreference(SDL_SystemPreference preference)
{
    switch (preference) {
    case SDL_SYSTEM_PREFERENCE_REDUCED_MOTION:
        return (system_pref_data.animations == 0);
    case SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST:
        return (system_pref_data.contrast != 0);
    case SDL_SYSTEM_PREFERENCE_COLORBLIND:
        return (system_pref_data.shapes != 0);
    case SDL_SYSTEM_PREFERENCE_PERSIST_SCROLLBARS:
        return (system_pref_data.hide_scrollbars == 0);
    case SDL_SYSTEM_PREFERENCE_SCREEN_READER:
        return (system_pref_data.screen_reader != 0);
    case SDL_SYSTEM_PREFERENCE_REDUCED_TRANSPARENCY:
    default:
        return SDL_Unsupported();
    }
}

bool Unix_GetSystemAccentColor(SDL_Color *color)
{
    if (!color) {
        return SDL_InvalidParamError("color");
    }
    if (!system_pref_data.has_accent_color) {
        return SDL_Unsupported();
    }
    *color = system_pref_data.accent_color;
    return true;
}

float Unix_GetSystemTextScale(void)
{
    if (!SDL_isnan(system_pref_data.text_scale) && !SDL_isinf(system_pref_data.text_scale) && system_pref_data.text_scale > 0.0) {
        return (float)system_pref_data.text_scale;
    }
    return 1.0f;
}

float Unix_GetSystemCursorScale(void)
{
    if (system_pref_data.cursor_size > 0) {
        return (float)system_pref_data.cursor_size / 24.0f;
    }
    return 1.0f;
}

#endif // SDL_USE_LIBDBUS
