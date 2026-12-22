/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Runs the OpenGL renderers on the offscreen video driver and looks at the pixels that
 * they draw. The software renderer draws the same as a reference where it can.
 *
 * "opengles" is SDL_render_gles.c on top of desktop OpenGL, see gles1_on_gl.c.
 */
#include "SDL_internal.h"
#include "render/SDL_sysrender.h"
#include "video/SDL_sysvideo.h"
#include <SDL3/SDL_opengl.h>

#include "regression.h"

#define OUTPUT_SIZE 64

#define SOFTWARE  0x1
#define OPENGL    0x2
#define OPENGLES2 0x4
#define OPENGLES  0x8
#define ALL_GL    (OPENGL | OPENGLES2 | OPENGLES)

static const struct
{
    int flag;
    const char *name;
} drivers[] = {
    { SOFTWARE, "software" },
    { OPENGL, "opengl" },
    { OPENGLES2, "opengles2" },
    { OPENGLES, "opengles" }
};

/* The renderer driver that is being tested */
static const char *driver;

static SDL_Renderer *CreateRenderer(void)
{
    SDL_Window *window = SDL_CreateWindow("regress_render_gl", OUTPUT_SIZE, OUTPUT_SIZE, 0);
    SDL_Renderer *renderer;

    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, driver);
    REQUIRE(renderer != NULL);
    return renderer;
}

static void DestroyRenderer(SDL_Renderer *renderer)
{
    SDL_Window *window = SDL_GetRenderWindow(renderer);

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
}

static bool HasDriver(void)
{
    SDL_Window *window = SDL_CreateWindow("regress_render_gl", OUTPUT_SIZE, OUTPUT_SIZE, 0);
    SDL_Renderer *renderer;

    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, driver);
    if (!renderer) {
        printf("%s is not available: %s\n", driver, SDL_GetError());
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    return renderer != NULL;
}

static void RunWithDrivers(int flags, void (*run)(void))
{
    bool tested = false;
    int i;

    if (!SDL_Init(SDL_INIT_VIDEO) || SDL_strcmp(SDL_GetCurrentVideoDriver(), "offscreen") != 0) {
        SKIP("the offscreen video driver is not available");
    }

    /* Without this, OpenGL is unloaded with the last window, and a leak checker can't tell its memory from ours */
    SDL_LoadObject("libEGL.so.1");

    for (i = 0; i < SDL_arraysize(drivers); ++i) {
        driver = drivers[i].name;
        if ((flags & drivers[i].flag) && HasDriver()) {
            const int before = regression_failures;

            run();
            printf("%s: %s\n", driver, (regression_failures == before) ? "ok" : "FAILED");
            tested |= (drivers[i].flag != SOFTWARE);
        }
    }
    SDL_Quit();
    if (!tested) {
        SKIP("no OpenGL renderer is available");
    }
}

/* Compares a pixel with an RGB color. The conversion from YUV may be a bit off. */
#define CHECK_PIXEL(renderer, x, y, rgb) CheckPixel(__LINE__, renderer, x, y, rgb)

static bool CheckPixel(int line, SDL_Renderer *renderer, int x, int y, Uint32 rgb)
{
    const SDL_Rect rect = { x, y, 1, 1 };
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, &rect);
    Uint8 r, g, b, a;

    REQUIRE(surface != NULL);
    REQUIRE(SDL_ReadSurfacePixel(surface, 0, 0, &r, &g, &b, &a));
    SDL_DestroySurface(surface);

    if (SDL_abs(r - (int)((rgb >> 16) & 0xff)) > 3 ||
        SDL_abs(g - (int)((rgb >> 8) & 0xff)) > 3 ||
        SDL_abs(b - (int)(rgb & 0xff)) > 3) {
        ++regression_failures;
        printf("%s:%d: %s: pixel %d,%d is %02x%02x%02x, expected %06x\n", __FILE__, line, driver, x, y, r, g, b, (unsigned int)rgb);
        fflush(stdout);
        return false;
    }
    return true;
}

static void Clear(SDL_Renderer *renderer, Uint32 rgb)
{
    REQUIRE(SDL_SetRenderDrawColor(renderer, (Uint8)(rgb >> 16), (Uint8)(rgb >> 8), (Uint8)rgb, 255));
    REQUIRE(SDL_RenderClear(renderer));
}

