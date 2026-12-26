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
#ifdef SDL_VIDEO_OPENGL_EGL
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wtypedef-redefinition"
#endif
#include "video/SDL_egl_c.h"
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#endif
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
    {
        SDL_SharedObject *egl = SDL_LoadObject("libEGL.so.1");
        (void)egl;
    }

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

static void Fill(SDL_Renderer *renderer, Uint32 rgb)
{
    REQUIRE(SDL_SetRenderDrawColor(renderer, (Uint8)(rgb >> 16), (Uint8)(rgb >> 8), (Uint8)rgb, 255));
    REQUIRE(SDL_RenderFillRect(renderer, NULL));
}

static SDL_Texture *CreateSolidTexture(SDL_Renderer *renderer, SDL_PixelFormat format, int w, int h, Uint32 pixel)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STATIC, w, h);
    SDL_Surface *surface = SDL_CreateSurface(w, h, format);

    REQUIRE(texture != NULL);
    REQUIRE(surface != NULL);
    REQUIRE(SDL_FillSurfaceRect(surface, NULL, pixel));
    REQUIRE(SDL_UpdateTexture(texture, NULL, surface->pixels, surface->pitch));
    SDL_DestroySurface(surface);
    return texture;
}

/* A palette that has the same color everywhere */
static SDL_Palette *CreateSolidPalette(Uint8 r, Uint8 g, Uint8 b)
{
    SDL_Palette *palette = SDL_CreatePalette(256);
    SDL_Color colors[256];
    int i;

    REQUIRE(palette != NULL);
    for (i = 0; i < SDL_arraysize(colors); ++i) {
        const SDL_Color color = { r, g, b, 255 };
        colors[i] = color;
    }
    REQUIRE(SDL_SetPaletteColors(palette, colors, 0, SDL_arraysize(colors)));
    return palette;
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

static void CheckFailedPlanes(void)
{
    static const struct
    {
        SDL_PixelFormat format;
        int planes;
    } formats[] = {
        { SDL_PIXELFORMAT_RGBA32, 1 },
        { SDL_PIXELFORMAT_IYUV, 3 },
        { SDL_PIXELFORMAT_I444, 3 },
        { SDL_PIXELFORMAT_NV12, 2 }
    };
    /* OpenGL ES 1 has only RGBA32 */
    const int num_formats = (SDL_strcmp(driver, "opengles") == 0) ? 1 : SDL_arraysize(formats);
    SDL_Renderer *renderer = CreateFailingRenderer();
    int i, plane;

    framebuffer_is_incomplete = true;
    CheckFailedTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET);
    framebuffer_is_incomplete = false;

    for (i = 0; i < num_formats; ++i) {
        for (plane = 1; plane <= formats[i].planes; ++plane) {
            const int before = regression_failures;

            texture_images_until_error = plane;
            CheckFailedTexture(renderer, formats[i].format, SDL_TEXTUREACCESS_STREAMING);
            CHECK_INT(texture_images_until_error, 0);
            if (regression_failures != before) {
                printf("    for plane %d of %s\n", plane, SDL_GetPixelFormatName(formats[i].format));
            }
        }
    }
    DestroyRenderer(renderer);
}

/* OpenGL textures that were already created were lost if the creation of an SDL texture failed */
static void failed_texture_leaks(void)
{
    RunWithDrivers(ALL_GL, CheckFailedPlanes);
}

/* Limited range BT.601 */
#define YUV_GRAY 126, 128, 128
#define RGB_GRAY 0x808080
#define YUV_RED  81, 90, 240
#define RGB_RED  0xff0000

/* Fills an image that has the layout of SDL_UpdateTexture() */
static void FillYUV(Uint8 *pixels, int pitch, SDL_PixelFormat format, int w, int h, int y, int u, int v)
{
    const bool full_chroma = (format == SDL_PIXELFORMAT_I444);
    const int chroma_pitch = full_chroma ? pitch : (pitch + 1) / 2;
    const int chroma_w = full_chroma ? w : (w + 1) / 2;
    const int chroma_h = full_chroma ? h : (h + 1) / 2;
    int i, row;

    for (row = 0; row < h; ++row) {
        SDL_memset(pixels, y, w);
        pixels += pitch;
    }
    if (format == SDL_PIXELFORMAT_NV12 || format == SDL_PIXELFORMAT_NV21) {
        for (row = 0; row < chroma_h; ++row) {
            for (i = 0; i < chroma_w; ++i) {
                pixels[2 * i + 0] = (Uint8)((format == SDL_PIXELFORMAT_NV12) ? u : v);
                pixels[2 * i + 1] = (Uint8)((format == SDL_PIXELFORMAT_NV12) ? v : u);
            }
            pixels += 2 * chroma_pitch;
        }
    } else {
        for (i = 0; i < 2; ++i) {
            const bool is_v = (i == ((format == SDL_PIXELFORMAT_YV12) ? 0 : 1));
            for (row = 0; row < chroma_h; ++row) {
                SDL_memset(pixels, is_v ? v : u, chroma_w);
                pixels += chroma_pitch;
            }
        }
    }
}

static SDL_Texture *CreateYUVTexture(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_Colorspace colorspace, SDL_TextureAccess access, int w, int h, int y, int u, int v)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    Uint8 *pixels = (Uint8 *)SDL_malloc((size_t)3 * (w + 1) * (h + 1));
    SDL_Texture *texture;

    REQUIRE(pixels != NULL);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, colorspace);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, access);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
    texture = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    REQUIRE(texture != NULL);
    REQUIRE(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));

    FillYUV(pixels, w, format, w, h, y, u, v);
    REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, w));
    SDL_free(pixels);
    return texture;
}

static const SDL_PixelFormat yuv_formats[] = {
    SDL_PIXELFORMAT_IYUV,
    SDL_PIXELFORMAT_YV12,
    SDL_PIXELFORMAT_I444,
    SDL_PIXELFORMAT_NV12,
    SDL_PIXELFORMAT_NV21
};

static void CheckLockedParts(void)
{
    static const SDL_Rect parts[] = {
        { 0, 0, 64, 16 },
        { 16, 24, 16, 16 },
        { 0, 48, 64, 16 },
        { 21, 33, 7, 5 },
        { 32, 0, 32, 64 },
        { 0, 0, 64, 64 }
    };
    SDL_Renderer *renderer = CreateRenderer();
    int i, j;

    for (i = 0; i < SDL_arraysize(yuv_formats); ++i) {
        const SDL_PixelFormat format = yuv_formats[i];

        for (j = 0; j < SDL_arraysize(parts); ++j) {
            const SDL_Rect *part = &parts[j];
            SDL_Texture *texture = CreateYUVTexture(renderer, format, SDL_COLORSPACE_BT601_LIMITED, SDL_TEXTUREACCESS_STREAMING, OUTPUT_SIZE, OUTPUT_SIZE, YUV_GRAY);
            const int before = regression_failures;
            void *pixels = NULL;
            int pitch = 0;

            REQUIRE(SDL_LockTexture(texture, part, &pixels, &pitch));
            REQUIRE(pixels != NULL);
            CHECK(pitch >= part->w);
            FillYUV((Uint8 *)pixels, pitch, format, part->w, part->h, YUV_RED);
            SDL_UnlockTexture(texture);

            Clear(renderer, 0x000000);
            REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
            CHECK_PIXEL(renderer, part->x + part->w / 2, part->y + part->h / 2, RGB_RED);
            CHECK_PIXEL(renderer, part->x + 1, part->y + 1, RGB_RED);
            CHECK_PIXEL(renderer, part->x + part->w - 2, part->y + part->h - 2, RGB_RED);
            if (part->x >= 2) {
                CHECK_PIXEL(renderer, part->x - 2, part->y + 2, RGB_GRAY);
            }
            if (part->y >= 2) {
                CHECK_PIXEL(renderer, part->x + 2, part->y - 2, RGB_GRAY);
            }
            if (part->x + part->w < OUTPUT_SIZE - 2) {
                CHECK_PIXEL(renderer, part->x + part->w + 1, part->y + 2, RGB_GRAY);
            }
            if (part->y + part->h < OUTPUT_SIZE - 2) {
                CHECK_PIXEL(renderer, part->x + 2, part->y + part->h + 1, RGB_GRAY);
            }
            if (regression_failures != before) {
                printf("    for %s, locked %d,%d %dx%d\n", SDL_GetPixelFormatName(format), part->x, part->y, part->w, part->h);
                fflush(stdout);
            }
            SDL_DestroyTexture(texture);
        }
    }
    DestroyRenderer(renderer);
}

/* The chroma planes follow the luma of the locked part, but the part was somewhere in a buffer for the whole texture */
static void lock_part_of_yuv_texture(void)
{
    RunWithDrivers(OPENGL | OPENGLES2, CheckLockedParts);
}

static void CheckLockAfterUpdate(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_BGRX32 };
    static const SDL_Rect parts[] = { { 16, 24, 16, 8 }, { 0, 48, 64, 16 }, { 32, 0, 32, 64 }, { 0, 0, 64, 64 } };
    SDL_Renderer *renderer = CreateRenderer();
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(parts); ++j) {
            const SDL_Rect *part = &parts[j];
            const int before = regression_failures;
            SDL_Texture *texture = SDL_CreateTexture(renderer, formats[i], SDL_TEXTUREACCESS_STREAMING, OUTPUT_SIZE, OUTPUT_SIZE);
            SDL_Surface *surface = SDL_CreateSurface(OUTPUT_SIZE, OUTPUT_SIZE, formats[i]);
            SDL_Surface *locked = NULL;

            REQUIRE(texture != NULL);
            REQUIRE(surface != NULL);
            REQUIRE(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGB(surface, 255, 0, 0)));
            REQUIRE(SDL_UpdateTexture(texture, NULL, surface->pixels, surface->pitch));
            SDL_DestroySurface(surface);

            REQUIRE(SDL_LockTextureToSurface(texture, part, &locked));
            REQUIRE(SDL_FillSurfaceRect(locked, NULL, SDL_MapSurfaceRGB(locked, 0, 0, 255)));
            SDL_UnlockTexture(texture);

            Clear(renderer, 0x000000);
            REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
            for (y = 4; y < OUTPUT_SIZE; y += 8) {
                for (x = 4; x < OUTPUT_SIZE; x += 8) {
                    const SDL_Point point = { x, y };
                    if (!CHECK_PIXEL(renderer, x, y, SDL_PointInRect(&point, part) ? 0x0000ff : 0xff0000)) {
                        y = OUTPUT_SIZE;
                        break;
                    }
                }
            }
            if (regression_failures != before) {
                printf("    for %s, locked %d,%d %dx%d\n", SDL_GetPixelFormatName(formats[i]), part->x, part->y, part->w, part->h);
            }
            SDL_DestroyTexture(texture);
        }
    }
    DestroyRenderer(renderer);
}

/* The OpenGL ES renderers uploaded the pixels around the locked part too, but those didn't come from the texture */
static void lock_part_of_updated_texture(void)
{
    RunWithDrivers(SOFTWARE | ALL_GL, CheckLockAfterUpdate);
}

