/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Host-compiled regression tests for Android JNI messagebox, activity recreation,
 * and onDestroy lifecycle behavior (#26, #27, #39). */

#include "SDL_internal.h"

#undef SDL_PLATFORM_LINUX
#define SDL_PLATFORM_ANDROID 1
#define SDL_VIDEO_DRIVER_ANDROID 1
#define SDL_AUDIO_DRIVER_OPENSLES 1
#define SDL_AUDIO_DRIVER_AAUDIO 1
#undef SDL_VIDEO_OPENGL_EGL
#define SDL_AUDIO_DISABLED 1
#define SDL_DIALOG_DISABLED 1
#define SDL_HAPTIC_DISABLED 1
#define SDL_HIDAPI_DISABLED 1
#define SDL_JOYSTICK_DISABLED 1
#define SDL_POWER_DISABLED 1

/* Avoid symbol clashes with SDL3-static's non-Android stubs */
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
#define SDL_GetAndroidActivity             Lifecycle_GetAndroidActivity
#define SDL_GetAndroidCachePath            Lifecycle_GetAndroidCachePath
#define SDL_GetAndroidExternalStoragePath  Lifecycle_GetAndroidExternalStoragePath
#define SDL_GetAndroidExternalStorageState Lifecycle_GetAndroidExternalStorageState
#define SDL_GetAndroidInternalStoragePath  Lifecycle_GetAndroidInternalStoragePath
#define SDL_GetAndroidJNIEnv               Lifecycle_GetAndroidJNIEnv
#define SDL_GetAndroidSDKVersion           Lifecycle_GetAndroidSDKVersion
#define SDL_IsChromebook                   Lifecycle_IsChromebook
#define SDL_IsDeXMode                      Lifecycle_IsDeXMode
#define SDL_IsGooglePlayOnPC               Lifecycle_IsGooglePlayOnPC
#define SDL_RequestAndroidPermission       Lifecycle_RequestAndroidPermission
#define SDL_SendAndroidBackButton          Lifecycle_SendAndroidBackButton
#define SDL_SendAndroidMessage             Lifecycle_SendAndroidMessage
#define SDL_ShowAndroidToast               Lifecycle_ShowAndroidToast

#define SDL_ANDROID_EXTERNAL_STORAGE_READ  0x01
#define SDL_ANDROID_EXTERNAL_STORAGE_WRITE 0x02
typedef void (SDLCALL *SDL_RequestAndroidPermissionCallback)(void *userdata, const char *permission, bool granted);

#include "../../../src/core/android/SDL_android.c"
#include "../../../src/video/android/SDL_androidevents.c"
#include "../../../src/video/android/SDL_androidwindow.c"

#include "../regression.h"

/* Globals normally defined in SDL_androidvideo.c */
int Android_SurfaceWidth = 640;
int Android_SurfaceHeight = 480;
float Android_ScreenDensity = 1.0f;
int Android_SafeInsetLeft = 0;
int Android_SafeInsetRight = 0;
int Android_SafeInsetTop = 0;
int Android_SafeInsetBottom = 0;

/* Audio pause/resume call counters for #39 */
static int opensles_pause_calls;
static int opensles_resume_calls;
static int aaudio_pause_calls;
static int aaudio_resume_calls;

void OPENSLES_PauseDevices(void) { ++opensles_pause_calls; }
void OPENSLES_ResumeDevices(void) { ++opensles_resume_calls; }
void AAUDIO_PauseDevices(void) { ++aaudio_pause_calls; }
void AAUDIO_ResumeDevices(void) { ++aaudio_resume_calls; }

/* Thread-marshaling instrumentation for #33 */
static SDL_ThreadID marshal_expected_tid;
static int marshal_wrong_thread_calls;
static int marshal_keydown_calls;
static int marshal_keyup_calls;
static int marshal_touch_calls;
static int marshal_mouse_calls;
static int marshal_pen_calls;
static int marshal_resolution_calls;
static int marshal_orientation_calls;
static int marshal_insets_calls;
static int marshal_darkmode_calls;
static SDL_DisplayOrientation marshal_last_orientation;

static void MarshalRecordCall(int *counter)
{
    if (marshal_expected_tid != 0 && SDL_GetCurrentThreadID() != marshal_expected_tid) {
        ++marshal_wrong_thread_calls;
    }
    ++(*counter);
}

/* Minimal Android video stubs */
void Android_SetScreenResolution(int sw, int sh, int dw, int dh, float density, float rate)
{
    (void)dw; (void)dh; (void)rate;
    MarshalRecordCall(&marshal_resolution_calls);
    Android_SurfaceWidth = sw;
    Android_SurfaceHeight = sh;
    Android_ScreenDensity = density;
}
void Android_SetScreenHDRHeadroom(float headroom) { (void)headroom; }
void Android_SetFormat(int wanted, int got) { (void)wanted; (void)got; }
void Android_SetOrientation(SDL_DisplayOrientation orientation)
{
    MarshalRecordCall(&marshal_orientation_calls);
    marshal_last_orientation = orientation;
}
void Android_SendResize(SDL_Window *window) { (void)window; }
void Android_SetWindowSafeAreaInsets(int l, int r, int t, int b)
{
    MarshalRecordCall(&marshal_insets_calls);
    Android_SafeInsetLeft = l;
    Android_SafeInsetRight = r;
    Android_SafeInsetTop = t;
    Android_SafeInsetBottom = b;
}
void Android_SetDarkMode(bool enabled)
{
    (void)enabled;
    MarshalRecordCall(&marshal_darkmode_calls);
}
void Android_OnKeyDown(int keycode)
{
    (void)keycode;
    MarshalRecordCall(&marshal_keydown_calls);
}
void Android_OnKeyUp(int keycode)
{
    (void)keycode;
    MarshalRecordCall(&marshal_keyup_calls);
}
void Android_RestoreScreenKeyboard(SDL_VideoDevice *_this, SDL_Window *window) { (void)_this; (void)window; }
SDL_TouchID Android_ConvertJavaTouchID(int touch_device_id) { return (SDL_TouchID)touch_device_id; }
void Android_OnTouch(SDL_Window *window, int touch_device_id_in, int pointer_finger_id_in, int action, float x, float y, float p)
{
    (void)window; (void)touch_device_id_in; (void)pointer_finger_id_in; (void)action; (void)x; (void)y; (void)p;
    MarshalRecordCall(&marshal_touch_calls);
}
void Android_OnMouse(SDL_Window *window, int state, int action, float x, float y, bool relative)
{
    (void)window; (void)state; (void)action; (void)x; (void)y; (void)relative;
    MarshalRecordCall(&marshal_mouse_calls);
}
void Android_OnPen(SDL_Window *window, int pen_id_in, SDL_PenDeviceType device_type, int button, int action, float x, float y, float p)
{
    (void)window; (void)pen_id_in; (void)device_type; (void)button; (void)action; (void)x; (void)y; (void)p;
    MarshalRecordCall(&marshal_pen_calls);
}

/* Fake NDK / Asset / System property stubs */
struct ANativeWindow
{
    int refcount;
};

static struct ANativeWindow fake_native_window;

ANativeWindow *ANativeWindow_fromSurface(JNIEnv *env, jobject surface)
{
    (void)env;
    if (!surface) {
        return NULL;
    }
    ++fake_native_window.refcount;
    return &fake_native_window;
}

void ANativeWindow_release(ANativeWindow *window)
{
    if (window) {
        --window->refcount;
    }
}

int32_t ANativeWindow_getWidth(ANativeWindow *window)
{
    (void)window;
    return Android_SurfaceWidth;
}

int32_t ANativeWindow_getHeight(ANativeWindow *window)
{
    (void)window;
    return Android_SurfaceHeight;
}

AAssetManager *AAssetManager_fromJava(JNIEnv *env, jobject assetManager) { (void)env; (void)assetManager; return NULL; }
AAsset *AAssetManager_open(AAssetManager *mgr, const char *filename, int mode) { (void)mgr; (void)filename; (void)mode; return NULL; }
void AAsset_close(AAsset *asset) { (void)asset; }
int64_t AAsset_getLength64(AAsset *asset) { (void)asset; return -1; }
int64_t AAsset_seek64(AAsset *asset, int64_t offset, int whence) { (void)asset; (void)offset; (void)whence; return -1; }
int AAsset_read(AAsset *asset, void *buf, size_t count) { (void)asset; (void)buf; (void)count; return -1; }
int __system_property_get(const char *name, char *value) { (void)name; (void)value; return 0; }

/* Fake JNI runtime */
struct _jmethodID
{
    char name[64];
};

static struct _jmethodID jni_methods[96];
static struct JNINativeInterface jni_funcs;
static struct JNIInvokeInterface jvm_funcs;
static JNIEnv fake_env = &jni_funcs;
static JavaVM fake_vm = &jvm_funcs;

static char fake_activity[] = "SDLActivity";
static char fake_surface[] = "Surface";
static char fake_string_class[] = "java/lang/String";
static char fake_exception[] = "android.view.WindowManager$BadTokenException";
static char fake_int_array[] = "int[]";
static char fake_obj_array[] = "Object[]";

static jthrowable fake_pending_exception;
static bool fake_null_context;
static bool fake_throw_on_get_context;
static bool fake_missing_messagebox_method;
static bool fake_throw_on_messagebox;
static jint fake_messagebox_return;
static SDL_AtomicInt fake_surface_available;
static int fake_live_local_refs;

static jint FakeAttachCurrentThread(JavaVM *vm, JNIEnv **env, void *args) { (void)vm; (void)args; *env = &fake_env; return JNI_OK; }
static jint FakeDetachCurrentThread(JavaVM *vm) { (void)vm; return JNI_OK; }
static jint FakeGetEnv(JavaVM *vm, void **env, jint version) { (void)vm; (void)version; *env = &fake_env; return JNI_OK; }

static jclass FakeFindClass(JNIEnv *env, const char *name)
{
    (void)env;
    CHECK(fake_pending_exception == NULL);
    ++fake_live_local_refs;
    if (SDL_strcmp(name, "java/lang/String") == 0) {
        return fake_string_class;
    }
    return fake_activity;
}

static jthrowable FakeExceptionOccurred(JNIEnv *env) { (void)env; return fake_pending_exception; }
static void FakeExceptionClear(JNIEnv *env) { (void)env; fake_pending_exception = NULL; }
static jboolean FakeExceptionCheck(JNIEnv *env) { (void)env; return fake_pending_exception != NULL; }
static jint FakePushLocalFrame(JNIEnv *env, jint capacity) { (void)env; (void)capacity; return 0; }
static jobject FakePopLocalFrame(JNIEnv *env, jobject result) { (void)env; return result; }
static jobject FakeNewGlobalRef(JNIEnv *env, jobject object) { (void)env; CHECK(fake_pending_exception == NULL); return object; }
static void FakeDeleteGlobalRef(JNIEnv *env, jobject object) { (void)env; (void)object; }
static void FakeDeleteLocalRef(JNIEnv *env, jobject object)
{
    (void)env;
    if (object) {
        --fake_live_local_refs;
    }
}

static jclass FakeGetObjectClass(JNIEnv *env, jobject object)
{
    (void)env;
    CHECK(fake_pending_exception == NULL);
    REQUIRE(object != NULL);
    ++fake_live_local_refs;
    return object;
}

static jmethodID FakeGetMethodID(JNIEnv *env, jclass cls, const char *name, const char *sig)
{
    int i;
    (void)env; (void)cls; (void)sig;
    CHECK(fake_pending_exception == NULL);
    if (fake_missing_messagebox_method && SDL_strcmp(name, "messageboxShowMessageBox") == 0) {
        return NULL;
    }
    for (i = 0; i < (int)SDL_arraysize(jni_methods); ++i) {
        if (!jni_methods[i].name[0] || SDL_strcmp(jni_methods[i].name, name) == 0) {
            SDL_strlcpy(jni_methods[i].name, name, sizeof(jni_methods[i].name));
            return &jni_methods[i];
        }
    }
    return NULL;
}

static jobject FakeCallStaticObjectMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    (void)env; (void)cls;
    CHECK(fake_pending_exception == NULL);
    if (SDL_strcmp(method->name, "getContext") == 0) {
        if (fake_throw_on_get_context) {
            fake_pending_exception = fake_exception;
            return NULL;
        }
        if (fake_null_context) {
            return NULL;
        }
        ++fake_live_local_refs;
        return fake_activity;
    }
    if (SDL_strcmp(method->name, "getNativeSurface") == 0) {
        if (SDL_GetAtomicInt(&fake_surface_available) != 0) {
            ++fake_live_local_refs;
            return fake_surface;
        }
        return NULL;
    }
    return NULL;
}

static jboolean FakeCallStaticBooleanMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    (void)env; (void)cls; (void)method;
    CHECK(fake_pending_exception == NULL);
    return JNI_TRUE;
}

static jint FakeCallStaticIntMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    (void)env; (void)cls; (void)method;
    CHECK(fake_pending_exception == NULL);
    return 0;
}

static void FakeCallStaticVoidMethod(JNIEnv *env, jclass cls, jmethodID method, ...)
{
    (void)env; (void)cls; (void)method;
    CHECK(fake_pending_exception == NULL);
}

static jint FakeCallIntMethod(JNIEnv *env, jobject obj, jmethodID method, ...)
{
    (void)env;
    CHECK(fake_pending_exception == NULL);
    REQUIRE(obj != NULL);
    if (SDL_strcmp(method->name, "messageboxShowMessageBox") == 0) {
        if (fake_throw_on_messagebox) {
            fake_pending_exception = fake_exception;
            return -1;
        }
        return fake_messagebox_return;
    }
    return 0;
}

static jstring FakeNewStringUTF(JNIEnv *env, const char *chars)
{
    (void)env;
    CHECK(fake_pending_exception == NULL);
    if (!chars) {
        return NULL;
    }
    ++fake_live_local_refs;
    return (jstring)chars;
}

static jsize FakeGetStringUTFLength(JNIEnv *env, jstring s) { (void)env; return s ? (jsize)SDL_strlen((const char *)s) : 0; }
static const char *FakeGetStringUTFChars(JNIEnv *env, jstring s, jboolean *is_copy) { (void)env; (void)is_copy; return (const char *)s; }
static void FakeReleaseStringUTFChars(JNIEnv *env, jstring s, const char *c) { (void)env; (void)s; (void)c; }