/* Replaces an OpenGL function in all renderers that are created later. With several replacements for one
 * function, the first one is used. */
typedef struct
{
    const char *name;
    SDL_FunctionPointer replacement;
    SDL_FunctionPointer *real;
} FunctionHook;

static const FunctionHook *function_hooks;
static SDL_FunctionPointer (*RealGetProcAddress)(SDL_VideoDevice *_this, const char *proc);

static SDL_FunctionPointer HookedGetProcAddress(SDL_VideoDevice *_this, const char *proc)
{
    SDL_FunctionPointer function = RealGetProcAddress(_this, proc);
    const FunctionHook *hook;

    for (hook = function_hooks; function && hook->name; ++hook) {
        if (SDL_strcmp(proc, hook->name) == 0) {
            *hook->real = function;
            return hook->replacement;
        }
    }
    return function;
}

static void HookFunctions(const FunctionHook *hooks)
{
    SDL_VideoDevice *device = SDL_GetVideoDevice();

    function_hooks = hooks;
    if (device->GL_GetProcAddress != HookedGetProcAddress) {
        RealGetProcAddress = device->GL_GetProcAddress;
        device->GL_GetProcAddress = HookedGetProcAddress;
    }
}

/* While this is on, freed memory is kept so that freeing it again is noticed and does no harm */
static bool keep_freed_memory;
static void *freed_memory[256];
static int num_freed_memory;
static int num_double_frees;
static SDL_free_func real_free;

static void SDLCALL KeepingFree(void *mem)
{
    if (keep_freed_memory && mem) {
        int i;
        for (i = 0; i < num_freed_memory; ++i) {
            if (freed_memory[i] == mem) {
                ++num_double_frees;
                return;
            }
        }
        if (num_freed_memory < SDL_arraysize(freed_memory)) {
            freed_memory[num_freed_memory++] = mem;
            return;
        }
    }
    real_free(mem);
}

static void KeepFreedMemory(bool enabled)
{
    if (!real_free) {
        SDL_malloc_func malloc_func;
        SDL_calloc_func calloc_func;
        SDL_realloc_func realloc_func;

        SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &real_free);
        REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, KeepingFree));
    }
    keep_freed_memory = enabled;
    while (!enabled && num_freed_memory > 0) {
        real_free(freed_memory[--num_freed_memory]);
    }
}

/* If this isn't zero, it counts the calls until one fails */
static int texture_images_until_error;
static bool framebuffer_is_incomplete;
static int num_textures;
static int num_framebuffers;

static void (APIENTRY *RealTexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels);
static GLenum (APIENTRY *RealCheckFramebufferStatus)(GLenum target);
static void (APIENTRY *RealGenTextures)(GLsizei n, GLuint *textures);
static void (APIENTRY *RealDeleteTextures)(GLsizei n, const GLuint *textures);
static void (APIENTRY *RealGenFramebuffers)(GLsizei n, GLuint *framebuffers);
static void (APIENTRY *RealDeleteFramebuffers)(GLsizei n, const GLuint *framebuffers);

static void APIENTRY FailingTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    if (texture_images_until_error > 0 && --texture_images_until_error == 0) {
        level = -1; /* GL_INVALID_VALUE */
    }
    RealTexImage2D(target, level, internalformat, width, height, border, format, type, pixels);
}

static GLenum APIENTRY FailingCheckFramebufferStatus(GLenum target)
{
    const GLenum status = RealCheckFramebufferStatus(target);
    return framebuffer_is_incomplete ? GL_FRAMEBUFFER_UNSUPPORTED_EXT : status;
}

static void APIENTRY CountingGenTextures(GLsizei n, GLuint *textures)
{
    num_textures += n;
    RealGenTextures(n, textures);
}

static void CountDeleted(GLsizei n, const GLuint *names, int *count)
{
    int i;
    for (i = 0; i < n; ++i) {
        if (names[i]) {
            --*count;
        }
    }
}

static void APIENTRY CountingDeleteTextures(GLsizei n, const GLuint *textures)
{
    CountDeleted(n, textures, &num_textures);
    RealDeleteTextures(n, textures);
}

