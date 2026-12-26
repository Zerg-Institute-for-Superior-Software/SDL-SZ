/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Android backend of hidapi. The test plays the part of HIDDeviceManager.java. */

#include "SDL_internal.h"

#include <sys/time.h>

/* The library has the backend of the host under these names */
#define PLATFORM_hid_close                    ANDROID_hid_close
#define PLATFORM_hid_enumerate                ANDROID_hid_enumerate
#define PLATFORM_hid_error                    ANDROID_hid_error
#define PLATFORM_hid_exit                     ANDROID_hid_exit
#define PLATFORM_hid_free_enumeration         ANDROID_hid_free_enumeration
#define PLATFORM_hid_get_device_info          ANDROID_hid_get_device_info
#define PLATFORM_hid_get_feature_report       ANDROID_hid_get_feature_report
#define PLATFORM_hid_get_indexed_string       ANDROID_hid_get_indexed_string
#define PLATFORM_hid_get_input_report         ANDROID_hid_get_input_report
#define PLATFORM_hid_get_manufacturer_string  ANDROID_hid_get_manufacturer_string
#define PLATFORM_hid_get_product_string       ANDROID_hid_get_product_string
#define PLATFORM_hid_get_report_descriptor    ANDROID_hid_get_report_descriptor
#define PLATFORM_hid_get_serial_number_string ANDROID_hid_get_serial_number_string
#define PLATFORM_hid_init                     ANDROID_hid_init
#define PLATFORM_hid_open                     ANDROID_hid_open
#define PLATFORM_hid_open_path                ANDROID_hid_open_path
#define PLATFORM_hid_read                     ANDROID_hid_read
#define PLATFORM_hid_read_timeout             ANDROID_hid_read_timeout
#define PLATFORM_hid_send_feature_report      ANDROID_hid_send_feature_report
#define PLATFORM_hid_set_nonblocking          ANDROID_hid_set_nonblocking
#define PLATFORM_hid_write                    ANDROID_hid_write

#define SDL_VIDEO_DISABLED 1

/* These are only available on Android */
#undef SDL_GetAndroidJNIEnv
#undef SDL_GetAndroidSDKVersion
#undef SDL_RequestAndroidPermission
#define SDL_GetAndroidJNIEnv         GetFakeJNIEnv
#define SDL_GetAndroidSDKVersion     GetFakeSDKVersion
#define SDL_RequestAndroidPermission RequestFakePermission

extern "C" {
static void *GetFakeJNIEnv(void);
static int GetFakeSDKVersion(void);
static bool RequestFakePermission(const char *permission, void (SDLCALL *cb)(void *userdata, const char *permission, bool granted), void *userdata);
}

#include "../../../src/hidapi/android/hid.cpp"

#include "../regression.h"

#define NATIVE(function) Java_org_libsdl_app_HIDDeviceManager_##function

/* A String or a byte[] */
struct JavaObject
{
    jsize length;
    jbyte bytes[256];
};

struct _jmethodID
{
    char name[32];
};

static struct _jmethodID java_methods[8];
static struct JNINativeInterface java_functions;
static JNIEnv java_env;
static JavaObject manager;
static const JavaObject *report_response;
static int report_response_feature = -1;

static jobject JavaNewGlobalRef(JNIEnv *env, jobject object)
{
    return object;
}

static void JavaDeleteRef(JNIEnv *env, jobject object)
{
}

static jclass JavaGetObjectClass(JNIEnv *env, jobject object)
{
    return object;
}

static jboolean JavaExceptionCheck(JNIEnv *env)
{
    return JNI_FALSE;
}

static jmethodID JavaGetMethodID(JNIEnv *env, jclass cls, const char *name, const char *signature)
{
    for (int i = 0; i < (int)SDL_arraysize(java_methods); ++i) {
        if (!java_methods[i].name[0] || SDL_strcmp(java_methods[i].name, name) == 0) {
            SDL_strlcpy(java_methods[i].name, name, sizeof(java_methods[i].name));
            return &java_methods[i];
        }
    }
    return NULL;
}

static jsize JavaGetLength(JNIEnv *env, jobject object)
{
    return ((JavaObject *)object)->length;
}

static const char *JavaGetStringUTFChars(JNIEnv *env, jstring string, jboolean *is_copy)
{
    return (const char *)((JavaObject *)string)->bytes;
}

static void JavaReleaseStringUTFChars(JNIEnv *env, jstring string, const char *chars)
{
}

static const jchar *JavaGetStringChars(JNIEnv *env, jstring string, jboolean *is_copy)
{
    static jchar chars[256];
    const JavaObject *object = (JavaObject *)string;

    if (object->length < 0) {
        /* Negative length encodes raw UTF-16 code units stored in bytes[]. */
        const int nchars = -object->length;
        SDL_memcpy(chars, object->bytes, (size_t)nchars * sizeof(jchar));
        return chars;
    }
    for (int i = 0; i < object->length; ++i) {
        chars[i] = (jchar)(unsigned char)object->bytes[i];
    }
    return chars;
}