static jintArray FakeNewIntArray(JNIEnv *env, jsize length)
{
    (void)env; (void)length;
    CHECK(fake_pending_exception == NULL);
    ++fake_live_local_refs;
    return fake_int_array;
}

static void FakeSetIntArrayRegion(JNIEnv *env, jintArray array, jsize start, jsize len, const jint *vals)
{
    (void)env; (void)array; (void)start; (void)len; (void)vals;
    CHECK(fake_pending_exception == NULL);
}

static jobjectArray FakeNewObjectArray(JNIEnv *env, jsize length, jclass cls, jobject initial)
{
    (void)env; (void)length; (void)cls; (void)initial;
    CHECK(fake_pending_exception == NULL);
    ++fake_live_local_refs;
    return fake_obj_array;
}

static void FakeSetObjectArrayElement(JNIEnv *env, jobjectArray array, jsize index, jobject val)
{
    (void)env; (void)array; (void)index; (void)val;
    CHECK(fake_pending_exception == NULL);
}

static jint FakeRegisterNatives(JNIEnv *env, jclass cls, const JNINativeMethod *methods, jint count)
{
    (void)env; (void)cls; (void)methods; (void)count;
    return JNI_OK;
}

static void init_fake_android(void)
{
    SDL_zero(jni_funcs);
    SDL_zero(jvm_funcs);
    SDL_zeroa(jni_methods);
    SDL_zero(fake_native_window);
    fake_pending_exception = NULL;
    fake_null_context = false;
    fake_throw_on_get_context = false;
    fake_missing_messagebox_method = false;
    fake_throw_on_messagebox = false;
    fake_messagebox_return = 0;
    SDL_SetAtomicInt(&fake_surface_available, 0);
    fake_live_local_refs = 0;
    opensles_pause_calls = 0;
    opensles_resume_calls = 0;
    aaudio_pause_calls = 0;
    aaudio_resume_calls = 0;

    jvm_funcs.AttachCurrentThread = FakeAttachCurrentThread;
    jvm_funcs.DetachCurrentThread = FakeDetachCurrentThread;
    jvm_funcs.GetEnv = FakeGetEnv;

    jni_funcs.FindClass = FakeFindClass;
    jni_funcs.ExceptionOccurred = FakeExceptionOccurred;
    jni_funcs.ExceptionClear = FakeExceptionClear;
    jni_funcs.ExceptionCheck = FakeExceptionCheck;
    jni_funcs.PushLocalFrame = FakePushLocalFrame;
    jni_funcs.PopLocalFrame = FakePopLocalFrame;
    jni_funcs.NewGlobalRef = FakeNewGlobalRef;
    jni_funcs.DeleteGlobalRef = FakeDeleteGlobalRef;
    jni_funcs.DeleteLocalRef = FakeDeleteLocalRef;
    jni_funcs.GetObjectClass = FakeGetObjectClass;
    jni_funcs.GetMethodID = FakeGetMethodID;
    jni_funcs.GetStaticMethodID = FakeGetMethodID;
    jni_funcs.CallStaticObjectMethod = FakeCallStaticObjectMethod;
    jni_funcs.CallStaticBooleanMethod = FakeCallStaticBooleanMethod;
    jni_funcs.CallStaticIntMethod = FakeCallStaticIntMethod;
    jni_funcs.CallStaticVoidMethod = FakeCallStaticVoidMethod;
    jni_funcs.CallIntMethod = FakeCallIntMethod;
    jni_funcs.NewStringUTF = FakeNewStringUTF;
    jni_funcs.GetStringUTFLength = FakeGetStringUTFLength;
    jni_funcs.GetStringUTFChars = FakeGetStringUTFChars;
    jni_funcs.ReleaseStringUTFChars = FakeReleaseStringUTFChars;
    jni_funcs.NewIntArray = FakeNewIntArray;
    jni_funcs.SetIntArrayRegion = FakeSetIntArrayRegion;
    jni_funcs.NewObjectArray = FakeNewObjectArray;
    jni_funcs.SetObjectArrayElement = FakeSetObjectArrayElement;
    jni_funcs.RegisterNatives = FakeRegisterNatives;

    mJavaVM = &fake_vm;
    SDL_JAVA_INTERFACE(nativeSetupJNI)(&fake_env, fake_activity);
    fake_live_local_refs = 0;
}

