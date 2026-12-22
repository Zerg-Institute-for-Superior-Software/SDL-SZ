/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The types that are in the headers of SDL's video driver */
#ifndef fake_psp_egl_h_
#define fake_psp_egl_h_

#define EGL_SUCCESS 0x3000

typedef int EGLint;
typedef void *EGLDisplay;
typedef void *EGLContext;
typedef void *EGLSurface;

EGLint eglGetError(void);

#endif /* fake_psp_egl_h_ */
