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

#include "../../../src/core/android/SDL_android.c"

#include "../regression.h"

struct _jmethodID
{
    char name[48];
};

static struct _jmethodID java_methods[64];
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
static jthrowable pending_exception;
static int descriptor;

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

static jobject JavaCallObjectMethod(JNIEnv *env, jobject object, jmethodID method, ...)
{
    CHECK_NO_EXCEPTION();
    if (SDL_strcmp(method->name, "getPackageResourcePath") == 0) {
        return apk_path;
    } else if (SDL_strcmp(method->name, "getName") == 0) {
        return exception_class_name;
    } else if (SDL_strcmp(method->name, "getMessage") == 0) {
        return object;
    }
    return NULL;
}

static jobject JavaCallStaticObjectMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    CHECK_NO_EXCEPTION();
    return activity;
}

static jint JavaCallStaticIntMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    va_list args;
    const char *uri;

    CHECK_NO_EXCEPTION();
    CHECK(SDL_strcmp(method->name, "openFileDescriptor") == 0);
    va_start(args, method);
    uri = (const char *)va_arg(args, jstring);
    va_end(args);

    if (SDL_strcmp(uri, "content://denied") == 0) {
        pending_exception = security_exception;
        return 0;
    }
    return descriptor;
}

static jstring JavaNewStringUTF(JNIEnv *env, const char *chars)
{
    CHECK_NO_EXCEPTION();
    return (jstring)chars;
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
    java_functions.GetStaticMethodID = JavaGetMethodID;
    java_functions.CallObjectMethod = JavaCallObjectMethod;
    java_functions.CallStaticObjectMethod = JavaCallStaticObjectMethod;
    java_functions.CallStaticIntMethod = JavaCallStaticIntMethod;
    java_functions.NewStringUTF = JavaNewStringUTF;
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
    CHECK_INT(Android_JNI_OpenFileDescriptor("content://file", "rb"), 42);
    CHECK(*SDL_GetError() == '\0');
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

static const RegressionCase cases[] = {
    { "asset_times", test_asset_times },
    { "open_file_descriptor", test_open_file_descriptor },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