/* Android_JNI_ShowMessageBox must fail cleanly without crashing or leaking JNI refs when
 * Activity context is NULL (e.g., during SDL_AppQuit), missing the method, throwing BadTokenException,
 * or returning -1 (#26). */
static void test_messagebox_null_context_and_exception(void)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 42, "OK" }
    };
    SDL_MessageBoxData data;
    int button_id = -99;

    init_fake_android();
    SDL_zero(data);
    data.flags = SDL_MESSAGEBOX_ERROR;
    data.title = "Fatal Error";
    data.message = "Something went wrong during quit";
    data.numbuttons = 1;
    data.buttons = buttons;

    /* 1. NULL Activity context (typical during SDL_AppQuit after Activity teardown) */
    fake_null_context = true;
    CHECK(!Android_JNI_ShowMessageBox(&data, &button_id));
    CHECK(fake_pending_exception == NULL);
    CHECK_INT(fake_live_local_refs, 0);
    fake_null_context = false;

    /* 2. Exception thrown by getContext() */
    fake_throw_on_get_context = true;
    CHECK(!Android_JNI_ShowMessageBox(&data, &button_id));
    CHECK(fake_pending_exception == NULL);
    CHECK_INT(fake_live_local_refs, 0);
    fake_throw_on_get_context = false;

    /* 3. Non-SDLActivity context missing messageboxShowMessageBox */
    fake_missing_messagebox_method = true;
    CHECK(!Android_JNI_ShowMessageBox(&data, &button_id));
    CHECK(fake_pending_exception == NULL);
    CHECK_INT(fake_live_local_refs, 0);
    fake_missing_messagebox_method = false;

    /* 4. Java throws WindowManager.BadTokenException during messageboxShowMessageBox */
    fake_throw_on_messagebox = true;
    CHECK(!Android_JNI_ShowMessageBox(&data, &button_id));
    CHECK(fake_pending_exception == NULL);
    CHECK_INT(fake_live_local_refs, 0);
    fake_throw_on_messagebox = false;

    /* 5. Java returns -1 (activity isFinishing/isDestroyed) when no button uses ID -1 */
    fake_messagebox_return = -1;
    CHECK(!Android_JNI_ShowMessageBox(&data, &button_id));
    CHECK_INT(fake_live_local_refs, 0);

    /* 6. Normal success path returns true, sets button_id, and leaks zero local refs */
    fake_messagebox_return = 42;
    CHECK(Android_JNI_ShowMessageBox(&data, &button_id));
    CHECK_INT(button_id, 42);
    CHECK_INT(fake_live_local_refs, 0);

    SDL_JAVA_INTERFACE(nativeQuit)(&fake_env, fake_activity);
}

