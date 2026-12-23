/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The VESA video driver, with a fake graphics card. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#define SDL_VIDEO_DRIVER_DOSVESA 1
#define DOSVESA_bootstrap        DUMMY_bootstrap

#include "fakedos.h"

static bool fail_driver_malloc;

static void *DriverMalloc(size_t size)
{
    return fail_driver_malloc ? NULL : SDL_malloc(size);
}

#pragma push_macro("SDL_malloc")
#undef SDL_malloc
#define SDL_malloc DriverMalloc
#include "../../../src/video/dos/SDL_dosvideo.c"
#pragma pop_macro("SDL_malloc")
#include "../../../src/video/dos/SDL_dosmodes.c"
#include "../../../src/video/dos/SDL_dosframebuffer.c"
#include "../../../src/video/dos/SDL_dosmouse.c"

#include "../regression.h"
#include "../../testautomation_memory.h"

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

void DOSVESA_PumpEvents(SDL_VideoDevice *device)
{
}

void DOSVESA_InitKeyboard(SDL_VideoDevice *device)
{
}

void DOSVESA_QuitKeyboard(SDL_VideoDevice *device)
{
}

#define TEXT_MODE    3
#define VGA_MODE     0x13
#define MODE_LIST    0xC0000 /* in the BIOS of the card */
#define BANK_ADDRESS 0xA0000
#define BANK_SIZE    0x10000
#define LFB_ADDRESS  0x800000
#define VRAM_SIZE    (4 * 1024 * 1024)

static const struct
{
    Uint16 id;
    Uint16 w, h;
    Uint8 bpp;
} vbe_modes[] = {
    { 0x101, 640, 480, 8 },
    { 0x105, 1024, 768, 8 },
    { 0x111, 640, 480, 16 },
    { 0x112, 640, 480, 32 },
    { 0x114, 800, 600, 16 },
};

static struct
{
    bool has_vbe;
    bool has_lfb;       /* Linear framebuffer, otherwise there are only banks of 64 KB */
    bool has_mouse;
    int mode;
    int w, h, bpp;
    unsigned int bank;
    unsigned int dac_index;
    Uint8 dac[256 * 3]; /* The palette, 6 bits per channel */
} card;

unsigned char inportb(unsigned short port)
{
    static unsigned char status = 0;

    status ^= VGA_STATUS_VBLANK;
    return status;
}

void outportb(unsigned short port, unsigned char data)
{
    if (port == VGA_DAC_WRITE_INDEX) {
        card.dac_index = data * 3;
    } else if (port == VGA_DAC_DATA) {
        CHECK(data <= 0x3F);
        card.dac[card.dac_index] = data;
        card.dac_index = (card.dac_index + 1) % SDL_arraysize(card.dac);
    }
}

void dosmemput(const void *buffer, size_t length, unsigned long offset)
{
    REQUIRE(card.mode != TEXT_MODE);
    REQUIRE(offset >= BANK_ADDRESS && offset + length <= BANK_ADDRESS + BANK_SIZE);
    offset = offset - BANK_ADDRESS + card.bank * BANK_SIZE;
    REQUIRE(offset + length <= VRAM_SIZE);
    memcpy(fake_memory + LFB_ADDRESS + offset, buffer, length);
}

int __dpmi_physical_address_mapping(__dpmi_meminfo *info)
{
    return (info->address == LFB_ADDRESS && info->size <= VRAM_SIZE) ? 0 : -1;
}

int __dpmi_free_physical_address_mapping(__dpmi_meminfo *info)
{
    return 0;
}

int __dpmi_simulate_real_mode_procedure_retf(__dpmi_regs *regs)
{
    return -1;
}

static void get_vbe_info(SDL_VESAHardwareInfo *info)
{
    memcpy(info->VESASignature, "VESA", 4);
    info->VESAVersion = 0x0200;
    info->VideoModePtr = (Uint32)(MODE_LIST >> 4) << 16;
    info->TotalMemory = VRAM_SIZE / 0x10000;
}

