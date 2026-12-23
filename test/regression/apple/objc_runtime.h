/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A small Objective-C runtime, so clang can build SDL's Apple code on Linux
 * with -fobjc-runtime=gnustep-1.9 -fobjc-arc. It has classes, methods,
 * reference counting, weak references, autorelease pools and blocks.
 */
#ifndef objc_runtime_h_
#define objc_runtime_h_

#include <stdbool.h>
#include <stddef.h>

/* The number of objects of this very class that were allocated and not freed yet */
extern int FakeObjC_CountObjects(const char *class_name);

/* For the implementation of NSObject */
extern void *FakeObjC_Alloc(void *class_object);
extern void FakeObjC_Dealloc(void *object);
extern void *FakeObjC_GetClass(void *object);
extern bool FakeObjC_IsKindOf(void *object, void *class_object);
extern bool FakeObjC_RespondsTo(void *object, const char *selector);

#endif /* objc_runtime_h_ */