static jsize JavaGetStringLength(JNIEnv *env, jobject object)
{
    const jsize len = ((JavaObject *)object)->length;
    return (len < 0) ? -len : len;
}

static void JavaReleaseStringChars(JNIEnv *env, jstring string, const jchar *chars)
{
}

static jbyteArray JavaNewByteArray(JNIEnv *env, jsize length)
{
    static JavaObject array;

    REQUIRE(length <= (jsize)sizeof(array.bytes));
    SDL_zero(array);
    array.length = length;
    return &array;
}

static jbyte *JavaGetByteArrayElements(JNIEnv *env, jbyteArray array, jboolean *is_copy)
{
    return ((JavaObject *)array)->bytes;
}

static void JavaReleaseByteArrayElements(JNIEnv *env, jbyteArray array, jbyte *elements, jint mode)
{
}

static jboolean JavaCallBooleanMethod(JNIEnv *env, jobject object, jmethodID method, va_list args)
{
    CHECK(object == &manager);

    if (SDL_strcmp(method->name, "readReport") == 0) {
        const int id = va_arg(args, jint);

        va_arg(args, jbyteArray);
        report_response_feature = va_arg(args, int);
        if (!report_response) {
            return JNI_FALSE;
        }
        NATIVE(HIDDeviceReportResponse)(env, object, id, (jbyteArray)report_response);
        return JNI_TRUE;
    }
    return (SDL_strcmp(method->name, "openDevice") == 0);
}

static void JavaCallVoidMethod(JNIEnv *env, jobject object, jmethodID method, va_list args)
{
    CHECK(object == &manager);
}

static void *GetFakeJNIEnv(void)
{
    return &java_env;
}

static int GetFakeSDKVersion(void)
{
    return 34;
}

static bool RequestFakePermission(const char *permission, void (SDLCALL *cb)(void *userdata, const char *permission, bool granted), void *userdata)
{
    return true;
}

static JavaObject new_string(const char *text)
{
    JavaObject string;

    SDL_zero(string);
    string.length = (jsize)SDL_strlcpy((char *)string.bytes, text, sizeof(string.bytes));
    return string;
}

static void connect_device(int id, const char *path, int vendor, int product, int report_id)
{
    JavaObject identifier = new_string(path);
    JavaObject serial = new_string("Serial");
    JavaObject manufacturer = new_string("Manufacturer");
    JavaObject name = new_string("Product");

    NATIVE(HIDDeviceConnected)(&java_env, &manager, id, &identifier, vendor, product, &serial, 1, &manufacturer, &name, 0, 3, 0, 0, report_id != 0, report_id);
}

static void start_manager(void)
{
    java_functions.NewGlobalRef = JavaNewGlobalRef;
    java_functions.DeleteGlobalRef = JavaDeleteRef;
    java_functions.DeleteLocalRef = JavaDeleteRef;
    java_functions.GetObjectClass = JavaGetObjectClass;
    java_functions.ExceptionCheck = JavaExceptionCheck;
    java_functions.GetMethodID = JavaGetMethodID;
    java_functions.GetStringLength = JavaGetStringLength;
    java_functions.GetStringChars = JavaGetStringChars;
    java_functions.ReleaseStringChars = JavaReleaseStringChars;
    java_functions.GetStringUTFLength = JavaGetLength;
    java_functions.GetStringUTFChars = JavaGetStringUTFChars;
    java_functions.ReleaseStringUTFChars = JavaReleaseStringUTFChars;
    java_functions.GetArrayLength = JavaGetLength;
    java_functions.NewByteArray = JavaNewByteArray;
    java_functions.GetByteArrayElements = JavaGetByteArrayElements;
    java_functions.ReleaseByteArrayElements = JavaReleaseByteArrayElements;
    java_functions.CallBooleanMethodV = JavaCallBooleanMethod;
    java_functions.CallVoidMethodV = JavaCallVoidMethod;
    java_env.functions = &java_functions;

    NATIVE(HIDDeviceRegisterCallback)(&java_env, &manager);
}