static void get_vbe_mode_info(int index, SDL_VESAModeHardwareInfo *info)
{
    info->ModeAttributes = VBE_MODEATTR_REQUIRED | (card.has_lfb ? VBE_MODEATTR_LFB : 0);
    info->WinAAttributes = VBE_WINATTR_USABLE;
    info->WinGranularity = BANK_SIZE / 1024;
    info->WinSize = BANK_SIZE / 1024;
    info->WinASegment = BANK_ADDRESS >> 4;
    info->BytesPerScanLine = (Uint16)(vbe_modes[index].w * (vbe_modes[index].bpp / 8));
    info->XResolution = vbe_modes[index].w;
    info->YResolution = vbe_modes[index].h;
    info->NumberOfPlanes = 1;
    info->BitsPerPixel = vbe_modes[index].bpp;
    if (vbe_modes[index].bpp == 8) {
        info->MemoryModel = VBE_MEMMODEL_PACKED_PIXEL;
    } else {
        const bool rgb565 = (vbe_modes[index].bpp == 16);
        info->MemoryModel = VBE_MEMMODEL_DIRECT_COLOR;
        info->RedMaskSize = rgb565 ? 5 : 8;
        info->RedMaskPos = rgb565 ? 11 : 16;
        info->GreenMaskSize = rgb565 ? 6 : 8;
        info->GreenMaskPos = rgb565 ? 5 : 8;
        info->BlueMaskSize = rgb565 ? 5 : 8;
        info->BlueMaskPos = 0;
    }
    info->PhysBasePtr = LFB_ADDRESS;
}

static int find_vbe_mode(int id)
{
    int i;

    for (i = 0; i < SDL_arraysize(vbe_modes); ++i) {
        if (vbe_modes[i].id == id) {
            return i;
        }
    }
    return -1;
}

static void set_mode(int mode, int w, int h, int bpp)
{
    card.mode = mode;
    card.w = w;
    card.h = h;
    card.bpp = bpp;
    card.bank = 0;
    memset(card.dac, 0x3F, sizeof(card.dac));
}

int __dpmi_int(int vector, __dpmi_regs *regs)
{
    int index;

    if (vector == 0x33) {
        const bool reset = (regs->x.ax == 0);
        regs->x.ax = (reset && card.has_mouse) ? 0xFFFF : 0;
        regs->x.bx = 0;
        regs->x.cx = 0;
        return 0;
    }

    REQUIRE(vector == 0x10);
    switch (regs->x.ax) {
    case 0x0003:
        set_mode(TEXT_MODE, 0, 0, 0);
        return 0;
    case 0x0013:
        set_mode(VGA_MODE, 320, 200, 8);
        return 0;
    case 0x1A00:
        regs->x.ax = 0x001A;
        return 0;
    default:
        break;
    }

    if (!card.has_vbe) {
        return 0;
    }
    switch (regs->x.ax) {
    case 0x4F00:
        get_vbe_info((SDL_VESAHardwareInfo *)(fake_memory + regs->x.es * 16 + regs->x.di));
        regs->x.ax = 0x004F;
        break;
    case 0x4F01:
        index = find_vbe_mode(regs->x.cx);
        REQUIRE(index >= 0);
        get_vbe_mode_info(index, (SDL_VESAModeHardwareInfo *)(fake_memory + regs->x.es * 16 + regs->x.di));
        regs->x.ax = 0x004F;
        break;
    case 0x4F02:
        if (regs->x.bx < 0x100) {
            /* These are the modes of the VGA BIOS */
            set_mode(regs->x.bx, 0, 0, 0);
            regs->x.ax = 0x004F;
            break;
        }
        index = find_vbe_mode(regs->x.bx & ~VBE_SETMODE_LFB);
        REQUIRE(index >= 0);
        set_mode(vbe_modes[index].id, vbe_modes[index].w, vbe_modes[index].h, vbe_modes[index].bpp);
        regs->x.ax = 0x004F;
        break;
    case 0x4F05:
        card.bank = regs->x.dx;
        regs->x.ax = 0x004F;
        break;
    default:
        regs->x.ax = 0x014F;
        break;
    }
    return 0;
}