static int SDLCALL surface_ready_worker(void *userdata)
{
    (void)userdata;
    SDL_Delay(40);
    Android_SetScreenResolution(1280, 720, 1280, 720, 2.0f, 60.0f);
    SDL_SetAtomicInt(&fake_surface_available, 1);
    SDL_JAVA_INTERFACE(onNativeSurfaceCreated)(&fake_env, fake_activity);
    SDL_JAVA_INTERFACE(onNativeSurfaceChanged)(&fake_env, fake_activity);
    return 0;
}

static int SDLCALL destroy_during_window_wait_worker(void *userdata)
{
    (void)userdata;
    SDL_Delay(30);
    SDL_JAVA_INTERFACE(nativeSendQuit)(&fake_env, fake_activity);
    return 0;
}

/* Android_CreateWindow() must wait for a replacement SDLSurface arriving during Activity
 * recreation (SDL_ANDROID_ALLOW_RECREATE_ACTIVITY=1), and abort promptly on activity destroy (#27). */
static void test_create_window_waits_for_recreated_surface(void)
{
    SDL_Window *window;
    SDL_Thread *worker;
    Uint64 start_ms, elapsed_ms;

    /* Case 1: Surface arrives asynchronously 40ms after Android_CreateWindow() begins */
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    init_fake_android();
    Android_InitEvents();
    Android_Window = NULL;
    Android_SurfaceWidth = 640;
    Android_SurfaceHeight = 480;
    SDL_SetAtomicInt(&fake_surface_available, 0);

    window = SDL_CreateWindow("android", 640, 480, 0);
    REQUIRE(window != NULL);

    worker = SDL_CreateThread(surface_ready_worker, "SurfaceReady", NULL);
    REQUIRE(worker != NULL);
    CHECK(Android_CreateWindow(SDL_GetVideoDevice(), window, 0));
    SDL_WaitThread(worker, NULL);

    CHECK(Android_Window == window);
    CHECK_INT(window->w, 1280);
    CHECK_INT(window->h, 720);
    CHECK_INT(fake_native_window.refcount, 1);
    CHECK(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL) == &fake_native_window);

    Android_DestroyWindow(SDL_GetVideoDevice(), window);
    CHECK(Android_Window == NULL);
    CHECK_INT(fake_native_window.refcount, 0);
    SDL_DestroyWindow(window);
    Android_QuitEvents();
    SDL_JAVA_INTERFACE(nativeQuit)(&fake_env, fake_activity);
    SDL_Quit();

    /* Case 2: Activity destroyed while waiting for surface must abort promptly instead of timing out */
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    init_fake_android();
    Android_InitEvents();
    Android_Window = NULL;
    SDL_SetAtomicInt(&fake_surface_available, 0);

    window = SDL_CreateWindow("android", 640, 480, 0);
    REQUIRE(window != NULL);

    worker = SDL_CreateThread(destroy_during_window_wait_worker, "DestroyWait", NULL);
    REQUIRE(worker != NULL);
    start_ms = SDL_GetTicks();
    CHECK(!Android_CreateWindow(SDL_GetVideoDevice(), window, 0));
    elapsed_ms = SDL_GetTicks() - start_ms;
    SDL_WaitThread(worker, NULL);

    CHECK(elapsed_ms < 1000);
    CHECK(Android_Window == NULL);
    CHECK(Android_IsDestroyed());
    SDL_DestroyWindow(window);
    Android_QuitEvents();
    SDL_JAVA_INTERFACE(nativeQuit)(&fake_env, fake_activity);
    SDL_Quit();
}

static int SDLCALL destroy_while_paused_worker(void *userdata)
{
    (void)userdata;
    SDL_Delay(20);
    SDL_JAVA_INTERFACE(nativeSendQuit)(&fake_env, fake_activity);
    return 0;
}

