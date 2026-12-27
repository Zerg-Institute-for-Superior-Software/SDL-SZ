/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The images are converted to and from the clipboard formats, but never put on the clipboard. */
#include "SDL_internal.h"

#include "video/windows/SDL_windowsclipboard.c"

#include "regression.h"

#define IMAGE_W 6
#define IMAGE_H 4

#define IMAGE_BI_ALPHABITFIELDS 6

/* If this is set, the first pixels in memory have the same values as the color masks in CreateDIB() */
static bool pixels_like_masks = false;

/* The color of a pixel as 0xAARRGGBB */
static Uint32 GetPixelColor(int x, int y)
{
    if (pixels_like_masks && y == IMAGE_H - 1 && x < 3) {
        return 0x00FF0000u >> (x * 8);
    }
    return 0xFF000000u | ((Uint32)(x * 40 + 5) << 16) | ((Uint32)(y * 60 + 7) << 8) | (Uint32)(x * 7 + y * 31);
}

/* Creates a 32-bit DIB, bottom-up and with red in the lowest byte */
static HANDLE CreateDIB(DWORD header_size, DWORD compression, bool masks_after_header, size_t unused_size)
{
    static const DWORD masks[4] = { 0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000 };
    const size_t masks_size = (compression == IMAGE_BI_ALPHABITFIELDS ? 4 : 3) * sizeof(DWORD);
    const size_t dib_size = header_size + (masks_after_header ? masks_size : 0) + IMAGE_W * IMAGE_H * 4;
    HANDLE hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, dib_size + unused_size);
    BITMAPINFOHEADER *header;
    Uint8 *data;
    int x, y;

    REQUIRE(hMem != NULL);
    header = (BITMAPINFOHEADER *)GlobalLock(hMem);
    REQUIRE(header != NULL);
    header->biSize = header_size;
    header->biWidth = IMAGE_W;
    header->biHeight = IMAGE_H;
    header->biPlanes = 1;
    header->biBitCount = 32;
    header->biCompression = compression;
    header->biSizeImage = IMAGE_W * IMAGE_H * 4;
    if (header_size > sizeof(*header)) {
        SDL_memcpy(header + 1, masks, SDL_min(header_size - sizeof(*header), sizeof(masks)));
    }

    data = (Uint8 *)header + header_size;
    if (masks_after_header) {
        SDL_memcpy(data, masks, masks_size);
        data += masks_size;
    }
    for (y = IMAGE_H - 1; y >= 0; --y) {
        for (x = 0; x < IMAGE_W; ++x) {
            const Uint32 color = GetPixelColor(x, y);
            *data++ = (Uint8)(color >> 16);
            *data++ = (Uint8)(color >> 8);
            *data++ = (Uint8)color;
            *data++ = (Uint8)(color >> 24);
        }
    }
    GlobalUnlock(hMem);
    return hMem;
}

/* Checks a BMP file in memory against GetPixelColor() */
static void CheckBMP(const void *bmp, size_t size)
{
    SDL_Surface *surface = SDL_LoadBMP_IO(SDL_IOFromConstMem(bmp, size), true);
    int wrong_pixels = 0;
    int x, y;

    if (!surface) {
        printf("SDL_LoadBMP_IO() failed: %s\n", SDL_GetError());
    }
    CHECK(surface != NULL);
    if (surface) {
        CHECK_INT(surface->w, IMAGE_W);
        CHECK_INT(surface->h, IMAGE_H);
        for (y = 0; y < IMAGE_H; ++y) {
            for (x = 0; x < IMAGE_W; ++x) {
                const Uint32 color = GetPixelColor(x, y);
                Uint8 r = 0, g = 0, b = 0;

                SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, NULL);
                if ((((Uint32)r << 16) | ((Uint32)g << 8) | b) != (color & 0xFFFFFF)) {
                    ++wrong_pixels;
                }
            }
        }
        CHECK_INT(wrong_pixels, 0);
        SDL_DestroySurface(surface);
    }
}

/* Converts a DIB to a BMP file like SDL_GetClipboardData() does, and frees the DIB */
static void *ConvertDIB(HANDLE hMem, size_t *size)
{
    void *bmp;

    *size = 0;
    SDL_ClearError();
    bmp = WIN_ConvertDIBtoBMP(hMem, size);
    if (!bmp) {
        printf("WIN_ConvertDIBtoBMP() failed: %s\n", SDL_GetError());
    }
    CHECK(bmp != NULL);
    GlobalFree(hMem);
    return bmp;
}

