/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of SDL_android.c that isn't about a subsystem. The test plays the part of SDLActivity.java. */

#include "SDL_internal.h"

#undef SDL_PLATFORM_LINUX
#define SDL_PLATFORM_ANDROID 1
#define SDL_AUDIO_DISABLED 1
#define SDL_DIALOG_DISABLED 1
#define SDL_HAPTIC_DISABLED 1
#define SDL_HIDAPI_DISABLED 1
#define SDL_JOYSTICK_DISABLED 1
#define SDL_POWER_DISABLED 1
#define SDL_VIDEO_DISABLED 1

/* On other platforms the library has functions with these names that always fail */
#undef SDL_GetAndroidActivity
#undef SDL_GetAndroidCachePath
#undef SDL_GetAndroidExternalStoragePath
#undef SDL_GetAndroidExternalStorageState
#undef SDL_GetAndroidInternalStoragePath
#undef SDL_GetAndroidJNIEnv
#undef SDL_GetAndroidSDKVersion
#undef SDL_IsChromebook
#undef SDL_IsDeXMode
#undef SDL_IsGooglePlayOnPC
#undef SDL_RequestAndroidPermission
#undef SDL_SendAndroidBackButton
#undef SDL_SendAndroidMessage
#undef SDL_ShowAndroidToast
#define SDL_GetAndroidActivity             GetAndroidActivity
#define SDL_GetAndroidCachePath            GetAndroidCachePath
#define SDL_GetAndroidExternalStoragePath  GetAndroidExternalStoragePath
#define SDL_GetAndroidExternalStorageState GetAndroidExternalStorageState
#define SDL_GetAndroidInternalStoragePath  GetAndroidInternalStoragePath
#define SDL_GetAndroidJNIEnv               GetAndroidJNIEnv
#define SDL_GetAndroidSDKVersion           GetAndroidSDKVersion
#define SDL_IsChromebook                   IsChromebook
#define SDL_IsDeXMode                      IsDeXMode
#define SDL_IsGooglePlayOnPC               IsGooglePlayOnPC
#define SDL_RequestAndroidPermission       RequestAndroidPermission
#define SDL_SendAndroidBackButton          SendAndroidBackButton
#define SDL_SendAndroidMessage             SendAndroidMessage
#define SDL_ShowAndroidToast               ShowAndroidToast

/* SDL_system.h only has these on Android */
#define SDL_ANDROID_EXTERNAL_STORAGE_READ  0x01
#define SDL_ANDROID_EXTERNAL_STORAGE_WRITE 0x02
typedef void (SDLCALL *SDL_RequestAndroidPermissionCallback)(void *userdata, const char *permission, bool granted);

/* Lets the test stop the thread that reads the APK file */
static void stop_loading_thread(int position);
static int num_names_read;

static size_t ReadApk(SDL_IOStream *context, void *ptr, size_t size)
{
    stop_loading_thread(++num_names_read);
    return SDL_ReadIO(context, ptr, size);
}
#undef SDL_ReadIO
#define SDL_ReadIO ReadApk

/* On Android, this also looks for an asset if there is no such file */
bool Android_JNI_GetAssetPathInfo(const char *path, SDL_PathInfo *info);

static bool GetFileOrAssetInfo(const char *path, SDL_PathInfo *info)
{
    return SDL_GetPathInfo(path, info) || Android_JNI_GetAssetPathInfo(path, info);
}
#undef SDL_GetPathInfo
#define SDL_GetPathInfo GetFileOrAssetInfo

#include "../../../src/core/android/SDL_android.c"

#include "../regression.h"

struct _jmethodID
{
    char name[48];
};

struct _jfieldID
{
    char name[48];
};

typedef struct FakeSAFDocument
{
    bool is_directory;
    jlong last_modified;
    jlong size;
    const char *uri;
} FakeSAFDocument;

typedef struct FakeStringArray
{
    jsize length;
    const char **items;
} FakeStringArray;

static struct _jmethodID java_methods[64];
static struct _jfieldID java_fields[16];
static struct JNINativeInterface java_functions;
static struct JNIInvokeInterface java_vm_functions;
static JNIEnv java_env = &java_functions;
static JavaVM java_vm = &java_vm_functions;

/* A String is a C string, only the address matters for other objects */
static char activity[] = "activity";
static char security_exception[] = "Permission Denial: opening provider";
static char exception_class_name[] = "java.lang.SecurityException";
static char apk_path[1024];

static SDL_AtomicInt num_local_frames;
static int num_paths_read;
static jthrowable pending_exception;
static int descriptor;
static bool last_open_no_overwrite;
static char last_open_uri[256];
static FakeSAFDocument fake_saf_doc;
static bool return_null_saf_doc;
static FakeStringArray fake_children_array;
static bool return_null_children_array;
static char last_children_uri[256];

