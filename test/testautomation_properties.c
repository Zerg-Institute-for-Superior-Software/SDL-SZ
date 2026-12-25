/**
 * Properties test suite
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"
#include "testautomation_memory.h"

/* Test case functions */

/**
 * Test basic functionality
 */
static void SDLCALL count_properties(void *userdata, SDL_PropertiesID props, const char *name)
{
    int *count = (int *)userdata;
    ++(*count);
}
static void SDLCALL count_foo_properties(void *userdata, SDL_PropertiesID props, const char *name)
{
    int *count = (int *)userdata;
    if (SDL_strcmp(name, "foo") == 0) {
        ++(*count);
    }
}
static int SDLCALL properties_testBasic(void *arg)
{
    SDL_PropertiesID props;
    char key[2], expected_value[2];
    SDL_PropertyType type;
    void *value;
    const char *value_string;
    Sint64 value_number;
    float value_float;
    bool value_bool;
    int i, result, count;

    props = SDL_CreateProperties();
    SDLTest_AssertPass("Call to SDL_CreateProperties()");
    SDLTest_AssertCheck(props != 0,
        "Verify props were created, got: %" SDL_PRIu32, props);

    for (i = 0; i < 10; ++i) {
        SDL_snprintf(key, SDL_arraysize(key), "%c", 'a' + i);
        SDL_snprintf(expected_value, SDL_arraysize(expected_value), "%c", 'a' + i);
        result = SDL_SetPointerProperty(props, key, expected_value);
        SDLTest_AssertPass("Call to SDL_SetPointerProperty()");
        SDLTest_AssertCheck(result == true,
            "Verify property value was set, got: %d", result);
        value = SDL_GetPointerProperty(props, key, NULL);
        SDLTest_AssertPass("Call to SDL_GetPointerProperty()");
        SDLTest_AssertCheck(value && SDL_strcmp((const char *)value, expected_value) == 0,
            "Verify property value was set, got %s, expected %s", value ? (const char *)value : "NULL", expected_value);
    }

    count = 0;
    SDL_EnumerateProperties(props, count_properties, &count);
    SDLTest_AssertCheck(count == 10,
            "Verify property count, expected 10, got: %d", count);

    for (i = 0; i < 10; ++i) {
        SDL_snprintf(key, SDL_arraysize(key), "%c", 'a' + i);
        result = SDL_SetPointerProperty(props, key, NULL);
        SDLTest_AssertPass("Call to SDL_SetPointerProperty(NULL)");
        SDLTest_AssertCheck(result == true,
            "Verify property value was set, got: %d", result);
        value = SDL_GetPointerProperty(props, key, NULL);
        SDLTest_AssertPass("Call to SDL_GetPointerProperty()");
        SDLTest_AssertCheck(value == NULL,
            "Verify property value was set, got %s, expected NULL", (const char *)value);
    }

    count = 0;
    SDL_EnumerateProperties(props, count_properties, &count);
    SDLTest_AssertCheck(count == 0,
            "Verify property count, expected 0, got: %d", count);

    /* Check default values */
    value = SDL_GetPointerProperty(props, "foo", (void *)0xabcd);
    SDLTest_AssertCheck(value == (void *)0xabcd,
            "Verify property, expected 0xabcd, got: %p", value);
    value_string = SDL_GetStringProperty(props, "foo", "abcd");
    SDLTest_AssertCheck(value_string && SDL_strcmp(value_string, "abcd") == 0,
            "Verify string property, expected abcd, got: %s", value_string);
    value_number = SDL_GetNumberProperty(props, "foo", 1234);
    SDLTest_AssertCheck(value_number == 1234,
            "Verify number property, expected 1234, got: %" SDL_PRIs64, value_number);
    value_float = SDL_GetFloatProperty(props, "foo", 1234.0f);
    SDLTest_AssertCheck(value_float == 1234.0f,
            "Verify float property, expected 1234, got: %f", value_float);
    value_bool = SDL_GetBooleanProperty(props, "foo", true);
    SDLTest_AssertCheck(value_bool == true,
            "Verify boolean property, expected true, got: %s", value_bool ? "true" : "false");

    /* Check data value */
    SDLTest_AssertPass("Call to SDL_SetPointerProperty(\"foo\", 0x01)");
    SDL_SetPointerProperty(props, "foo", (void *)0x01);
    type = SDL_GetPropertyType(props, "foo");
    SDLTest_AssertCheck(type == SDL_PROPERTY_TYPE_POINTER,
            "Verify property type, expected %d, got: %d", SDL_PROPERTY_TYPE_POINTER, (int)type);
    value = SDL_GetPointerProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value == (void *)0x01,
            "Verify property, expected 0x01, got: %p", value);
    value_string = SDL_GetStringProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value_string == NULL,
            "Verify string property, expected NULL, got: %s", value_string);
    value_number = SDL_GetNumberProperty(props, "foo", 0);
    SDLTest_AssertCheck(value_number == 0,
            "Verify number property, expected 0, got: %" SDL_PRIs64, value_number);
    value_float = SDL_GetFloatProperty(props, "foo", 0.0f);
    SDLTest_AssertCheck(value_float == 0.0f,
            "Verify float property, expected 0, got: %f", value_float);
    value_bool = SDL_GetBooleanProperty(props, "foo", false);
    SDLTest_AssertCheck(value_bool == false,
            "Verify boolean property, expected false, got: %s", value_bool ? "true" : "false");

    /* Check string value */
    SDLTest_AssertPass("Call to SDL_SetStringProperty(\"foo\", \"bar\")");
    SDL_SetStringProperty(props, "foo", "bar");
    type = SDL_GetPropertyType(props, "foo");
    SDLTest_AssertCheck(type == SDL_PROPERTY_TYPE_STRING,
            "Verify property type, expected %d, got: %d", SDL_PROPERTY_TYPE_STRING, (int)type);
    value = SDL_GetPointerProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value == NULL,
            "Verify property, expected NULL, got: %p", value);
    value_string = SDL_GetStringProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value_string != NULL && SDL_strcmp(value_string, "bar") == 0,
            "Verify string property, expected bar, got: %s", value_string);
    value_number = SDL_GetNumberProperty(props, "foo", 0);
    SDLTest_AssertCheck(value_number == 0,
            "Verify number property, expected 0, got: %" SDL_PRIs64, value_number);
    value_float = SDL_GetFloatProperty(props, "foo", 0.0f);
    SDLTest_AssertCheck(value_float == 0.0f,
            "Verify float property, expected 0, got: %f", value_float);
    value_bool = SDL_GetBooleanProperty(props, "foo", false);
    SDLTest_AssertCheck(value_bool == true,
            "Verify boolean property, expected true, got: %s", value_bool ? "true" : "false");

    /* Check number value */
    SDLTest_AssertPass("Call to SDL_SetNumberProperty(\"foo\", 1)");
    SDL_SetNumberProperty(props, "foo", 1);
    type = SDL_GetPropertyType(props, "foo");
    SDLTest_AssertCheck(type == SDL_PROPERTY_TYPE_NUMBER,
            "Verify property type, expected %d, got: %d", SDL_PROPERTY_TYPE_NUMBER, (int)type);
    value = SDL_GetPointerProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value == NULL,
            "Verify property, expected NULL, got: %p", value);
    value_string = SDL_GetStringProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value_string && SDL_strcmp(value_string, "1") == 0,
            "Verify string property, expected 1, got: %s", value_string);
    value_number = SDL_GetNumberProperty(props, "foo", 0);
    SDLTest_AssertCheck(value_number == 1,
            "Verify number property, expected 1, got: %" SDL_PRIs64, value_number);
    value_float = SDL_GetFloatProperty(props, "foo", 0.0f);
    SDLTest_AssertCheck(value_float == 1.0f,
            "Verify float property, expected 1, got: %f", value_float);
    value_bool = SDL_GetBooleanProperty(props, "foo", false);
    SDLTest_AssertCheck(value_bool == true,
            "Verify boolean property, expected true, got: %s", value_bool ? "true" : "false");

    /* Check float value */
    SDLTest_AssertPass("Call to SDL_SetFloatProperty(\"foo\", 1)");
    SDL_SetFloatProperty(props, "foo", 1.75f);
    type = SDL_GetPropertyType(props, "foo");
    SDLTest_AssertCheck(type == SDL_PROPERTY_TYPE_FLOAT,
            "Verify property type, expected %d, got: %d", SDL_PROPERTY_TYPE_FLOAT, (int)type);
    value = SDL_GetPointerProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value == NULL,
            "Verify property, expected NULL, got: %p", value);
    value_string = SDL_GetStringProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value_string && SDL_strcmp(value_string, "1.750000") == 0,
            "Verify string property, expected 1.750000, got: %s", value_string);
    value_number = SDL_GetNumberProperty(props, "foo", 0);
    SDLTest_AssertCheck(value_number == 2,
            "Verify number property, expected 2, got: %" SDL_PRIs64, value_number);
    value_float = SDL_GetFloatProperty(props, "foo", 0.0f);
    SDLTest_AssertCheck(value_float == 1.75f,
            "Verify float property, expected 1.75, got: %f", value_float);
    value_bool = SDL_GetBooleanProperty(props, "foo", false);
    SDLTest_AssertCheck(value_bool == true,
            "Verify boolean property, expected true, got: %s", value_bool ? "true" : "false");

    /* Check boolean value */
    SDLTest_AssertPass("Call to SDL_SetBooleanProperty(\"foo\", true)");
    SDL_SetBooleanProperty(props, "foo", 3); /* Note we're testing non-true/false value here */
    type = SDL_GetPropertyType(props, "foo");
    SDLTest_AssertCheck(type == SDL_PROPERTY_TYPE_BOOLEAN,
            "Verify property type, expected %d, got: %d", SDL_PROPERTY_TYPE_BOOLEAN, (int)type);
    value = SDL_GetPointerProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value == NULL,
            "Verify property, expected NULL, got: %p", value);
    value_string = SDL_GetStringProperty(props, "foo", NULL);
    SDLTest_AssertCheck(value_string && SDL_strcmp(value_string, "true") == 0,
            "Verify string property, expected true, got: %s", value_string);
    value_number = SDL_GetNumberProperty(props, "foo", 0);
    SDLTest_AssertCheck(value_number == 1,
            "Verify number property, expected 1, got: %" SDL_PRIs64, value_number);
    value_float = SDL_GetFloatProperty(props, "foo", 0.0f);
    SDLTest_AssertCheck(value_float == 1.0f,
            "Verify float property, expected 1, got: %f", value_float);
    value_bool = SDL_GetBooleanProperty(props, "foo", false);
    SDLTest_AssertCheck(value_bool == true,
            "Verify boolean property, expected true, got: %s", value_bool ? "true" : "false");

    /* Make sure we have exactly one property named foo */
    count = 0;
    SDL_EnumerateProperties(props, count_foo_properties, &count);
    SDLTest_AssertCheck(count == 1,
            "Verify foo property count, expected 1, got: %d", count);

    SDL_DestroyProperties(props);

    return TEST_COMPLETED;
}