static void CheckUnalignedPitch(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_BGRX32 };
    static const SDL_Rect rect = { 8, 16, 40, 40 };
    static const Uint8 yuv_red[] = { YUV_RED };
    SDL_Renderer *renderer = CreateRenderer();
    Uint8 pixels[OUTPUT_SIZE * (OUTPUT_SIZE * 4 + 3)];
    SDL_Texture *texture;
    int i, padding, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (padding = 1; padding <= 3; ++padding) {
            const int pitch = rect.w * 4 + padding;
            const Uint8 *red = (const Uint8 *)((formats[i] == SDL_PIXELFORMAT_RGBA32) ? "\xFF\x20\x00\xFF" : "\x00\x20\xFF\xFF");
            const int before = regression_failures;

            SDL_memset(pixels, 0x55, sizeof(pixels));
            for (y = 0; y < rect.h; ++y) {
                for (x = 0; x < rect.w; ++x) {
                    SDL_memcpy(&pixels[y * pitch + x * 4], red, 4);
                }
            }
            texture = CreateSolidTexture(renderer, formats[i], OUTPUT_SIZE, OUTPUT_SIZE, 0xFFFFFFFF);
            REQUIRE(SDL_UpdateTexture(texture, &rect, pixels, pitch));
            Clear(renderer, 0x000000);
            REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
            CHECK_PIXEL(renderer, rect.x, rect.y, 0xff2000);
            CHECK_PIXEL(renderer, rect.x + 1, rect.y + 5, 0xff2000);
            CHECK_PIXEL(renderer, rect.x + 20, rect.y + 22, 0xff2000);
            CHECK_PIXEL(renderer, rect.x + rect.w - 1, rect.y + rect.h - 1, 0xff2000);
            CHECK_PIXEL(renderer, rect.x + rect.w, rect.y + 20, 0xffffff);
            CHECK_PIXEL(renderer, rect.x + 20, rect.y + rect.h, 0xffffff);
            if (regression_failures != before) {
                printf("    for %s with a pitch of %d\n", SDL_GetPixelFormatName(formats[i]), pitch);
            }
            SDL_DestroyTexture(texture);
        }
    }

    /* An odd pitch for the U and V values */
    texture = CreateYUVTexture(renderer, SDL_PIXELFORMAT_NV12, SDL_COLORSPACE_BT601_LIMITED, SDL_TEXTUREACCESS_STREAMING, OUTPUT_SIZE, OUTPUT_SIZE, YUV_GRAY);
    SDL_memset(pixels, 0x55, sizeof(pixels));
    SDL_memset(pixels, yuv_red[0], OUTPUT_SIZE * OUTPUT_SIZE);
    for (y = 0; y < OUTPUT_SIZE / 2; ++y) {
        for (x = 0; x < OUTPUT_SIZE; ++x) {
            pixels[OUTPUT_SIZE * OUTPUT_SIZE + y * (OUTPUT_SIZE + 1) + x] = yuv_red[1 + (x & 1)];
        }
    }
    REQUIRE(SDL_UpdateNVTexture(texture, NULL, pixels, OUTPUT_SIZE, &pixels[OUTPUT_SIZE * OUTPUT_SIZE], OUTPUT_SIZE + 1));
    Clear(renderer, 0x000000);
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    CHECK_PIXEL(renderer, 0, 0, RGB_RED);
    CHECK_PIXEL(renderer, 31, 11, RGB_RED);
    CHECK_PIXEL(renderer, 63, 63, RGB_RED);
    SDL_DestroyTexture(texture);

    DestroyRenderer(renderer);
}

/* The OpenGL renderer uploaded the wrong bytes if the pitch isn't a multiple of the pixel size */
static void update_texture_with_unaligned_pitch(void)
{
    RunWithDrivers(OPENGL | OPENGLES2, CheckUnalignedPitch);
}

/* New memory contains this while the pixels are read */
#define OLD_MEMORY 0xa5

static bool dirty_memory;
static SDL_malloc_func real_malloc;

static void *SDLCALL DirtyMalloc(size_t size)
{
    void *mem = real_malloc(size);
    if (mem && dirty_memory) {
        SDL_memset(mem, OLD_MEMORY, size);
    }
    return mem;
}

/* Reads a viewport that is twice as large as the output, which is filled with green */
static void CheckReadOutside(SDL_Renderer *renderer, int output_size)
{
    const SDL_Rect viewport = { 0, 0, 2 * output_size, 2 * output_size };
    SDL_Surface *surface;
    int x, y;
    int num_leaked = 0;

    Clear(renderer, 0x00ff00);
    REQUIRE(SDL_SetRenderViewport(renderer, &viewport));
    dirty_memory = true;
    surface = SDL_RenderReadPixels(renderer, NULL);
    dirty_memory = false;
    REQUIRE(surface != NULL);
    REQUIRE(surface->w >= output_size && surface->h >= output_size);

    for (y = 0; y < surface->h; ++y) {
        for (x = 0; x < surface->w; ++x) {
            Uint8 r, g, b, a;

            REQUIRE(SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a));
            if (x < output_size && y < output_size) {
                if (r != 0 || g != 255 || b != 0) {
                    CHECK(!"the pixels of the output are green");
                    x = surface->w;
                    y = surface->h;
                }
            } else if (r == OLD_MEMORY || g == OLD_MEMORY || b == OLD_MEMORY) {
                ++num_leaked;
            }
        }
    }
    CHECK_INT(num_leaked, 0);
    SDL_DestroySurface(surface);
}

static void CheckReadPixels(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 32, 32);

    REQUIRE(target != NULL);
    CheckReadOutside(renderer, OUTPUT_SIZE);
    REQUIRE(SDL_SetRenderTarget(renderer, target));
    CheckReadOutside(renderer, 32);
    DestroyRenderer(renderer);
}

/* glReadPixels() doesn't change the memory of pixels that are outside the window, for example with SDL_LOGICAL_PRESENTATION_OVERSCAN */
static void read_pixels_outside_output(void)
{
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;

    SDL_GetMemoryFunctions(&real_malloc, &calloc_func, &realloc_func, &free_func);
    REQUIRE(SDL_SetMemoryFunctions(DirtyMalloc, calloc_func, realloc_func, free_func));
    RunWithDrivers(ALL_GL, CheckReadPixels);
    REQUIRE(SDL_SetMemoryFunctions(real_malloc, calloc_func, realloc_func, free_func));
}

/* Creates two renderers, the context of the second one is current afterwards */
static void CreateTwoRenderers(SDL_Renderer **a, SDL_Renderer **b)
{
    *a = CreateRenderer();
    *b = CreateRenderer();
}

static void MakeCurrent(SDL_Renderer *renderer, Uint32 rgb)
{
    Clear(renderer, rgb);
    REQUIRE(SDL_FlushRenderer(renderer));
    if (SDL_strcmp(driver, "software") != 0) {
        REQUIRE(SDL_GL_GetCurrentWindow() == SDL_GetRenderWindow(renderer));
    }
}

static SDL_Texture *CreateIndexedTexture(SDL_Renderer *renderer, SDL_Palette *palette)
{
    static const Uint8 pixels[16 * 16];
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, 16, 16);

    REQUIRE(texture != NULL);
    REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, 16));
    REQUIRE(SDL_SetTexturePalette(texture, palette));
    return texture;
}

static void CheckPalettesOfTwoRenderers(void)
{
    SDL_Palette *red = CreateSolidPalette(255, 0, 0);
    SDL_Palette *blue = CreateSolidPalette(0, 0, 255);
    SDL_Renderer *a, *b;
    SDL_Texture *indexed, *textures[8];
    int i;

    CreateTwoRenderers(&a, &b);
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        textures[i] = CreateSolidTexture(b, SDL_PIXELFORMAT_RGBA32, 16, 16, 0xffffffff);
    }

    /* Create a palette of A while B is current */
    indexed = CreateIndexedTexture(a, NULL);
    MakeCurrent(b, 0x000000);
    REQUIRE(SDL_SetTexturePalette(indexed, red));
    REQUIRE(SDL_RenderTexture(a, indexed, NULL, NULL));
    CHECK_PIXEL(a, 5, 5, 0xff0000);

    /* Replace it, so that it is destroyed */
    MakeCurrent(b, 0x000000);
    REQUIRE(SDL_SetTexturePalette(indexed, blue));
    REQUIRE(SDL_RenderTexture(a, indexed, NULL, NULL));
    CHECK_PIXEL(a, 5, 5, 0x0000ff);

    /* Destroy the other one with its texture */
    MakeCurrent(b, 0x000000);
    SDL_DestroyTexture(indexed);

    for (i = 0; i < SDL_arraysize(textures); ++i) {
        Clear(b, 0x000000);
        REQUIRE(SDL_RenderTexture(b, textures[i], NULL, NULL));
        CHECK_PIXEL(b, 5, 5, 0xffffff);
    }

    DestroyRenderer(a);
    DestroyRenderer(b);
    SDL_DestroyPalette(red);
    SDL_DestroyPalette(blue);
}

/* Palettes were created and destroyed in the OpenGL context that happened to be current */
static void palettes_of_two_renderers(void)
{
    RunWithDrivers(SOFTWARE | OPENGL | OPENGLES2, CheckPalettesOfTwoRenderers);
}

static int num_swaps;
static SDL_Window *swapped_window;
static bool (*RealSwapWindow)(SDL_VideoDevice *_this, SDL_Window *window);

static bool RecordSwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    ++num_swaps;
    swapped_window = window;
    return RealSwapWindow(_this, window);
}

static void CheckDrawingWithTwoRenderers(void)
{
    SDL_VideoDevice *device = SDL_GetVideoDevice();
    SDL_Renderer *a, *b;
    SDL_Texture *target;

    CreateTwoRenderers(&a, &b);
    target = SDL_CreateTexture(a, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, OUTPUT_SIZE, OUTPUT_SIZE);
    REQUIRE(target != NULL);

    /* Nothing is queued for A, so only the call itself can make its context current */
    MakeCurrent(a, 0xff0000);
    MakeCurrent(b, 0x0000ff);
    CHECK_PIXEL(a, 5, 5, 0xff0000);

    MakeCurrent(b, 0x0000ff);
    REQUIRE(SDL_SetRenderTarget(a, target));
    Clear(a, 0x00ff00);
    CHECK_PIXEL(a, 5, 5, 0x00ff00);
    CHECK_PIXEL(b, 5, 5, 0x0000ff);
    REQUIRE(SDL_SetRenderTarget(a, NULL));
    CHECK_PIXEL(a, 5, 5, 0xff0000);
    REQUIRE(SDL_RenderTexture(a, target, NULL, NULL));
    CHECK_PIXEL(a, 5, 5, 0x00ff00);

    if (device->GL_SwapWindow) {
        RealSwapWindow = device->GL_SwapWindow;
        device->GL_SwapWindow = RecordSwapWindow;
        num_swaps = 0;
        MakeCurrent(b, 0x0000ff);
        CHECK(SDL_RenderPresent(a));
        CHECK_INT(num_swaps, 1);
        CHECK(swapped_window == SDL_GetRenderWindow(a));
        device->GL_SwapWindow = RealSwapWindow;
    }

    DestroyRenderer(a);
    DestroyRenderer(b);
}

/* The OpenGL ES renderers changed the target, read and presented in the OpenGL context that happened to be current */
static void draw_with_two_renderers(void)
{
    RunWithDrivers(ALL_GL, CheckDrawingWithTwoRenderers);
}

static int swap_interval;
static SDL_Window *swap_interval_window;
static bool (*RealSetSwapInterval)(SDL_VideoDevice *_this, int interval);

static bool RecordSetSwapInterval(SDL_VideoDevice *_this, int interval)
{
    swap_interval = interval;
    swap_interval_window = SDL_GL_GetCurrentWindow();
    return RealSetSwapInterval(_this, interval);
}

static void CheckVSyncOfTwoRenderers(void)
{
    SDL_VideoDevice *device = SDL_GetVideoDevice();
    SDL_Renderer *a, *b;

    REQUIRE(device->GL_SetSwapInterval != NULL);
    CreateTwoRenderers(&a, &b);
    RealSetSwapInterval = device->GL_SetSwapInterval;
    device->GL_SetSwapInterval = RecordSetSwapInterval;

    MakeCurrent(b, 0x000000);
    CHECK(SDL_SetRenderVSync(a, 1));
    CHECK_INT(swap_interval, 1);
    CHECK(swap_interval_window == SDL_GetRenderWindow(a));

    CHECK(SDL_SetRenderVSync(b, 0));
    CHECK_INT(swap_interval, 0);
    CHECK(swap_interval_window == SDL_GetRenderWindow(b));

    device->GL_SetSwapInterval = RealSetSwapInterval;
    DestroyRenderer(a);
    DestroyRenderer(b);
}

/* The swap interval belongs to the current window */
static void vsync_of_two_renderers(void)
{
    RunWithDrivers(ALL_GL, CheckVSyncOfTwoRenderers);
}

static void CheckSwitchedPalette(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Palette *red = CreateSolidPalette(255, 0, 0);
    SDL_Palette *green = CreateSolidPalette(0, 255, 0);
    SDL_Texture *red_texture = CreateIndexedTexture(renderer, red);
    SDL_Texture *green_texture = CreateIndexedTexture(renderer, green);
    SDL_Texture *texture = CreateIndexedTexture(renderer, red);

    /* Both palettes are up to date after this */
    REQUIRE(SDL_RenderTexture(renderer, green_texture, NULL, NULL));
    CHECK_PIXEL(renderer, 5, 5, 0x00ff00);
    REQUIRE(SDL_RenderTexture(renderer, red_texture, NULL, NULL));
    CHECK_PIXEL(renderer, 5, 5, 0xff0000);

    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    CHECK_PIXEL(renderer, 5, 5, 0xff0000);
    REQUIRE(SDL_SetTexturePalette(texture, green));
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    CHECK_PIXEL(renderer, 5, 5, 0x00ff00);
    REQUIRE(SDL_SetTexturePalette(texture, red));
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    CHECK_PIXEL(renderer, 5, 5, 0xff0000);

    DestroyRenderer(renderer);
    SDL_DestroyPalette(red);
    SDL_DestroyPalette(green);
}