static void clipboard_html(void)
{
    static const char doc[] = "<html><head>\xc3\xa9</head><body>abc</body></html>";
    static const char wrapped[] = "<html><body><!--StartFragment-->abc<!--EndFragment--></body></html>";
    static const char *const invalid[] = {
        "StartHTML:0\nEndHTML:3\nabc",
        "StartHTML:56\nEndHTML:59\nStartFragment:58\nEndFragment:57\nabc",
        "StartHTML:56\nEndHTML:58\nStartFragment:56\nEndFragment:59\nabc",
        "StartHTML:-1\nEndHTML:59\nStartFragment:56\nEndFragment:59\nabc",
        "StartFragment:-2\nEndFragment:32\nabc",
        "StartFragment:18446744073709551616\nEndFragment:60\nabc",
        "StartHTML:0000000054\nEndHTML:0000000099\nabc",
        "StartFragment:34\nEndFragment:33\nabc",
        "StartFragment:32\nEndFragment:35\nab",
        "StartFragment:32\nEndFragment:3x\nabc"
    };
    static const char fragment[] = "StartHTML:-1\nEndHTML:-1\nStartFragment:56\nEndFragment:59\nabc";
    size_t size, start, end;
    HANDLE mem;
    char *out;

    for (int i = 0; i < 2; ++i) {
        const char *input = i ? "abc" : doc;
        const char *expected = i ? wrapped : doc;
        mem = WIN_ConvertHTMLToCFHTML(input, SDL_strlen(input));
        REQUIRE(mem != NULL);
        const char *raw = (const char *)GlobalLock(mem);
        REQUIRE(raw != NULL);
        const char *abc = SDL_strstr(raw, "abc");
        REQUIRE(abc != NULL);
        char field[64];
        SDL_snprintf(field, sizeof(field), "StartFragment:%010d", (int)(abc - raw));
        CHECK(SDL_strstr(raw, field) != NULL);
        SDL_snprintf(field, sizeof(field), "EndFragment:%010d", (int)(abc - raw) + 3);
        CHECK(SDL_strstr(raw, field) != NULL);
        GlobalUnlock(mem);
        out = (char *)WIN_ConvertCFHTMLToHTML(mem, &size);
        REQUIRE(out != NULL);
        CHECK_INT(size, SDL_strlen(expected));
        CHECK(SDL_strcmp(out, expected) == 0);
        SDL_free(out);
        GlobalFree(mem);
    }
    REQUIRE(WIN_GetHTMLRange(fragment, sizeof(fragment) - 1, &start, &end));
    CHECK_INT(start, sizeof(fragment) - 4);
    CHECK_INT(end, sizeof(fragment) - 1);
    for (size_t i = 0; i < SDL_arraysize(invalid); ++i) {
        CHECK(!WIN_GetHTMLRange(invalid[i], SDL_strlen(invalid[i]), &start, &end));
    }
    CHECK(WIN_ConvertHTMLToCFHTML("abc", SDL_SIZE_MAX) == NULL);
    char type[64];
    CHECK_INT(GetClipboardFormatMimeType(GetClipboardFormatHTML(), type), SDL_strlen("text/html") + 1);
    CHECK(SDL_strcmp(type, "text/html") == 0);
    CHECK_INT(GetClipboardFormatMimeType(CF_UNICODETEXT, NULL), SDL_strlen("text/plain;charset=utf-8") + 1);
    CHECK_INT(GetClipboardFormatMimeType(CF_HDROP, NULL), SDL_strlen("text/uri-list") + 1);
}