/**
 * Test copy functionality
 */
static void SDLCALL copy_cleanup(void *userdata, void *value)
{
}
static int SDLCALL properties_testCopy(void *arg)
{
    SDL_PropertiesID a, b;
    int num;
    const char *string;
    void *data;
    int result;

    a = SDL_CreateProperties();
    SDL_SetNumberProperty(a, "num", 1);
    SDL_SetStringProperty(a, "string", "foo");
    SDL_SetPointerProperty(a, "data", &a);
    SDL_SetPointerPropertyWithCleanup(a, "cleanup", &a, copy_cleanup, &a);

    b = SDL_CreateProperties();
    SDL_SetNumberProperty(b, "num", 2);

    SDLTest_AssertPass("Call to SDL_CopyProperties(a, 0)");
    result = SDL_CopyProperties(a, 0);
    SDLTest_AssertCheck(result == false,
                        "SDL_CopyProperties() result, got %d, expected false", result);

    SDLTest_AssertPass("Call to SDL_CopyProperties(0, b)");
    result = SDL_CopyProperties(0, b);
    SDLTest_AssertCheck(result == false,
                        "SDL_CopyProperties() result, got %d, expected false", result);

    SDLTest_AssertPass("Call to SDL_CopyProperties(a, b)");
    result = SDL_CopyProperties(a, b);
    SDLTest_AssertCheck(result == true,
        "SDL_CopyProperties() result, got %d, expected true", result);

    SDL_DestroyProperties(a);

    num = (int)SDL_GetNumberProperty(b, "num", 0);
    SDLTest_AssertCheck(num == 1,
        "Checking number property, got %d, expected 1", num);

    string = SDL_GetStringProperty(b, "string", NULL);
    SDLTest_AssertCheck(string && SDL_strcmp(string, "foo") == 0,
        "Checking string property, got \"%s\", expected \"foo\"", string);

    data = SDL_GetPointerProperty(b, "data", NULL);
    SDLTest_AssertCheck(data == &a,
        "Checking data property, got %p, expected %p", data, &a);

    data = SDL_GetPointerProperty(b, "cleanup", NULL);
    SDLTest_AssertCheck(data == NULL,
        "Checking cleanup property, got %p, expected NULL", data);

    SDL_DestroyProperties(b);

    return TEST_COMPLETED;
}

