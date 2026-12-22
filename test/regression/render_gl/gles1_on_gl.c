/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The OpenGL ES 1 renderer on top of desktop OpenGL. The fixed function pipeline of a
 * compatibility context does the same as OpenGL ES 1.1, only some names are different.
 */
#include "SDL_internal.h"

#ifndef SDL_VIDEO_RENDER_OGL_ES
#define SDL_VIDEO_RENDER_OGL_ES 1
#endif
#include "video/SDL_sysvideo.h"
#include <SDL3/SDL_opengles.h>

static void (APIENTRY *RealOrtho)(double left, double right, double bottom, double top, double near_val, double far_val);

static void APIENTRY Orthof(GLfloat left, GLfloat right, GLfloat bottom, GLfloat top, GLfloat near_val, GLfloat far_val)
{
    RealOrtho(left, right, bottom, top, near_val, far_val);
}

static SDL_FunctionPointer GetGLES1ProcAddress(const char *proc)
{
    char name[64];
    char *suffix;

    if (SDL_strcmp(proc, "glOrthof") == 0) {
        RealOrtho = (void (APIENTRY *)(double, double, double, double, double, double))SDL_GL_GetProcAddress("glOrtho");
        return RealOrtho ? (SDL_FunctionPointer)Orthof : NULL;
    }
    SDL_strlcpy(name, proc, sizeof(name));
    suffix = SDL_strstr(name, "OES");
    if (suffix) {
        *suffix = '\0';
    }
    return SDL_GL_GetProcAddress(name);
}

#undef SDL_GL_GetProcAddress
#define SDL_GL_GetProcAddress GetGLES1ProcAddress
#undef SDL_GL_CONTEXT_PROFILE_ES
#define SDL_GL_CONTEXT_PROFILE_ES SDL_GL_CONTEXT_PROFILE_COMPATIBILITY
#include "render/opengles/SDL_render_gles.c"