static void start_card(bool has_vbe, bool has_lfb)
{
    Uint8 *list = fake_memory + MODE_LIST;
    int i;

    SDL_zero(card);
    card.has_vbe = has_vbe;
    card.has_lfb = has_lfb;
    card.mode = TEXT_MODE;
    for (i = 0; i < SDL_arraysize(vbe_modes); ++i) {
        *list++ = (Uint8)(vbe_modes[i].id & 0xFF);
        *list++ = (Uint8)(vbe_modes[i].id >> 8);
    }
    *list++ = 0xFF;
    *list++ = 0xFF;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "vesa", SDL_HINT_OVERRIDE);
}

static void init_video(bool has_vbe, bool has_lfb)
{
    start_card(has_vbe, has_lfb);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

/* SDL_GetCurrentDisplayMode() must return a pointer that is valid for as long as the display */
static void check_current_mode(int w, int h)
{
    SDL_VideoDisplay *display = SDL_GetVideoDisplay(SDL_GetPrimaryDisplay());
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display->id);
    bool listed = (mode == &display->desktop_mode);
    int i;

    for (i = 0; i < display->num_fullscreen_modes; ++i) {
        if (mode == &display->fullscreen_modes[i]) {
            listed = true;
        }
    }
    CHECK(listed);
    if (listed) {
        CHECK_INT(mode->w, w);
        CHECK_INT(mode->h, h);
    }
}

static void current_mode_pointer(void)
{
    SDL_Window *window;

    init_video(true, true);

    printf("hidden window\n");
    window = SDL_CreateWindow("", 800, 600, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    check_current_mode(800, 600);

    printf("window that is recreated with the mode that it has\n");
    REQUIRE(SDL_RecreateWindow(window, SDL_WINDOW_HIDDEN));
    check_current_mode(800, 600);
    SDL_DestroyWindow(window);
    check_current_mode(800, 600);

    printf("visible window\n");
    window = SDL_CreateWindow("", 640, 480, 0);
    REQUIRE(window != NULL);
    check_current_mode(640, 480);
    CHECK(SDL_SetWindowSize(window, 640, 480));
    check_current_mode(640, 480);
    CHECK_INT(card.w, 640);
    CHECK_INT(card.h, 480);
    SDL_DestroyWindow(window);
    check_current_mode(640, 480);

    SDL_Quit();
}

/* Fills the window with a color and checks that all of it can be seen on the screen */
static void check_drawing(SDL_Window *window)
{
    static int color = 0x10;
    SDL_Surface *surface = SDL_GetWindowSurface(window);
    const Uint8 *vram = fake_memory + LFB_ADDRESS;
    int i, wrong = 0;

    REQUIRE(surface != NULL);
    CHECK_INT(surface->w, card.w);
    CHECK_INT(surface->h, card.h);
    CHECK_INT(SDL_BYTESPERPIXEL(surface->format) * 8, card.bpp);

    ++color;
    memset(surface->pixels, color, (size_t)surface->pitch * surface->h);
    CHECK(SDL_UpdateWindowSurface(window));
    for (i = 0; i < card.w * card.h * (card.bpp / 8); ++i) {
        wrong += (vram[i] != color);
    }
    CHECK_INT(wrong, 0);
}

/* 1024x768 has only 256 colors, and a program has to ask for such a mode */
static void window_larger_than_modes(void)
{
    static const struct
    {
        int w, h;
        SDL_WindowFlags flags;
    } tests[] = {
        { 1280, 720, 0 },
        { 1280, 720, SDL_WINDOW_FULLSCREEN },
        { 640, 1000, 0 },
        { 800, 600, 0 },
        { 700, 500, 0 },
    };
    int i, w, h;

    init_video(true, false);
    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *window = SDL_CreateWindow("", tests[i].w, tests[i].h, tests[i].flags);

        printf("%dx%d\n", tests[i].w, tests[i].h);
        REQUIRE(window != NULL);
        CHECK_INT(card.w, 800);
        CHECK_INT(card.h, 600);
        check_current_mode(800, 600);
        SDL_GetWindowSize(window, &w, &h);
        CHECK_INT(w, 800);
        CHECK_INT(h, 600);
        check_drawing(window);
        SDL_DestroyWindow(window);
    }
    SDL_Quit();
}