static bool SDLCALL terminating_event_watch(void *userdata, SDL_Event *event)
{
    bool *saw_terminating = (bool *)userdata;
    if (event->type == SDL_EVENT_TERMINATING) {
        *saw_terminating = true;
    }
    return true;
}

/* Android_OnDestroy() while paused must not call Android_ResumeAudio() (which can stall
 * restarting AAudio/OpenSLES streams during Android's tight onDestroy window), must flush
 * stale events, and must deliver SDL_EVENT_QUIT and SDL_EVENT_TERMINATING promptly (#39). */
static void test_destroy_while_paused_skips_audio_resume_and_delivers_quit(void)
{
    SDL_Event ev;
    SDL_Thread *worker;
    bool saw_quit = false;
    bool saw_terminating = false;
    bool saw_stale_user = false;

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    REQUIRE(SDL_AddEventWatch(terminating_event_watch, &saw_terminating));
    init_fake_android();
    Android_InitEvents();

    /* Pause the app first (this pauses OpenSLES + AAudio when SDL_HINT_ANDROID_BLOCK_ON_PAUSE is true) */
    SDL_JAVA_INTERFACE(nativePause)(&fake_env, fake_activity);
    Android_PumpEvents(0);
    CHECK_INT(opensles_pause_calls, 1);
    CHECK_INT(aaudio_pause_calls, 1);
    CHECK_INT(opensles_resume_calls, 0);
    CHECK_INT(aaudio_resume_calls, 0);

    /* Push a stale event to confirm Android_OnDestroy flushes pre-destroy events */
    SDL_zero(ev);
    ev.type = SDL_EVENT_USER;
    CHECK(SDL_PushEvent(&ev));

    /* Block in paused Android_PumpEvents and deliver nativeSendQuit() from another thread */
    worker = SDL_CreateThread(destroy_while_paused_worker, "DestroyPaused", NULL);
    REQUIRE(worker != NULL);
    Android_PumpEvents(0);
    SDL_WaitThread(worker, NULL);

    CHECK(Android_IsDestroyed());
    CHECK_INT(opensles_resume_calls, 0);
    CHECK_INT(aaudio_resume_calls, 0);

    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) {
            saw_quit = true;
        } else if (ev.type == SDL_EVENT_USER) {
            saw_stale_user = true;
        }
    }
    CHECK(saw_quit);
    CHECK(saw_terminating);
    CHECK(!saw_stale_user);

    SDL_RemoveEventWatch(terminating_event_watch, &saw_terminating);
    Android_QuitEvents();
    SDL_JAVA_INTERFACE(nativeQuit)(&fake_env, fake_activity);
    SDL_Quit();
}

/* Re-creating an Activity after a prior instance queued nativeSendQuit() must clear any
 * unconsumed SDL_ANDROID_LIFECYCLE_DESTROY event and clean up prior JNI/lifecycle objects
 * in nativeSetupJNI() so the new Activity is not immediately killed on its first wake (#27). */
static void test_recreated_activity_clears_stale_destroy_event(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    init_fake_android();
    Android_InitEvents();

    /* Simulate prior Activity sending nativeSendQuit() whose thread exited without pumping it */
    SDL_JAVA_INTERFACE(nativeSendQuit)(&fake_env, fake_activity);

    /* Recreate Activity: nativeSetupJNI() + Android_InitEvents() */
    SDL_JAVA_INTERFACE(nativeSetupJNI)(&fake_env, fake_activity);
    Android_QuitEvents();
    Android_InitEvents();

    /* First wake event on the recreated Activity must NOT pop a stale DESTROY event */
    Android_SendLifecycleEvent(SDL_ANDROID_LIFECYCLE_WAKE);
    Android_PumpEvents(0);
    CHECK(!Android_IsDestroyed());

    Android_QuitEvents();
    SDL_JAVA_INTERFACE(nativeQuit)(&fake_env, fake_activity);
    SDL_Quit();
}

typedef struct MarshalWatchState
{
    SDL_ThreadID main_tid;
    int wrong_thread_events;
    int drop_file_events;
    int drop_complete_events;
    int text_input_events;
    int locale_events;
    int clipboard_events;
    int focus_events;
    int kbd_shown_events;
    int kbd_hidden_events;
    char last_drop_file[64];
    char last_text[64];
} MarshalWatchState;

static bool SDLCALL marshal_event_watch(void *userdata, SDL_Event *event)
{
    MarshalWatchState *st = (MarshalWatchState *)userdata;
    if (SDL_GetCurrentThreadID() != st->main_tid) {
        ++st->wrong_thread_events;
    }
    switch (event->type) {
    case SDL_EVENT_DROP_FILE:
        ++st->drop_file_events;
        if (event->drop.data) {
            SDL_strlcpy(st->last_drop_file, event->drop.data, sizeof(st->last_drop_file));
        }
        break;
    case SDL_EVENT_DROP_COMPLETE:
        ++st->drop_complete_events;
        break;
    case SDL_EVENT_TEXT_INPUT:
        ++st->text_input_events;
        if (event->text.text) {
            SDL_strlcpy(st->last_text, event->text.text, sizeof(st->last_text));
        }
        break;
    case SDL_EVENT_LOCALE_CHANGED:
        ++st->locale_events;
        break;
    case SDL_EVENT_CLIPBOARD_UPDATE:
        ++st->clipboard_events;
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        ++st->focus_events;
        break;
    case SDL_EVENT_SCREEN_KEYBOARD_SHOWN:
        ++st->kbd_shown_events;
        break;
    case SDL_EVENT_SCREEN_KEYBOARD_HIDDEN:
        ++st->kbd_hidden_events;
        break;
    default:
        break;
    }
    return true;
}