/* Java stops the app when native code goes on after an exception with anything but cleaning up */
#define CHECK_NO_EXCEPTION() CHECK(pending_exception == NULL)

static jint JavaAttachCurrentThread(JavaVM *vm, JNIEnv **env, void *args)
{
    *env = &java_env;
    return JNI_OK;
}

static jint JavaDetachCurrentThread(JavaVM *vm)
{
    return JNI_OK;
}

static jint JavaGetEnv(JavaVM *vm, void **env, jint version)
{
    *env = &java_env;
    return JNI_OK;
}

static jclass JavaFindClass(JNIEnv *env, const char *name)
{
    CHECK_NO_EXCEPTION();
    return activity;
}

static jthrowable JavaExceptionOccurred(JNIEnv *env)
{
    return pending_exception;
}

static void JavaExceptionClear(JNIEnv *env)
{
    pending_exception = NULL;
}

static jboolean JavaExceptionCheck(JNIEnv *env)
{
    return pending_exception != NULL;
}

static jint JavaPushLocalFrame(JNIEnv *env, jint capacity)
{
    SDL_AtomicIncRef(&num_local_frames);
    return 0;
}

static jobject JavaPopLocalFrame(JNIEnv *env, jobject result)
{
    (void)SDL_AtomicDecRef(&num_local_frames);
    return result;
}

static jobject JavaNewGlobalRef(JNIEnv *env, jobject object)
{
    CHECK_NO_EXCEPTION();
    return object;
}

static void JavaDeleteRef(JNIEnv *env, jobject object)
{
}

static jclass JavaGetObjectClass(JNIEnv *env, jobject object)
{
    CHECK_NO_EXCEPTION();
    return object;
}

static jmethodID JavaGetMethodID(JNIEnv *env, jclass cls, const char *name, const char *signature)
{
    int i;

    CHECK_NO_EXCEPTION();
    for (i = 0; i < SDL_arraysize(java_methods); ++i) {
        if (!java_methods[i].name[0] || SDL_strcmp(java_methods[i].name, name) == 0) {
            SDL_strlcpy(java_methods[i].name, name, sizeof(java_methods[i].name));
            return &java_methods[i];
        }
    }
    return NULL;
}

static jfieldID JavaGetFieldID(JNIEnv *env, jclass cls, const char *name, const char *signature)
{
    int i;

    CHECK_NO_EXCEPTION();
    for (i = 0; i < SDL_arraysize(java_fields); ++i) {
        if (!java_fields[i].name[0] || SDL_strcmp(java_fields[i].name, name) == 0) {
            SDL_strlcpy(java_fields[i].name, name, sizeof(java_fields[i].name));
            return &java_fields[i];
        }
    }
    return NULL;
}

static jboolean JavaGetBooleanField(JNIEnv *env, jobject obj, jfieldID field)
{
    const FakeSAFDocument *doc = (const FakeSAFDocument *)obj;

    CHECK_NO_EXCEPTION();
    if (SDL_strcmp(field->name, "isDirectory") == 0) {
        return doc->is_directory ? JNI_TRUE : JNI_FALSE;
    }
    return JNI_FALSE;
}

static jlong JavaGetLongField(JNIEnv *env, jobject obj, jfieldID field)
{
    const FakeSAFDocument *doc = (const FakeSAFDocument *)obj;

    CHECK_NO_EXCEPTION();
    if (SDL_strcmp(field->name, "lastModified") == 0) {
        return doc->last_modified;
    } else if (SDL_strcmp(field->name, "size") == 0) {
        return doc->size;
    }
    return 0;
}

static jsize JavaGetArrayLength(JNIEnv *env, jarray array)
{
    const FakeStringArray *arr = (const FakeStringArray *)array;

    CHECK_NO_EXCEPTION();
    REQUIRE(arr != NULL);
    return arr->length;
}

static jobject JavaGetObjectArrayElement(JNIEnv *env, jobjectArray array, jsize index)
{
    const FakeStringArray *arr = (const FakeStringArray *)array;

    CHECK_NO_EXCEPTION();
    REQUIRE(arr != NULL && index >= 0 && index < arr->length);
    return (jobject)arr->items[index];
}

static jobject JavaCallObjectMethod(JNIEnv *env, jobject object, jmethodID method, ...)
{
    CHECK_NO_EXCEPTION();
    if (SDL_strcmp(method->name, "getPackageResourcePath") == 0) {
        ++num_paths_read;
        stop_loading_thread(0);
        return apk_path;
    } else if (SDL_strcmp(method->name, "getName") == 0) {
        return exception_class_name;
    } else if (SDL_strcmp(method->name, "getMessage") == 0) {
        return object;
    } else if (SDL_strcmp(method->name, "getUri") == 0) {
        const FakeSAFDocument *doc = (const FakeSAFDocument *)object;
        return (jobject)doc->uri;
    }
    return NULL;
}

