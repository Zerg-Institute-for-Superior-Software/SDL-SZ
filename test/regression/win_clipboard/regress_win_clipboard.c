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

static const RegressionCase cases[] = {
    { "dibv5_color_masks", dibv5_color_masks },
    { "bmp_truncated_header", bmp_truncated_header },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
