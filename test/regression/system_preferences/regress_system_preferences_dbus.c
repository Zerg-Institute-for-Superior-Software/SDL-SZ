/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "SDL_internal.h"
#include "regression.h"

#include <dbus/dbus.h>

/* White-box include of SDL_system_preferences.c to directly test DBus_ExtractPref
 * and DBus_SystemPrefMessageFilter against real libdbus messages. */
#define Unix_SystemPref_Init      Test_Unix_SystemPref_Init
#define Unix_SystemPref_Quit      Test_Unix_SystemPref_Quit
#define Unix_GetSystemPreference  Test_Unix_GetSystemPreference
#define Unix_GetSystemAccentColor Test_Unix_GetSystemAccentColor
#define Unix_GetSystemTextScale   Test_Unix_GetSystemTextScale
#define Unix_GetSystemCursorScale Test_Unix_GetSystemCursorScale
#include "core/linux/SDL_system_preferences.c"

static void InitRealDBusContext(SDL_DBusContext *ctx)
{
    SDL_zero(*ctx);
    ctx->message_is_signal = dbus_message_is_signal;
    ctx->message_iter_init = dbus_message_iter_init;
    ctx->message_iter_next = dbus_message_iter_next;
    ctx->message_iter_get_basic = dbus_message_iter_get_basic;
    ctx->message_iter_get_arg_type = dbus_message_iter_get_arg_type;
    ctx->message_iter_recurse = dbus_message_iter_recurse;
}

static DBusMessage *MakeSettingChangedVariant(const char *ns, const char *key, const char *sig, int basic_type, const void *val_ptr)
{
    DBusMessage *msg = dbus_message_new_signal("/org/freedesktop/portal/desktop",
                                               "org.freedesktop.portal.Settings",
                                               "SettingChanged");
    REQUIRE(msg != NULL);
    DBusMessageIter iter, var_iter;
    dbus_message_iter_init_append(msg, &iter);
    REQUIRE(dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &ns));
    REQUIRE(dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &key));
    REQUIRE(dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, sig, &var_iter));
    REQUIRE(dbus_message_iter_append_basic(&var_iter, basic_type, val_ptr));
    REQUIRE(dbus_message_iter_close_container(&iter, &var_iter));
    return msg;
}