static jobject JavaCallStaticObjectMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    va_list args;

    CHECK_NO_EXCEPTION();
    if (SDL_strcmp(method->name, "getSAFDocument") == 0) {
        return return_null_saf_doc ? NULL : (jobject)&fake_saf_doc;
    } else if (SDL_strcmp(method->name, "getSAFDocumentChildrenNames") == 0) {
        const char *uri;
        va_start(args, method);
        uri = (const char *)va_arg(args, jstring);
        va_end(args);
        SDL_strlcpy(last_children_uri, uri ? uri : "", sizeof(last_children_uri));
        return return_null_children_array ? NULL : (jobject)&fake_children_array;
    }
    return activity;
}

static jint JavaCallStaticIntMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    va_list args;
    const char *uri;
    const char *mode;
    int no_overwrite;

    CHECK_NO_EXCEPTION();
    CHECK(SDL_strcmp(method->name, "openFileDescriptor") == 0);
    va_start(args, method);
    uri = (const char *)va_arg(args, jstring);
    mode = (const char *)va_arg(args, jstring);
    no_overwrite = va_arg(args, int);
    va_end(args);
    (void)mode;
    SDL_strlcpy(last_open_uri, uri ? uri : "", sizeof(last_open_uri));
    last_open_no_overwrite = (no_overwrite != JNI_FALSE);

    if (SDL_strcmp(uri, "content://denied") == 0) {
        pending_exception = security_exception;
        return 0;
    }
    return descriptor;
}

static char fake_jni_strings[16][512];
static int fake_jni_string_index;

static jstring JavaNewStringUTF(JNIEnv *env, const char *chars)
{
    char *slot;

    CHECK_NO_EXCEPTION();
    if (!chars) {
        return NULL;
    }
    slot = fake_jni_strings[fake_jni_string_index++ % SDL_arraysize(fake_jni_strings)];
    SDL_strlcpy(slot, chars, sizeof(fake_jni_strings[0]));
    return (jstring)slot;
}

static jsize JavaGetStringUTFLength(JNIEnv *env, jstring string)
{
    CHECK_NO_EXCEPTION();
    return string ? (jsize)SDL_strlen((const char *)string) : 0;
}

static const char *JavaGetStringUTFChars(JNIEnv *env, jstring string, jboolean *is_copy)
{
    CHECK_NO_EXCEPTION();
    return (const char *)string;
}

static void JavaReleaseStringUTFChars(JNIEnv *env, jstring string, const char *chars)
{
}

AAssetManager *AAssetManager_fromJava(JNIEnv *env, jobject assetManager)
{
    return NULL;
}

AAsset *AAssetManager_open(AAssetManager *mgr, const char *filename, int mode)
{
    return NULL;
}

void AAsset_close(AAsset *asset)
{
}

int64_t AAsset_getLength64(AAsset *asset)
{
    return -1;
}

int64_t AAsset_seek64(AAsset *asset, int64_t offset, int whence)
{
    return -1;
}

int AAsset_read(AAsset *asset, void *buf, size_t count)
{
    return -1;
}

int __system_property_get(const char *name, char *value)
{
    return 0;
}

static void start_activity(void)
{
    java_vm_functions.AttachCurrentThread = JavaAttachCurrentThread;
    java_vm_functions.DetachCurrentThread = JavaDetachCurrentThread;
    java_vm_functions.GetEnv = JavaGetEnv;
    java_functions.FindClass = JavaFindClass;
    java_functions.ExceptionOccurred = JavaExceptionOccurred;
    java_functions.ExceptionClear = JavaExceptionClear;
    java_functions.ExceptionCheck = JavaExceptionCheck;
    java_functions.PushLocalFrame = JavaPushLocalFrame;
    java_functions.PopLocalFrame = JavaPopLocalFrame;
    java_functions.NewGlobalRef = JavaNewGlobalRef;
    java_functions.DeleteGlobalRef = JavaDeleteRef;
    java_functions.DeleteLocalRef = JavaDeleteRef;
    java_functions.GetObjectClass = JavaGetObjectClass;
    java_functions.GetMethodID = JavaGetMethodID;
    java_functions.GetFieldID = JavaGetFieldID;
    java_functions.GetBooleanField = JavaGetBooleanField;
    java_functions.GetLongField = JavaGetLongField;
    java_functions.GetStaticMethodID = JavaGetMethodID;
    java_functions.GetArrayLength = JavaGetArrayLength;
    java_functions.GetObjectArrayElement = JavaGetObjectArrayElement;
    java_functions.CallObjectMethod = JavaCallObjectMethod;
    java_functions.CallStaticObjectMethod = JavaCallStaticObjectMethod;
    java_functions.CallStaticIntMethod = JavaCallStaticIntMethod;
    java_functions.NewStringUTF = JavaNewStringUTF;
    java_functions.GetStringUTFLength = JavaGetStringUTFLength;
    java_functions.GetStringUTFChars = JavaGetStringUTFChars;
    java_functions.ReleaseStringUTFChars = JavaReleaseStringUTFChars;

    mJavaVM = &java_vm;
    SDL_JAVA_INTERFACE(nativeSetupJNI)(&java_env, activity);
}