/**
 * Test that a copied property doesn't share the string that SDL_GetStringProperty() caches
 */
static int SDLCALL properties_testCopyCachedString(void *arg)
{
    SDL_PropertiesID a, b;
    const char *string_a, *string_b;

    a = SDL_CreateProperties();
    b = SDL_CreateProperties();
    SDL_SetNumberProperty(a, "number", 5);
    SDL_SetFloatProperty(a, "float", 1.5f);
    SDL_GetStringProperty(a, "number", NULL);
    SDL_GetStringProperty(a, "float", NULL);

    SDL_CopyProperties(a, b);
    SDLTest_AssertPass("Call to SDL_CopyProperties(a, b)");

    string_a = SDL_GetStringProperty(a, "number", NULL);
    string_b = SDL_GetStringProperty(b, "number", NULL);
    SDLTest_AssertCheck(string_b && SDL_strcmp(string_b, "5") == 0,
        "Checking copied number as a string, got \"%s\", expected \"5\"", string_b);
    SDLTest_AssertCheck(string_a != string_b, "Checking that the number strings are separate");
    if (string_a == string_b) {
        /* Destroying both groups would free the string twice */
        return TEST_ABORTED;
    }

    string_a = SDL_GetStringProperty(a, "float", NULL);
    string_b = SDL_GetStringProperty(b, "float", NULL);
    SDLTest_AssertCheck(string_a != string_b, "Checking that the float strings are separate");

    SDL_DestroyProperties(a);
    SDLTest_AssertPass("Call to SDL_DestroyProperties(a)");
    string_b = SDL_GetStringProperty(b, "float", NULL);
    SDLTest_AssertCheck(string_b && SDL_strcmp(string_b, "1.500000") == 0,
        "Checking copied float as a string, got \"%s\", expected \"1.500000\"", string_b);
    SDL_DestroyProperties(b);

    return TEST_COMPLETED;
}

/**
 * Test cleanup functionality
 */
