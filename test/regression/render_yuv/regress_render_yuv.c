/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Textures with 4:2:0 chroma and an odd size have (size + 1) / 2 chroma samples in each direction, so the last sample
 * belongs to a single column or row of pixels. These tests look at the pixels that the renderers draw for them.
 *
 * Every case is a renderer. It is skipped if the machine doesn't have it. Nothing appears on the desktop.
 */
#include "SDL_internal.h"
#include "video/SDL_surface_c.h"

#include "regression.h"

#define MAX_SIZE      102
#define OUTPUT_WIDTH  320
#define OUTPUT_HEIGHT 160

typedef struct Size
{
    int w, h;
} Size;

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *output;

static void OpenRenderer(const char *name)
{
#ifdef SDL_PLATFORM_WINDOWS
    const char *video_driver = "windows";
#else
    const char *video_driver = "offscreen";

    /* Without this, OpenGL is unloaded with the last window, and a leak checker can't tell its memory from ours */
    SDL_LoadObject("libEGL.so.1");
#endif

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, video_driver, SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("the video driver is not available");
    }
    window = SDL_CreateWindow("regress_render_yuv", OUTPUT_WIDTH, OUTPUT_HEIGHT, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, name);
    if (!renderer) {
        printf("%s: %s\n", name, SDL_GetError());
        SKIP("the renderer is not available");
    }
    output = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, OUTPUT_WIDTH, OUTPUT_HEIGHT);
    REQUIRE(output != NULL);
    REQUIRE(SDL_SetRenderTarget(renderer, output));
}

static void CloseRenderer(void)
{
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* Chroma samples that are next to each other are very different */
static Uint8 GetSample(char plane, int x, int y)
{
    switch (plane) {
    case 'Y':
        return (Uint8)(100 + (x * 7 + y * 13) % 50);
    case 'U':
        return ((x + y) & 1) ? 160 : 96;
    default:
        return ((x + y) & 2) ? 160 : 96;
    }
}

static bool HasInterleavedChroma(SDL_PixelFormat format)
{
    return format == SDL_PIXELFORMAT_NV12 || format == SDL_PIXELFORMAT_NV21 || format == SDL_PIXELFORMAT_P010;
}

static bool HasFullChroma(SDL_PixelFormat format)
{
    return format == SDL_PIXELFORMAT_I444 || format == SDL_PIXELFORMAT_I4FL;
}

/* Creates a texture with the samples of an image. If the texture is larger than the image, it repeats the last
 * column and row. */
static SDL_Texture *CreateImageTexture(SDL_PixelFormat format, Size size, Size image)
{
    static Uint8 pixels[3 * MAX_SIZE * MAX_SIZE * 2];
    const bool swapped = (format == SDL_PIXELFORMAT_YV12 || format == SDL_PIXELFORMAT_NV21);
    const int bytes = SDL_BYTESPERPIXEL(format);
    const int divisor = HasFullChroma(format) ? 1 : 2;
    const int chroma_w = (size.w + divisor - 1) / divisor;
    const int chroma_h = (size.h + divisor - 1) / divisor;
    const int max_x = (image.w - 1) / divisor;
    const int max_y = (image.h - 1) / divisor;
    const char planes[2] = { swapped ? 'V' : 'U', swapped ? 'U' : 'V' };
    SDL_PropertiesID props;
    SDL_Texture *texture;
    Uint8 *dst = pixels;
    int i, x, y;

/* The samples with 16 bits are in the native byte order */
#define ADD_SAMPLE(value)                                    \
    do {                                                     \
        if (bytes == 2) {                                    \
            const Uint16 wide = (Uint16)((value) << 8);      \
            SDL_memcpy(dst, &wide, sizeof(wide));            \
        } else {                                             \
            *dst = (value);                                  \
        }                                                    \
        dst += bytes;                                        \
    } while (0)

    REQUIRE(size.w <= MAX_SIZE && size.h <= MAX_SIZE);
    for (y = 0; y < size.h; ++y) {
        for (x = 0; x < size.w; ++x) {
            ADD_SAMPLE(GetSample('Y', SDL_min(x, image.w - 1), SDL_min(y, image.h - 1)));
        }
    }
    if (HasInterleavedChroma(format)) {
        for (y = 0; y < chroma_h; ++y) {
            for (x = 0; x < chroma_w * 2; ++x) {
                ADD_SAMPLE(GetSample(planes[x % 2], SDL_min(x / 2, max_x), SDL_min(y, max_y)));
            }
        }
    } else {
        for (i = 0; i < 2; ++i) {
            for (y = 0; y < chroma_h; ++y) {
                for (x = 0; x < chroma_w; ++x) {
                    ADD_SAMPLE(GetSample(planes[i], SDL_min(x, max_x), SDL_min(y, max_y)));
                }
            }
        }
    }

    props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, size.w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, size.h);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, (bytes == 2) ? SDL_COLORSPACE_BT2020_LIMITED : SDL_COLORSPACE_BT601_LIMITED);
    texture = SDL_CreateTextureWithProperties(renderer, props);
    if (!texture) {
        printf("%s: %s\n", SDL_GetPixelFormatName(format), SDL_GetError());
    }
    REQUIRE(texture != NULL);
    SDL_DestroyProperties(props);
    REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, size.w * bytes));
    return texture;
}