static void dibv5_color_masks(void)
{
    static const struct
    {
        DWORD header_size;
        DWORD compression;
        bool masks_after_header;
        size_t unused_size;
        bool pixels_like_masks;
    } tests[] = {
        /* Only the first version of the header needs masks after it */
        { sizeof(BITMAPINFOHEADER), BI_BITFIELDS, true, 0, false },
        { sizeof(BITMAPINFOHEADER), IMAGE_BI_ALPHABITFIELDS, true, 0, false },
        { 52 /* BITMAPV2INFOHEADER */, BI_BITFIELDS, false, 0, false },
        { 56 /* BITMAPV3INFOHEADER */, BI_BITFIELDS, false, 0, false },
        { 56 /* BITMAPV3INFOHEADER */, IMAGE_BI_ALPHABITFIELDS, false, 0, false },
        { sizeof(BITMAPV4HEADER), BI_BITFIELDS, false, 0, false },
        { sizeof(BITMAPV5HEADER), BI_BITFIELDS, false, 0, false },
        { sizeof(BITMAPV5HEADER), IMAGE_BI_ALPHABITFIELDS, false, 0, false },
        { sizeof(BITMAPV5HEADER), BI_BITFIELDS, false, 0, true },
        /* GlobalSize() may return more than what was asked for */
        { sizeof(BITMAPV5HEADER), BI_BITFIELDS, false, 8, true },
        { sizeof(BITMAPV5HEADER), BI_BITFIELDS, false, 16, false },
        /* The format of a CF_DIBV5 that Windows creates from a CF_BITMAP or CF_DIB */
        { sizeof(BITMAPV5HEADER), BI_BITFIELDS, true, 0, false },
        { sizeof(BITMAPV5HEADER), BI_BITFIELDS, true, 0, true },
        { sizeof(BITMAPV5HEADER), BI_BITFIELDS, true, 8, false }
    };
    SDL_Surface *surface;
    SDL_IOStream *io;
    HANDLE hMem;
    UINT format = 0;
    void *file, *bmp;
    size_t size;
    int i, x, y;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        printf("test %d: header size %d, compression %d, %s, %d unused bytes\n", i, (int)tests[i].header_size, (int)tests[i].compression,
               tests[i].masks_after_header ? "masks after the header" : "no masks after the header", (int)tests[i].unused_size);
        pixels_like_masks = tests[i].pixels_like_masks;
        bmp = ConvertDIB(CreateDIB(tests[i].header_size, tests[i].compression, tests[i].masks_after_header, tests[i].unused_size), &size);
        if (bmp) {
            const size_t masks_size = (tests[i].compression == IMAGE_BI_ALPHABITFIELDS ? 4 : 3) * sizeof(DWORD);

            CHECK_INT(((BITMAPFILEHEADER *)bmp)->bfOffBits, sizeof(BITMAPFILEHEADER) + tests[i].header_size + (tests[i].masks_after_header ? masks_size : 0));
            if (tests[i].compression == BI_BITFIELDS) { /* SDL doesn't load the other kind */
                CheckBMP(bmp, size);
            }
            SDL_free(bmp);
        }
    }

    /* SDL_SaveBMP() writes such a header for images with alpha */
    pixels_like_masks = false;
    surface = SDL_CreateSurface(IMAGE_W, IMAGE_H, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(surface != NULL);
    for (y = 0; y < IMAGE_H; ++y) {
        for (x = 0; x < IMAGE_W; ++x) {
            const Uint32 color = GetPixelColor(x, y);
            SDL_WriteSurfacePixel(surface, x, y, (Uint8)(color >> 16), (Uint8)(color >> 8), (Uint8)color, (Uint8)(color >> 24));
        }
    }
    io = SDL_IOFromDynamicMem();
    REQUIRE(SDL_SaveBMP_IO(surface, io, false));
    SDL_DestroySurface(surface);
    REQUIRE(SDL_SeekIO(io, 0, SDL_IO_SEEK_SET) == 0);
    file = SDL_LoadFile_IO(io, &size, true);
    REQUIRE(file != NULL);
    hMem = WIN_ConvertBMPtoDIB(file, size, &format);
    CHECK(hMem != NULL);
    CHECK_INT(format, CF_DIBV5);
    SDL_free(file);
    if (hMem) {
        bmp = ConvertDIB(hMem, &size);
        if (bmp) {
            CheckBMP(bmp, size);
            SDL_free(bmp);
        }
    }
}

/* Allocates memory that ends where an unreadable page starts */
static Uint8 *AllocateGuarded(size_t size)
{
    const size_t page = 4096;
    DWORD old_protection;
    Uint8 *memory = (Uint8 *)VirtualAlloc(NULL, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);

    REQUIRE(memory != NULL && size <= page);
    REQUIRE(VirtualProtect(memory + page, page, PAGE_NOACCESS, &old_protection));
    return memory + page - size;
}

static void FreeGuarded(Uint8 *memory)
{
    VirtualFree((void *)((uintptr_t)memory & ~(uintptr_t)4095), 0, MEM_RELEASE);
}