static void vga_only(void)
{
    const SDL_DisplayMode *mode;
    SDL_Window *window;

    init_video(false, false);
    mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    REQUIRE(mode != NULL);
    CHECK_INT(mode->w, 320);
    CHECK_INT(mode->h, 200);
    CHECK_INT(mode->format, SDL_PIXELFORMAT_INDEX8);

    /* This goes back to the desktop mode */
    window = SDL_CreateWindow("", 320, 200, 0);
    REQUIRE(window != NULL);
    CHECK_INT(card.mode, VGA_MODE);
    check_drawing(window);
    SDL_DestroyWindow(window);
    check_current_mode(320, 200);

    window = SDL_CreateWindow("", 640, 480, 0);
    REQUIRE(window != NULL);
    CHECK_INT(card.mode, VGA_MODE);
    check_drawing(window);
    SDL_Quit();
    CHECK_INT(card.mode, TEXT_MODE);

    /* There is no change if the usual desktop mode exists */
    init_video(true, true);
    mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    REQUIRE(mode != NULL);
    CHECK_INT(mode->w, 640);
    CHECK_INT(mode->h, 480);
    SDL_Quit();
}

static void set_format(SDL_Window *window, SDL_PixelFormat format)
{
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), NULL);
    bool found = false;
    int i;

    printf("%s\n", SDL_GetPixelFormatName(format));
    REQUIRE(modes != NULL);
    for (i = 0; modes[i]; ++i) {
        if (modes[i]->w == 640 && modes[i]->h == 480 && modes[i]->format == format) {
            found = true;
            CHECK(SDL_SetWindowFullscreenMode(window, modes[i]));
        }
    }
    SDL_free(modes);
    REQUIRE(found);
    CHECK_INT(card.w, 640);
    CHECK_INT(card.h, 480);
    CHECK_INT(card.bpp, SDL_BYTESPERPIXEL(format) * 8);
    CHECK_INT(SDL_GetWindowPixelFormat(window), format);
}

