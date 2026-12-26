/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of the NDK's native window API that SDL's headers use. */
#ifndef fake_android_native_window_jni_h_
#define fake_android_native_window_jni_h_

#include <jni.h>

typedef struct ANativeWindow ANativeWindow;

extern ANativeWindow *ANativeWindow_fromSurface(JNIEnv *env, jobject surface);
extern void ANativeWindow_release(ANativeWindow *window);
extern int32_t ANativeWindow_getWidth(ANativeWindow *window);
extern int32_t ANativeWindow_getHeight(ANativeWindow *window);

#endif /* fake_android_native_window_jni_h_ */