/* The start of a BMP file with 1x1 pixels in 24-bit format */
static void InitHeaders(BITMAPFILEHEADER *file_header, BITMAPINFOHEADER *header)
{
    SDL_zerop(file_header);
    file_header->bfType = 0x4D42;
    file_header->bfSize = sizeof(*file_header) + sizeof(*header) + 4;
    file_header->bfOffBits = sizeof(*file_header) + sizeof(*header);
    SDL_zerop(header);
    header->biSize = sizeof(*header);
    header->biWidth = 1;
    header->biHeight = 1;
    header->biPlanes = 1;
    header->biBitCount = 24;
    header->biCompression = BI_RGB;
    header->biSizeImage = 4;
}

static void bmp_truncated_header(void)
{
    static const DWORD small_header_sizes[] = { 0, 12 /* BITMAPCOREHEADER */, 39 };
    BITMAPFILEHEADER file_header;
    BITMAPINFOHEADER header;
    Uint8 file[sizeof(file_header) + sizeof(header) + 4];
    HANDLE hMem;
    UINT format;
    size_t size;
    int i;

    InitHeaders(&file_header, &header);
    SDL_zeroa(file);
    SDL_memcpy(file, &file_header, sizeof(file_header));
    SDL_memcpy(file + sizeof(file_header), &header, sizeof(header));

    for (size = sizeof(file); size > 0; --size) {
        Uint8 *truncated = AllocateGuarded(size);

        SDL_memcpy(truncated, file, size);
        SDL_ClearError();
        hMem = WIN_ConvertBMPtoDIB(truncated, size, &format);
        if (size == sizeof(file)) {
            CHECK(hMem != NULL);
            CHECK_INT(format, CF_DIB);
            CHECK_INT(GlobalSize(hMem), sizeof(header) + 4);
        } else {
            CHECK(hMem == NULL);
            CHECK(SDL_strcmp(SDL_GetError(), "Invalid BMP data") == 0);
        }
        GlobalFree(hMem);
        FreeGuarded(truncated);
    }

    /* The file is large enough here, but the header isn't one that the clipboard formats have */
    for (i = 0; i < (int)SDL_arraysize(small_header_sizes); ++i) {
        header.biSize = small_header_sizes[i];
        SDL_memcpy(file + sizeof(file_header), &header, sizeof(header));
        SDL_ClearError();
        hMem = WIN_ConvertBMPtoDIB(file, sizeof(file), &format);
        CHECK(hMem == NULL);
        CHECK(SDL_strcmp(SDL_GetError(), "Invalid BMP data") == 0);
        GlobalFree(hMem);
    }
}

typedef struct BMPLayout
{
    const char *name;
    DWORD header_size;
    WORD bits;
    DWORD compression;
    LONG height;           /* negative if the first row is at the top */
    bool has_image_size;   /* false if biSizeImage is 0 */
    DWORD colors_used;     /* biClrUsed */
    DWORD num_colors;      /* number of colors or color masks after the header */
    DWORD num_dib_colors;  /* number of those that the clipboard format has */
    DWORD gap;             /* unused bytes before the pixels */
    DWORD unused_size;     /* unused bytes after the pixels */
} BMPLayout;

static DWORD GetTestImageSize(const BMPLayout *layout)
{
    if (layout->compression == BI_RLE8) {
        return IMAGE_H * (IMAGE_W * 2 + 2) + 2;
    }
    return ((IMAGE_W * layout->bits + 31) / 32 * 4) * IMAGE_H;
}