/* The size of the window stays the same */
static void format_change(void)
{
    static const struct
    {
        const char *name;
        bool has_lfb;
        const char *direct;
    } tests[] = {
        { "linear framebuffer", true, "0" },
        { "banks", false, "0" },
        { "banks without a copy", false, "1" },
    };
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *window;
        SDL_Renderer *renderer;
        Uint32 pixel;

        printf("%s\n", tests[i].name);
        SDL_SetHint(SDL_HINT_DOS_ALLOW_DIRECT_FRAMEBUFFER, tests[i].direct);
        init_video(true, tests[i].has_lfb);
        window = SDL_CreateWindow("", 640, 480, 0);
        REQUIRE(window != NULL);
        set_format(window, SDL_PIXELFORMAT_RGB565);
        check_drawing(window);
        set_format(window, SDL_PIXELFORMAT_INDEX8);
        check_drawing(window);
        check_drawing(window);
        set_format(window, SDL_PIXELFORMAT_XRGB8888);
        check_drawing(window);

        /* The software renderer draws to the surface of the window */
        CHECK(SDL_DestroyWindowSurface(window));
        renderer = SDL_CreateRenderer(window, SDL_SOFTWARE_RENDERER);
        REQUIRE(renderer != NULL);
        set_format(window, SDL_PIXELFORMAT_RGB565);
        CHECK(SDL_SetRenderDrawColor(renderer, 0xFF, 0x00, 0xFF, 0xFF));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_RenderPresent(renderer));
        SDL_memcpy(&pixel, fake_memory + LFB_ADDRESS, sizeof(pixel));
        CHECK_INT(pixel, 0xF81FF81F);
        SDL_Quit();
    }
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt allocations;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = real_malloc(size);
    if (memory) {
        SDL_AddAtomicInt(&allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory = real_calloc(count, size);
    if (memory) {
        SDL_AddAtomicInt(&allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_realloc(void *memory, size_t size)
{
    void *result = real_realloc(memory, size);
    if (result && !memory) {
        SDL_AddAtomicInt(&allocations, 1);
    }
    return result;
}

static void SDLCALL counting_free(void *memory)
{
    if (memory) {
        SDL_AddAtomicInt(&allocations, -1);
    }
    real_free(memory);
}

static void leak_with_new_windows(SDL_Window *unused)
{
    SDL_Window *window = SDL_CreateWindow("", 640, 480, 0);

    REQUIRE(window != NULL);
    REQUIRE(SDL_GetWindowSurface(window) != NULL);
    CHECK(SDL_UpdateWindowSurface(window));
    SDL_DestroyWindow(window);
}

static void leak_with_new_modes(SDL_Window *window)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8 };
    SDL_DisplayMode mode;
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_zero(mode);
        mode.w = 640;
        mode.h = 480;
        mode.format = formats[i];
        CHECK(SDL_SetWindowFullscreenMode(window, &mode));
        CHECK_INT(card.bpp, SDL_BITSPERPIXEL(formats[i]));
        REQUIRE(SDL_GetWindowSurface(window) != NULL);
        CHECK(SDL_UpdateWindowSurface(window));
    }
}

static void leak_with_same_size(SDL_Window *window)
{
    CHECK(SDL_SetWindowSize(window, 640, 480));
    REQUIRE(SDL_GetWindowSurface(window) != NULL);
    CHECK(SDL_UpdateWindowSurface(window));
}

static void surface_leak(void)
{
    static const struct
    {
        const char *name;
        void (*run)(SDL_Window *window);
        bool needs_window;
    } tests[] = {
        { "new windows", leak_with_new_windows, false },
        { "new modes", leak_with_new_modes, true },
        { "same size", leak_with_same_size, true },
    };
    int i, j, before = 0;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    init_video(true, true);
    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *window = NULL;

        printf("%s\n", tests[i].name);
        if (tests[i].needs_window) {
            window = SDL_CreateWindow("", 640, 480, 0);
            REQUIRE(window != NULL);
        }
        for (j = 0; j < 20; ++j) {
            if (j == 10) {
                before = SDL_GetAtomicInt(&allocations);
            }
            tests[i].run(window);
            SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        }
        CHECK_INT(SDL_GetAtomicInt(&allocations), before);
        if (window) {
            SDL_DestroyWindow(window);
        }
    }
    SDL_Quit();
}

/* Lets each of the allocations of SDL_GetWindowSurface() fail, one after the other */
static void surface_without_memory(void)
{
    static const struct
    {
        const char *name;
        int w, h;
        bool has_lfb;
        const char *direct;
    } tests[] = {
        { "linear framebuffer", 640, 480, true, "0" },
        { "banks", 640, 480, false, "0" },
        { "without a copy", 640, 480, true, "1" },
        { "256 colors", 1024, 768, true, "0" },
        { "256 colors without a copy", 1024, 768, true, "1" },
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *window;
        SDL_Surface *surface;
        bool failed = true;

        printf("%s\n", tests[i].name);
        SDL_SetHint(SDL_HINT_DOS_ALLOW_DIRECT_FRAMEBUFFER, tests[i].direct);
        init_video(true, tests[i].has_lfb);
        window = SDL_CreateWindow("", tests[i].w, tests[i].h, 0);
        REQUIRE(window != NULL);

        for (j = 0; failed && j < 100; ++j) {
            FailAllocation(j);
            surface = SDL_GetWindowSurface(window);
            failed = RestoreAllocations();
            if (surface) {
                /* The pixels belong to this one */
                const SDL_Surface *owner = (SDL_Surface *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), DOS_SURFACE, NULL);

                printf("surface with allocation %d %s\n", j, failed ? "failing" : "working");
                REQUIRE(owner != NULL);
                CHECK(owner->pixels == surface->pixels);
                check_drawing(window);
            } else {
                CHECK(failed);
            }
            CHECK(SDL_DestroyWindowSurface(window));
        }
        CHECK(!failed);
        SDL_Quit();
    }
}

static int count_pixels(int color)
{
    const Uint8 *vram = fake_memory + LFB_ADDRESS;
    int i, count = 0;

    for (i = 0; i < card.w * card.h; ++i) {
        count += (vram[i] == color);
    }
    return count;
}