/* Sends an input report with the bytes 1, 2, 3, ... and reads it with a buffer of the given size */
static void check_read(hid_device *device, int id, int report_id, int report_size, int buffer_size)
{
    const int header = report_id ? 1 : 0;
    const int expected = SDL_min(report_size + header, buffer_size);
    JavaObject report;
    unsigned char buffer[256];
    int i;

    SDL_zero(report);
    report.length = report_size;
    for (i = 0; i < report_size; ++i) {
        report.bytes[i] = (jbyte)(i + 1);
    }
    NATIVE(HIDDeviceInputReport)(&java_env, &manager, id, &report);

    SDL_memset(buffer, 0xEE, sizeof(buffer));
    printf("report of %d bytes, buffer of %d bytes\n", report_size, buffer_size);
    CHECK_INT(hid_read(device, buffer, buffer_size), expected);
    for (i = 0; i < expected; ++i) {
        if (report_id && i == 0) {
            CHECK_INT(buffer[0], report_id);
        } else {
            CHECK_INT(buffer[i], i + 1 - header);
        }
    }
    CHECK_INT(buffer[buffer_size], 0xEE);
    CHECK_INT(hid_read(device, buffer, sizeof(buffer)), 0);
}

/* Reports over BLE come without their ID, so the backend adds it. The report can still be longer than the buffer. */
static void test_read_buffer_size(void)
{
    static const int sizes[] = { 1, 45, 63, 64, 65, 200 };
    hid_device *ble;
    hid_device *usb;
    int i;

    start_manager();
    connect_device(1, "SteamController.00:11:22:33:44:55", 0x28DE, 0x1303, 0x45);
    connect_device(2, "/dev/bus/usb/001/002", 0x054C, 0x05C4, 0);
    ble = hid_open_path("SteamController.00:11:22:33:44:55");
    usb = hid_open_path("/dev/bus/usb/001/002");
    REQUIRE(ble != NULL && usb != NULL);

    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        check_read(usb, 2, 0, sizes[i], 64);
        check_read(ble, 1, 0x45, sizes[i], 64);
        check_read(ble, 1, 0x45, sizes[i], 1);
        check_read(ble, 1, 0x45, sizes[i], 0);
    }

    hid_close(ble);
    hid_close(usb);
}

/* The Java code answers with the report ID in the first byte, as the device sends it or as 0 if there are no IDs */
static void check_get_report(hid_device *device, bool feature, int report_id, const char *response, int response_size, const char *expected, int expected_size, int buffer_size)
{
    JavaObject array;
    unsigned char buffer[64];
    int result;

    SDL_zero(array);
    array.length = response_size;
    SDL_memcpy(array.bytes, response, response_size);
    report_response = &array;
    report_response_feature = -1;

    SDL_memset(buffer, 0xEE, sizeof(buffer));
    buffer[0] = (unsigned char)report_id;
    if (feature) {
        result = hid_get_feature_report(device, buffer, buffer_size);
    } else {
        result = hid_get_input_report(device, buffer, buffer_size);
    }
    CHECK_INT(report_response_feature, feature);
    CHECK_INT(result, expected_size);
    CHECK(SDL_memcmp(buffer, expected, expected_size) == 0);
    CHECK_INT(buffer[SDL_max(expected_size, 1)], 0xEE);
    report_response = NULL;
}