/* Creates a BMP file in memory */
static Uint8 *CreateBMP(const BMPLayout *layout, size_t *size)
{
    static const DWORD masks[4] = { 0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000 };
    const DWORD image_size = GetTestImageSize(layout);
    const DWORD offset = sizeof(BITMAPFILEHEADER) + layout->header_size + layout->num_colors * sizeof(DWORD) + layout->gap;
    BITMAPFILEHEADER file_header;
    BITMAPINFOHEADER header;
    Uint8 *file, *data;
    DWORD i;
    int x, y;

    *size = offset + image_size + layout->unused_size;
    file = (Uint8 *)SDL_malloc(*size);
    REQUIRE(file != NULL);
    SDL_memset(file, 0xEE, *size);

    SDL_zero(file_header);
    file_header.bfType = 0x4D42;
    file_header.bfSize = (DWORD)*size;
    file_header.bfOffBits = offset;
    SDL_memcpy(file, &file_header, sizeof(file_header));

    SDL_zero(header);
    header.biSize = layout->header_size;
    header.biWidth = IMAGE_W;
    header.biHeight = layout->height;
    header.biPlanes = 1;
    header.biBitCount = layout->bits;
    header.biCompression = layout->compression;
    header.biSizeImage = layout->has_image_size ? image_size : 0;
    header.biClrUsed = layout->colors_used;
    data = file + sizeof(file_header);
    SDL_memset(data, 0, layout->header_size);
    SDL_memcpy(data, &header, sizeof(header));
    if (layout->header_size > sizeof(header)) {
        SDL_memcpy(data + sizeof(header), masks, sizeof(masks));
    }

    data += layout->header_size;
    if (layout->compression == BI_BITFIELDS) {
        SDL_memcpy(data, masks, layout->num_colors * sizeof(DWORD));
    } else {
        for (i = 0; i < layout->num_colors; ++i) {
            const DWORD color = (i * 0x070503 + 0x102030) & 0xFFFFFF;
            SDL_memcpy(data + i * sizeof(color), &color, sizeof(color));
        }
    }

    data = file + offset;
    if (layout->compression == BI_RLE8) {
        for (y = 0; y < IMAGE_H; ++y) {
            for (x = 0; x < IMAGE_W; ++x) {
                *data++ = 1;
                *data++ = (Uint8)(y * IMAGE_W + x);
            }
            *data++ = 0;
            *data++ = 0; /* end of the row */
        }
        *data++ = 0;
        *data++ = 1; /* end of the image */
    } else {
        for (i = 0; i < image_size; ++i) {
            data[i] = (Uint8)((layout->bits == 8) ? (i % (IMAGE_W * IMAGE_H)) : (i * 37 + 11));
        }
    }
    return file;
}

static void CheckSameImage(const void *expected_bmp, size_t expected_size, const void *bmp, size_t size)
{
    SDL_Surface *expected = SDL_LoadBMP_IO(SDL_IOFromConstMem(expected_bmp, expected_size), true);
    SDL_Surface *surface = SDL_LoadBMP_IO(SDL_IOFromConstMem(bmp, size), true);
    int wrong_pixels = 0;
    int x, y;

    REQUIRE(expected != NULL);
    CHECK(surface != NULL);
    if (surface) {
        CHECK_INT(surface->w, expected->w);
        CHECK_INT(surface->h, expected->h);
        CHECK_INT(surface->format, expected->format);
        for (y = 0; y < expected->h; ++y) {
            for (x = 0; x < expected->w; ++x) {
                Uint8 a[4] = { 0, 0, 0, 0 }, b[4] = { 1, 1, 1, 1 };

                REQUIRE(SDL_ReadSurfacePixel(expected, x, y, &a[0], &a[1], &a[2], &a[3]));
                SDL_ReadSurfacePixel(surface, x, y, &b[0], &b[1], &b[2], &b[3]);
                if (SDL_memcmp(a, b, sizeof(a)) != 0) {
                    ++wrong_pixels;
                }
            }
        }
        CHECK_INT(wrong_pixels, 0);
    }
    SDL_DestroySurface(expected);
    SDL_DestroySurface(surface);
}