/* The mouse cursor is black and white, it has to use these colors in the palette of the window */
static void cursor_colors(void)
{
    static const struct
    {
        const char *name;
        bool has_lfb;
    } tests[] = {
        { "linear framebuffer", true },
        { "banks", false },
    };
    const SDL_Color blue = { 0x00, 0x00, 0xFF, 0xFF };
    const SDL_Color black = { 0x00, 0x00, 0x00, 0xFF };
    const SDL_Color white = { 0xFF, 0xFF, 0xFF, 0xFF };
    int i, j;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *window;
        SDL_Surface *surface;
        SDL_Palette *palette;
        SDL_Color colors[256];

        printf("%s\n", tests[i].name);
        SDL_SetHint(SDL_HINT_DOS_ALLOW_DIRECT_FRAMEBUFFER, "0");
        init_video(true, tests[i].has_lfb);
        card.has_mouse = true;
        DOSVESA_InitMouse(SDL_GetVideoDevice());
        CHECK(SDL_ShowCursor());

        window = SDL_CreateWindow("", 640, 480, 0);
        REQUIRE(window != NULL);
        set_format(window, SDL_PIXELFORMAT_INDEX8);
        surface = SDL_GetWindowSurface(window);
        REQUIRE(surface != NULL);
        palette = SDL_CreateSurfacePalette(surface);
        REQUIRE(palette != NULL);
        SDL_memset(surface->pixels, 0, (size_t)surface->pitch * surface->h);

        for (j = 0; j < SDL_arraysize(colors); ++j) {
            colors[j] = blue;
        }
        for (j = 1; j <= 3; ++j) {
            const int black_index = 10 * j;
            const int white_index = 10 * j + 5;
            Uint32 version;

            printf("palette %d\n", j);
            colors[black_index] = black;
            colors[white_index] = white;
            CHECK(SDL_SetPaletteColors(palette, colors, 0, SDL_arraysize(colors)));
            CHECK(SDL_UpdateWindowSurface(window));
            CHECK(count_pixels(black_index) > 0);
            CHECK(count_pixels(white_index) > 0);
            CHECK_INT(count_pixels(0) + count_pixels(black_index) + count_pixels(white_index), card.w * card.h);

            /* The cursor isn't converted again without a reason, this is slow */
            version = SDL_GetSurfacePalette(fb_state.surface)->version;
            CHECK(SDL_UpdateWindowSurface(window));
            CHECK_INT(SDL_GetSurfacePalette(fb_state.surface)->version, version);
            CHECK(count_pixels(black_index) > 0);

            colors[black_index] = blue;
            colors[white_index] = blue;
        }
        SDL_Quit();
    }
}

/* Checks a color on the screen of a mode with 256 colors */
static void check_screen_color(int x, int y, const SDL_Color *color)
{
    const Uint8 *dac = &card.dac[fake_memory[LFB_ADDRESS + y * card.w + x] * 3];

    if (dac[0] != color->r >> 2 || dac[1] != color->g >> 2 || dac[2] != color->b >> 2) {
        printf("%d,%d is %02x,%02x,%02x instead of %02x,%02x,%02x\n", x, y, dac[0], dac[1], dac[2], color->r >> 2, color->g >> 2, color->b >> 2);
        CHECK(!"wrong color on the screen");
    }
}