/* The new palette wasn't bound if the same texture was drawn before and the palette was already uploaded */
static void switch_to_known_palette(void)
{
    RunWithDrivers(SOFTWARE | OPENGL | OPENGLES2, CheckSwitchedPalette);
}

typedef struct
{
    SDL_PixelFormat format;
    const char *opengl_property;
    const char *opengles2_property;
    int size;
    GLint internalformat;
    GLenum gl_format;
    Uint8 pixel[4];
} WrappedPlane;

/* The planes have other formats than the ones that SDL would choose, so an upload without pixels replaces them */
static const WrappedPlane wrapped_planes[] = {
    { SDL_PIXELFORMAT_RGBX32, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_NUMBER, 16, GL_RGB, GL_RGB, { 255, 0, 0 } },
    { SDL_PIXELFORMAT_IYUV, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_NUMBER, 16, GL_R8, GL_RED, { 81 } },
    { SDL_PIXELFORMAT_IYUV, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_U_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_U_NUMBER, 8, GL_R8, GL_RED, { 90 } },
    { SDL_PIXELFORMAT_IYUV, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_V_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_V_NUMBER, 8, GL_R8, GL_RED, { 240 } },
    { SDL_PIXELFORMAT_I444, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_NUMBER, 16, GL_R8, GL_RED, { 81 } },
    { SDL_PIXELFORMAT_I444, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_U_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_U_NUMBER, 16, GL_R8, GL_RED, { 90 } },
    { SDL_PIXELFORMAT_I444, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_V_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_V_NUMBER, 16, GL_R8, GL_RED, { 240 } },
    { SDL_PIXELFORMAT_NV12, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_NUMBER, 16, GL_R8, GL_RED, { 81 } },
    { SDL_PIXELFORMAT_NV12, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_UV_NUMBER, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_UV_NUMBER, 8, GL_RG8, GL_RG, { 90, 240 } }
};

static void (APIENTRY *AppGenTextures)(GLsizei n, GLuint *textures);
static void (APIENTRY *AppBindTexture)(GLenum target, GLuint texture);
static void (APIENTRY *AppPixelStorei)(GLenum pname, GLint param);
static void (APIENTRY *AppTexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels);
static GLenum (APIENTRY *AppGetError)(void);

static void LoadAppFunctions(void)
{
    AppGenTextures = (void (APIENTRY *)(GLsizei, GLuint *))SDL_GL_GetProcAddress("glGenTextures");
    AppBindTexture = (void (APIENTRY *)(GLenum, GLuint))SDL_GL_GetProcAddress("glBindTexture");
    AppPixelStorei = (void (APIENTRY *)(GLenum, GLint))SDL_GL_GetProcAddress("glPixelStorei");
    AppTexImage2D = (void (APIENTRY *)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *))SDL_GL_GetProcAddress("glTexImage2D");
    AppGetError = (GLenum (APIENTRY *)(void))SDL_GL_GetProcAddress("glGetError");
    REQUIRE(AppGenTextures && AppBindTexture && AppPixelStorei && AppTexImage2D && AppGetError);
}

static void CheckWrappedFormats(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_RGBA64_FLOAT };
    const bool opengl = (SDL_strcmp(driver, "opengl") == 0);
    const char *property = opengl ? SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_NUMBER : SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_NUMBER;
    const char *result_property = opengl ? SDL_PROP_TEXTURE_OPENGL_TEXTURE_NUMBER : SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_NUMBER;
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    LoadAppFunctions();
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_Texture *texture;
        GLuint app_texture = 0;

        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, formats[i]);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);

        /* The property of another renderer has no effect */
        SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, renderer);
        texture = SDL_CreateTextureWithProperties(renderer, props);
        CHECK(texture != NULL);
        SDL_DestroyTexture(texture);

        AppGenTextures(1, &app_texture);
        REQUIRE(app_texture != 0);
        SDL_SetNumberProperty(props, property, app_texture);
        SDL_ClearError();
        texture = SDL_CreateTextureWithProperties(renderer, props);
        printf("%s: %s\n", SDL_GetPixelFormatName(formats[i]), texture ? "created" : SDL_GetError());
        if (formats[i] == SDL_PIXELFORMAT_RGBA32 || (!opengl && formats[i] == SDL_PIXELFORMAT_RGB565)) {
            REQUIRE(texture != NULL);
            CHECK_INT((int)SDL_GetNumberProperty(SDL_GetTextureProperties(texture), result_property, 0), (int)app_texture);
        } else {
            CHECK(texture == NULL);
            CHECK(*SDL_GetError() != '\0');
        }
        SDL_DestroyTexture(texture);
        SDL_DestroyProperties(props);
    }

    DestroyRenderer(renderer);
}

/* The texture of the application was ignored without an error if the renderer doesn't support its format */
static void wrap_texture_with_other_format(void)
{
    RunWithDrivers(OPENGL | OPENGLES2, CheckWrappedFormats);
}

/* Creates a texture like an application or a video decoder does */
static GLuint CreateAppTexture(const WrappedPlane *plane)
{
    const int channels = (plane->gl_format == GL_RGBA) ? 4 : (plane->gl_format == GL_RGB) ? 3 : (plane->gl_format == GL_RG) ? 2 : 1;
    Uint8 pixels[16 * 16 * 4];
    GLuint texture = 0;
    int i;

    for (i = 0; i < plane->size * plane->size * channels; ++i) {
        pixels[i] = plane->pixel[i % channels];
    }
    while (AppGetError() != GL_NO_ERROR) {
    }
    AppGenTextures(1, &texture);
    AppBindTexture(GL_TEXTURE_2D, texture);
    AppPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    AppTexImage2D(GL_TEXTURE_2D, 0, plane->internalformat, plane->size, plane->size, 0, plane->gl_format, GL_UNSIGNED_BYTE, pixels);
    return (AppGetError() == GL_NO_ERROR) ? texture : 0;
}

static void CheckWrappedTextures(void)
{
    const bool opengl = (SDL_strcmp(driver, "opengl") == 0);
    SDL_Renderer *renderer;
    int i = 0;

    REQUIRE(SDL_SetHint("SDL_RENDER_OPENGL_NV12_RG_SHADER", "1"));
    renderer = CreateRenderer();
    LoadAppFunctions();

    while (i < SDL_arraysize(wrapped_planes)) {
        const SDL_PixelFormat format = wrapped_planes[i].format;
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_Texture *texture;
        bool supported = true;

        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
        for (; i < SDL_arraysize(wrapped_planes) && wrapped_planes[i].format == format; ++i) {
            const GLuint plane = CreateAppTexture(&wrapped_planes[i]);
            if (!plane) {
                supported = false;
            }
            SDL_SetNumberProperty(props, opengl ? wrapped_planes[i].opengl_property : wrapped_planes[i].opengles2_property, plane);
        }
        if (supported) {
            texture = SDL_CreateTextureWithProperties(renderer, props);
            REQUIRE(texture != NULL);
            Clear(renderer, 0x000000);
            REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
            if (!CHECK_PIXEL(renderer, 5, 5, 0xff0000)) {
                printf("    for %s\n", SDL_GetPixelFormatName(format));
            }
            SDL_DestroyTexture(texture);
        } else {
            printf("%s: no texture for %s\n", driver, SDL_GetPixelFormatName(format));
        }
        SDL_DestroyProperties(props);
    }
    DestroyRenderer(renderer);
    SDL_ResetHint("SDL_RENDER_OPENGL_NV12_RG_SHADER");
}

/* A texture of the application was cleared when SDL wrapped it */
static void wrap_existing_texture(void)
{
    RunWithDrivers(OPENGL | OPENGLES2, CheckWrappedTextures);
}

static void CheckClippedTarget(void)
{
    const SDL_Rect clip = { 0, 0, OUTPUT_SIZE, 16 };
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, OUTPUT_SIZE, OUTPUT_SIZE);
    int frame;

    REQUIRE(target != NULL);
    REQUIRE(SDL_SetRenderClipRect(renderer, &clip));
    REQUIRE(SDL_SetRenderTarget(renderer, target));
    REQUIRE(SDL_SetRenderClipRect(renderer, &clip));

    for (frame = 0; frame < 2; ++frame) {
        REQUIRE(SDL_SetRenderTarget(renderer, target));
        Clear(renderer, 0x000000);
        Fill(renderer, 0x00ff00);
        CHECK_PIXEL(renderer, 32, 4, 0x00ff00);
        CHECK_PIXEL(renderer, 32, 60, 0x000000);

        REQUIRE(SDL_SetRenderTarget(renderer, NULL));
        Clear(renderer, 0x000000);
        Fill(renderer, 0xff0000);
        CHECK_PIXEL(renderer, 32, 4, 0xff0000);
        CHECK_PIXEL(renderer, 32, 60, 0x000000);
        REQUIRE(SDL_RenderPresent(renderer));
    }
    DestroyRenderer(renderer);
}

/* The rows of a window count from the bottom, but the clip rect wasn't set again for the same rect on a texture */
static void same_clip_rect_on_target(void)
{
    RunWithDrivers(SOFTWARE | ALL_GL, CheckClippedTarget);
}

/* Memory of the same size is reused immediately, like many allocators do */
#define MAX_REUSED_BLOCKS 256

static struct
{
    void *mem;
    size_t size;
    bool free;
} reused_blocks[MAX_REUSED_BLOCKS];
static int num_reused_blocks;
static SDL_calloc_func reused_calloc;
static SDL_realloc_func reused_realloc;
static SDL_free_func reused_free;

static void *SDLCALL ReusingCalloc(size_t nmemb, size_t size)
{
    void *mem;
    int i;

    for (i = 0; i < num_reused_blocks; ++i) {
        if (reused_blocks[i].free && reused_blocks[i].size == nmemb * size) {
            reused_blocks[i].free = false;
            SDL_memset(reused_blocks[i].mem, 0, nmemb * size);
            return reused_blocks[i].mem;
        }
    }
    mem = reused_calloc(nmemb, size);
    if (mem && num_reused_blocks < SDL_arraysize(reused_blocks)) {
        reused_blocks[num_reused_blocks].mem = mem;
        reused_blocks[num_reused_blocks].size = nmemb * size;
        ++num_reused_blocks;
    }
    return mem;
}

static void *SDLCALL ReusingRealloc(void *mem, size_t size)
{
    int i;

    /* The old address may be used for a block with another size after this */
    for (i = 0; mem && i < num_reused_blocks; ++i) {
        if (reused_blocks[i].mem == mem) {
            reused_blocks[i] = reused_blocks[--num_reused_blocks];
            break;
        }
    }
    return reused_realloc(mem, size);
}

static void SDLCALL ReusingFree(void *mem)
{
    int i;

    for (i = 0; mem && i < num_reused_blocks; ++i) {
        if (reused_blocks[i].mem == mem) {
            reused_blocks[i].free = true;
            return;
        }
    }
    reused_free(mem);
}

/* Every column has its own color */
static SDL_Texture *CreateStripes(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_Palette *palette, SDL_ScaleMode scale_mode, int size)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STATIC, size, size);
    SDL_Surface *surface = SDL_CreateSurface(size, size, format);
    int x, y;

    REQUIRE(texture != NULL);
    REQUIRE(surface != NULL);
    REQUIRE(!palette || SDL_SetSurfacePalette(surface, palette));
    REQUIRE(!palette || SDL_SetTexturePalette(texture, palette));
    for (y = 0; y < size; ++y) {
        for (x = 0; x < size; ++x) {
            const Uint8 value = (Uint8)(x * 255 / (size - 1));
            REQUIRE(SDL_WriteSurfacePixel(surface, x, y, value, value, value, 255));
        }
    }
    REQUIRE(SDL_UpdateTexture(texture, NULL, surface->pixels, surface->pitch));
    REQUIRE(SDL_SetTextureScaleMode(texture, scale_mode));
    SDL_DestroySurface(surface);
    return texture;
}