static void SDLCALL cleanup(void *userdata, void *value)
{
    int *count = (int *)userdata;
    ++(*count);
}
static int SDLCALL properties_testCleanup(void *arg)
{
    SDL_PropertiesID props;
    char key[2], expected_value[2];
    int i, count;

    props = SDL_CreateProperties();

    SDLTest_AssertPass("Call to SDL_SetPointerProperty(cleanup)");
    count = 0;
    SDL_SetPointerPropertyWithCleanup(props, "a", "0", cleanup, &count);
    SDL_ClearProperty(props, "a");
    SDLTest_AssertCheck(count == 1,
        "Verify cleanup for deleting property, got %d, expected 1", count);

    SDLTest_AssertPass("Call to SDL_DestroyProperties()");
    count = 0;
    for (i = 0; i < 10; ++i) {
        SDL_snprintf(key, SDL_arraysize(key), "%c", 'a' + i);
        SDL_snprintf(expected_value, SDL_arraysize(expected_value), "%c", 'a' + i);
        SDL_SetPointerPropertyWithCleanup(props, key, expected_value, cleanup, &count);
    }
    SDL_DestroyProperties(props);
    SDLTest_AssertCheck(count == 10,
        "Verify cleanup for destroying properties, got %d, expected 10", count);

    return TEST_COMPLETED;
}

/**
 * Test cleanup callbacks that change the group that their property is in
 */
#define MAX_CLEANUP_NUMBERS 16

struct cleanup_group
{
    SDL_PropertiesID props;
    int cleanup_calls;
    int released_calls;
    int seen[MAX_CLEANUP_NUMBERS];
    int seen_other;
};
static void SDLCALL cleanup_released(void *userdata, void *value)
{
    struct cleanup_group *group = (struct cleanup_group *)userdata;
    ++group->released_calls;
}
static void SDLCALL cleanup_and_set_property(void *userdata, void *value)
{
    struct cleanup_group *group = (struct cleanup_group *)userdata;
    ++group->cleanup_calls;
    SDL_SetPointerPropertyWithCleanup(group->props, "released", value, cleanup_released, group);
}
static void SDLCALL cleanup_and_clear_property(void *userdata, void *value)
{
    struct cleanup_group *group = (struct cleanup_group *)userdata;
    if (++group->cleanup_calls == 1) {
        SDL_ClearProperty(group->props, "object");
    }
}
static void create_cleanup_group(struct cleanup_group *group, int numbers, SDL_CleanupPropertyCallback callback)
{
    char name[16];
    int i;

    SDL_zerop(group);
    group->props = SDL_CreateProperties();
    SDL_SetPointerPropertyWithCleanup(group->props, "object", group, callback, group);
    for (i = 0; i < numbers; ++i) {
        SDL_snprintf(name, sizeof(name), "number%d", i);
        SDL_SetNumberProperty(group->props, name, i);
    }
}
static void SDLCALL enumerate_cleanup_group(void *userdata, SDL_PropertiesID props, const char *name)
{
    struct cleanup_group *group = (struct cleanup_group *)userdata;
    if (SDL_strncmp(name, "number", 6) == 0) {
        const int i = SDL_atoi(name + 6);
        if (i >= 0 && i < MAX_CLEANUP_NUMBERS && SDL_GetNumberProperty(props, name, -1) == i) {
            ++group->seen[i];
            return;
        }
    }
    ++group->seen_other;
}
/* Checks that the group has all of its numbers and some other properties, and nothing else */
static bool check_cleanup_group(struct cleanup_group *group, int numbers, int others)
{
    bool result = (SDL_GetNumProperties(group->props) == numbers + others);
    int i;

    SDL_zeroa(group->seen);
    group->seen_other = 0;
    SDL_EnumerateProperties(group->props, enumerate_cleanup_group, group);
    for (i = 0; i < MAX_CLEANUP_NUMBERS; ++i) {
        if (group->seen[i] != ((i < numbers) ? 1 : 0)) {
            result = false;
        }
    }
    return result && (group->seen_other == others);
}
static int SDLCALL properties_testCleanupSetsProperty(void *arg)
{
    struct cleanup_group group;
    SDL_PropertiesID src;
    void *value;
    int i;

    /* The number of properties decides whether the new one makes the hash table grow */
    for (i = 0; i <= MAX_CLEANUP_NUMBERS; ++i) {
        create_cleanup_group(&group, i, cleanup_and_set_property);
        SDL_ClearProperty(group.props, "object");
        SDLTest_AssertPass("Call to SDL_ClearProperty() with %d other properties", i);
        SDLTest_AssertCheck(group.cleanup_calls == 1,
            "Verify cleanup calls, got %d, expected 1", group.cleanup_calls);
        SDLTest_AssertCheck(!SDL_HasProperty(group.props, "object"),
            "Verify that the property was removed");
        value = SDL_GetPointerProperty(group.props, "released", NULL);
        SDLTest_AssertCheck(value == &group,
            "Verify property set by the cleanup callback, got %p, expected %p", value, (void *)&group);
        SDLTest_AssertCheck(check_cleanup_group(&group, i, 1),
            "Verify that no other property changed");
        SDL_DestroyProperties(group.props);
        SDLTest_AssertCheck(group.released_calls == 1,
            "Verify cleanup calls for the new property, got %d, expected 1", group.released_calls);
    }

    src = SDL_CreateProperties();
    SDL_SetNumberProperty(src, "object", 42);
    for (i = 0; i <= MAX_CLEANUP_NUMBERS; ++i) {
        int number;

        create_cleanup_group(&group, i, cleanup_and_set_property);
        SDL_CopyProperties(src, group.props);
        SDLTest_AssertPass("Call to SDL_CopyProperties() with %d other properties", i);
        SDLTest_AssertCheck(group.cleanup_calls == 1,
            "Verify cleanup calls, got %d, expected 1", group.cleanup_calls);
        number = (int)SDL_GetNumberProperty(group.props, "object", 0);
        SDLTest_AssertCheck(number == 42,
            "Verify copied property, got %d, expected 42", number);
        value = SDL_GetPointerProperty(group.props, "released", NULL);
        SDLTest_AssertCheck(value == &group,
            "Verify property set by the cleanup callback, got %p, expected %p", value, (void *)&group);
        SDLTest_AssertCheck(check_cleanup_group(&group, i, 2),
            "Verify that no other property changed");
        SDL_DestroyProperties(group.props);
    }
    SDL_DestroyProperties(src);

    return TEST_COMPLETED;
}
static int SDLCALL properties_testCleanupDuringDestroy(void *arg)
{
    struct cleanup_group group;
    int i;

    for (i = 0; i <= MAX_CLEANUP_NUMBERS; ++i) {
        create_cleanup_group(&group, i, cleanup_and_set_property);
        SDL_DestroyProperties(group.props);
        SDLTest_AssertPass("Call to SDL_DestroyProperties() with %d other properties", i);
        SDLTest_AssertCheck(group.cleanup_calls == 1,
            "Verify cleanup calls, got %d, expected 1", group.cleanup_calls);
        /* The cleanup function is also called if setting the property fails */
        SDLTest_AssertCheck(group.released_calls == 1,
            "Verify cleanup calls for the property set by the callback, got %d, expected 1", group.released_calls);
    }

    return TEST_COMPLETED;
}
static int SDLCALL properties_testCleanupWhileReplacing(void *arg)
{
    static const char * const types[] = { "pointer", "string", "number", "float", "boolean" };
    struct cleanup_group group;
    int i;

    for (i = 0; i < SDL_arraysize(types); ++i) {
        bool result = false;

        create_cleanup_group(&group, 2, cleanup_and_clear_property);
        switch (i) {
        case 0:
            result = SDL_SetPointerProperty(group.props, "object", &group);
            break;
        case 1:
            result = SDL_SetStringProperty(group.props, "object", "value");
            break;
        case 2:
            result = SDL_SetNumberProperty(group.props, "object", 1);
            break;
        case 3:
            result = SDL_SetFloatProperty(group.props, "object", 1.0f);
            break;
        case 4:
            result = SDL_SetBooleanProperty(group.props, "object", true);
            break;
        }
        SDLTest_AssertPass("Call to replace a property that has a cleanup callback with a %s", types[i]);
        SDLTest_AssertCheck(result, "Verify result, got %d, expected 1", result);
        SDLTest_AssertCheck(group.cleanup_calls == 1,
            "Verify cleanup calls, got %d, expected 1", group.cleanup_calls);
        SDLTest_AssertCheck(check_cleanup_group(&group, 2, SDL_HasProperty(group.props, "object") ? 1 : 0),
            "Verify that no other property changed");
        SDL_DestroyProperties(group.props);
        SDLTest_AssertCheck(group.cleanup_calls == 1,
            "Verify cleanup calls after destroying the group, got %d, expected 1", group.cleanup_calls);
    }

    return TEST_COMPLETED;
}