/* All of these are valid, and SDL_LoadBMP() loads them */
static void bmp_layouts(void)
{
    static const BMPLayout layouts[] = {
        /* The size of the image is optional if it isn't compressed */
        { "24-bit", sizeof(BITMAPINFOHEADER), 24, BI_RGB, IMAGE_H, true, 0, 0, 0, 0, 0 },
        { "24-bit without image size", sizeof(BITMAPINFOHEADER), 24, BI_RGB, IMAGE_H, false, 0, 0, 0, 0, 0 },
        { "24-bit top-down without image size", sizeof(BITMAPINFOHEADER), 24, BI_RGB, -IMAGE_H, false, 0, 0, 0, 0, 0 },
        { "24-bit without image size, with unused bytes", sizeof(BITMAPINFOHEADER), 24, BI_RGB, IMAGE_H, false, 0, 0, 0, 10, 7 },
        { "16-bit without image size", sizeof(BITMAPINFOHEADER), 16, BI_RGB, IMAGE_H, false, 0, 0, 0, 0, 0 },
        { "32-bit without image size", sizeof(BITMAPINFOHEADER), 32, BI_RGB, IMAGE_H, false, 0, 0, 0, 0, 0 },
        /* The masks are after the header, or in the later versions of it */
        { "color masks", sizeof(BITMAPINFOHEADER), 32, BI_BITFIELDS, IMAGE_H, true, 0, 3, 3, 0, 0 },
        { "color masks without image size", sizeof(BITMAPINFOHEADER), 32, BI_BITFIELDS, IMAGE_H, false, 0, 3, 3, 0, 0 },
        { "color masks in a V4 header", sizeof(BITMAPV4HEADER), 32, BI_BITFIELDS, IMAGE_H, false, 0, 0, 0, 0, 0 },
        { "color masks in a V5 header", sizeof(BITMAPV5HEADER), 32, BI_BITFIELDS, IMAGE_H, false, 0, 0, 0, 0, 0 },
        /* If the number of colors is 0, all of them are there */
        { "1-bit with all colors", sizeof(BITMAPINFOHEADER), 1, BI_RGB, IMAGE_H, true, 0, 2, 2, 0, 0 },
        { "4-bit with all colors", sizeof(BITMAPINFOHEADER), 4, BI_RGB, IMAGE_H, false, 0, 16, 16, 0, 0 },
        { "8-bit with all colors", sizeof(BITMAPINFOHEADER), 8, BI_RGB, IMAGE_H, true, 0, 256, 256, 0, 0 },
        { "8-bit with 24 colors", sizeof(BITMAPINFOHEADER), 8, BI_RGB, IMAGE_H, true, 24, 24, 24, 0, 0 },
        { "RLE with all colors", sizeof(BITMAPINFOHEADER), 8, BI_RLE8, IMAGE_H, true, 0, 256, 256, 0, 0 },
        { "RLE with 24 colors", sizeof(BITMAPINFOHEADER), 8, BI_RLE8, IMAGE_H, true, 24, 24, 24, 0, 0 },
        /* These are only suggestions for a palette of the display. Windows doesn't expect them on the clipboard. */
        { "24-bit with colors", sizeof(BITMAPINFOHEADER), 24, BI_RGB, IMAGE_H, true, 5, 5, 0, 0, 0 }
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(layouts); ++i) {
        const BMPLayout *layout = &layouts[i];
        const size_t colors_size = layout->num_dib_colors * sizeof(DWORD);
        const DWORD image_size = GetTestImageSize(layout);
        size_t file_size, bmp_size;
        Uint8 *file = CreateBMP(layout, &file_size);
        const Uint8 *file_colors = file + sizeof(BITMAPFILEHEADER) + layout->header_size;
        void *bmp;
        UINT format = 0;
        HANDLE hMem;

        printf("%s\n", layout->name);
        SDL_ClearError();
        hMem = WIN_ConvertBMPtoDIB(file, file_size, &format);
        if (!hMem) {
            printf("WIN_ConvertBMPtoDIB() failed: %s\n", SDL_GetError());
        }
        CHECK(hMem != NULL);
        CHECK_INT(format, (layout->header_size == sizeof(BITMAPV5HEADER)) ? CF_DIBV5 : CF_DIB);
        if (hMem) {
            /* The DIB is the header, the colors and the pixels without any gaps */
            CHECK_INT(GlobalSize(hMem), layout->header_size + colors_size + image_size);
            if (GlobalSize(hMem) == layout->header_size + colors_size + image_size) {
                const Uint8 *dib = (const Uint8 *)GlobalLock(hMem);
                const BITMAPINFOHEADER *header = (const BITMAPINFOHEADER *)dib;

                CHECK_INT(header->biSize, layout->header_size);
                CHECK_INT(header->biWidth, IMAGE_W);
                CHECK_INT(header->biHeight, layout->height);
                CHECK_INT(header->biBitCount, layout->bits);
                CHECK_INT(header->biCompression, layout->compression);
                CHECK_INT(header->biSizeImage, image_size);
                CHECK_INT(header->biClrUsed, layout->num_dib_colors ? layout->colors_used : 0);
                CHECK(SDL_memcmp(dib + layout->header_size, file_colors, colors_size) == 0);
                CHECK(SDL_memcmp(dib + layout->header_size + colors_size, file + ((BITMAPFILEHEADER *)file)->bfOffBits, image_size) == 0);
                GlobalUnlock(hMem);
            }

            bmp = ConvertDIB(hMem, &bmp_size);
            if (bmp) {
                CheckSameImage(file, file_size, bmp, bmp_size);
                SDL_free(bmp);
            }
        }
        SDL_free(file);
    }
}