typedef struct FakeUIThreadState
{
    bool ui_was_main_thread;
} FakeUIThreadState;

static int SDLCALL fake_android_ui_callbacks_worker(void *userdata)
{
    FakeUIThreadState *st = (FakeUIThreadState *)userdata;
    st->ui_was_main_thread = SDL_IsMainThread();

    SDL_JAVA_INTERFACE(nativeSetScreenResolution)(&fake_env, fake_activity, 1920, 1080, 1920, 1080, 2.5f, 120.0f);
    SDL_JAVA_INTERFACE(nativeSetNaturalOrientation)(&fake_env, fake_activity, SDL_ORIENTATION_LANDSCAPE);
    SDL_JAVA_INTERFACE(onNativeRotationChanged)(&fake_env, fake_activity, 0);
    SDL_JAVA_INTERFACE(onNativeInsetsChanged)(&fake_env, fake_activity, 10, 20, 30, 40);
    SDL_JAVA_INTERFACE(onNativeDarkModeChanged)(&fake_env, fake_activity, JNI_TRUE);
    SDL_JAVA_INTERFACE(onNativeKeyDown)(&fake_env, fake_activity, 29);
    SDL_JAVA_INTERFACE(onNativeKeyUp)(&fake_env, fake_activity, 29);
    SDL_JAVA_INTERFACE(onNativeTouch)(&fake_env, fake_activity, 1, 0, 0, 0.5f, 0.5f, 1.0f);
    SDL_JAVA_INTERFACE(onNativeMouse)(&fake_env, fake_activity, 1, 0, 100.0f, 200.0f, JNI_FALSE);
    SDL_JAVA_INTERFACE(onNativePen)(&fake_env, fake_activity, 7, 1, 1, 0, 10.0f, 20.0f, 0.75f);
    SDL_JAVA_INTERFACE(onNativeDropFile)(&fake_env, fake_activity, (jstring)"/sdcard/dropped.png");
    SDL_JAVA_INTERFACE_INPUT_CONNECTION(nativeCommitText)(&fake_env, fake_activity, (jstring)"hello-android", 1);
    SDL_JAVA_INTERFACE(onNativeClipboardChanged)(&fake_env, fake_activity);
    SDL_JAVA_INTERFACE(onNativeLocaleChanged)(&fake_env, fake_activity);
    SDL_JAVA_INTERFACE(nativeFocusChanged)(&fake_env, fake_activity, JNI_FALSE);
    SDL_JAVA_INTERFACE(nativeFocusChanged)(&fake_env, fake_activity, JNI_TRUE);
    SDL_JAVA_INTERFACE(onNativeScreenKeyboardShown)(&fake_env, fake_activity);
    SDL_JAVA_INTERFACE(onNativeScreenKeyboardHidden)(&fake_env, fake_activity);
    return 0;
}

/* JNI callbacks invoked on the Android Java UI thread must be marshaled onto the SDL
 * main C thread and dispatched during Android_PumpEvents(), while SDL_IsMainThread()
 * identifies the SDL main thread cleanly (#33). */