/* A ContentResolver throws a SecurityException if another app has taken back the permission for its file */
static void test_open_file_descriptor(void)
{
    start_activity();

    descriptor = 42;
    CHECK_INT(Android_JNI_OpenFileDescriptor("content://file", "rb"), 42);

    CHECK_INT(Android_JNI_OpenFileDescriptor("content://denied", "rb"), -1);
    CHECK(pending_exception == NULL);
    printf("error: %s\n", SDL_GetError());
    CHECK(SDL_strstr(SDL_GetError(), exception_class_name) != NULL);
    CHECK(SDL_strstr(SDL_GetError(), security_exception) != NULL);
    pending_exception = NULL;

    SDL_ClearError();
    descriptor = -1;
    CHECK_INT(Android_JNI_OpenFileDescriptor("content://missing", "rb"), -1);
    CHECK(*SDL_GetError() != '\0');

    SDL_ClearError();
    descriptor = 42;
    CHECK_INT(Android_JNI_OpenFileDescriptor("content://tree#dir\\./sub/../file.txt", "wx"), 42);
    CHECK(SDL_strcmp(last_open_uri, "content://tree#dir/file.txt") == 0);
    CHECK(last_open_no_overwrite);
    CHECK_INT(Android_JNI_OpenFileDescriptor("content://file", "rb"), 42);
    CHECK(!last_open_no_overwrite);
    CHECK(*SDL_GetError() == '\0');
    CHECK_INT(SDL_GetAtomicInt(&num_local_frames), 0);

    SDL_JAVA_INTERFACE(nativeQuit)(&java_env, activity);
}

static void test_content_uri_normalization(void)
{
    char *s;

    CHECK(GetURIWithNormalizedPath(NULL, false) == NULL);

    s = GetURIWithNormalizedPath("content://auth/doc/1", false);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/doc/1") == 0);
    SDL_free(s);

    s = GetURIWithNormalizedPath("content://auth/tree#", true);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#") == 0);
    SDL_free(s);

    /* Single segment without trailing slash exercises the exact +2 allocation margin under ASan */
    s = GetURIWithNormalizedPath("content://auth/tree#a", false);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#a") == 0);
    SDL_free(s);

    s = GetURIWithNormalizedPath("content://auth/tree#a", true);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#a/") == 0);
    SDL_free(s);

    /* Mixed separators, double slashes, '.' and '..' segments */
    s = GetURIWithNormalizedPath("content://auth/tree#a\\b//./c/../d/", false);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#a/b/d") == 0);
    SDL_free(s);

    s = GetURIWithNormalizedPath("content://auth/tree#a\\b//./c/../d", true);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#a/b/d/") == 0);
    SDL_free(s);

    /* Collapsing back to root stays at '#' without buffer underflow */
    s = GetURIWithNormalizedPath("content://auth/tree#a/..", false);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#") == 0);
    SDL_free(s);

    s = GetURIWithNormalizedPath("content://auth/tree#///./", false);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#") == 0);
    SDL_free(s);

    /* Names merely starting with '..' are valid filenames */
    s = GetURIWithNormalizedPath("content://auth/tree#..hidden/..file", false);
    REQUIRE(s != NULL);
    CHECK(SDL_strcmp(s, "content://auth/tree#..hidden/..file") == 0);
    SDL_free(s);

    /* Root escape attempts must be rejected */
    CHECK(GetURIWithNormalizedPath("content://auth/tree#..", false) == NULL);
    CHECK(GetURIWithNormalizedPath("content://auth/tree#a/../..", false) == NULL);
}

typedef struct EnumCapture
{
    int count;
    char dirname[256];
    char names[4][64];
    SDL_EnumerationResult stop_after;
} EnumCapture;