/* Returns what has been drawn since the last time */
static SDL_Surface *ReadOutput(void)
{
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, NULL);
    SDL_Surface *converted;

    REQUIRE(surface != NULL);
    converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_XRGB8888);
    REQUIRE(converted != NULL);
    SDL_DestroySurface(surface);
    REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
    REQUIRE(SDL_RenderClear(renderer));
    return converted;
}

static SDL_Surface *Draw(SDL_Texture *texture, SDL_ScaleMode scale_mode, const SDL_FRect *src, const SDL_FRect *dst)
{
    REQUIRE(SDL_SetTextureScaleMode(texture, scale_mode));
    REQUIRE(SDL_RenderTexture(renderer, texture, src, dst));
    return ReadOutput();
}

/* Draws several copies next to each other */
static SDL_Surface *DrawWrapped(SDL_Texture *texture, int w, int h, int copies)
{
    /* Start with a part of the texture, before its origin */
    const float first = -1.0f;
    const float last = first + copies;
    const SDL_FPoint position[4] = { { 0.0f, 0.0f }, { (float)(w * copies), 0.0f }, { (float)(w * copies), (float)(h * copies) }, { 0.0f, (float)(h * copies) } };
    const SDL_FPoint tex_coord[4] = { { first, first }, { last, first }, { last, last }, { first, last } };
    const int indices[6] = { 0, 1, 2, 0, 2, 3 };
    const SDL_FColor white = { 1.0f, 1.0f, 1.0f, 1.0f };
    SDL_Vertex vertices[4];
    int i;

    for (i = 0; i < 4; ++i) {
        vertices[i].position = position[i];
        vertices[i].color = white;
        vertices[i].tex_coord = tex_coord[i];
    }
    REQUIRE(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));
    REQUIRE(SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP));
    REQUIRE(SDL_RenderGeometry(renderer, texture, vertices, 4, indices, 6));
    REQUIRE(SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO));
    return ReadOutput();
}

static const Uint8 *GetPixel(const SDL_Surface *surface, int x, int y)
{
    return (const Uint8 *)surface->pixels + y * surface->pitch + x * 4;
}

static bool IsSimilar(const Uint8 *a, const Uint8 *b, int tolerance)
{
    return SDL_abs(a[0] - b[0]) <= tolerance && SDL_abs(a[1] - b[1]) <= tolerance && SDL_abs(a[2] - b[2]) <= tolerance;
}