static void CheckStripes(SDL_PixelFormat format, SDL_ScaleMode scale_mode)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Palette *palette = NULL;
    SDL_Texture *texture;
    void *old_data;
    int x;

    if (format == SDL_PIXELFORMAT_INDEX8) {
        SDL_Color colors[256];
        for (x = 0; x < SDL_arraysize(colors); ++x) {
            colors[x].r = colors[x].g = colors[x].b = (Uint8)x;
            colors[x].a = 255;
        }
        palette = SDL_CreatePalette(256);
        REQUIRE(palette != NULL);
        REQUIRE(SDL_SetPaletteColors(palette, colors, 0, SDL_arraysize(colors)));
    }

    /* Draw a small texture, use another one, and destroy the small one */
    texture = CreateStripes(renderer, format, palette, scale_mode, 4);
    old_data = texture->internal;
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    REQUIRE(SDL_RenderPresent(renderer));
    CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA32, 8, 8, 0);
    SDL_DestroyTexture(texture);

    /* The new one gets its memory */
    texture = CreateStripes(renderer, format, palette, scale_mode, OUTPUT_SIZE);
    CHECK(texture->internal == old_data);
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    for (x = 0; x < OUTPUT_SIZE; x += 9) {
        const Uint32 value = x * 255 / (OUTPUT_SIZE - 1);
        if (!CHECK_PIXEL(renderer, x, 5, (value << 16) | (value << 8) | value)) {
            printf("    for %s\n", SDL_GetPixelFormatName(format));
            break;
        }
    }
    DestroyRenderer(renderer);
    SDL_DestroyPalette(palette);
}

static void CheckNewTexture(void)
{
    CheckStripes(SDL_PIXELFORMAT_RGBA32, SDL_SCALEMODE_PIXELART);
    CheckStripes(SDL_PIXELFORMAT_RGBX32, SDL_SCALEMODE_PIXELART);
    CheckStripes(SDL_PIXELFORMAT_INDEX8, SDL_SCALEMODE_LINEAR);
    CheckStripes(SDL_PIXELFORMAT_INDEX8, SDL_SCALEMODE_PIXELART);
}

/* A new texture was drawn with the size of a destroyed one if it had the same address */
static void new_texture_in_old_memory(void)
{
    SDL_malloc_func malloc_func;

    SDL_GetMemoryFunctions(&malloc_func, &reused_calloc, &reused_realloc, &reused_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, ReusingCalloc, ReusingRealloc, ReusingFree));
    RunWithDrivers(OPENGL | OPENGLES2, CheckNewTexture);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, reused_calloc, reused_realloc, reused_free));
}

static void CheckOpaqueFormats(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGBX32, SDL_PIXELFORMAT_BGRX32 };
    static const SDL_PixelFormat target_formats[] = { SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_RGBX32, SDL_PIXELFORMAT_BGRX32 };
    static const SDL_BlendMode blend_modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    static const SDL_ScaleMode scale_modes[] = { SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_PIXELART };
    SDL_Renderer *renderer = CreateRenderer();
    int i, j, k, l;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Texture *texture = SDL_CreateTexture(renderer, formats[i], SDL_TEXTUREACCESS_STATIC, 16, 16);
        Uint8 pixels[16 * 16 * 4];

        /* The last byte isn't used by the format */
        REQUIRE(texture != NULL);
        for (j = 0; j < sizeof(pixels); j += 4) {
            pixels[j + 0] = (formats[i] == SDL_PIXELFORMAT_RGBX32) ? 0xc0 : 0x40;
            pixels[j + 1] = 0x80;
            pixels[j + 2] = (formats[i] == SDL_PIXELFORMAT_RGBX32) ? 0x40 : 0xc0;
            pixels[j + 3] = 0;
        }
        REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, 16 * 4));

        for (j = 0; j < SDL_arraysize(target_formats); ++j) {
            SDL_Texture *target = SDL_CreateTexture(renderer, target_formats[j], SDL_TEXTUREACCESS_TARGET, 16, 16);

            REQUIRE(target != NULL);
            REQUIRE(SDL_SetTextureBlendMode(target, SDL_BLENDMODE_BLEND));
            for (k = 0; k < SDL_arraysize(blend_modes); ++k) {
                for (l = 0; l < SDL_arraysize(scale_modes); ++l) {
                    REQUIRE(SDL_SetTextureBlendMode(texture, blend_modes[k]));
                    REQUIRE(SDL_SetTextureScaleMode(texture, scale_modes[l]));
                    REQUIRE(SDL_SetRenderTarget(renderer, target));
                    Clear(renderer, 0x000000);
                    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
                    REQUIRE(SDL_SetRenderTarget(renderer, NULL));
                    Clear(renderer, 0x000000);
                    REQUIRE(SDL_RenderTexture(renderer, target, NULL, NULL));
                    if (!CHECK_PIXEL(renderer, 5, 5, 0xc08040)) {
                        printf("    for %s on %s, blend mode %d\n", SDL_GetPixelFormatName(formats[i]), SDL_GetPixelFormatName(target_formats[j]), (int)blend_modes[k]);
                    }
                }
            }
            SDL_DestroyTexture(target);
        }
        SDL_DestroyTexture(texture);
    }
    DestroyRenderer(renderer);
}

/* The unused byte of a texture without alpha was used as alpha with some formats of the render target */
static void texture_without_alpha_on_target(void)
{
    RunWithDrivers(SOFTWARE | ALL_GL, CheckOpaqueFormats);
}

/* Draws a red texture on the window, on render targets, and on the window again */
static void CheckRedTextureOnTargets(SDL_Renderer *renderer, SDL_Texture *texture)
{
    static const SDL_PixelFormat target_formats[] = { SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_RGBX32, SDL_PIXELFORMAT_BGRX32 };
    int i;

    for (i = 0; i < SDL_arraysize(target_formats); ++i) {
        SDL_Texture *target = SDL_CreateTexture(renderer, target_formats[i], SDL_TEXTUREACCESS_TARGET, 16, 16);
        const int before = regression_failures;

        REQUIRE(target != NULL);
        Clear(renderer, 0x000000);
        REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);
        REQUIRE(SDL_SetRenderTarget(renderer, target));
        Clear(renderer, 0x000000);
        REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);
        REQUIRE(SDL_SetRenderTarget(renderer, NULL));
        Clear(renderer, 0x000000);
        REQUIRE(SDL_RenderTexture(renderer, target, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);
        Clear(renderer, 0x000000);
        REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);
        if (regression_failures != before) {
            printf("    for %s on %s\n", SDL_GetPixelFormatName(texture->format), SDL_GetPixelFormatName(target_formats[i]));
        }
        SDL_DestroyTexture(target);
    }
}

static void CheckYUVTargets(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < SDL_arraysize(yuv_formats); ++i) {
        SDL_Texture *texture = CreateYUVTexture(renderer, yuv_formats[i], SDL_COLORSPACE_BT601_LIMITED, SDL_TEXTUREACCESS_STATIC, 16, 16, YUV_RED);
        CheckRedTextureOnTargets(renderer, texture);
        SDL_DestroyTexture(texture);
    }
    DestroyRenderer(renderer);
}

/* Red and blue were swapped with the targets that have blue in the first byte */
static void yuv_texture_on_target(void)
{
    RunWithDrivers(SOFTWARE | OPENGL | OPENGLES2, CheckYUVTargets);
}

#ifndef EGL_GL_TEXTURE_2D_KHR
#define EGL_GL_TEXTURE_2D_KHR 0x30B1
#endif

/* Creates an EGL image from a texture of the application, and an SDL texture from the image like a video decoder does */
static void CheckExternalTexture(void)
{
    static const WrappedPlane red = { SDL_PIXELFORMAT_RGBA32, NULL, NULL, 16, GL_RGBA, GL_RGBA, { 255, 0, 0, 255 } };
    SDL_Renderer *renderer = CreateRenderer();
    void *(APIENTRY *create_image)(void *display, void *context, unsigned int target, void *buffer, const int *attribs) = (void *(APIENTRY *)(void *, void *, unsigned int, void *, const int *))SDL_EGL_GetProcAddress("eglCreateImageKHR");
    unsigned int (APIENTRY *destroy_image)(void *display, void *image) = (unsigned int (APIENTRY *)(void *, void *))SDL_EGL_GetProcAddress("eglDestroyImageKHR");
    void (APIENTRY *set_image)(GLenum target, void *image) = (void (APIENTRY *)(GLenum, void *))SDL_GL_GetProcAddress("glEGLImageTargetTexture2DOES");
    void *display = SDL_EGL_GetCurrentDisplay();
    void *image;
    SDL_Texture *texture;
    SDL_PropertiesID props;

    if (!SDL_GL_ExtensionSupported("GL_OES_EGL_image_external") || !create_image || !destroy_image || !set_image) {
        SKIP("external textures are not supported");
    }
    LoadAppFunctions();
    image = create_image(display, SDL_GL_GetCurrentContext(), EGL_GL_TEXTURE_2D_KHR, (void *)(uintptr_t)CreateAppTexture(&red), NULL);
    if (!image) {
        SKIP("a texture can't be used as an EGL image");
    }
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_EXTERNAL_OES, SDL_TEXTUREACCESS_STATIC, 16, 16);
    REQUIRE(texture != NULL);
    props = SDL_GetTextureProperties(texture);
    AppBindTexture((GLenum)SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_TARGET_NUMBER, 0),
                   (GLuint)SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_NUMBER, 0));
    set_image((GLenum)SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_TARGET_NUMBER, 0), image);
    REQUIRE(AppGetError() == GL_NO_ERROR);

    CheckRedTextureOnTargets(renderer, texture);

    SDL_DestroyTexture(texture);
    destroy_image(display, image);
    DestroyRenderer(renderer);
}

/* The same as above for textures that a video decoder fills, for example on Android */
static void external_texture_on_target(void)
{
    RunWithDrivers(OPENGLES2, CheckExternalTexture);
}

static void CheckUnspecifiedMatrix(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21 };
    const SDL_Colorspace unspecified = SDL_DEFINE_COLORSPACE(SDL_COLOR_TYPE_YCBCR, SDL_COLOR_RANGE_LIMITED, SDL_COLOR_PRIMARIES_BT709, SDL_TRANSFER_CHARACTERISTICS_BT709, SDL_MATRIX_COEFFICIENTS_UNSPECIFIED, SDL_CHROMA_LOCATION_LEFT);
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        /* Red in BT.709 for a size of HD video, and in BT.601 for a smaller one */
        SDL_Texture *hd = CreateYUVTexture(renderer, formats[i], unspecified, SDL_TEXTUREACCESS_STATIC, 1280, 720, 63, 102, 240);
        SDL_Texture *sd = CreateYUVTexture(renderer, formats[i], unspecified, SDL_TEXTUREACCESS_STATIC, 320, 240, YUV_RED);
        const int before = regression_failures;

        REQUIRE(SDL_RenderTexture(renderer, hd, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);
        REQUIRE(SDL_RenderTexture(renderer, sd, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);
        if (regression_failures != before) {
            printf("    for %s\n", SDL_GetPixelFormatName(formats[i]));
        }
        SDL_DestroyTexture(hd);
        SDL_DestroyTexture(sd);
    }
    DestroyRenderer(renderer);
}

/* The size of the texture decides which matrix is used if the colorspace doesn't specify one */
static void yuv_matrix_for_size(void)
{
    RunWithDrivers(SOFTWARE | OPENGL | OPENGLES2, CheckUnspecifiedMatrix);
}

/* The whole output is red */
static void CheckRedOutput(int line, SDL_Renderer *renderer)
{
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, NULL);
    int x, y;
    int num_wrong = 0;

    REQUIRE(surface != NULL);
    for (y = 0; y < surface->h; ++y) {
        for (x = 0; x < surface->w; ++x) {
            Uint8 r, g, b, a;

            REQUIRE(SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a));
            if (r < 250 || g > 5 || b > 5) {
                ++num_wrong;
            }
        }
    }
    if (num_wrong) {
        ++regression_failures;
        printf("%s:%d: %s: the number of pixels that aren't red is %d, expected 0\n", __FILE__, line, driver, num_wrong);
    }
    SDL_DestroySurface(surface);
}

