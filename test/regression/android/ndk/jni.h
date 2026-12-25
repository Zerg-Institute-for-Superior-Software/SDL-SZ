/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of JNI that SDL uses. The tests fill in the functions that they need. */
#ifndef fake_jni_h_
#define fake_jni_h_

#include <stdarg.h>
#include <stdint.h>

#define JNIEXPORT __attribute__((visibility("default")))
#define JNICALL

#define JNI_FALSE 0
#define JNI_TRUE  1

#define JNI_OK        0
#define JNI_ERR       (-1)
#define JNI_EDETACHED (-2)

#define JNI_VERSION_1_4 0x00010004

typedef uint8_t jboolean;
typedef int8_t jbyte;
typedef uint16_t jchar;
typedef int16_t jshort;
typedef int32_t jint;
typedef int64_t jlong;
typedef float jfloat;
typedef double jdouble;
typedef jint jsize;

typedef void *jobject;
typedef jobject jclass;
typedef jobject jstring;
typedef jobject jthrowable;
typedef jobject jarray;
typedef jarray jobjectArray;
typedef jarray jbyteArray;
typedef jarray jintArray;

typedef struct _jmethodID *jmethodID;
typedef struct _jfieldID *jfieldID;

typedef struct JNINativeMethod
{
    const char *name;
    const char *signature;
    void *fnPtr;
} JNINativeMethod;

struct JNINativeInterface;
struct JNIInvokeInterface;

#ifdef __cplusplus
struct _JNIEnv;
struct _JavaVM;
typedef _JNIEnv JNIEnv;
typedef _JavaVM JavaVM;
#else
typedef const struct JNINativeInterface *JNIEnv;
typedef const struct JNIInvokeInterface *JavaVM;
#endif

struct JNIInvokeInterface
{
    jint (*AttachCurrentThread)(JavaVM *vm, JNIEnv **env, void *args);
    jint (*DetachCurrentThread)(JavaVM *vm);
    jint (*GetEnv)(JavaVM *vm, void **env, jint version);
};

struct JNINativeInterface
{
    jclass (*FindClass)(JNIEnv *env, const char *name);
    jthrowable (*ExceptionOccurred)(JNIEnv *env);
    void (*ExceptionClear)(JNIEnv *env);
    jboolean (*ExceptionCheck)(JNIEnv *env);
    jint (*PushLocalFrame)(JNIEnv *env, jint capacity);
    jobject (*PopLocalFrame)(JNIEnv *env, jobject result);
    jobject (*NewGlobalRef)(JNIEnv *env, jobject object);
    void (*DeleteGlobalRef)(JNIEnv *env, jobject object);
    void (*DeleteLocalRef)(JNIEnv *env, jobject object);
    jboolean (*IsSameObject)(JNIEnv *env, jobject object1, jobject object2);
    jobject (*NewObject)(JNIEnv *env, jclass cls, jmethodID method, ...);
    jclass (*GetObjectClass)(JNIEnv *env, jobject object);
    jmethodID (*GetMethodID)(JNIEnv *env, jclass cls, const char *name, const char *signature);
    jfieldID (*GetFieldID)(JNIEnv *env, jclass cls, const char *name, const char *signature);
    jboolean (*GetBooleanField)(JNIEnv *env, jobject obj, jfieldID fieldID);
    jlong (*GetLongField)(JNIEnv *env, jobject obj, jfieldID fieldID);
    jobject (*CallObjectMethod)(JNIEnv *env, jobject object, jmethodID method, ...);
    jobject (*CallObjectMethodV)(JNIEnv *env, jobject object, jmethodID method, va_list args);
    jboolean (*CallBooleanMethod)(JNIEnv *env, jobject object, jmethodID method, ...);
    jboolean (*CallBooleanMethodV)(JNIEnv *env, jobject object, jmethodID method, va_list args);
    jint (*CallIntMethod)(JNIEnv *env, jobject object, jmethodID method, ...);
    jint (*CallIntMethodV)(JNIEnv *env, jobject object, jmethodID method, va_list args);
    void (*CallVoidMethodV)(JNIEnv *env, jobject object, jmethodID method, va_list args);
    jmethodID (*GetStaticMethodID)(JNIEnv *env, jclass cls, const char *name, const char *signature);
    jobject (*CallStaticObjectMethod)(JNIEnv *env, jclass cls, jmethodID method, ...);
    jboolean (*CallStaticBooleanMethod)(JNIEnv *env, jclass cls, jmethodID method, ...);
    jint (*CallStaticIntMethod)(JNIEnv *env, jclass cls, jmethodID method, ...);
    void (*CallStaticVoidMethod)(JNIEnv *env, jclass cls, jmethodID method, ...);
    jsize (*GetStringLength)(JNIEnv *env, jstring string);
    const jchar *(*GetStringChars)(JNIEnv *env, jstring string, jboolean *is_copy);
    void (*ReleaseStringChars)(JNIEnv *env, jstring string, const jchar *chars);
    jstring (*NewStringUTF)(JNIEnv *env, const char *chars);
    jsize (*GetStringUTFLength)(JNIEnv *env, jstring string);
    const char *(*GetStringUTFChars)(JNIEnv *env, jstring string, jboolean *is_copy);
    void (*ReleaseStringUTFChars)(JNIEnv *env, jstring string, const char *chars);
    jsize (*GetArrayLength)(JNIEnv *env, jarray array);
    jobjectArray (*NewObjectArray)(JNIEnv *env, jsize length, jclass cls, jobject initial);
    jobject (*GetObjectArrayElement)(JNIEnv *env, jobjectArray array, jsize index);
    void (*SetObjectArrayElement)(JNIEnv *env, jobjectArray array, jsize index, jobject value);
    jbyteArray (*NewByteArray)(JNIEnv *env, jsize length);
    jbyte *(*GetByteArrayElements)(JNIEnv *env, jbyteArray array, jboolean *is_copy);
    void (*ReleaseByteArrayElements)(JNIEnv *env, jbyteArray array, jbyte *elements, jint mode);
    jintArray (*NewIntArray)(JNIEnv *env, jsize length);
    void (*SetIntArrayRegion)(JNIEnv *env, jintArray array, jsize start, jsize length, const jint *values);
    jint (*RegisterNatives)(JNIEnv *env, jclass cls, const JNINativeMethod *methods, jint count);
};