static void bmp_layouts_invalid(void)
{
    static const BMPLayout layouts[] = {
        { "missing color masks", sizeof(BITMAPINFOHEADER), 32, BI_BITFIELDS, IMAGE_H, true, 0, 0, 0, 0, 20 },
        { "2 of 3 color masks", sizeof(BITMAPINFOHEADER), 32, BI_BITFIELDS, IMAGE_H, true, 0, 2, 0, 0, 20 },
        { "missing colors", sizeof(BITMAPINFOHEADER), 8, BI_RGB, IMAGE_H, true, 0, 0, 0, 0, 2000 },
        { "255 of 256 colors", sizeof(BITMAPINFOHEADER), 8, BI_RGB, IMAGE_H, true, 0, 255, 0, 0, 2000 },
        { "RLE without image size", sizeof(BITMAPINFOHEADER), 8, BI_RLE8, IMAGE_H, false, 0, 256, 0, 0, 0 }
    };
    static const struct
    {
        LONG w, h;
        WORD bits;
    } sizes[] = {
        { 0, IMAGE_H, 32 },
        { IMAGE_W, 0, 32 },
        { -IMAGE_W, IMAGE_H, 32 },
        { IMAGE_W, IMAGE_H + 1, 32 },
        { IMAGE_W, -(IMAGE_H + 1), 32 },
        { IMAGE_W + 1, IMAGE_H, 32 },
        { IMAGE_W, IMAGE_H, 0 },
        { IMAGE_W, IMAGE_H, 0xFFFF },
        /* These don't fit in 32 bits, and the last ones not even in 64 bits */
        { 0x08000000 + IMAGE_W, IMAGE_H, 32 },
        { 0x10000, 0x10000, 32 },
        { 0x10000, -0x10000, 32 },
        { 0x7FFFFFFF, 0x7FFFFFFF, 32 },
        { 0x7FFFFFFF, -0x7FFFFFFF - 1, 32 },
        { 1717882064, 536903681, 160 }, /* 2^64 + 64 bytes */
        { 0x7FFFFFFF, -0x7FFFFFFF - 1, 0xFFFF }
    };
    static const BMPLayout valid_layout = { "", sizeof(BITMAPINFOHEADER), 32, BI_RGB, IMAGE_H, false, 0, 0, 0, 0, 0 };
    size_t file_size;
    Uint8 *file;
    UINT format;
    HANDLE hMem;
    int i;

    for (i = 0; i < (int)SDL_arraysize(layouts); ++i) {
        file = CreateBMP(&layouts[i], &file_size);
        printf("%s\n", layouts[i].name);
        SDL_ClearError();
        hMem = WIN_ConvertBMPtoDIB(file, file_size, &format);
        CHECK(hMem == NULL);
        CHECK(SDL_strcmp(SDL_GetError(), "Invalid BMP data") == 0);
        GlobalFree(hMem);
        SDL_free(file);
    }

    file = CreateBMP(&valid_layout, &file_size);
    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        BITMAPINFOHEADER *header = (BITMAPINFOHEADER *)(file + sizeof(BITMAPFILEHEADER));

        printf("%ldx%ld with %d bits per pixel\n", (long)sizes[i].w, (long)sizes[i].h, sizes[i].bits);
        header->biWidth = sizes[i].w;
        header->biHeight = sizes[i].h;
        header->biBitCount = sizes[i].bits;
        SDL_ClearError();
        hMem = WIN_ConvertBMPtoDIB(file, file_size, &format);
        CHECK(hMem == NULL);
        CHECK(SDL_strcmp(SDL_GetError(), "Invalid BMP data") == 0);
        GlobalFree(hMem);
    }
    SDL_free(file);
}

static const RegressionCase cases[] = {
    { "clipboard_html", clipboard_html },
    { "dibv5_color_masks", dibv5_color_masks },
    { "bmp_truncated_header", bmp_truncated_header },
    { "bmp_layouts", bmp_layouts },
    { "bmp_layouts_invalid", bmp_layouts_invalid },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