static void CheckRepeatedTextures(void)
{
    static const int sizes[] = { 16, 24 }; /* 24 is not a power of two */
    static const float xy[] = { 0.0f, 0.0f, 64.0f, 0.0f, 64.0f, 64.0f, 0.0f, 64.0f };
    static const float uv[] = { 0.0f, 0.0f, 3.0f, 0.0f, 3.0f, 3.0f, 0.0f, 3.0f };
    static const Uint8 indices[] = { 0, 1, 2, 0, 2, 3 };
    const SDL_FColor white = { 1.0f, 1.0f, 1.0f, 1.0f };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        SDL_Texture *texture = CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA32, sizes[i], sizes[i], 0xff0000ff);

        REQUIRE(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));
        Clear(renderer, 0x000000);
        CHECK(SDL_RenderTextureTiled(renderer, texture, NULL, 1.0f, NULL));
        CheckRedOutput(__LINE__, renderer);

        if (sizes[i] == 16 || SDL_GetBooleanProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_TEXTURE_WRAPPING_BOOLEAN, false)) {
            REQUIRE(SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP));
            Clear(renderer, 0x000000);
            CHECK(SDL_RenderGeometryRaw(renderer, texture, xy, 2 * sizeof(float), &white, 0, uv, 2 * sizeof(float), 4, indices, 6, 1));
            CheckRedOutput(__LINE__, renderer);
            REQUIRE(SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO));
        }
        SDL_DestroyTexture(texture);
    }
    DestroyRenderer(renderer);
}

/* OpenGL ES 1 textures are padded to a power of two, and the padding was repeated too */
static void repeat_non_power_of_two(void)
{
    RunWithDrivers(SOFTWARE | ALL_GL, CheckRepeatedTextures);
}

static void CheckTextureEdges(void)
{
    static const SDL_ScaleMode scale_modes[] = { SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_NEAREST };
    SDL_Renderer *renderer = CreateRenderer();
    int i, x, y;

    for (i = 0; i < SDL_arraysize(scale_modes); ++i) {
        /* The first two columns and rows are red, the others blue */
        SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);
        Uint8 pixels[4][4][4];

        REQUIRE(texture != NULL);
        SDL_zeroa(pixels);
        for (y = 0; y < 4; ++y) {
            for (x = 0; x < 4; ++x) {
                pixels[y][x][(x < 2 && y < 2) ? 0 : 2] = 255;
                pixels[y][x][3] = 255;
            }
        }
        REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, sizeof(pixels[0])));
        REQUIRE(SDL_SetTextureScaleMode(texture, scale_modes[i]));
        REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
        CHECK_PIXEL(renderer, 0, 0, 0xff0000);
        CHECK_PIXEL(renderer, 0, 12, 0xff0000);
        CHECK_PIXEL(renderer, 12, 0, 0xff0000);
        CHECK_PIXEL(renderer, OUTPUT_SIZE - 1, 12, 0x0000ff);
        CHECK_PIXEL(renderer, 12, OUTPUT_SIZE - 1, 0x0000ff);
        SDL_DestroyTexture(texture);
    }
    DestroyRenderer(renderer);
}

/* The opposite edge was mixed into the edges of a scaled texture */
static void edges_of_scaled_texture(void)
{
    RunWithDrivers(SOFTWARE | ALL_GL, CheckTextureEdges);
}

static void CheckClippedViewports(void)
{
    static const SDL_Rect viewports[] = { { 0, 0, 32, 32 }, { 32, 0, 32, 32 }, { 0, 32, 32, 32 }, { 32, 32, 32, 32 } };
    const SDL_Rect clip = { 0, 0, 16, 16 };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    Clear(renderer, 0x000000);
    for (i = 0; i < SDL_arraysize(viewports); ++i) {
        REQUIRE(SDL_SetRenderViewport(renderer, &viewports[i]));
        REQUIRE(SDL_SetRenderClipRect(renderer, &clip));
        Fill(renderer, 0x00ff00);
    }
    REQUIRE(SDL_SetRenderClipRect(renderer, NULL));
    REQUIRE(SDL_SetRenderViewport(renderer, NULL));
    for (i = 0; i < SDL_arraysize(viewports); ++i) {
        CHECK_PIXEL(renderer, viewports[i].x + 8, viewports[i].y + 8, 0x00ff00);
        CHECK_PIXEL(renderer, viewports[i].x + 24, viewports[i].y + 8, 0x000000);
        CHECK_PIXEL(renderer, viewports[i].x + 8, viewports[i].y + 24, 0x000000);
    }
    DestroyRenderer(renderer);
}

/* The clip rect is relative to the viewport, but it didn't move if only the viewport changed */
static void same_clip_rect_in_viewports(void)
{
    RunWithDrivers(SOFTWARE | ALL_GL, CheckClippedViewports);
}

static void CheckDrawAfterFailure(void)
{
    /* There is no conversion from YCgCo */
    const SDL_Colorspace ycgco = SDL_DEFINE_COLORSPACE(SDL_COLOR_TYPE_YCBCR, SDL_COLOR_RANGE_FULL, SDL_COLOR_PRIMARIES_BT709, SDL_TRANSFER_CHARACTERISTICS_BT709, SDL_MATRIX_COEFFICIENTS_YCGCO, SDL_CHROMA_LOCATION_LEFT);
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12 };
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *red = CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA8888, 16, 16, 0xff0000ff);
    SDL_Texture *green = CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA8888, 16, 16, 0x00ff00ff);
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_PropertiesID props = SDL_CreateProperties();

        REQUIRE(SDL_RenderTexture(renderer, red, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);

        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, formats[i]);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, ycgco);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
        CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);
        SDL_DestroyProperties(props);

        REQUIRE(SDL_RenderTexture(renderer, green, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0x00ff00);
    }
    DestroyRenderer(renderer);
}

/* After an error, the next textures were bound to the texture unit of a chroma plane */
static void draw_after_failed_yuv_texture(void)
{
    RunWithDrivers(OPENGL | OPENGLES2, CheckDrawAfterFailure);
}

static SDL_Renderer *checked_renderer;
static int num_checked_draws;

static void (APIENTRY *RealDrawArrays)(GLenum mode, GLint first, GLsizei count);
static GLboolean (APIENTRY *AppIsEnabled)(GLenum cap);
static void (APIENTRY *AppGetIntegerv)(GLenum pname, GLint *params);
static void (APIENTRY *AppGetPointerv)(GLenum pname, GLvoid **params);

/* All arrays that OpenGL reads must be in the vertices of the current batch */
static void APIENTRY CheckingDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    static const GLenum arrays[] = { GL_VERTEX_ARRAY, GL_COLOR_ARRAY, GL_TEXTURE_COORD_ARRAY };
    static const GLenum pointers[] = { GL_VERTEX_ARRAY_POINTER, GL_COLOR_ARRAY_POINTER, GL_TEXTURE_COORD_ARRAY_POINTER };
    static const GLenum strides[] = { GL_VERTEX_ARRAY_STRIDE, GL_COLOR_ARRAY_STRIDE, GL_TEXTURE_COORD_ARRAY_STRIDE };
    static const GLenum buffer_bindings[] = {
        0x8896, /* GL_VERTEX_ARRAY_BUFFER_BINDING */
        0x8898, /* GL_COLOR_ARRAY_BUFFER_BINDING */
        0x889A  /* GL_TEXTURE_COORD_ARRAY_BUFFER_BINDING */
    };
    const uintptr_t vertices = (uintptr_t)checked_renderer->vertex_data;
    const uintptr_t end = vertices + checked_renderer->vertex_data_used;
    GLint bound_vbo = 0;
    bool valid = true;
    int i;

    if (SDL_strcmp(driver, "opengl") == 0) {
        AppGetIntegerv(0x8894 /* GL_ARRAY_BUFFER_BINDING */, &bound_vbo);
    }

    for (i = 0; i < SDL_arraysize(arrays); ++i) {
        if (AppIsEnabled(arrays[i])) {
            GLvoid *pointer = NULL;
            GLint stride = 0;

            AppGetPointerv(pointers[i], &pointer);
            AppGetIntegerv(strides[i], &stride);
            if (bound_vbo != 0) {
                GLint array_vbo = 0;
                AppGetIntegerv(buffer_bindings[i], &array_vbo);
                if (array_vbo != bound_vbo ||
                    (uintptr_t)pointer + (uintptr_t)(first + count - 1) * stride >= checked_renderer->vertex_data_used) {
                    printf("%s: array 0x%x is not in the current VBO vertices\n", driver, (unsigned int)arrays[i]);
                    valid = false;
                }
            } else if ((uintptr_t)pointer < vertices || (uintptr_t)pointer + (uintptr_t)(first + count - 1) * stride >= end) {
                printf("%s: array 0x%x is not in the current vertices\n", driver, (unsigned int)arrays[i]);
                valid = false;
            }
        }
    }
    CHECK(valid);
    if (valid) {
        RealDrawArrays(mode, first, count);
    }
    ++num_checked_draws;
}

static const FunctionHook checked_functions[] = {
    { "glDrawArrays", (SDL_FunctionPointer)CheckingDrawArrays, (SDL_FunctionPointer *)&RealDrawArrays },
    { NULL, NULL, NULL }
};

static void CheckUntexturedDraws(void)
{
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    int i, j;

    HookFunctions(checked_functions);
    for (i = 0; i < 2; ++i) {
        /* The memory for vertices of a new renderer is small, and grows below */
        renderer = CreateRenderer();
        checked_renderer = renderer;
        AppIsEnabled = (GLboolean (APIENTRY *)(GLenum))SDL_GL_GetProcAddress("glIsEnabled");
        AppGetIntegerv = (void (APIENTRY *)(GLenum, GLint *))SDL_GL_GetProcAddress("glGetIntegerv");
        AppGetPointerv = (void (APIENTRY *)(GLenum, GLvoid **))SDL_GL_GetProcAddress("glGetPointerv");
        REQUIRE(AppIsEnabled && AppGetIntegerv && AppGetPointerv);

        texture = CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA32, 16, 16, 0xffffffff);
        Clear(renderer, 0x000000);
        REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xffffff);

        /* After an update or a new texture, draw many rectangles without a texture */
        if (i == 0) {
            const Uint32 pixel = 0xffffffff;
            const SDL_Rect rect = { 0, 0, 1, 1 };
            REQUIRE(SDL_UpdateTexture(texture, &rect, &pixel, sizeof(pixel)));
        } else {
            CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA32, 16, 16, 0xffffffff);
        }
        num_checked_draws = 0;
        for (j = 0; j < 100; ++j) {
            Fill(renderer, 0x00ff00);
        }
        CHECK_PIXEL(renderer, 5, 5, 0x00ff00);
        CHECK(num_checked_draws > 0);
        DestroyRenderer(renderer);
    }
}

/* OpenGL ES 1 still read the texture coordinates of an old batch, whose memory may be gone */
static void untextured_draw_after_update(void)
{
    RunWithDrivers(OPENGL | OPENGLES, CheckUntexturedDraws);
}

static void CheckDrawAfterFailedTarget(void)
{
    SDL_Renderer *renderer = CreateFailingRenderer();
    SDL_Texture *texture = CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA32, 16, 16, SDL_Swap32BE(0x00ff00ff));

    Clear(renderer, 0x000000);
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    CHECK_PIXEL(renderer, 5, 5, 0x00ff00);

    framebuffer_is_incomplete = true;
    CheckFailedTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET);
    framebuffer_is_incomplete = false;

    Clear(renderer, 0x000000);
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    CHECK_PIXEL(renderer, 5, 5, 0x00ff00);
    DestroyRenderer(renderer);
}

/* OpenGL ES 1 didn't bind the last texture again after the creation of another one failed */
static void draw_after_failed_target(void)
{
    RunWithDrivers(ALL_GL, CheckDrawAfterFailedTarget);
}

static void CheckDestroyedIndexedTexture(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int shared;

    for (shared = 0; shared < 2; ++shared) {
        SDL_Palette *red = CreateSolidPalette(255, 0, 0);
        SDL_Palette *blue = CreateSolidPalette(0, 0, 255);
        SDL_Texture *texture = CreateIndexedTexture(renderer, red);
        SDL_Texture *other = CreateIndexedTexture(renderer, shared ? red : blue);

        Clear(renderer, 0x00ff00);
        REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
        SDL_DestroyTexture(texture);
        CHECK_PIXEL(renderer, 5, 5, 0xff0000);

        SDL_DestroyTexture(other);
        SDL_DestroyPalette(red);
        SDL_DestroyPalette(blue);
    }
    DestroyRenderer(renderer);
}