static SDL_EnumerationResult SDLCALL capture_content_cb(void *userdata, const char *dirname, const char *fname)
{
    EnumCapture *cap = (EnumCapture *)userdata;
    if (cap->count == 0) {
        SDL_strlcpy(cap->dirname, dirname, sizeof(cap->dirname));
    }
    if (cap->count < 4) {
        SDL_strlcpy(cap->names[cap->count], fname, sizeof(cap->names[cap->count]));
    }
    cap->count++;
    return (cap->stop_after != SDL_ENUM_CONTINUE) ? cap->stop_after : SDL_ENUM_CONTINUE;
}

static void test_content_enumerate_and_info(void)
{
    SDL_PathInfo info;
    EnumCapture cap;
    const char *items[3] = { "alpha.txt", NULL, "beta.bin" };

    start_activity();

    /* 1. Verify SDL_PathInfo converts Android epoch ms -> SDL_Time ns, clamps negative size, and handles NULL info */
    return_null_saf_doc = false;
    fake_saf_doc.is_directory = false;
    fake_saf_doc.last_modified = 1700000000123LL;
    fake_saf_doc.size = 4096;
    fake_saf_doc.uri = "content://auth/tree/root/document/root";

    CHECK(Android_JNI_GetContentInfo("content://auth/tree/root#sub/file.dat", &info));
    CHECK_INT(info.type, SDL_PATHTYPE_FILE);
    CHECK(info.size == 4096);
    CHECK(info.modify_time == (SDL_Time)(1700000000123LL * SDL_NS_PER_MS));
    CHECK(info.create_time == info.modify_time);
    CHECK(info.access_time == info.modify_time);

    /* Negative size from SAF provider must clamp to 0 (not underflow to Uint64 max) */
    fake_saf_doc.is_directory = true;
    fake_saf_doc.size = -1;
    CHECK(Android_JNI_GetContentInfo("content://auth/tree/root#", &info));
    CHECK_INT(info.type, SDL_PATHTYPE_DIRECTORY);
    CHECK(info.size == 0);

    /* NULL info pointer must succeed without crashing */
    CHECK(Android_JNI_GetContentInfo("content://auth/tree/root#", NULL));

    /* NULL SAFDocument return fails cleanly */
    return_null_saf_doc = true;
    CHECK(!Android_JNI_GetContentInfo("content://auth/tree/root#missing", &info));
    return_null_saf_doc = false;

    /* 2. Enumerate SDL '#' URI: skips NULL array elements cleanly */
    return_null_children_array = false;
    fake_children_array.length = 3;
    fake_children_array.items = items;
    SDL_zero(cap);
    cap.stop_after = SDL_ENUM_CONTINUE;
    CHECK(Android_JNI_EnumerateContentDirectory("content://auth/tree/root#sub\\dir", capture_content_cb, &cap));
    CHECK_INT(cap.count, 2);
    CHECK(SDL_strcmp(cap.dirname, "content://auth/tree/root#sub/dir/") == 0);
    CHECK(SDL_strcmp(cap.names[0], "alpha.txt") == 0);
    CHECK(SDL_strcmp(cap.names[1], "beta.bin") == 0);

    /* 3. Enumerate raw tree URI (no '#'): resolves document URI and appends "%2F" */
    SDL_zero(cap);
    cap.stop_after = SDL_ENUM_SUCCESS;
    CHECK(Android_JNI_EnumerateContentDirectory("content://auth/tree/root", capture_content_cb, &cap));
    CHECK_INT(cap.count, 1);
    CHECK(SDL_strcmp(cap.dirname, "content://auth/tree/root/document/root%2F") == 0);
    CHECK(SDL_strcmp(last_children_uri, "content://auth/tree/root/document/root%2F") == 0);

    /* 4. NULL children array fails cleanly without crashing GetArrayLength */
    return_null_children_array = true;
    CHECK(!Android_JNI_EnumerateContentDirectory("content://auth/tree/root#", capture_content_cb, &cap));
    return_null_children_array = false;

    CHECK_INT(SDL_GetAtomicInt(&num_local_frames), 0);
    SDL_JAVA_INTERFACE(nativeQuit)(&java_env, activity);
}

typedef struct ApkEntry
{
    const char *name;
    Uint32 size;
    int year, month, day, hour, minute, second;
    Sint64 seconds; /* since 1970 */
} ApkEntry;