/**
 * Test locking functionality
 */
struct properties_thread_data
{
    bool done;
    SDL_PropertiesID props;
};
static int SDLCALL properties_thread(void *arg)
{
    struct properties_thread_data *data = (struct properties_thread_data *)arg;

    while (!data->done) {
        SDL_LockProperties(data->props);
        SDL_SetPointerProperty(data->props, "a", "thread_loop");
        SDL_UnlockProperties(data->props);
    }
    SDL_LockProperties(data->props);
    SDL_SetPointerProperty(data->props, "a", "thread_done");
    SDL_UnlockProperties(data->props);
    return 0;
}
static int SDLCALL properties_testLocking(void *arg)
{
    struct properties_thread_data data;
    SDL_Thread *thread;
    void *value;

    SDLTest_AssertPass("Testing property locking");
    data.done = false;
    data.props = SDL_CreateProperties();
    SDLTest_AssertPass("Setting property to 'init'");
    SDL_SetPointerProperty(data.props, "a", "init");
    thread = SDL_CreateThread(properties_thread, "properties_thread", &data);
    if (thread) {
        SDLTest_AssertPass("Waiting for property to change to 'thread_loop'");
        for ( ; ; )
        {
            SDL_Delay(10);
            SDL_LockProperties(data.props);
            value = SDL_GetPointerProperty(data.props, "a", NULL);
            SDL_UnlockProperties(data.props);

            if (!value || SDL_strcmp((const char *)value, "thread_loop") == 0) {
                break;
            }
        }
        SDLTest_AssertCheck(value && SDL_strcmp((const char *)value, "thread_loop") == 0,
            "After thread loop, property is %s, expected 'thread_loop'", value ? (const char *)value : "NULL");

        SDLTest_AssertPass("Setting property to 'main'");
        SDL_LockProperties(data.props);
        SDL_SetPointerProperty(data.props, "a", "main");
        SDL_Delay(100);
        value = SDL_GetPointerProperty(data.props, "a", NULL);
        SDLTest_AssertCheck(value && SDL_strcmp((const char *)value, "main") == 0,
            "After 100ms sleep, property is %s, expected 'main'", value ? (const char *)value : "NULL");
        SDL_UnlockProperties(data.props);

        data.done = true;
        SDL_WaitThread(thread, NULL);

        value = SDL_GetPointerProperty(data.props, "a", NULL);
        SDLTest_AssertCheck(value && SDL_strcmp((const char *)value, "thread_done") == 0,
            "After thread complete, property is %s, expected 'thread_done'", value ? (const char *)value : "NULL");
    }
    SDL_DestroyProperties(data.props);

    return TEST_COMPLETED;
}