/* The palette was removed before the texture was drawn, unless it was the last texture with this palette */
static void destroy_indexed_texture_after_draw(void)
{
    RunWithDrivers(SOFTWARE | ALL_GL, CheckDestroyedIndexedTexture);
}

static void ResetViewState(SDL_Renderer *renderer)
{
    REQUIRE(SDL_SetRenderViewport(renderer, NULL));
    REQUIRE(SDL_SetRenderClipRect(renderer, NULL));
    REQUIRE(SDL_SetRenderScale(renderer, 1.0f, 1.0f));
    REQUIRE(SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED));
}

static void CheckWindowShape(void)
{
    const SDL_Rect left = { 0, 0, OUTPUT_SIZE / 2, OUTPUT_SIZE };
    const SDL_Rect corner = { 0, 0, 16, 16 };
    SDL_Surface *shape = SDL_CreateSurface(OUTPUT_SIZE, OUTPUT_SIZE, SDL_PIXELFORMAT_ARGB8888);
    SDL_Window *window = SDL_CreateWindow("regress_render_gl", OUTPUT_SIZE, OUTPUT_SIZE, SDL_WINDOW_TRANSPARENT);
    SDL_Renderer *renderer;
    int i;

    /* Only the left half is a part of the window */
    REQUIRE(shape != NULL);
    REQUIRE(SDL_FillSurfaceRect(shape, NULL, 0));
    REQUIRE(SDL_FillSurfaceRect(shape, &left, 0xffffffff));
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetWindowShape(window, shape));
    renderer = SDL_CreateRenderer(window, driver);
    REQUIRE(renderer != NULL);

    for (i = 0; i < 6; ++i) {
        int logical_w = 0, logical_h = 0;
        float scale_x = 0.0f, scale_y = 0.0f;
        SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
        SDL_Rect rect;

        printf("%s: state %d\n", driver, i);
        ResetViewState(renderer);
        Clear(renderer, 0xff0000);
        switch (i) {
        case 1:
            REQUIRE(SDL_SetRenderViewport(renderer, &corner));
            break;
        case 2:
            REQUIRE(SDL_SetRenderClipRect(renderer, &corner));
            break;
        case 3:
            REQUIRE(SDL_SetRenderScale(renderer, 0.5f, 0.5f));
            break;
        case 4:
            REQUIRE(SDL_SetRenderLogicalPresentation(renderer, 64, 32, SDL_LOGICAL_PRESENTATION_LETTERBOX));
            break;
        case 5:
            REQUIRE(SDL_SetRenderLogicalPresentation(renderer, 16, 16, SDL_LOGICAL_PRESENTATION_STRETCH));
            REQUIRE(SDL_SetRenderViewport(renderer, &corner));
            REQUIRE(SDL_SetRenderClipRect(renderer, &corner));
            break;
        default:
            break;
        }
        REQUIRE(SDL_RenderPresent(renderer));

        /* The application still has the state that it has set */
        CHECK(SDL_RenderViewportSet(renderer) == (i == 1 || i == 5));
        CHECK(SDL_RenderClipEnabled(renderer) == (i == 2 || i == 5));
        REQUIRE(SDL_GetRenderScale(renderer, &scale_x, &scale_y));
        CHECK(scale_x == ((i == 3) ? 0.5f : 1.0f) && scale_y == scale_x);
        REQUIRE(SDL_GetRenderLogicalPresentation(renderer, &logical_w, &logical_h, &mode));
        CHECK_INT(logical_w, (i == 4) ? 64 : (i == 5) ? 16 : 0);
        CHECK_INT(logical_h, (i == 4) ? 32 : (i == 5) ? 16 : 0);
        if (i == 1 || i == 5) {
            REQUIRE(SDL_GetRenderViewport(renderer, &rect));
            CHECK(SDL_RectsEqual(&rect, &corner));
        }

        ResetViewState(renderer);
        CHECK_PIXEL(renderer, 4, 4, 0xff0000);
        CHECK_PIXEL(renderer, 28, 60, 0xff0000);
        CHECK_PIXEL(renderer, 36, 4, 0x000000);
        CHECK_PIXEL(renderer, 36, 60, 0x000000);
        CHECK_PIXEL(renderer, 60, 4, 0x000000);
        CHECK_PIXEL(renderer, 60, 60, 0x000000);
    }

    /* Drawing after that uses the state of the application */
    Clear(renderer, 0xff0000);
    REQUIRE(SDL_SetRenderViewport(renderer, &corner));
    REQUIRE(SDL_RenderPresent(renderer));
    Clear(renderer, 0x0000ff);
    Fill(renderer, 0x00ff00);
    REQUIRE(SDL_SetRenderViewport(renderer, NULL));
    CHECK_PIXEL(renderer, 4, 4, 0x00ff00);
    CHECK_PIXEL(renderer, 20, 4, 0x0000ff);
    CHECK_PIXEL(renderer, 4, 20, 0x0000ff);

    SDL_DestroySurface(shape);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
}

/* The shape was drawn with the viewport, clip rectangle and logical size of the application */
static void window_shape_with_viewport(void)
{
    /* The software renderer doesn't support the blend mode for this */
    RunWithDrivers(ALL_GL, CheckWindowShape);
}

/* Streaming VBO ring buffer hooks and verification for the desktop OpenGL renderer */
static PFNGLGENBUFFERSARBPROC RealGenBuffers;
static PFNGLDELETEBUFFERSARBPROC RealDeleteBuffers;
static PFNGLBINDBUFFERARBPROC RealBindBuffer;
static PFNGLBUFFERDATAARBPROC RealBufferData;
static PFNGLBUFFERSUBDATAARBPROC RealBufferSubData;

static struct
{
    int gen_count;
    int delete_count;
    int bind_nonzero_count;
    int bind_zero_count;
    int orphan_count;
    int subdata_count;
    GLuint last_bound;
} vbo_stats;

static void APIENTRY HookedGenBuffers(GLsizei n, GLuint *buffers)
{
    vbo_stats.gen_count += n;
    RealGenBuffers(n, buffers);
}

static void APIENTRY HookedDeleteBuffers(GLsizei n, const GLuint *buffers)
{
    int i;
    for (i = 0; i < n; ++i) {
        if (buffers[i] != 0) {
            ++vbo_stats.delete_count;
        }
    }
    RealDeleteBuffers(n, buffers);
}

static void APIENTRY HookedBindBuffer(GLenum target, GLuint buffer)
{
    if (target == GL_ARRAY_BUFFER_ARB) {
        if (buffer != 0) {
            ++vbo_stats.bind_nonzero_count;
        } else {
            ++vbo_stats.bind_zero_count;
        }
        vbo_stats.last_bound = buffer;
    }
    RealBindBuffer(target, buffer);
}

static void APIENTRY HookedBufferData(GLenum target, GLsizeiptrARB size, const GLvoid *data, GLenum usage)
{
    if (target == GL_ARRAY_BUFFER_ARB && data == NULL && size > 0) {
        ++vbo_stats.orphan_count;
    }
    RealBufferData(target, size, data, usage);
}

static void APIENTRY HookedBufferSubData(GLenum target, GLintptrARB offset, GLsizeiptrARB size, const GLvoid *data)
{
    if (target == GL_ARRAY_BUFFER_ARB && size > 0) {
        ++vbo_stats.subdata_count;
    }
    RealBufferSubData(target, offset, size, data);
}

static const FunctionHook vbo_hooks[] = {
    { "glGenBuffers", (SDL_FunctionPointer)HookedGenBuffers, (SDL_FunctionPointer *)&RealGenBuffers },
    { "glGenBuffersARB", (SDL_FunctionPointer)HookedGenBuffers, (SDL_FunctionPointer *)&RealGenBuffers },
    { "glDeleteBuffers", (SDL_FunctionPointer)HookedDeleteBuffers, (SDL_FunctionPointer *)&RealDeleteBuffers },
    { "glDeleteBuffersARB", (SDL_FunctionPointer)HookedDeleteBuffers, (SDL_FunctionPointer *)&RealDeleteBuffers },
    { "glBindBuffer", (SDL_FunctionPointer)HookedBindBuffer, (SDL_FunctionPointer *)&RealBindBuffer },
    { "glBindBufferARB", (SDL_FunctionPointer)HookedBindBuffer, (SDL_FunctionPointer *)&RealBindBuffer },
    { "glBufferData", (SDL_FunctionPointer)HookedBufferData, (SDL_FunctionPointer *)&RealBufferData },
    { "glBufferDataARB", (SDL_FunctionPointer)HookedBufferData, (SDL_FunctionPointer *)&RealBufferData },
    { "glBufferSubData", (SDL_FunctionPointer)HookedBufferSubData, (SDL_FunctionPointer *)&RealBufferSubData },
    { "glBufferSubDataARB", (SDL_FunctionPointer)HookedBufferSubData, (SDL_FunctionPointer *)&RealBufferSubData },
    { NULL, NULL, NULL }
};

static void VerifyPrimitivesRender(SDL_Renderer *renderer)
{
    SDL_Texture *tex = CreateSolidTexture(renderer, SDL_PIXELFORMAT_RGBA32, 8, 8, 0xFF0000FFu);
    const SDL_FRect quad = { 4.0f, 4.0f, 16.0f, 16.0f };
    const SDL_FRect tex_dst = { 28.0f, 4.0f, 16.0f, 16.0f };
    int frame;

    for (frame = 0; frame < 12; ++frame) {
        Clear(renderer, 0x000000);

        /* Untextured filled rect (geometry) */
        REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 255, 0, 255));
        REQUIRE(SDL_RenderFillRect(renderer, &quad));

        /* Textured quad */
        REQUIRE(SDL_RenderTexture(renderer, tex, NULL, &tex_dst));

        /* Lines */
        REQUIRE(SDL_SetRenderDrawColor(renderer, 255, 255, 0, 255));
        REQUIRE(SDL_RenderLine(renderer, 4.0f, 36.0f, 40.0f, 36.0f));

        /* Points */
        REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 255, 255, 255));
        REQUIRE(SDL_RenderPoint(renderer, 12.0f, 50.0f));

        REQUIRE(SDL_FlushRenderer(renderer));
    }

    CHECK_PIXEL(renderer, 10, 10, 0x00ff00);
    CHECK_PIXEL(renderer, 34, 10, 0xff0000);
    CHECK_PIXEL(renderer, 20, 36, 0xffff00);
    CHECK_PIXEL(renderer, 12, 50, 0x00ffff);
    CHECK_PIXEL(renderer, 58, 58, 0x000000);

    SDL_DestroyTexture(tex);
}

static void CheckStreamingVBO(void)
{
    SDL_Renderer *renderer;

    /* 1. VBO streaming path enabled (default on GL 1.5+ / GL_ARB_vertex_buffer_object) */
    SDL_zero(vbo_stats);
    HookFunctions(vbo_hooks);
    SDL_ResetHint("GL_ARB_vertex_buffer_object");
    renderer = CreateRenderer();
    VerifyPrimitivesRender(renderer);
    CHECK_INT(vbo_stats.gen_count, 8);
    CHECK(vbo_stats.bind_nonzero_count >= 12);
    CHECK_INT(vbo_stats.bind_zero_count, vbo_stats.bind_nonzero_count);
    CHECK_INT((int)vbo_stats.last_bound, 0);
    CHECK(vbo_stats.orphan_count > 0);
    CHECK(vbo_stats.subdata_count > 0);
    DestroyRenderer(renderer);
    CHECK_INT(vbo_stats.delete_count, 8);

    /* 2. Client-side vertex array fallback when VBO support is disabled */
    SDL_zero(vbo_stats);
    SDL_SetHint("GL_ARB_vertex_buffer_object", "0");
    renderer = CreateRenderer();
    VerifyPrimitivesRender(renderer);
    CHECK_INT(vbo_stats.gen_count, 0);
    CHECK_INT(vbo_stats.bind_nonzero_count, 0);
    DestroyRenderer(renderer);
    static const FunctionHook no_hooks[] = { { NULL, NULL, NULL } };
    SDL_ResetHint("GL_ARB_vertex_buffer_object");
    HookFunctions(no_hooks);
}

static void streaming_vbo_rendering_and_fallback(void)
{
    RunWithDrivers(OPENGL, CheckStreamingVBO);
}