/* SDL only reads the directory at the end of an APK file, so this leaves out the files themselves */
static void create_apk(const char *name, const ApkEntry *entries, int num_entries)
{
    SDL_IOStream *io;
    Sint64 directory, end;
    int i;

    REQUIRE(getcwd(apk_path, sizeof(apk_path) - 64) != NULL);
    SDL_strlcat(apk_path, "/", sizeof(apk_path));
    SDL_strlcat(apk_path, name, sizeof(apk_path));

    io = SDL_IOFromFile(apk_path, "wb");
    REQUIRE(io != NULL);
    REQUIRE(SDL_WriteU32LE(io, 0x04034b50));
    directory = SDL_TellIO(io);

    for (i = 0; i < num_entries; ++i) {
        const ApkEntry *entry = &entries[i];
        const size_t name_length = SDL_strlen(entry->name);

        SDL_WriteU32LE(io, 0x02014b50);
        SDL_WriteU16LE(io, 20); /* version made by */
        SDL_WriteU16LE(io, 20); /* version needed */
        SDL_WriteU16LE(io, 0);  /* flags */
        SDL_WriteU16LE(io, 0);  /* compression method */
        SDL_WriteU16LE(io, (Uint16)((entry->hour << 11) | (entry->minute << 5) | (entry->second / 2)));
        SDL_WriteU16LE(io, (Uint16)(((entry->year - 1980) << 9) | (entry->month << 5) | entry->day));
        SDL_WriteU32LE(io, 0); /* checksum */
        SDL_WriteU32LE(io, entry->size);
        SDL_WriteU32LE(io, entry->size);
        SDL_WriteU16LE(io, (Uint16)name_length);
        SDL_WriteU16LE(io, 0); /* extra field length */
        SDL_WriteU16LE(io, 0); /* comment length */
        SDL_WriteU16LE(io, 0); /* disk number */
        SDL_WriteU16LE(io, 0); /* internal attributes */
        SDL_WriteU32LE(io, 0); /* external attributes */
        SDL_WriteU32LE(io, 0); /* offset of the file */
        SDL_WriteIO(io, entry->name, name_length);
    }

    end = SDL_TellIO(io);
    SDL_WriteU32LE(io, 0x06054b50);
    SDL_WriteU16LE(io, 0); /* disk number */
    SDL_WriteU16LE(io, 0); /* disk with the directory */
    SDL_WriteU16LE(io, (Uint16)num_entries);
    SDL_WriteU16LE(io, (Uint16)num_entries);
    SDL_WriteU32LE(io, (Uint32)(end - directory));
    SDL_WriteU32LE(io, (Uint32)directory);
    SDL_WriteU16LE(io, 0); /* comment length */
    REQUIRE(SDL_CloseIO(io));
}

static void test_asset_times(void)
{
    static const ApkEntry entries[] = {
        { "assets/first", 1, 1981, 1, 1, 1, 1, 2, 347158862 },
        { "assets/january", 2, 2024, 1, 15, 12, 34, 56, 1705322096 },
        { "assets/leap_day", 3, 2024, 2, 29, 0, 0, 0, 1709164800 },
        { "assets/march", 4, 2024, 3, 1, 0, 0, 0, 1709251200 },
        { "assets/end_of_year", 5, 2025, 12, 31, 23, 59, 58, 1767225598 }
    };
    SDL_PathInfo info;
    int i;

    start_activity();
    create_apk("regress_android_core_times.apk", entries, SDL_arraysize(entries));

    for (i = 0; i < SDL_arraysize(entries); ++i) {
        const char *path = entries[i].name + SDL_strlen("assets/");

        printf("%s\n", path);
        SDL_zero(info);
        CHECK(Android_JNI_GetAssetPathInfo(path, &info));
        CHECK_INT(info.type, SDL_PATHTYPE_FILE);
        CHECK_INT(info.size, entries[i].size);
        CHECK_INT(info.modify_time, entries[i].seconds * SDL_NS_PER_SECOND);
        CHECK_INT(info.create_time, entries[i].seconds * SDL_NS_PER_SECOND);
        CHECK_INT(info.access_time, entries[i].seconds * SDL_NS_PER_SECOND);
    }

    SDL_JAVA_INTERFACE(nativeQuit)(&java_env, activity);
    remove(apk_path);
}

/* The thread that reads the APK file stops at this position, until the other thread is done or waits for it */
static int stop_position = -1;
static SDL_Semaphore *thread_stopped;
static SDL_Semaphore *other_thread_done;

static void stop_loading_thread(int position)
{
    if (position == stop_position) {
        stop_position = -1;
        SDL_SignalSemaphore(thread_stopped);
        SDL_WaitSemaphoreTimeout(other_thread_done, 300);
    }
}

static int SDLCALL find_asset_thread(void *userdata)
{
    SDL_PathInfo info;

    return Android_JNI_GetAssetPathInfo("levels/two", &info);
}

static SDL_EnumerationResult SDLCALL count_asset(void *userdata, const char *dirname, const char *fname)
{
    ++*(int *)userdata;
    return SDL_ENUM_CONTINUE;
}