static void APIENTRY CountingGenFramebuffers(GLsizei n, GLuint *framebuffers)
{
    num_framebuffers += n;
    RealGenFramebuffers(n, framebuffers);
}

static void APIENTRY CountingDeleteFramebuffers(GLsizei n, const GLuint *framebuffers)
{
    CountDeleted(n, framebuffers, &num_framebuffers);
    RealDeleteFramebuffers(n, framebuffers);
}

static const FunctionHook failing_functions[] = {
    { "glTexImage2D", (SDL_FunctionPointer)FailingTexImage2D, (SDL_FunctionPointer *)&RealTexImage2D },
    { "glCheckFramebufferStatus", (SDL_FunctionPointer)FailingCheckFramebufferStatus, (SDL_FunctionPointer *)&RealCheckFramebufferStatus },
    { "glCheckFramebufferStatusEXT", (SDL_FunctionPointer)FailingCheckFramebufferStatus, (SDL_FunctionPointer *)&RealCheckFramebufferStatus },
    { "glGenTextures", (SDL_FunctionPointer)CountingGenTextures, (SDL_FunctionPointer *)&RealGenTextures },
    { "glDeleteTextures", (SDL_FunctionPointer)CountingDeleteTextures, (SDL_FunctionPointer *)&RealDeleteTextures },
    { "glGenFramebuffers", (SDL_FunctionPointer)CountingGenFramebuffers, (SDL_FunctionPointer *)&RealGenFramebuffers },
    { "glGenFramebuffersEXT", (SDL_FunctionPointer)CountingGenFramebuffers, (SDL_FunctionPointer *)&RealGenFramebuffers },
    { "glDeleteFramebuffers", (SDL_FunctionPointer)CountingDeleteFramebuffers, (SDL_FunctionPointer *)&RealDeleteFramebuffers },
    { "glDeleteFramebuffersEXT", (SDL_FunctionPointer)CountingDeleteFramebuffers, (SDL_FunctionPointer *)&RealDeleteFramebuffers },
    { NULL, NULL, NULL }
};

static void CheckFailedTexture(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_TextureAccess access)
{
    const int textures_before = num_textures;
    const int framebuffers_before = num_framebuffers;
    SDL_Texture *texture;

    SDL_ClearError();
    num_double_frees = 0;
    KeepFreedMemory(true);
    texture = SDL_CreateTexture(renderer, format, access, 16, 16);
    KeepFreedMemory(false);
    CHECK(texture == NULL);
    CHECK_INT(num_double_frees, 0);
    CHECK(SDL_GetError()[0] != '\0');
    CHECK_INT(num_textures, textures_before);
    CHECK_INT(num_framebuffers, framebuffers_before);
}

static SDL_Renderer *CreateFailingRenderer(void)
{
    SDL_Renderer *renderer;

    /* OpenGL errors are only checked in a debug context */
    HookFunctions(failing_functions);
    REQUIRE(SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG));
    renderer = CreateRenderer();
    SDL_GL_ResetAttributes();
    return renderer;
}

static void CheckFailedTextures(void)
{
    SDL_Renderer *renderer = CreateFailingRenderer();
    SDL_Texture *texture;

    framebuffer_is_incomplete = true;
    CheckFailedTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET);
    framebuffer_is_incomplete = false;

    texture_images_until_error = 1;
    CheckFailedTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC);
    CHECK_INT(texture_images_until_error, 0);
    texture_images_until_error = 1;
    CheckFailedTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING);
    CHECK_INT(texture_images_until_error, 0);

    /* The renderer still works */
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 16, 16);
    CHECK(texture != NULL);
    CHECK(SDL_SetRenderTarget(renderer, texture));
    Clear(renderer, 0x00ff00);
    CHECK_PIXEL(renderer, 5, 5, 0x00ff00);
    DestroyRenderer(renderer);
}

/* The data of a texture was freed when its creation failed, and then again by SDL_DestroyTexture() */
static void failed_texture_creation(void)
{
    RunWithDrivers(OPENGL | OPENGLES2, CheckFailedTextures);
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "failed_texture_creation", failed_texture_creation },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