/* A program can get 256 colors without asking for them, so it has to see something if it doesn't set a palette */
static void default_palette(void)
{
    static const struct
    {
        const char *name;
        bool has_vbe;
        bool has_lfb;
        const char *direct;
    } tests[] = {
        { "only VGA", false, false, "0" },
        { "linear framebuffer", true, true, "0" },
        { "banks", true, false, "0" },
        { "banks without a copy", true, false, "1" },
    };
    static const SDL_Color colors[] = {
        { 0x00, 0x00, 0x00, 0xFF },
        { 0xFF, 0xFF, 0xFF, 0xFF },
        { 0xFF, 0x00, 0x00, 0xFF },
        { 0x00, 0xFF, 0x00, 0xFF },
        { 0x00, 0x00, 0xFF, 0xFF },
        { 0x92, 0x49, 0xAA, 0xFF },
    };
    const SDL_Color own_color = { 0x40, 0x81, 0xC3, 0xFF };
    int i, j;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *window;
        SDL_Renderer *renderer;
        SDL_Surface *surface, *image;
        SDL_Palette *palette;

        printf("%s\n", tests[i].name);
        SDL_SetHint(SDL_HINT_DOS_ALLOW_DIRECT_FRAMEBUFFER, tests[i].direct);
        init_video(tests[i].has_vbe, tests[i].has_lfb);
        window = SDL_CreateWindow("", 1024, 768, 0);
        REQUIRE(window != NULL);
        CHECK_INT(SDL_GetWindowPixelFormat(window), SDL_PIXELFORMAT_INDEX8);

        printf("surface\n");
        surface = SDL_GetWindowSurface(window);
        REQUIRE(surface != NULL);
        check_screen_color(0, 0, &colors[0]);
        image = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_XRGB8888);
        REQUIRE(image != NULL);
        for (j = 0; j < SDL_arraysize(colors); ++j) {
            SDL_Rect rect = { 10 * j, 0, 10, 10 };

            CHECK(SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, colors[j].r, colors[j].g, colors[j].b)));
            CHECK(SDL_FillSurfaceRect(image, NULL, SDL_MapSurfaceRGB(image, colors[j].r, colors[j].g, colors[j].b)));
            rect.y = 10;
            CHECK(SDL_BlitSurface(image, NULL, surface, &rect));
        }
        SDL_DestroySurface(image);
        CHECK(SDL_UpdateWindowSurface(window));
        for (j = 0; j < SDL_arraysize(colors); ++j) {
            check_screen_color(10 * j, 0, &colors[j]);
            check_screen_color(10 * j, 10, &colors[j]);
        }
        check_screen_color(card.w - 1, card.h - 1, &colors[0]);
        CHECK(SDL_DestroyWindowSurface(window));

        printf("renderer\n");
        renderer = SDL_CreateRenderer(window, SDL_SOFTWARE_RENDERER);
        REQUIRE(renderer != NULL);
        for (j = 0; j < SDL_arraysize(colors); ++j) {
            CHECK(SDL_SetRenderDrawColor(renderer, colors[j].r, colors[j].g, colors[j].b, 0xFF));
            CHECK(SDL_RenderClear(renderer));
            CHECK(SDL_RenderPresent(renderer));
            check_screen_color(0, 0, &colors[j]);
        }
        SDL_DestroyRenderer(renderer);

        printf("palette of the program\n");
        surface = SDL_GetWindowSurface(window);
        REQUIRE(surface != NULL);
        for (j = 0; j < 2; ++j) {
            palette = (j == 0) ? SDL_GetSurfacePalette(surface) : SDL_CreateSurfacePalette(surface);
            REQUIRE(palette != NULL);
            CHECK(SDL_SetPaletteColors(palette, &own_color, 5 + j, 1));
            SDL_memset(surface->pixels, 5 + j, (size_t)surface->pitch * surface->h);
            CHECK(SDL_UpdateWindowSurface(window));
            check_screen_color(0, 0, &own_color);
        }
        SDL_Quit();
    }
}

static void check_window_size(SDL_Window *window, int w, int h)
{
    int window_w, window_h;

    SDL_GetWindowSize(window, &window_w, &window_h);
    CHECK_INT(window_w, w);
    CHECK_INT(window_h, h);
    check_current_mode(w, h);
    check_drawing(window);
}