static void test_assets_on_two_threads(void)
{
    static const ApkEntry entries[] = {
        { "assets/levels/one", 1, 2024, 1, 15, 12, 34, 56, 0 },
        { "assets/levels/two", 2, 2024, 1, 15, 12, 34, 56, 0 },
        { "assets/levels/three", 3, 2024, 1, 15, 12, 34, 56, 0 }
    };
    int position;

    create_apk("regress_android_core_threads.apk", entries, SDL_arraysize(entries));
    thread_stopped = SDL_CreateSemaphore(0);
    other_thread_done = SDL_CreateSemaphore(0);
    REQUIRE(thread_stopped != NULL && other_thread_done != NULL);

    /* Before SDL opens the file, and after it has read some of the entries */
    for (position = 0; position < 3; ++position) {
        SDL_Thread *thread;
        SDL_PathInfo info;
        int found = 0;
        int count = 0;

        printf("position %d\n", position);
        start_activity();
        num_names_read = 0;
        stop_position = position;
        thread = SDL_CreateThread(find_asset_thread, "loading", NULL);
        REQUIRE(thread != NULL);
        SDL_WaitSemaphore(thread_stopped);

        CHECK(Android_JNI_GetAssetPathInfo("levels/three", &info));
        CHECK(Android_JNI_EnumerateAssetDirectory("levels", count_asset, &count));
        CHECK_INT(count, 3);

        SDL_SignalSemaphore(other_thread_done);
        SDL_WaitThread(thread, &found);
        CHECK_INT(found, 1);
        while (SDL_TryWaitSemaphore(other_thread_done)) {
        }

        SDL_JAVA_INTERFACE(nativeQuit)(&java_env, activity);
    }

    SDL_DestroySemaphore(thread_stopped);
    SDL_DestroySemaphore(other_thread_done);
    remove(apk_path);
}

/* SDL doesn't try again for every asset if it can't read the file */
static void test_missing_package(void)
{
    SDL_PathInfo info;
    int count = 0;

    start_activity();
    SDL_strlcpy(apk_path, "/no/such/file.apk", sizeof(apk_path));

    CHECK(!Android_JNI_GetAssetPathInfo("levels/two", &info));
    CHECK(Android_JNI_EnumerateAssetDirectory("", count_asset, &count));
    CHECK_INT(count, 0);
    CHECK_INT(num_paths_read, 1);

    SDL_JAVA_INTERFACE(nativeQuit)(&java_env, activity);
}