static void test_jni_callbacks_marshaled_to_main_thread(void)
{
    SDL_Window *window;
    SDL_Thread *ui_thread;
    MarshalWatchState watch;
    FakeUIThreadState ui_state;

    marshal_expected_tid = 0;
    marshal_wrong_thread_calls = 0;
    marshal_keydown_calls = 0;
    marshal_keyup_calls = 0;
    marshal_touch_calls = 0;
    marshal_mouse_calls = 0;
    marshal_pen_calls = 0;
    marshal_resolution_calls = 0;
    marshal_orientation_calls = 0;
    marshal_insets_calls = 0;
    marshal_darkmode_calls = 0;
    marshal_last_orientation = SDL_ORIENTATION_UNKNOWN;
    SDL_zero(watch);
    SDL_zero(ui_state);

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    init_fake_android();
    SDL_JAVA_INTERFACE(nativeInitMainThread)(&fake_env, fake_activity);
    Android_InitEvents();

    CHECK(SDL_IsMainThread());
    watch.main_tid = SDL_GetCurrentThreadID();
    marshal_expected_tid = watch.main_tid;

    window = SDL_CreateWindow("android_marshal", 640, 480, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_StartTextInput(window));
    Android_Window = window;
    REQUIRE(SDL_AddEventWatch(marshal_event_watch, &watch));

    /* Run all JNI callbacks from a separate thread simulating the Android Java UI thread */
    ui_thread = SDL_CreateThread(fake_android_ui_callbacks_worker, "FakeAndroidUI", &ui_state);
    REQUIRE(ui_thread != NULL);
    SDL_WaitThread(ui_thread, NULL);

    CHECK(!ui_state.ui_was_main_thread);
    /* Nothing should have executed directly on the Java UI thread before Android_PumpEvents() */
    CHECK_INT(marshal_wrong_thread_calls, 0);
    CHECK_INT(watch.wrong_thread_events, 0);
    CHECK_INT(marshal_keydown_calls, 0);
    CHECK_INT(marshal_touch_calls, 0);
    CHECK_INT(watch.drop_file_events, 0);
    CHECK_INT(watch.text_input_events, 0);

    /* Pump on the SDL main C thread: all callbacks and event watches must run here */
    Android_PumpEvents(0);

    CHECK_INT(marshal_wrong_thread_calls, 0);
    CHECK_INT(watch.wrong_thread_events, 0);
    CHECK_INT(marshal_resolution_calls, 1);
    CHECK_INT(Android_SurfaceWidth, 1920);
    CHECK_INT(Android_SurfaceHeight, 1080);
    CHECK_INT(marshal_orientation_calls, 1);
    CHECK_INT(marshal_last_orientation, SDL_ORIENTATION_LANDSCAPE);
    CHECK_INT(marshal_insets_calls, 1);
    CHECK_INT(Android_SafeInsetLeft, 10);
    CHECK_INT(Android_SafeInsetBottom, 40);
    CHECK_INT(marshal_darkmode_calls, 1);
    CHECK_INT(marshal_keydown_calls, 1);
    CHECK_INT(marshal_keyup_calls, 1);
    CHECK_INT(marshal_touch_calls, 1);
    CHECK_INT(marshal_mouse_calls, 1);
    CHECK_INT(marshal_pen_calls, 1);
    CHECK_INT(watch.drop_file_events, 1);
    CHECK_INT(watch.drop_complete_events, 1);
    CHECK(SDL_strcmp(watch.last_drop_file, "/sdcard/dropped.png") == 0);
    CHECK_INT(watch.text_input_events, 1);
    CHECK(SDL_strcmp(watch.last_text, "hello-android") == 0);
    CHECK_INT(watch.clipboard_events, 1);
    CHECK_INT(watch.locale_events, 1);
    CHECK_INT(watch.focus_events, 2);
    CHECK_INT(watch.kbd_shown_events, 1);
    CHECK_INT(watch.kbd_hidden_events, 1);

    /* Unconsumed queued string commands must be freed cleanly by nativeQuit() without leaks */
    SDL_JAVA_INTERFACE(onNativeDropFile)(&fake_env, fake_activity, (jstring)"/sdcard/unconsumed.bin");
    SDL_JAVA_INTERFACE_INPUT_CONNECTION(nativeCommitText)(&fake_env, fake_activity, (jstring)"unconsumed", 1);

    SDL_RemoveEventWatch(marshal_event_watch, &watch);
    Android_Window = NULL;
    SDL_StopTextInput(window);
    SDL_DestroyWindow(window);
    Android_QuitEvents();
    SDL_JAVA_INTERFACE(nativeQuit)(&fake_env, fake_activity);
    SDL_JAVA_INTERFACE(nativeCleanupMainThread)(&fake_env, fake_activity);
    marshal_expected_tid = 0;
    SDL_Quit();
}

/* Returning from the Android background must emit SDL_EVENT_WINDOW_EXPOSED so
 * event-driven apps redraw after resume (libsdl-org/SDL#17040). */
static void test_resume_emits_window_exposed(void)
{
    SDL_Window *window;
    SDL_Event event;
    int exposed_count = 0;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    init_fake_android();
    SDL_JAVA_INTERFACE(nativeInitMainThread)(&fake_env, fake_activity);
    Android_InitEvents();

    window = SDL_CreateWindow("android_exposed", 640, 480, 0);
    REQUIRE(window != NULL);
    Android_Window = window;
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    Android_OnPause();
    Android_OnResume();

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_WINDOW_EXPOSED && event.window.windowID == SDL_GetWindowID(window)) {
            ++exposed_count;
        }
    }
    CHECK_INT(exposed_count, 1);

    Android_Window = NULL;
    SDL_DestroyWindow(window);
    Android_QuitEvents();
    SDL_JAVA_INTERFACE(nativeQuit)(&fake_env, fake_activity);
    SDL_JAVA_INTERFACE(nativeCleanupMainThread)(&fake_env, fake_activity);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "messagebox_null_context_and_exception", test_messagebox_null_context_and_exception },
    { "create_window_waits_for_recreated_surface", test_create_window_waits_for_recreated_surface },
    { "destroy_while_paused_skips_audio_resume_and_delivers_quit", test_destroy_while_paused_skips_audio_resume_and_delivers_quit },
    { "recreated_activity_clears_stale_destroy_event", test_recreated_activity_clears_stale_destroy_event },
    { "jni_callbacks_marshaled_to_main_thread", test_jni_callbacks_marshaled_to_main_thread },
    { "resume_emits_window_exposed", test_resume_emits_window_exposed },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