/* A fullscreen window has the size of its mode, other windows get a mode for their new size */
static void window_size(void)
{
    static const struct
    {
        int w, h, expected_w, expected_h;
    } tests[] = {
        { 800, 600, 800, 600 },
        { 640, 480, 640, 480 },
        { 700, 500, 800, 600 },
        { 640, 400, 640, 480 },
        { 1280, 720, 800, 600 },
    };
    SDL_DisplayMode mode;
    const SDL_DisplayMode *window_mode;
    SDL_Window *window;
    SDL_Event event;
    int i;

    init_video(true, true);

    printf("fullscreen window\n");
    window = SDL_CreateWindow("", 640, 480, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), 800, 600, 0.0f, false, &mode));
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    check_window_size(window, 800, 600);
    for (i = 0; i < SDL_arraysize(tests); ++i) {
        printf("%dx%d\n", tests[i].w, tests[i].h);
        CHECK(SDL_SetWindowSize(window, tests[i].w, tests[i].h));
        check_window_size(window, 800, 600);
        window_mode = SDL_GetWindowFullscreenMode(window);
        REQUIRE(window_mode != NULL);
        CHECK_INT(window_mode->w, 800);
        CHECK_INT(window_mode->h, 600);
    }
    SDL_DestroyWindow(window);

    printf("hidden window\n");
    window = SDL_CreateWindow("", 640, 480, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    check_window_size(window, 640, 480);
    for (i = 0; i < SDL_arraysize(tests); ++i) {
        printf("%dx%d\n", tests[i].w, tests[i].h);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        CHECK(SDL_SetWindowSize(window, tests[i].w, tests[i].h));
        REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_WINDOW_RESIZED, SDL_EVENT_WINDOW_RESIZED) == 1);
        CHECK_INT(event.window.data1, tests[i].expected_w);
        CHECK_INT(event.window.data2, tests[i].expected_h);
        check_window_size(window, tests[i].expected_w, tests[i].expected_h);
    }
    CHECK(SDL_ShowWindow(window));
    check_window_size(window, 800, 600);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* There is no desktop, so a window covers the screen even if it isn't fullscreen */
static void leave_fullscreen(void)
{
    static const struct
    {
        int w, h, mode_w, mode_h;
    } tests[] = {
        { 640, 480, 640, 480 },
        { 800, 600, 800, 600 },
        { 640, 480, 800, 600 },
        { 800, 600, 640, 480 },
    };
    int i, j;

    init_video(true, true);
    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_DisplayMode mode;
        SDL_Window *window = SDL_CreateWindow("", tests[i].w, tests[i].h, 0);

        printf("window %dx%d, mode %dx%d\n", tests[i].w, tests[i].h, tests[i].mode_w, tests[i].mode_h);
        REQUIRE(window != NULL);
        REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), tests[i].mode_w, tests[i].mode_h, 0.0f, false, &mode));
        CHECK(SDL_SetWindowFullscreenMode(window, &mode));
        check_window_size(window, tests[i].mode_w, tests[i].mode_h);
        for (j = 0; j < 2; ++j) {
            CHECK(SDL_SetWindowFullscreen(window, false));
            CHECK(!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
            check_window_size(window, tests[i].w, tests[i].h);

            CHECK(SDL_SetWindowFullscreen(window, true));
            CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
            check_window_size(window, tests[i].mode_w, tests[i].mode_h);
        }
        SDL_DestroyWindow(window);
    }
    SDL_Quit();
}

/* Mode 0 has only 40 columns, so the program has to end in the normal text mode if it can't use the graphics */
static void failed_init(void)
{
    fail_driver_malloc = true;
    start_card(true, true);
    CHECK(!SDL_Init(SDL_INIT_VIDEO));
    CHECK_INT(card.mode, TEXT_MODE);
    SDL_Quit();
    CHECK_INT(card.mode, TEXT_MODE);

    fail_driver_malloc = false;
    init_video(true, true);
    CHECK_INT(card.mode, TEXT_MODE);
    SDL_Quit();
    CHECK_INT(card.mode, TEXT_MODE);
}

static const RegressionCase cases[] = {
    { "current_mode_pointer", current_mode_pointer },
    { "window_larger_than_modes", window_larger_than_modes },
    { "vga_only", vga_only },
    { "format_change", format_change },
    { "surface_leak", surface_leak },
    { "surface_without_memory", surface_without_memory },
    { "cursor_colors", cursor_colors },
    { "default_palette", default_palette },
    { "window_size", window_size },
    { "leave_fullscreen", leave_fullscreen },
    { "failed_init", failed_init },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