static void test_get_input_report(void)
{
    unsigned char buffer[8] = { 0 };
    hid_device *usb;

    start_manager();
    connect_device(1, "/dev/bus/usb/001/002", 0x054C, 0x05C4, 0);
    usb = hid_open_path("/dev/bus/usb/001/002");
    REQUIRE(usb != NULL);

    check_get_report(usb, false, 0x01, "\x01\x02\x03\x04\x05\x06\x07\x08", 8, "\x01\x02\x03\x04\x05\x06\x07\x08", 8, 64);
    check_get_report(usb, false, 0x00, "\x00\x02\x03\x04", 4, "\x00\x02\x03\x04", 4, 64);
    check_get_report(usb, false, 0x01, "\x01\x02\x03\x04\x05\x06\x07\x08", 8, "\x01\x02\x03\x04", 4, 4);

    /* The device can answer with another report, the caller sees that by its ID */
    check_get_report(usb, false, 0x01, "\x31\x02\x03\x04", 4, "\x31\x02\x03\x04", 4, 4);

    check_get_report(usb, true, 0x01, "\x01\x02\x03\x04\x05\x06\x07\x08", 8, "\x01\x02\x03\x04\x05\x06\x07\x08", 8, 64);
    check_get_report(usb, true, 0x01, "\x01\x02\x03\x04\x05\x06\x07\x08", 8, "\x01\x02\x03\x04", 4, 4);

    /* Feature reports over BLE come without their ID */
    check_get_report(usb, true, 0x01, "\x02\x03\x04", 3, "\x01\x02\x03\x04", 4, 64);

    CHECK_INT(hid_get_input_report(usb, buffer, sizeof(buffer)), -1);

    hid_close(usb);
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int num_blocks;

static void *SDLCALL counting_malloc(size_t size)
{
    ++num_blocks;
    return original_malloc(size);
}

static void *SDLCALL counting_calloc(size_t nmemb, size_t size)
{
    ++num_blocks;
    return original_calloc(nmemb, size);
}

static void *SDLCALL counting_realloc(void *mem, size_t size)
{
    if (!mem) {
        ++num_blocks;
    }
    return original_realloc(mem, size);
}

static void SDLCALL counting_free(void *mem)
{
    if (mem) {
        --num_blocks;
    }
    original_free(mem);
}

/* An app can replace SDL's allocator, so memory has to be freed by the one that it came from */
static void test_enumeration_allocator(void)
{
    hid_device_info *devices;
    int blocks_before;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    start_manager();
    connect_device(1, "/dev/bus/usb/001/002", 0x054C, 0x05C4, 0);

    /* SDL allocates some things the first time it needs them */
    hid_free_enumeration(hid_enumerate(0, 0));

    blocks_before = num_blocks;
    devices = hid_enumerate(0x054C, 0x05C4);
    REQUIRE(devices != NULL);
    CHECK(SDL_strcmp(devices->path, "/dev/bus/usb/001/002") == 0);
    CHECK(SDL_wcscmp(devices->product_string, L"Product") == 0);
    CHECK(devices->next == NULL);
    hid_free_enumeration(devices);
    CHECK_INT(num_blocks, blocks_before);

    /* This frees the strings that came from Java */
    NATIVE(HIDDeviceDisconnected)(&java_env, &manager, 1);
    CHECK(hid_enumerate(0x054C, 0x05C4) == NULL);
    CHECK_INT(num_blocks, blocks_before);

    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
}

static void check_string(int (*get_string)(hid_device *device, wchar_t *string, size_t maxlen), hid_device *device, const wchar_t *expected)
{
    wchar_t buffer[32];
    const size_t length = SDL_wcslen(expected);

    for (size_t maxlen = 1; maxlen < SDL_arraysize(buffer); ++maxlen) {
        const size_t copied = SDL_min(length, maxlen - 1);

        SDL_memset(buffer, 0xEE, sizeof(buffer));
        CHECK_INT(get_string(device, buffer, maxlen), 0);
        CHECK(SDL_wcsncmp(buffer, expected, copied) == 0);
        CHECK_INT(buffer[copied], 0);
        CHECK(SDL_memcmp(&buffer[maxlen], "\xEE\xEE\xEE\xEE", 4) == 0);
    }
}

static void test_short_string_buffer(void)
{
    hid_device *usb;

    start_manager();
    connect_device(1, "/dev/bus/usb/001/002", 0x054C, 0x05C4, 0);
    usb = hid_open_path("/dev/bus/usb/001/002");
    REQUIRE(usb != NULL);

    check_string(hid_get_manufacturer_string, usb, L"Manufacturer");
    check_string(hid_get_product_string, usb, L"Product");
    check_string(hid_get_serial_number_string, usb, L"Serial");

    hid_close(usb);
}

static void test_mutf8_device_strings(void)
{
    static const char mutf8_path[] = "/dev/bus/usb/\xED\xA0\xBD\xED\xB8\x80/002";
    static const char utf8_path[] = "/dev/bus/usb/\xF0\x9F\x98\x80/002";
    static const jchar utf16_product[] = { 'P', 'a', 'd', ' ', 0xD83D, 0xDE00 };
    JavaObject identifier = new_string(mutf8_path);
    JavaObject serial = new_string("SN01");
    JavaObject manufacturer = new_string("Mfg");
    JavaObject name;
    hid_device_info *devices;
    hid_device *dev;

    SDL_zero(name);
    name.length = -(jsize)SDL_arraysize(utf16_product);
    SDL_memcpy(name.bytes, utf16_product, sizeof(utf16_product));

    start_manager();
    NATIVE(HIDDeviceConnected)(&java_env, &manager, 7, &identifier, 0x1234, 0x5678, &serial, 1, &manufacturer, &name, 0, 3, 0, 0, JNI_FALSE, 0);

    devices = hid_enumerate(0x1234, 0x5678);
    REQUIRE(devices != NULL);
    CHECK(SDL_strcmp(devices->path, utf8_path) == 0);
    if (sizeof(wchar_t) >= 4) {
        CHECK(devices->product_string != NULL);
        CHECK_INT((int)SDL_wcslen(devices->product_string), 5);
        CHECK_INT((int)devices->product_string[4], 0x1F600);
    }
    hid_free_enumeration(devices);

    dev = hid_open_path(utf8_path);
    REQUIRE(dev != NULL);
    hid_close(dev);
    NATIVE(HIDDeviceDisconnected)(&java_env, &manager, 7);
}

static const RegressionCase cases[] = {
    { "enumeration_allocator", test_enumeration_allocator },
    { "get_input_report", test_get_input_report },
    { "mutf8_device_strings", test_mutf8_device_strings },
    { "read_buffer_size", test_read_buffer_size },
    { "short_string_buffer", test_short_string_buffer },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