static void CheckGLES2ExtraTextureFormatsPass(void)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_RGBA5551,
        SDL_PIXELFORMAT_RGBA4444,
        SDL_PIXELFORMAT_BGRA32,
        SDL_PIXELFORMAT_BGRX32,
        SDL_PIXELFORMAT_RGBA32,
        SDL_PIXELFORMAT_RGBX32
    };
    SDL_Renderer *renderer = CreateRenderer();
    int i, j;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_PixelFormat fmt = formats[i];
        SDL_Texture *src = SDL_CreateTexture(renderer, fmt, SDL_TEXTUREACCESS_STATIC, 16, 16);
        SDL_Surface *surf;

        REQUIRE(src != NULL);
        CHECK_INT((int)src->format, (int)fmt);

        surf = SDL_CreateSurface(16, 16, fmt);
        REQUIRE(surf != NULL);
        if (fmt == SDL_PIXELFORMAT_BGRX32 || fmt == SDL_PIXELFORMAT_RGBX32) {
            /* Set red with zero in the unused X byte to verify opaque shader path under blending */
            Uint8 *px = (Uint8 *)surf->pixels;
            int k;
            for (k = 0; k < 16 * 16; ++k) {
                if (fmt == SDL_PIXELFORMAT_BGRX32) {
                    px[k * 4 + 0] = 0x00; /* B */
                    px[k * 4 + 1] = 0x00; /* G */
                    px[k * 4 + 2] = 0xFF; /* R */
                    px[k * 4 + 3] = 0x00; /* X (must be treated as opaque) */
                } else {
                    px[k * 4 + 0] = 0xFF; /* R */
                    px[k * 4 + 1] = 0x00; /* G */
                    px[k * 4 + 2] = 0x00; /* B */
                    px[k * 4 + 3] = 0x00; /* X (must be treated as opaque) */
                }
            }
        } else {
            REQUIRE(SDL_FillSurfaceRect(surf, NULL, SDL_MapSurfaceRGBA(surf, 0xFF, 0x00, 0x00, 0xFF)));
        }
        REQUIRE(SDL_UpdateTexture(src, NULL, surf->pixels, surf->pitch));
        SDL_DestroySurface(surf);
        REQUIRE(SDL_SetTextureBlendMode(src, SDL_BLENDMODE_BLEND));

        /* Render directly to window framebuffer */
        REQUIRE(SDL_SetRenderTarget(renderer, NULL));
        Clear(renderer, 0x00FF00);
        REQUIRE(SDL_RenderTexture(renderer, src, NULL, NULL));
        CHECK_PIXEL(renderer, 5, 5, 0xFF0000);

        /* Render onto every target format and verify both target readback and blit to window */
        for (j = 0; j < SDL_arraysize(formats); ++j) {
            SDL_Texture *target = SDL_CreateTexture(renderer, formats[j], SDL_TEXTUREACCESS_TARGET, 16, 16);
            REQUIRE(target != NULL);
            CHECK_INT((int)target->format, (int)formats[j]);

            REQUIRE(SDL_SetRenderTarget(renderer, target));
            Clear(renderer, 0x0000FF);
            REQUIRE(SDL_RenderTexture(renderer, src, NULL, NULL));
            CHECK_PIXEL(renderer, 5, 5, 0xFF0000);

            REQUIRE(SDL_SetRenderTarget(renderer, NULL));
            Clear(renderer, 0x0000FF);
            REQUIRE(SDL_RenderTexture(renderer, target, NULL, NULL));
            CHECK_PIXEL(renderer, 5, 5, 0xFF0000);

            SDL_DestroyTexture(target);
        }

        SDL_DestroyTexture(src);
    }

    DestroyRenderer(renderer);
}

static void CheckGLES2ExtraTextureFormats(void)
{
    /* Pass 1: default driver capabilities (with GL_EXT_texture_format_BGRA8888 if available) */
    CheckGLES2ExtraTextureFormatsPass();

    /* Pass 2: explicitly disable GL_EXT_texture_format_BGRA8888 to verify shader colorswap fallback */
    SDL_SetHint("GL_EXT_texture_format_BGRA8888", "0");
    CheckGLES2ExtraTextureFormatsPass();
    SDL_ResetHint("GL_EXT_texture_format_BGRA8888");
}

static void gles2_extra_texture_formats(void)
{
    RunWithDrivers(OPENGLES2, CheckGLES2ExtraTextureFormats);
}

static void CheckGenerateTextureMipmap(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_PropertiesID props;
    SDL_Texture *tex;
    SDL_Texture *stream_tex;
    SDL_Texture *target_tex;
    Uint32 pixels[16 * 16];
    int x, y;
    void *locked_pixels = NULL;
    int locked_pitch = 0;

    /* NULL texture must fail cleanly */
    CHECK(!SDL_GenerateTextureMipmap(NULL));

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTURE_CREATE_MIPMAPS_BOOLEAN, true);
    tex = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    REQUIRE(tex != NULL);

    if (SDL_strcmp(driver, "software") == 0) {
        CHECK(!SDL_GenerateTextureMipmap(tex));
        SDL_DestroyTexture(tex);
        DestroyRenderer(renderer);
        return;
    }

    /* Fill 16x16 alternating red/blue checkerboard (little-endian RGBA32 bytes: R,G,B,A) */
    for (y = 0; y < 16; ++y) {
        for (x = 0; x < 16; ++x) {
            const bool red = (((x + y) & 1) == 0);
            pixels[y * 16 + x] = red ? 0xFF0000FFu : 0xFFFF0000u;
        }
    }
    REQUIRE(SDL_UpdateTexture(tex, NULL, pixels, 16 * 4));
    REQUIRE(SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR));
    REQUIRE(SDL_GenerateTextureMipmap(tex));

    /* Draw 16x16 checkerboard downscaled to 1x1 and verify mipmap averaging (~purple) */
    {
        SDL_FRect dst = { 4.0f, 4.0f, 1.0f, 1.0f };
        SDL_Rect sample = { 4, 4, 1, 1 };
        SDL_Surface *readback;
        Uint8 r = 0, g = 0, b = 0, a = 0;

        Clear(renderer, 0x00FF00);
        REQUIRE(SDL_RenderTexture(renderer, tex, NULL, &dst));
        readback = SDL_RenderReadPixels(renderer, &sample);
        REQUIRE(readback != NULL);
        REQUIRE(SDL_ReadSurfacePixel(readback, 0, 0, &r, &g, &b, &a));
        CHECK(r >= 100 && r <= 155);
        CHECK(g <= 20);
        CHECK(b >= 100 && b <= 155);
        SDL_DestroySurface(readback);
    }

    /* Streaming texture: locked must fail, unlocked must succeed */
    stream_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, 8, 8);
    REQUIRE(stream_tex != NULL);
    REQUIRE(SDL_LockTexture(stream_tex, NULL, &locked_pixels, &locked_pitch));
    CHECK(!SDL_GenerateTextureMipmap(stream_tex));
    SDL_memset(locked_pixels, 0xFF, (size_t)locked_pitch * 8);
    SDL_UnlockTexture(stream_tex);
    CHECK(SDL_GenerateTextureMipmap(stream_tex));

    /* Target texture: drawing then generating mipmaps must flush and succeed */
    target_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 8, 8);
    REQUIRE(target_tex != NULL);
    REQUIRE(SDL_SetRenderTarget(renderer, target_tex));
    Clear(renderer, 0xFF00FF);
    CHECK(SDL_GenerateTextureMipmap(target_tex));
    REQUIRE(SDL_SetRenderTarget(renderer, NULL));

    /* Planar YUV texture must reject mipmap generation cleanly without corrupting state */
    {
        SDL_Texture *yuv_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STATIC, 8, 8);
        if (yuv_tex) {
            CHECK(!SDL_GenerateTextureMipmap(yuv_tex));
            SDL_DestroyTexture(yuv_tex);
        }
    }

    SDL_DestroyTexture(target_tex);
    SDL_DestroyTexture(stream_tex);
    SDL_DestroyTexture(tex);
    DestroyRenderer(renderer);
}

static void generate_texture_mipmap(void)
{
    RunWithDrivers(SOFTWARE | OPENGL | OPENGLES2, CheckGenerateTextureMipmap);
}

#ifdef SDL_VIDEO_OPENGL_EGL
static struct
{
    bool advertise_dmabuf;
    bool advertise_modifiers;
    bool fail_create_image;
    bool fail_target_tex;
    int create_calls;
    int destroy_calls;
    int target_calls;
    GLenum last_target;
    EGLImageKHR last_target_image;
    EGLint last_width;
    EGLint last_height;
    EGLint last_fourcc;
    EGLint last_plane_fd[4];
    EGLint last_plane_offset[4];
    EGLint last_plane_pitch[4];
    Uint64 last_plane_mod[4];
    int last_plane_mod_seen;
    EGLint last_yuv_cs;
    EGLint last_yuv_range;
    PFNEGLQUERYSTRINGPROC real_query_string;
    PFNEGLCREATEIMAGEKHRPROC real_create_image;
    PFNEGLDESTROYIMAGEKHRPROC real_destroy_image;
    SDL_FunctionPointer (*real_gl_get_proc)(SDL_VideoDevice *_this, const char *proc);
} dmabuf_mock;

static const char *EGLAPIENTRY MockEglQueryString(EGLDisplay dpy, EGLint name)
{
    if (name == EGL_EXTENSIONS && dpy != EGL_NO_DISPLAY) {
        if (dmabuf_mock.advertise_dmabuf && dmabuf_mock.advertise_modifiers) {
            return "EGL_KHR_image_base EGL_EXT_image_dma_buf_import EGL_EXT_image_dma_buf_import_modifiers";
        }
        if (dmabuf_mock.advertise_dmabuf) {
            return "EGL_KHR_image_base EGL_EXT_image_dma_buf_import";
        }
        return "EGL_KHR_image_base";
    }
    return dmabuf_mock.real_query_string ? dmabuf_mock.real_query_string(dpy, name) : NULL;
}

static EGLImageKHR EGLAPIENTRY MockEglCreateImageKHR(EGLDisplay dpy, EGLContext ctx, EGLenum target, EGLClientBuffer buffer, const EGLint *attribs)
{
    int i;
    (void)dpy;
    (void)ctx;
    (void)buffer;

    ++dmabuf_mock.create_calls;
    CHECK_INT((int)target, EGL_LINUX_DMA_BUF_EXT);
    dmabuf_mock.last_width = 0;
    dmabuf_mock.last_height = 0;
    dmabuf_mock.last_fourcc = 0;
    dmabuf_mock.last_plane_mod_seen = 0;
    dmabuf_mock.last_yuv_cs = 0;
    dmabuf_mock.last_yuv_range = 0;
    for (i = 0; i < 4; ++i) {
        dmabuf_mock.last_plane_fd[i] = -1;
        dmabuf_mock.last_plane_offset[i] = -1;
        dmabuf_mock.last_plane_pitch[i] = -1;
        dmabuf_mock.last_plane_mod[i] = 0;
    }

    for (i = 0; attribs && attribs[i] != EGL_NONE; i += 2) {
        const EGLint k = attribs[i];
        const EGLint v = attribs[i + 1];
        switch (k) {
        case EGL_WIDTH: dmabuf_mock.last_width = v; break;
        case EGL_HEIGHT: dmabuf_mock.last_height = v; break;
        case EGL_LINUX_DRM_FOURCC_EXT: dmabuf_mock.last_fourcc = v; break;
        case EGL_DMA_BUF_PLANE0_FD_EXT: dmabuf_mock.last_plane_fd[0] = v; break;
        case EGL_DMA_BUF_PLANE0_OFFSET_EXT: dmabuf_mock.last_plane_offset[0] = v; break;
        case EGL_DMA_BUF_PLANE0_PITCH_EXT: dmabuf_mock.last_plane_pitch[0] = v; break;
        case EGL_DMA_BUF_PLANE1_FD_EXT: dmabuf_mock.last_plane_fd[1] = v; break;
        case EGL_DMA_BUF_PLANE1_OFFSET_EXT: dmabuf_mock.last_plane_offset[1] = v; break;
        case EGL_DMA_BUF_PLANE1_PITCH_EXT: dmabuf_mock.last_plane_pitch[1] = v; break;
        case EGL_DMA_BUF_PLANE2_FD_EXT: dmabuf_mock.last_plane_fd[2] = v; break;
        case EGL_DMA_BUF_PLANE2_OFFSET_EXT: dmabuf_mock.last_plane_offset[2] = v; break;
        case EGL_DMA_BUF_PLANE2_PITCH_EXT: dmabuf_mock.last_plane_pitch[2] = v; break;
        case EGL_DMA_BUF_PLANE3_FD_EXT: dmabuf_mock.last_plane_fd[3] = v; break;
        case EGL_DMA_BUF_PLANE3_OFFSET_EXT: dmabuf_mock.last_plane_offset[3] = v; break;
        case EGL_DMA_BUF_PLANE3_PITCH_EXT: dmabuf_mock.last_plane_pitch[3] = v; break;
        case EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT:
            dmabuf_mock.last_plane_mod[0] = (dmabuf_mock.last_plane_mod[0] & 0xFFFFFFFF00000000ULL) | (Uint32)v;
            ++dmabuf_mock.last_plane_mod_seen;
            break;
        case EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT:
            dmabuf_mock.last_plane_mod[0] = (dmabuf_mock.last_plane_mod[0] & 0x00000000FFFFFFFFULL) | ((Uint64)(Uint32)v << 32);
            break;
        case EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT:
            dmabuf_mock.last_plane_mod[1] = (dmabuf_mock.last_plane_mod[1] & 0xFFFFFFFF00000000ULL) | (Uint32)v;
            ++dmabuf_mock.last_plane_mod_seen;
            break;
        case EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT:
            dmabuf_mock.last_plane_mod[1] = (dmabuf_mock.last_plane_mod[1] & 0x00000000FFFFFFFFULL) | ((Uint64)(Uint32)v << 32);
            break;
        case EGL_YUV_COLOR_SPACE_HINT_EXT: dmabuf_mock.last_yuv_cs = v; break;
        case EGL_SAMPLE_RANGE_HINT_EXT: dmabuf_mock.last_yuv_range = v; break;
        default: break;
        }
    }

    if (dmabuf_mock.fail_create_image) {
        return EGL_NO_IMAGE_KHR;
    }
    return (EGLImageKHR)(uintptr_t)(0x1000u + (uintptr_t)dmabuf_mock.create_calls);
}