static void case_type_confusion_and_malformed_signals(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    ResetSystemPrefDefaults();

    SDL_DBusContext dbus_ctx;
    InitRealDBusContext(&dbus_ctx);

    // Set canary values in adjacent struct fields to detect any OOB type-confusion write.
    system_pref_data.contrast = 0x11223344u;
    system_pref_data.animations = 0x55667788u;
    system_pref_data.text_scale = 1.25;

    // 1. Send DBUS_TYPE_DOUBLE into a Uint32 preference ('contrast'): MUST reject cleanly!
    {
        double evil = 9999.5;
        DBusMessage *msg = MakeSettingChangedVariant("org.freedesktop.appearance", "contrast", "d", DBUS_TYPE_DOUBLE, &evil);
        DBusHandlerResult r = DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx);
        CHECK_INT(r, DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK_INT(system_pref_data.contrast, 0x11223344u);
        CHECK_INT(system_pref_data.animations, 0x55667788u);
        dbus_message_unref(msg);
    }

    // 2. Send DBUS_TYPE_UINT32 into a double preference ('text-scaling-factor'): MUST reject cleanly!
    {
        dbus_uint32_t bad_u32 = 42u;
        DBusMessage *msg = MakeSettingChangedVariant("org.gnome.desktop.interface", "text-scaling-factor", "u", DBUS_TYPE_UINT32, &bad_u32);
        DBusHandlerResult r = DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx);
        CHECK_INT(r, DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK(system_pref_data.text_scale == 1.25);
        dbus_message_unref(msg);
    }

    // 3. Send NaN into 'text-scaling-factor': MUST reject cleanly!
    {
        double nan_val = SDL_sqrt(-1.0);
        DBusMessage *msg = MakeSettingChangedVariant("org.gnome.desktop.interface", "text-scaling-factor", "d", DBUS_TYPE_DOUBLE, &nan_val);
        DBusHandlerResult r = DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx);
        CHECK_INT(r, DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK(system_pref_data.text_scale == 1.25);
        dbus_message_unref(msg);
    }

    // 4. Malformed PropertiesChanged dict entry: non-string key (u -> v) MUST NOT abort libdbus!
    {
        DBusMessage *msg = dbus_message_new_signal("/org/a11y/bus",
                                                   "org.freedesktop.DBus.Properties",
                                                   "PropertiesChanged");
        REQUIRE(msg != NULL);
        const char *iface = "org.a11y.Status";
        dbus_uint32_t bad_key = 7u;
        dbus_bool_t bval = 1;
        DBusMessageIter iter, arr, entry, var;
        dbus_message_iter_init_append(msg, &iter);
        REQUIRE(dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &iface));
        REQUIRE(dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{uv}", &arr));
        REQUIRE(dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, NULL, &entry));
        REQUIRE(dbus_message_iter_append_basic(&entry, DBUS_TYPE_UINT32, &bad_key));
        REQUIRE(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &var));
        REQUIRE(dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &bval));
        REQUIRE(dbus_message_iter_close_container(&entry, &var));
        REQUIRE(dbus_message_iter_close_container(&arr, &entry));
        REQUIRE(dbus_message_iter_close_container(&iter, &arr));

        DBusHandlerResult r = DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx);
        CHECK_INT(r, DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK_INT(system_pref_data.screen_reader, 0);
        dbus_message_unref(msg);
    }

    // 5. Malformed PropertiesChanged dict entry: value is raw UINT32 instead of VARIANT ({su})!
    {
        DBusMessage *msg = dbus_message_new_signal("/org/a11y/bus",
                                                   "org.freedesktop.DBus.Properties",
                                                   "PropertiesChanged");
        REQUIRE(msg != NULL);
        const char *iface = "org.a11y.Status";
        const char *key = "ScreenReaderEnabled";
        dbus_uint32_t raw_u32 = 1u;
        DBusMessageIter iter, arr, entry;
        dbus_message_iter_init_append(msg, &iter);
        REQUIRE(dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &iface));
        REQUIRE(dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{su}", &arr));
        REQUIRE(dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, NULL, &entry));
        REQUIRE(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key));
        REQUIRE(dbus_message_iter_append_basic(&entry, DBUS_TYPE_UINT32, &raw_u32));
        REQUIRE(dbus_message_iter_close_container(&arr, &entry));
        REQUIRE(dbus_message_iter_close_container(&iter, &arr));

        DBusHandlerResult r = DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx);
        CHECK_INT(r, DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK_INT(system_pref_data.screen_reader, 0);
        dbus_message_unref(msg);
    }

    SDL_Quit();
}