/* Checks a part of the output. The expected picture repeats after its size. */
static void CheckPicture(SDL_Surface *actual, const SDL_Surface *expected, Size period, int w, int h, int tolerance, const char *what)
{
    int num_wrong = 0;
    int x, y;

    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const Uint8 *a = GetPixel(actual, x, y);
            const Uint8 *e = GetPixel(expected, x % period.w, y % period.h);

            if (!IsSimilar(a, e, tolerance)) {
                if (num_wrong == 0) {
                    printf("%s: pixel %d,%d is %02x%02x%02x, expected %02x%02x%02x\n", what, x, y, a[2], a[1], a[0], e[2], e[1], e[0]);
                }
                ++num_wrong;
            }
        }
    }
    if (num_wrong) {
        ++regression_failures;
        printf("%s: %d of %d pixels are wrong\n", what, num_wrong, w * h);
        fflush(stdout);
    }
    SDL_DestroySurface(actual);
}

/* The samples as colors with the coefficients of BT.601 */
static SDL_Surface *CreateExpectedImage(SDL_PixelFormat format, Size size)
{
    const int divisor = HasFullChroma(format) ? 1 : 2;
    SDL_Surface *surface = SDL_CreateSurface(size.w, size.h, SDL_PIXELFORMAT_XRGB8888);
    int x, y;

    REQUIRE(surface != NULL);
    for (y = 0; y < size.h; ++y) {
        for (x = 0; x < size.w; ++x) {
            const float luma = (GetSample('Y', x, y) - 16) * 255.0f / 219.0f;
            const float u = (GetSample('U', x / divisor, y / divisor) - 128) * 255.0f / 224.0f;
            const float v = (GetSample('V', x / divisor, y / divisor) - 128) * 255.0f / 224.0f;
            const float r = luma + 1.402f * v;
            const float g = luma - 0.344136f * u - 0.714136f * v;
            const float b = luma + 1.772f * u;

            REQUIRE(SDL_WriteSurfacePixel(surface, x, y, (Uint8)SDL_clamp(r, 0.0f, 255.0f), (Uint8)SDL_clamp(g, 0.0f, 255.0f), (Uint8)SDL_clamp(b, 0.0f, 255.0f), 255));
        }
    }
    return surface;
}

/* The Direct3D 11 and 12 renderers pad these textures to an even size and repeat the padding too */
static bool RepeatsPadding(SDL_PixelFormat format, Size size)
{
    const char *name = SDL_GetRendererName(renderer);

    return (SDL_strcmp(name, "direct3d11") == 0 || SDL_strcmp(name, "direct3d12") == 0) &&
           HasInterleavedChroma(format) && ((size.w & 1) || (size.h & 1));
}