static EGLBoolean EGLAPIENTRY MockEglDestroyImageKHR(EGLDisplay dpy, EGLImageKHR image)
{
    (void)dpy;
    (void)image;
    ++dmabuf_mock.destroy_calls;
    return EGL_TRUE;
}

static void APIENTRY MockGlEGLImageTargetTexture2DOES(GLenum target, GLvoid *image)
{
    ++dmabuf_mock.target_calls;
    dmabuf_mock.last_target = target;
    dmabuf_mock.last_target_image = (EGLImageKHR)image;
    if (dmabuf_mock.fail_target_tex) {
        /* Force a GL error via an invalid enum on real GL context if needed; our mock checks fail_create_image too */
    }
}

static SDL_FunctionPointer MockDMABufGetProcAddress(SDL_VideoDevice *_this, const char *proc)
{
    if (SDL_strcmp(proc, "glEGLImageTargetTexture2DOES") == 0) {
        return (SDL_FunctionPointer)MockGlEGLImageTargetTexture2DOES;
    }
    return dmabuf_mock.real_gl_get_proc(_this, proc);
}

/* OpenGLES2 zero-copy DMA-BUF texture import via EGL_EXT_image_dma_buf_import (#150). */
static void CheckGLES2DMABufImport(void)
{
    SDL_VideoDevice *device = SDL_GetVideoDevice();
    SDL_Renderer *renderer;
    SDL_PropertiesID props;
    SDL_Texture *tex;
    Uint32 dummy_pixels[4] = { 0 };

    SDL_zero(dmabuf_mock);
    dmabuf_mock.advertise_dmabuf = true;
    dmabuf_mock.advertise_modifiers = true;
    dmabuf_mock.real_gl_get_proc = device->GL_GetProcAddress;
    device->GL_GetProcAddress = MockDMABufGetProcAddress;

    renderer = CreateRenderer();
    REQUIRE(device->egl_data != NULL);

    dmabuf_mock.real_query_string = device->egl_data->eglQueryString;
    dmabuf_mock.real_create_image = device->egl_data->eglCreateImageKHR;
    dmabuf_mock.real_destroy_image = device->egl_data->eglDestroyImageKHR;
    device->egl_data->eglQueryString = MockEglQueryString;
    device->egl_data->eglCreateImageKHR = MockEglCreateImageKHR;
    device->egl_data->eglDestroyImageKHR = MockEglDestroyImageKHR;

    /* 1) Single-plane RGBA32 DMA-BUF into GL_TEXTURE_2D (inferred ABGR8888 fourcc) */
    if (SDL_GL_ExtensionSupported("GL_OES_EGL_image")) {
        props = SDL_CreateProperties();
        REQUIRE(props != 0);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 32);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_FD_NUMBER, 42);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_OFFSET_NUMBER, 64);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_PITCH_NUMBER, 128);
        tex = SDL_CreateTextureWithProperties(renderer, props);
        SDL_DestroyProperties(props);
        REQUIRE(tex != NULL);
        CHECK_INT(dmabuf_mock.create_calls, 1);
        CHECK_INT(dmabuf_mock.target_calls, 1);
        CHECK_INT((int)dmabuf_mock.last_target, GL_TEXTURE_2D);
        CHECK_INT(dmabuf_mock.last_width, 32);
        CHECK_INT(dmabuf_mock.last_height, 16);
        CHECK_INT(dmabuf_mock.last_fourcc, (EGLint)((Uint32)'A' | ((Uint32)'B' << 8) | ((Uint32)'2' << 16) | ((Uint32)'4' << 24)));
        CHECK_INT(dmabuf_mock.last_plane_fd[0], 42);
        CHECK_INT(dmabuf_mock.last_plane_offset[0], 64);
        CHECK_INT(dmabuf_mock.last_plane_pitch[0], 128);
        CHECK(SDL_GetPointerProperty(SDL_GetTextureProperties(tex), SDL_PROP_TEXTURE_OPENGLES2_DMABUF_EGL_IMAGE_POINTER, NULL) == dmabuf_mock.last_target_image);
        /* Imported DMA-BUF textures must reject CPU updates & mipmaps */
        CHECK(!SDL_UpdateTexture(tex, NULL, dummy_pixels, 128));
        CHECK(!SDL_GenerateTextureMipmap(tex));
        SDL_DestroyTexture(tex);
        CHECK_INT(dmabuf_mock.destroy_calls, 1);
    }

    /* 2) Multi-plane NV12 DMA-BUF with modifier & BT.709 limited colorspace via EXTERNAL_OES */
#ifdef GL_TEXTURE_EXTERNAL_OES
    if (SDL_GL_ExtensionSupported("GL_OES_EGL_image_external")) {
        const Uint32 nv12_fourcc = ((Uint32)'N' | ((Uint32)'V' << 8) | ((Uint32)'1' << 16) | ((Uint32)'2' << 24));
        const Uint64 test_mod = 0x0100000000000001ULL;
        const int prev_create = dmabuf_mock.create_calls;
        const int prev_destroy = dmabuf_mock.destroy_calls;
        props = SDL_CreateProperties();
        REQUIRE(props != 0);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_EXTERNAL_OES);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_BT709_LIMITED);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 64);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 48);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_DRM_FOURCC_NUMBER, nv12_fourcc);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_DRM_MODIFIER_NUMBER, (Sint64)test_mod);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_FD_NUMBER, 10);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_OFFSET_NUMBER, 0);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_PITCH_NUMBER, 64);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_FD1_NUMBER, 11);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_OFFSET1_NUMBER, 3072);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_PITCH1_NUMBER, 64);
        tex = SDL_CreateTextureWithProperties(renderer, props);
        SDL_DestroyProperties(props);
        REQUIRE(tex != NULL);
        CHECK_INT(dmabuf_mock.create_calls, prev_create + 1);
        CHECK_INT((int)dmabuf_mock.last_target, GL_TEXTURE_EXTERNAL_OES);
        CHECK_INT(dmabuf_mock.last_fourcc, (EGLint)nv12_fourcc);
        CHECK_INT(dmabuf_mock.last_plane_fd[0], 10);
        CHECK_INT(dmabuf_mock.last_plane_fd[1], 11);
        CHECK_INT(dmabuf_mock.last_plane_offset[1], 3072);
        CHECK_INT(dmabuf_mock.last_plane_mod_seen, 2);
        CHECK(dmabuf_mock.last_plane_mod[0] == test_mod);
        CHECK(dmabuf_mock.last_plane_mod[1] == test_mod);
        CHECK_INT(dmabuf_mock.last_yuv_cs, EGL_ITU_REC709_EXT);
        CHECK_INT(dmabuf_mock.last_yuv_range, EGL_YUV_NARROW_RANGE_EXT);
        SDL_DestroyTexture(tex);
        CHECK_INT(dmabuf_mock.destroy_calls, prev_destroy + 1);
    }
#endif

    /* 3) Negative validation checks: bad FD, zero pitch, render target access, missing extension */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_FD_NUMBER, -1);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_PITCH_NUMBER, 64);
    CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);

    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_FD_NUMBER, 5);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_PITCH_NUMBER, 0);
    CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);

    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_DMABUF_PITCH_NUMBER, 64);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
    CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);

    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    dmabuf_mock.advertise_dmabuf = false;
    CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);

    dmabuf_mock.advertise_dmabuf = true;
    dmabuf_mock.fail_create_image = true;
    CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);
    SDL_DestroyProperties(props);

    /* Restore EGL/GL hooks cleanly before destroying renderer */
    device->egl_data->eglQueryString = dmabuf_mock.real_query_string;
    device->egl_data->eglCreateImageKHR = dmabuf_mock.real_create_image;
    device->egl_data->eglDestroyImageKHR = dmabuf_mock.real_destroy_image;
    device->GL_GetProcAddress = dmabuf_mock.real_gl_get_proc;

    DestroyRenderer(renderer);
}
#endif

static void gles2_dmabuf_texture_import(void)
{
#ifdef SDL_VIDEO_OPENGL_EGL
    RunWithDrivers(OPENGLES2, CheckGLES2DMABufImport);
#else
    SKIP("EGL is not enabled on this platform");
#endif
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "failed_texture_creation", failed_texture_creation },
        { "lock_part_of_yuv_texture", lock_part_of_yuv_texture },
        { "lock_part_of_updated_texture", lock_part_of_updated_texture },
        { "update_texture_with_unaligned_pitch", update_texture_with_unaligned_pitch },
        { "read_pixels_outside_output", read_pixels_outside_output },
        { "palettes_of_two_renderers", palettes_of_two_renderers },
        { "draw_with_two_renderers", draw_with_two_renderers },
        { "vsync_of_two_renderers", vsync_of_two_renderers },
        { "switch_to_known_palette", switch_to_known_palette },
        { "wrap_existing_texture", wrap_existing_texture },
        { "wrap_texture_with_other_format", wrap_texture_with_other_format },
        { "same_clip_rect_on_target", same_clip_rect_on_target },
        { "new_texture_in_old_memory", new_texture_in_old_memory },
        { "texture_without_alpha_on_target", texture_without_alpha_on_target },
        { "yuv_texture_on_target", yuv_texture_on_target },
        { "external_texture_on_target", external_texture_on_target },
        { "yuv_matrix_for_size", yuv_matrix_for_size },
        { "repeat_non_power_of_two", repeat_non_power_of_two },
        { "edges_of_scaled_texture", edges_of_scaled_texture },
        { "same_clip_rect_in_viewports", same_clip_rect_in_viewports },
        { "failed_texture_leaks", failed_texture_leaks },
        { "draw_after_failed_yuv_texture", draw_after_failed_yuv_texture },
        { "untextured_draw_after_update", untextured_draw_after_update },
        { "draw_after_failed_target", draw_after_failed_target },
        { "destroy_indexed_texture_after_draw", destroy_indexed_texture_after_draw },
        { "window_shape_with_viewport", window_shape_with_viewport },
        { "streaming_vbo_rendering_and_fallback", streaming_vbo_rendering_and_fallback },
        { "gles2_extra_texture_formats", gles2_extra_texture_formats },
        { "generate_texture_mipmap", generate_texture_mipmap },
        { "gles2_dmabuf_texture_import", gles2_dmabuf_texture_import },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