static void case_valid_portal_and_a11y_signals(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    ResetSystemPrefDefaults();

    SDL_DBusContext dbus_ctx;
    InitRealDBusContext(&dbus_ctx);

    // 1. Valid contrast = 1 -> HIGH_CONTRAST = true + event emitted.
    {
        dbus_uint32_t c = 1u;
        DBusMessage *msg = MakeSettingChangedVariant("org.freedesktop.appearance", "contrast", "u", DBUS_TYPE_UINT32, &c);
        CHECK_INT(DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx), DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK(Test_Unix_GetSystemPreference(SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST));
        dbus_message_unref(msg);
    }

    // 2. Valid text-scaling-factor = 1.5 -> text scale == 1.5f.
    {
        double ts = 1.5;
        DBusMessage *msg = MakeSettingChangedVariant("org.gnome.desktop.interface", "text-scaling-factor", "d", DBUS_TYPE_DOUBLE, &ts);
        CHECK_INT(DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx), DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK(Test_Unix_GetSystemTextScale() == 1.5f);
        dbus_message_unref(msg);
    }

    // 3. Valid accent-color (ddd) = (0.2, 0.4, 0.8) -> (51, 102, 204, 255).
    {
        DBusMessage *msg = dbus_message_new_signal("/org/freedesktop/portal/desktop",
                                                   "org.freedesktop.portal.Settings",
                                                   "SettingChanged");
        REQUIRE(msg != NULL);
        const char *ns = "org.freedesktop.appearance";
        const char *key = "accent-color";
        double r = 0.2, g = 0.4, b = 0.8;
        DBusMessageIter iter, var, st;
        dbus_message_iter_init_append(msg, &iter);
        REQUIRE(dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &ns));
        REQUIRE(dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &key));
        REQUIRE(dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "(ddd)", &var));
        REQUIRE(dbus_message_iter_open_container(&var, DBUS_TYPE_STRUCT, NULL, &st));
        REQUIRE(dbus_message_iter_append_basic(&st, DBUS_TYPE_DOUBLE, &r));
        REQUIRE(dbus_message_iter_append_basic(&st, DBUS_TYPE_DOUBLE, &g));
        REQUIRE(dbus_message_iter_append_basic(&st, DBUS_TYPE_DOUBLE, &b));
        REQUIRE(dbus_message_iter_close_container(&var, &st));
        REQUIRE(dbus_message_iter_close_container(&iter, &var));

        CHECK_INT(DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx), DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        SDL_Color col = { 0, 0, 0, 0 };
        CHECK(Test_Unix_GetSystemAccentColor(&col));
        CHECK_INT(col.r, 51);
        CHECK_INT(col.g, 102);
        CHECK_INT(col.b, 204);
        CHECK_INT(col.a, 255);
        dbus_message_unref(msg);
    }

    // 4. Valid PropertiesChanged ScreenReaderEnabled = true.
    {
        DBusMessage *msg = dbus_message_new_signal("/org/a11y/bus",
                                                   "org.freedesktop.DBus.Properties",
                                                   "PropertiesChanged");
        REQUIRE(msg != NULL);
        const char *iface = "org.a11y.Status";
        const char *key = "ScreenReaderEnabled";
        dbus_bool_t enabled = 1;
        DBusMessageIter iter, arr, entry, var;
        dbus_message_iter_init_append(msg, &iter);
        REQUIRE(dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &iface));
        REQUIRE(dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &arr));
        REQUIRE(dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, NULL, &entry));
        REQUIRE(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key));
        REQUIRE(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &var));
        REQUIRE(dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &enabled));
        REQUIRE(dbus_message_iter_close_container(&entry, &var));
        REQUIRE(dbus_message_iter_close_container(&arr, &entry));
        REQUIRE(dbus_message_iter_close_container(&iter, &arr));

        CHECK_INT(DBus_SystemPrefMessageFilter(NULL, msg, &dbus_ctx), DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
        CHECK(Test_Unix_GetSystemPreference(SDL_SYSTEM_PREFERENCE_SCREEN_READER));
        dbus_message_unref(msg);
    }

    // Verify all 4 events landed in SDL's queue.
    int seen_pref = 0, seen_text = 0, seen_accent = 0;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_SYSTEM_PREFERENCE_CHANGED) {
            ++seen_pref;
        } else if (ev.type == SDL_EVENT_SYSTEM_TEXT_SCALE_CHANGED) {
            ++seen_text;
        } else if (ev.type == SDL_EVENT_SYSTEM_ACCENT_COLOR_CHANGED) {
            ++seen_accent;
        }
    }
    CHECK_INT(seen_pref, 2);
    CHECK_INT(seen_text, 1);
    CHECK_INT(seen_accent, 1);

    SDL_Quit();
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "type_confusion_and_malformed_signals", case_type_confusion_and_malformed_signals },
        { "valid_portal_and_a11y_signals", case_valid_portal_and_a11y_signals },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