/**
 * Test changing properties while they are enumerated
 */
#define MAX_ENUMERATED 32

struct enumerated_properties
{
    bool clear;
    int seen[MAX_ENUMERATED];
    int seen_other;
};
static void SDLCALL enumerate_and_change(void *userdata, SDL_PropertiesID props, const char *name)
{
    struct enumerated_properties *data = (struct enumerated_properties *)userdata;
    char *end = NULL;
    const long i = SDL_strtol(name, &end, 10);

    if (end == name || *end || i < 0 || i >= MAX_ENUMERATED) {
        ++data->seen_other;
        return;
    }
    ++data->seen[i];
    if (data->clear) {
        SDL_ClearProperty(props, name);
    } else {
        char new_name[32];
        SDL_snprintf(new_name, sizeof(new_name), "seen %s", name);
        SDL_SetBooleanProperty(props, new_name, true);
    }
}
static int SDLCALL properties_testEnumerateAndChange(void *arg)
{
    int i, clear, count;

    for (clear = 0; clear <= 1; ++clear) {
        for (count = 1; count <= MAX_ENUMERATED; ++count) {
            struct enumerated_properties data;
            SDL_PropertiesID props = SDL_CreateProperties();
            char name[32];
            int wrong = 0, num, expected;
            bool result;

            for (i = 0; i < count; ++i) {
                SDL_snprintf(name, sizeof(name), "%d", i);
                SDL_SetNumberProperty(props, name, i);
            }
            SDL_zero(data);
            data.clear = (clear != 0);
            result = SDL_EnumerateProperties(props, enumerate_and_change, &data);
            SDLTest_AssertPass("Call to SDL_EnumerateProperties() with %d properties, %s", count, clear ? "each one is cleared" : "each one adds another one");
            SDLTest_AssertCheck(result, "Verify result, got %d, expected 1", result);

            for (i = 0; i < count; ++i) {
                if (data.seen[i] != 1) {
                    ++wrong;
                }
            }
            SDLTest_AssertCheck(wrong == 0,
                "Verify that the callback was called once for each property, got %d wrong ones", wrong);

            num = SDL_GetNumProperties(props);
            expected = clear ? 0 : 2 * count;
            SDLTest_AssertCheck(num == expected,
                "Verify property count, got %d, expected %d", num, expected);
            if (!clear) {
                wrong = 0;
                for (i = 0; i < count; ++i) {
                    SDL_snprintf(name, sizeof(name), "seen %d", i);
                    if (!SDL_GetBooleanProperty(props, name, false)) {
                        ++wrong;
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "Verify added properties, %d are missing", wrong);
            }
            SDL_DestroyProperties(props);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Test that SDL_GetStringProperty() follows the changes of a number or float property
 */
static void check_string_property(SDL_PropertiesID props, const char *name, const char *expected)
{
    const char *string = SDL_GetStringProperty(props, name, NULL);
    SDLTest_AssertCheck(string && SDL_strcmp(string, expected) == 0,
        "Checking %s property as a string, got \"%s\", expected \"%s\"", name, string, expected);
}
static int SDLCALL properties_testChangedNumberAsString(void *arg)
{
    SDL_PropertiesID props = SDL_CreateProperties();

    SDL_SetNumberProperty(props, "number", 1);
    check_string_property(props, "number", "1");
    SDL_SetNumberProperty(props, "number", -20);
    SDLTest_AssertPass("Call to SDL_SetNumberProperty() with another value");
    check_string_property(props, "number", "-20");
    SDL_SetNumberProperty(props, "number", -20);
    SDLTest_AssertPass("Call to SDL_SetNumberProperty() with the same value");
    check_string_property(props, "number", "-20");

    SDL_SetFloatProperty(props, "float", 1.75f);
    check_string_property(props, "float", "1.750000");
    SDL_SetFloatProperty(props, "float", 2.5f);
    SDLTest_AssertPass("Call to SDL_SetFloatProperty() with another value");
    check_string_property(props, "float", "2.500000");
    SDL_SetFloatProperty(props, "float", 2.5f);
    SDLTest_AssertPass("Call to SDL_SetFloatProperty() with the same value");
    check_string_property(props, "float", "2.500000");

    SDL_SetBooleanProperty(props, "boolean", true);
    check_string_property(props, "boolean", "true");
    SDL_SetBooleanProperty(props, "boolean", false);
    SDLTest_AssertPass("Call to SDL_SetBooleanProperty() with another value");
    check_string_property(props, "boolean", "false");

    SDL_DestroyProperties(props);

    return TEST_COMPLETED;
}

/**
 * Test that the cleanup callback is called once if there is not enough memory to set the property
 */
static int SDLCALL properties_testCleanupOutOfMemory(void *arg)
{
    int numbers, i, j, count;
    bool failed;

    /* The hash table has to grow for the fourth property */
    for (numbers = 0; numbers <= 3; numbers += 3) {
        i = 0;
        do {
            SDL_PropertiesID props = SDL_CreateProperties();
            char name[16];
            void *value;
            bool result;

            for (j = 0; j < numbers; ++j) {
                SDL_snprintf(name, sizeof(name), "number%d", j);
                SDL_SetNumberProperty(props, name, j);
            }

            count = 0;
            FailAllocation(i);
            result = SDL_SetPointerPropertyWithCleanup(props, "object", &count, cleanup, &count);
            failed = RestoreAllocations();
            SDLTest_AssertPass("Call to SDL_SetPointerPropertyWithCleanup() with %d other properties, allocation %d %s",
                numbers, i, failed ? "fails" : "is not reached");
            SDLTest_AssertCheck(result == !failed,
                "Verify result, got %d, expected %d", result, !failed);
            SDLTest_AssertCheck(count == (result ? 0 : 1),
                "Verify cleanup calls, got %d, expected %d", count, result ? 0 : 1);
            value = SDL_GetPointerProperty(props, "object", NULL);
            SDLTest_AssertCheck(value == (result ? &count : NULL),
                "Verify property, got %p, expected %p", value, result ? (void *)&count : NULL);

            SDL_DestroyProperties(props);
            SDLTest_AssertCheck(count == 1,
                "Verify cleanup calls after destroying the group, got %d, expected 1", count);
            ++i;
        } while (failed);
        SDLTest_AssertCheck(i > 1, "Verify that an allocation failed");
    }

    return TEST_COMPLETED;
}

/**
 * Test copying two groups to each other on two threads
 */
struct properties_copy_data
{
    SDL_PropertiesID src;
    SDL_PropertiesID dst;
    SDL_Semaphore *started;
    SDL_Semaphore *finished;
};
static int SDLCALL properties_copy_thread(void *arg)
{
    const struct properties_copy_data *data = (const struct properties_copy_data *)arg;

    SDL_SignalSemaphore(data->started);
    SDL_CopyProperties(data->src, data->dst);
    SDL_SignalSemaphore(data->finished);
    return 0;
}
static int SDLCALL properties_testCopyBothWays(void *arg)
{
    /* The threads still use this if they are stuck */
    static struct properties_copy_data data[2];
    SDL_PropertiesID props[2];
    SDL_Semaphore *started, *finished;
    SDL_Thread *threads[2];
    int round, i;

    props[0] = SDL_CreateProperties();
    props[1] = SDL_CreateProperties();
    SDL_SetNumberProperty(props[0], "first", 1);
    SDL_SetNumberProperty(props[1], "second", 2);
    started = SDL_CreateSemaphore(0);
    finished = SDL_CreateSemaphore(0);

    for (round = 0; round < 6; ++round) {
        const SDL_PropertiesID a = props[round & 1];
        const SDL_PropertiesID b = props[(round & 1) ^ 1];

        data[0].src = b;
        data[0].dst = a;
        data[1].src = a;
        data[1].dst = b;

        /* Let the copy from b and then the copy to b wait for the same lock, so that the first one continues
           while the second one might already hold the lock for a */
        SDL_LockProperties(b);
        for (i = 0; i < 2; ++i) {
            data[i].started = started;
            data[i].finished = finished;
            threads[i] = SDL_CreateThread(properties_copy_thread, "properties_copy", &data[i]);
            if (threads[i]) {
                SDL_WaitSemaphore(started);
                SDL_Delay(20);
            }
        }
        SDL_UnlockProperties(b);

        for (i = 0; i < 2; ++i) {
            if (threads[i] && !SDL_WaitSemaphoreTimeout(finished, 10000)) {
                SDLTest_AssertCheck(false, "Verify that both calls to SDL_CopyProperties() return");
                return TEST_ABORTED;
            }
        }
        SDL_WaitThread(threads[0], NULL);
        SDL_WaitThread(threads[1], NULL);
        if (!threads[0] || !threads[1]) {
            break;
        }
    }
    SDL_DestroySemaphore(started);
    SDL_DestroySemaphore(finished);

    if (round == 6) {
        SDLTest_AssertPass("Both calls to SDL_CopyProperties() returned");
        for (i = 0; i < 2; ++i) {
            SDLTest_AssertCheck(SDL_GetNumberProperty(props[i], "first", 0) == 1 && SDL_GetNumberProperty(props[i], "second", 0) == 2,
                "Verify that group %d has the properties of both groups", i);
        }
    }
    SDL_DestroyProperties(props[0]);
    SDL_DestroyProperties(props[1]);

    if (round < 6) {
        SDLTest_Log("Couldn't create the threads: %s", SDL_GetError());
        return TEST_SKIPPED;
    }
    return TEST_COMPLETED;
}

/**
 * Test copying to a group with cleanup callbacks that change the source group
 */
#define MAX_COPIED 32

struct copied_group
{
    SDL_PropertiesID src;
    bool clear;
    int cleanup_calls;
};
static void SDLCALL cleanup_and_change_source(void *userdata, void *value)
{
    struct copied_group *group = (struct copied_group *)userdata;
    const char *name = (const char *)value;

    ++group->cleanup_calls;
    if (group->clear) {
        SDL_ClearProperty(group->src, name);
    } else {
        char new_name[32];
        SDL_snprintf(new_name, sizeof(new_name), "released %s", name);
        SDL_SetBooleanProperty(group->src, new_name, true);
    }
}
static int SDLCALL properties_testCopyCleanupChangesSource(void *arg)
{
    char names[MAX_COPIED][8];
    int i, clear, count;

    for (i = 0; i < MAX_COPIED; ++i) {
        SDL_snprintf(names[i], sizeof(names[i]), "%d", i);
    }

    for (clear = 0; clear <= 1; ++clear) {
        for (count = 1; count <= MAX_COPIED; ++count) {
            struct copied_group group;
            SDL_PropertiesID dst = SDL_CreateProperties();
            int wrong = 0, num, expected;
            bool result;

            SDL_zero(group);
            group.src = SDL_CreateProperties();
            group.clear = (clear != 0);
            for (i = 0; i < count; ++i) {
                SDL_SetNumberProperty(group.src, names[i], i);
                SDL_SetPointerPropertyWithCleanup(dst, names[i], names[i], cleanup_and_change_source, &group);
            }

            result = SDL_CopyProperties(group.src, dst);
            SDLTest_AssertPass("Call to SDL_CopyProperties() with %d properties, each cleanup %s", count, clear ? "clears the property in the source" : "adds a property to the source");
            SDLTest_AssertCheck(result, "Verify result, got %d, expected 1", result);
            SDLTest_AssertCheck(group.cleanup_calls == count,
                "Verify cleanup calls, got %d, expected %d", group.cleanup_calls, count);
            for (i = 0; i < count; ++i) {
                if (SDL_GetPropertyType(dst, names[i]) != SDL_PROPERTY_TYPE_NUMBER || SDL_GetNumberProperty(dst, names[i], -1) != i) {
                    ++wrong;
                }
            }
            SDLTest_AssertCheck(wrong == 0, "Verify copied properties, %d are wrong", wrong);

            num = SDL_GetNumProperties(group.src);
            expected = clear ? 0 : 2 * count;
            SDLTest_AssertCheck(num == expected,
                "Verify property count of the source, got %d, expected %d", num, expected);
            SDL_DestroyProperties(dst);
            SDL_DestroyProperties(group.src);
        }
    }

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Properties test cases */
static const SDLTest_TestCaseReference propertiesTestBasic = {
    properties_testBasic, "properties_testBasic", "Test basic property functionality", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCopy = {
    properties_testCopy, "properties_testCopy", "Test property copy functionality", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCopyCachedString = {
    properties_testCopyCachedString, "properties_testCopyCachedString", "Test copying a property that was read as a string", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCleanup = {
    properties_testCleanup, "properties_testCleanup", "Test property cleanup functionality", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCleanupSetsProperty = {
    properties_testCleanupSetsProperty, "properties_testCleanupSetsProperty", "Test a cleanup callback that sets a property in the same group", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCleanupDuringDestroy = {
    properties_testCleanupDuringDestroy, "properties_testCleanupDuringDestroy", "Test a cleanup callback that sets a property while its group is destroyed", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCleanupWhileReplacing = {
    properties_testCleanupWhileReplacing, "properties_testCleanupWhileReplacing", "Test a cleanup callback that clears the property that is being replaced", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestLocking = {
    properties_testLocking, "properties_testLocking", "Test property locking functionality", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestEnumerateAndChange = {
    properties_testEnumerateAndChange, "properties_testEnumerateAndChange", "Test changing properties while they are enumerated", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestChangedNumberAsString = {
    properties_testChangedNumberAsString, "properties_testChangedNumberAsString", "Test reading a number as a string after it changed", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCleanupOutOfMemory = {
    properties_testCleanupOutOfMemory, "properties_testCleanupOutOfMemory", "Test the cleanup callback when setting the property fails", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCopyBothWays = {
    properties_testCopyBothWays, "properties_testCopyBothWays", "Test copying two groups to each other at the same time", TEST_ENABLED
};

static const SDLTest_TestCaseReference propertiesTestCopyCleanupChangesSource = {
    properties_testCopyCleanupChangesSource, "properties_testCopyCleanupChangesSource", "Test copying with cleanup callbacks that change the source", TEST_ENABLED
};

/* Sequence of Properties test cases */
static const SDLTest_TestCaseReference *propertiesTests[] = {
    &propertiesTestBasic,
    &propertiesTestCopy,
    &propertiesTestCopyCachedString,
    &propertiesTestCleanup,
    &propertiesTestCleanupSetsProperty,
    &propertiesTestCleanupDuringDestroy,
    &propertiesTestCleanupWhileReplacing,
    &propertiesTestLocking,
    &propertiesTestEnumerateAndChange,
    &propertiesTestChangedNumberAsString,
    &propertiesTestCleanupOutOfMemory,
    &propertiesTestCopyBothWays,
    &propertiesTestCopyCleanupChangesSource,
    NULL
};

/* Properties test suite (global) */
SDLTest_TestSuiteReference propertiesTestSuite = {
    "Properties",
    NULL,
    propertiesTests,
    NULL
};