static void test_mutf8_utf8_conversion(void)
{
    /* Standard UTF-8 for "hi 😀 \U0010FFFF café 日本語" */
    static const char utf8_mixed[] =
        "hi \xF0\x9F\x98\x80 \xF4\x8F\xBF\xBF caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
    /* Exact JNI Modified UTF-8 (CESU-8 surrogate pairs for U+1F600 and U+10FFFF) */
    static const char mutf8_mixed[] =
        "hi \xED\xA0\xBD\xED\xB8\x80 \xED\xAF\xBF\xED\xBF\xBF caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
    static const char utf8_embedded_nul[] = { 'a', '\0', 'b', (char)0xF0, (char)0x9F, (char)0x98, (char)0x80, '!' };
    static const char mutf8_embedded_nul[] = { 'a', (char)0xC0, (char)0x80, 'b', (char)0xED, (char)0xA0, (char)0xBD, (char)0xED, (char)0xB8, (char)0x80, '!' };
    static const char invalid_utf8[] = { 'X', (char)0xFF, (char)0xED, (char)0xA0, (char)0x80, (char)0xC0, (char)0xAF, 'Y' };
    char *encoded;
    char *decoded;
    size_t enc_len = 0;
    size_t dec_len = 0;

    /* 1. Fast-path validity checks */
    CHECK(SDL_Android_IsValidMUTF8("plain ASCII 123", 15));
    CHECK(SDL_Android_IsValidMUTF8("caf\xC3\xA9 \xE6\x97\xA5", 9));
    CHECK(!SDL_Android_IsValidMUTF8(utf8_mixed, sizeof(utf8_mixed) - 1));
    CHECK(!SDL_Android_IsValidMUTF8(utf8_embedded_nul, sizeof(utf8_embedded_nul)));
    CHECK(!SDL_Android_IsValidMUTF8(invalid_utf8, sizeof(invalid_utf8)));

    /* 2. Astral supplementary characters round-trip (UTF-8 <-> Modified UTF-8) */
    encoded = SDL_Android_UTF8ToMUTF8(utf8_mixed, sizeof(utf8_mixed) - 1, &enc_len);
    REQUIRE(encoded != NULL);
    CHECK_INT(enc_len, sizeof(mutf8_mixed) - 1);
    CHECK(SDL_memcmp(encoded, mutf8_mixed, enc_len + 1) == 0);

    decoded = SDL_Android_MUTF8ToUTF8(encoded, enc_len, &dec_len);
    REQUIRE(decoded != NULL);
    CHECK_INT(dec_len, sizeof(utf8_mixed) - 1);
    CHECK(SDL_memcmp(decoded, utf8_mixed, dec_len + 1) == 0);
    SDL_free(decoded);
    SDL_free(encoded);

    /* 3. Embedded NUL + astral character round-trip */
    encoded = SDL_Android_UTF8ToMUTF8(utf8_embedded_nul, sizeof(utf8_embedded_nul), &enc_len);
    REQUIRE(encoded != NULL);
    CHECK_INT(enc_len, sizeof(mutf8_embedded_nul));
    CHECK(SDL_memcmp(encoded, mutf8_embedded_nul, enc_len) == 0);
    CHECK(encoded[enc_len] == '\0');

    decoded = SDL_Android_MUTF8ToUTF8(encoded, enc_len, &dec_len);
    REQUIRE(decoded != NULL);
    CHECK_INT(dec_len, sizeof(utf8_embedded_nul));
    CHECK(SDL_memcmp(decoded, utf8_embedded_nul, dec_len) == 0);
    SDL_free(decoded);
    SDL_free(encoded);

    /* 4. Malformed / overlong / lone-surrogate UTF-8 is sanitized to U+FFFD so ART CheckJNI never aborts */
    encoded = SDL_Android_UTF8ToMUTF8(invalid_utf8, sizeof(invalid_utf8), &enc_len);
    REQUIRE(encoded != NULL);
    CHECK(SDL_Android_IsValidMUTF8(encoded, enc_len));
    CHECK(encoded[0] == 'X');
    CHECK(encoded[enc_len - 1] == 'Y');
    CHECK(SDL_strstr(encoded, "\xEF\xBF\xBD") != NULL);
    SDL_free(encoded);

    /* 5. End-to-end JNI boundary checks through SDL_android.c */
    start_activity();

    /* nativeGetHint receives MUTF-8 name from Java and returns MUTF-8 value to Java */
    REQUIRE(SDL_SetHint("SDL_TEST_EMOJI_\xF0\x9F\x98\x80", "val_\xF0\x9F\x98\x80"));
    {
        jstring jval = SDL_JAVA_INTERFACE(nativeGetHint)(&java_env, activity, (jstring)"SDL_TEST_EMOJI_\xED\xA0\xBD\xED\xB8\x80");
        REQUIRE(jval != NULL);
        CHECK(SDL_strcmp((const char *)jval, "val_\xED\xA0\xBD\xED\xB8\x80") == 0);
    }
    SDL_ResetHint("SDL_TEST_EMOJI_\xF0\x9F\x98\x80");

    /* Android_JNI_OpenFileDescriptor converts standard UTF-8 URI to Modified UTF-8 before passing to Java */
    descriptor = 77;
    CHECK_INT(Android_JNI_OpenFileDescriptor("content://tree#\xF0\x9F\x98\x80.txt", "rb"), 77);
    CHECK(SDL_strcmp(last_open_uri, "content://tree#\xED\xA0\xBD\xED\xB8\x80.txt") == 0);

    /* Android_JNI_EnumerateContentDirectory converts Modified UTF-8 filenames from Java to standard UTF-8 */
    {
        const char *mutf8_items[1] = { "doc_\xED\xA0\xBD\xED\xB8\x80.dat" };
        EnumCapture cap;

        return_null_children_array = false;
        fake_children_array.length = 1;
        fake_children_array.items = mutf8_items;
        SDL_zero(cap);
        cap.stop_after = SDL_ENUM_CONTINUE;
        CHECK(Android_JNI_EnumerateContentDirectory("content://auth/tree/root#", capture_content_cb, &cap));
        CHECK_INT(cap.count, 1);
        CHECK(SDL_strcmp(cap.names[0], "doc_\xF0\x9F\x98\x80.dat") == 0);
    }

    CHECK_INT(SDL_GetAtomicInt(&num_local_frames), 0);
    SDL_JAVA_INTERFACE(nativeQuit)(&java_env, activity);
}

static const RegressionCase cases[] = {
    { "asset_times", test_asset_times },
    { "assets_on_two_threads", test_assets_on_two_threads },
    { "content_uri_normalization", test_content_uri_normalization },
    { "content_enumerate_and_info", test_content_enumerate_and_info },
    { "missing_package", test_missing_package },
    { "mutf8_utf8_conversion", test_mutf8_utf8_conversion },
    { "open_file_descriptor", test_open_file_descriptor },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