#ifdef __cplusplus

struct _JNIEnv
{
    const struct JNINativeInterface *functions;

    jthrowable ExceptionOccurred() { return functions->ExceptionOccurred(this); }
    void ExceptionClear() { functions->ExceptionClear(this); }
    jboolean ExceptionCheck() { return functions->ExceptionCheck(this); }
    jobject NewGlobalRef(jobject object) { return functions->NewGlobalRef(this, object); }
    void DeleteGlobalRef(jobject object) { functions->DeleteGlobalRef(this, object); }
    void DeleteLocalRef(jobject object) { functions->DeleteLocalRef(this, object); }
    jboolean IsSameObject(jobject object1, jobject object2) { return functions->IsSameObject(this, object1, object2); }
    jclass GetObjectClass(jobject object) { return functions->GetObjectClass(this, object); }
    jmethodID GetMethodID(jclass cls, const char *name, const char *signature) { return functions->GetMethodID(this, cls, name, signature); }

    jobject CallObjectMethod(jobject object, jmethodID method, ...)
    {
        va_list args;
        va_start(args, method);
        jobject result = functions->CallObjectMethodV(this, object, method, args);
        va_end(args);
        return result;
    }

    jboolean CallBooleanMethod(jobject object, jmethodID method, ...)
    {
        va_list args;
        va_start(args, method);
        jboolean result = functions->CallBooleanMethodV(this, object, method, args);
        va_end(args);
        return result;
    }

    jint CallIntMethod(jobject object, jmethodID method, ...)
    {
        va_list args;
        va_start(args, method);
        jint result = functions->CallIntMethodV(this, object, method, args);
        va_end(args);
        return result;
    }

    void CallVoidMethod(jobject object, jmethodID method, ...)
    {
        va_list args;
        va_start(args, method);
        functions->CallVoidMethodV(this, object, method, args);
        va_end(args);
    }

    jsize GetStringLength(jstring string) { return functions->GetStringLength(this, string); }
    const jchar *GetStringChars(jstring string, jboolean *is_copy) { return functions->GetStringChars(this, string, is_copy); }
    void ReleaseStringChars(jstring string, const jchar *chars) { functions->ReleaseStringChars(this, string, chars); }
    jsize GetStringUTFLength(jstring string) { return functions->GetStringUTFLength(this, string); }
    const char *GetStringUTFChars(jstring string, jboolean *is_copy) { return functions->GetStringUTFChars(this, string, is_copy); }
    void ReleaseStringUTFChars(jstring string, const char *chars) { functions->ReleaseStringUTFChars(this, string, chars); }
    jsize GetArrayLength(jarray array) { return functions->GetArrayLength(this, array); }
    jbyteArray NewByteArray(jsize length) { return functions->NewByteArray(this, length); }
    jbyte *GetByteArrayElements(jbyteArray array, jboolean *is_copy) { return functions->GetByteArrayElements(this, array, is_copy); }
    void ReleaseByteArrayElements(jbyteArray array, jbyte *elements, jint mode) { functions->ReleaseByteArrayElements(this, array, elements, mode); }
};

struct _JavaVM
{
    const struct JNIInvokeInterface *functions;
};

#endif /* __cplusplus */

#endif /* fake_jni_h_ */