static void CheckSize(SDL_PixelFormat format, Size size)
{
    const Size all = { OUTPUT_WIDTH, OUTPUT_HEIGHT };
    /* The weights of the samples are rounded differently for textures of different sizes */
    const int linear_tolerance = 10;
    /* The same image, in a texture where each chroma sample belongs to two columns and rows */
    const Size even_size = { (size.w + 1) & ~1, (size.h + 1) & ~1 };
    SDL_Texture *texture = CreateImageTexture(format, size, size);
    SDL_Texture *even_texture = CreateImageTexture(format, even_size, size);
    const SDL_FRect image = { 0.0f, 0.0f, (float)size.w, (float)size.h };
    const SDL_FRect scaled = { 0.0f, 0.0f, size.w * 3.0f, size.h * 3.0f };
    const SDL_FRect src = { size.w / 3 + 1.0f, size.h / 3 + 1.0f, size.w / 2.0f, size.h / 2.0f };
    const SDL_FRect dst = { 0.0f, 0.0f, src.w * 5.0f, src.h * 5.0f };
    SDL_Surface *expected;
    char what[64];

#define DESCRIBE(test) (SDL_snprintf(what, sizeof(what), "%s %dx%d, %s", SDL_GetPixelFormatName(format), size.w, size.h, test), what)

    expected = Draw(even_texture, SDL_SCALEMODE_NEAREST, &image, &image);
    if (SDL_BYTESPERPIXEL(format) == 1) {
        SDL_Surface *surface = CreateExpectedImage(format, size);
        CheckPicture(Draw(texture, SDL_SCALEMODE_NEAREST, NULL, &image), surface, size, size.w, size.h, 3, DESCRIBE("colors"));
        SDL_DestroySurface(surface);
    }
    CheckPicture(Draw(texture, SDL_SCALEMODE_NEAREST, NULL, &image), expected, all, all.w, all.h, 3, DESCRIBE("original size"));
    if (!RepeatsPadding(format, size)) {
        CheckPicture(DrawWrapped(texture, size.w, size.h, 3), expected, size, size.w * 3, size.h * 3, 3, DESCRIBE("wrapped"));
    }
    SDL_DestroySurface(expected);

    expected = Draw(even_texture, SDL_SCALEMODE_LINEAR, &image, &scaled);
    CheckPicture(Draw(texture, SDL_SCALEMODE_LINEAR, NULL, &scaled), expected, all, all.w, all.h, linear_tolerance, DESCRIBE("linear"));
    SDL_DestroySurface(expected);

    if (src.x + src.w <= size.w && src.y + src.h <= size.h) {
        expected = Draw(even_texture, SDL_SCALEMODE_NEAREST, &src, &dst);
        CheckPicture(Draw(texture, SDL_SCALEMODE_NEAREST, &src, &dst), expected, all, all.w, all.h, 3, DESCRIBE("part, nearest"));
        SDL_DestroySurface(expected);

        expected = Draw(even_texture, SDL_SCALEMODE_LINEAR, &src, &dst);
        CheckPicture(Draw(texture, SDL_SCALEMODE_LINEAR, &src, &dst), expected, all, all.w, all.h, linear_tolerance, DESCRIBE("part, linear"));
        SDL_DestroySurface(expected);
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyTexture(even_texture);
}

static void CheckRenderer(const char *name)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21,
        SDL_PIXELFORMAT_P010, SDL_PIXELFORMAT_I0FL, SDL_PIXELFORMAT_I444, SDL_PIXELFORMAT_I4FL
    };
    static const Size sizes[] = { { 1, 1 }, { 3, 3 }, { 17, 8 }, { 16, 9 }, { 16, 8 }, { 17, 9 }, { 101, 51 } };
    const SDL_PixelFormat *supported;
    int i, j;

    OpenRenderer(name);
    supported = (const SDL_PixelFormat *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, NULL);
    REQUIRE(supported != NULL);
    for (; *supported; ++supported) {
        for (i = 0; i < SDL_arraysize(formats); ++i) {
            if (*supported == formats[i]) {
                printf("%s\n", SDL_GetPixelFormatName(formats[i]));
                fflush(stdout);
                for (j = 0; j < SDL_arraysize(sizes); ++j) {
                    CheckSize(formats[i], sizes[j]);
                }
            }
        }
    }
    CloseRenderer();
}

static void software(void)
{
    CheckRenderer("software");
}

static void opengl(void)
{
    CheckRenderer("opengl");
}

static void opengles2(void)
{
    CheckRenderer("opengles2");
}

static void gpu(void)
{
    CheckRenderer("gpu");
}

static void direct3d(void)
{
    CheckRenderer("direct3d");
}

static void direct3d11(void)
{
    SDL_SetHint(SDL_HINT_RENDER_DIRECT3D11_WARP, "1");
    CheckRenderer("direct3d11");
}

static void direct3d12(void)
{
    CheckRenderer("direct3d12");
}

static const RegressionCase cases[] = {
    { "software", software },
    { "opengl", opengl },
    { "opengles2", opengles2 },
    { "gpu", gpu },
    { "direct3d", direct3d },
    { "direct3d11", direct3d11 },
    { "direct3d12", direct3d12 },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
