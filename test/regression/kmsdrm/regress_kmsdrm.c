/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the KMSDRM driver with the video subsystem on top, on the graphics card in fakekms.c.
   The driver and SDL_egl.c are included to build them against that card. */

#include "SDL_internal.h"

#undef SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC
#undef SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC_GBM

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/linux/SDL_evdev.h"
#include "video/SDL_vulkan_internal.h"

#include "fakekms.h"

/* The input devices of this computer aren't used. */

static bool InitInput(void)
{
    return true;
}

static void DoNothing(void)
{
}

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#define SDL_LoadObject                   FakeKMS_LoadObject
#define SDL_LoadFunction                 FakeKMS_LoadFunction
#define SDL_UnloadObject                 FakeKMS_UnloadObject
#define SDL_EVDEV_Init                   InitInput
#define SDL_EVDEV_Quit                   DoNothing
#define SDL_EVDEV_Poll                   DoNothing
#define SDL_EVDEV_SetVTSwitchCallbacks   FakeKMS_SetVTSwitchCallbacks
#define open                             FakeKMS_open

#include "video/SDL_egl.c"
#include "video/kmsdrm/SDL_kmsdrmdyn.c"
#include "video/kmsdrm/SDL_kmsdrmevents.c"
#include "video/kmsdrm/SDL_kmsdrmmouse.c"
#include "video/kmsdrm/SDL_kmsdrmopengles.c"
#include "video/kmsdrm/SDL_kmsdrmvideo.c"
#include "video/kmsdrm/SDL_kmsdrmvulkan.c"

#undef open

#include "regression.h"
#include "../../testautomation_memory.h"

/* An allocator that notices when something writes behind the end of a block. It can also keep the freed blocks to
   notice when something writes to them later. */

typedef union BlockHeader
{
    struct
    {
        size_t size;
        union BlockHeader *next;
    } info;
    Uint8 alignment[32];
} BlockHeader;

#define GUARD_SIZE  1024
#define GUARD_VALUE 0xAB
#define FREED_VALUE 0xDD

static int num_blocks;
static int num_overflows;
static bool keep_freed_blocks;
static BlockHeader *freed_blocks;

static void *SDLCALL TestMalloc(size_t size)
{
    BlockHeader *block = (BlockHeader *)malloc(sizeof(*block) + size + GUARD_SIZE);

    if (!block) {
        return NULL;
    }
    block->info.size = size;
    memset((Uint8 *)(block + 1) + size, GUARD_VALUE, GUARD_SIZE);
    ++num_blocks;
    return block + 1;
}

static void *SDLCALL TestCalloc(size_t nmemb, size_t size)
{
    void *mem = TestMalloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL TestFree(void *mem)
{
    if (mem) {
        BlockHeader *block = (BlockHeader *)mem - 1;
        const Uint8 *guard = (const Uint8 *)mem + block->info.size;
        int i;

        --num_blocks;
        for (i = 0; i < GUARD_SIZE; ++i) {
            if (guard[i] != GUARD_VALUE) {
                ++num_overflows;
                break;
            }
        }
        if (keep_freed_blocks) {
            memset(mem, FREED_VALUE, block->info.size);
            block->info.next = freed_blocks;
            freed_blocks = block;
        } else {
            free(block);
        }
    }
}

static void *SDLCALL TestRealloc(void *mem, size_t size)
{
    void *newmem = TestMalloc(size);

    if (newmem && mem) {
        memcpy(newmem, mem, SDL_min(((BlockHeader *)mem - 1)->info.size, size));
        TestFree(mem);
    }
    return newmem;
}

static int CountChangedFreedBlocks(void)
{
    const BlockHeader *block;
    int result = 0;

    for (block = freed_blocks; block; block = block->info.next) {
        const Uint8 *mem = (const Uint8 *)(block + 1);
        size_t i;

        for (i = 0; i < block->info.size; ++i) {
            if (mem[i] != FREED_VALUE) {
                ++result;
                break;
            }
        }
    }
    return result;
}

/* The driver has three ways to show a frame */
typedef enum SwapMethod
{
    SWAP_LEGACY,          /* page flips, without the atomic interface of the kernel */
    SWAP_DOUBLE_BUFFERED, /* atomic commits that wait for the display */
    SWAP_FENCED,          /* atomic commits with fences */
    NUM_SWAP_METHODS
} SwapMethod;

static void Init(SwapMethod method)
{
    fakekms.atomic = (method != SWAP_LEGACY);
    fakekms.native_fences = (method == SWAP_FENCED);
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "kmsdrm", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_KMSDRM_DEVICE_INDEX, "0", SDL_HINT_OVERRIDE);
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        printf("SDL_InitSubSystem: %s\n", SDL_GetError());
        REQUIRE(!"the driver works with the fake card");
    }
}

static void Quit(void)
{
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static SDL_Window *CreateWindowOnDisplay(SDL_WindowFlags flags, int display)
{
    SDL_DisplayID *displays = SDL_GetDisplays(NULL);
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Window *window;

    REQUIRE(displays != NULL);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(displays[display]));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(displays[display]));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 640);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 480);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, (Sint64)flags);
    window = SDL_CreateWindowWithProperties(props);
    if (!window) {
        printf("SDL_CreateWindowWithProperties: %s\n", SDL_GetError());
        REQUIRE(window != NULL);
    }
    SDL_DestroyProperties(props);
    SDL_free(displays);
    return window;
}

static SDL_Window *CreateWindow(SDL_WindowFlags flags)
{
    return CreateWindowOnDisplay(flags, 0);
}

static SDL_GLContext CreateContext(SDL_Window *window)
{
    SDL_GLContext context = SDL_GL_CreateContext(window);

    if (!context) {
        printf("SDL_GL_CreateContext: %s\n", SDL_GetError());
        REQUIRE(context != NULL);
    }
    return context;
}

/* Draws a frame and tells whether it has reached the display */
static bool ShowFrame(SDL_Window *window, int display)
{
    const int num_frames = fakekms.num_frames;

    if (!SDL_GL_SwapWindow(window)) {
        printf("SDL_GL_SwapWindow: %s\n", SDL_GetError());
        return false;
    }
    return fakekms.num_frames == num_frames + 1 && fakekms.screens[display].frame == fakekms.num_frames;
}

/* A window without a renderer or OpenGL doesn't have anything to do with the graphics of the other windows. */
static void second_window(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window, *second;
        SDL_GLContext context;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));

        second = CreateWindow(0);
        CHECK_INT(fakekms.screens[0].frame, fakekms.num_frames);
        CHECK(fakekms.screens[0].cursor != NULL);
        CHECK(ShowFrame(window, 0));

        SDL_DestroyWindow(second);
        CHECK_INT(fakekms.screens[0].frame, fakekms.num_frames);
        CHECK(ShowFrame(window, 0));

        /* The card is given back with the last window that uses it, even if there are others. */
        second = CreateWindow(0);
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.num_gbm_surfaces, 0);
        CHECK_INT(fakekms.num_gbm_devices, 0);
        CHECK(!FakeKMS_IsMaster());
        CHECK_INT(fakekms.screens[0].frame, 0);

        /* And it can be used again. */
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));
        SDL_DestroyWindow(second);
        CHECK(ShowFrame(window, 0));

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.num_gbm_devices, 0);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static void CheckCursorOfSize(int w, int h)
{
    SDL_Surface *surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    SDL_Cursor *cursor;
    int x, y;
    int num_wrong_pixels = 0;

    REQUIRE(surface != NULL);
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            CHECK(SDL_WriteSurfacePixel(surface, x, y, (Uint8)x, (Uint8)y, 0x55, SDL_ALPHA_OPAQUE));
        }
    }
    cursor = SDL_CreateColorCursor(surface, 0, 0);
    REQUIRE(cursor != NULL);
    CHECK(SDL_SetCursor(cursor));

    REQUIRE(fakekms.screens[0].cursor != NULL);
    for (y = 0; y < fakekms.cursor_size; ++y) {
        for (x = 0; x < fakekms.cursor_size; ++x) {
            const Uint32 expected = (x < w && y < h) ? (0xFF000055 | (x << 16) | (y << 8)) : 0;
            if (FakeKMS_GetCursorPixel(0, x, y) != expected) {
                ++num_wrong_pixels;
            }
        }
    }
    CHECK_INT(num_wrong_pixels, 0);

    SDL_DestroyCursor(cursor);
    SDL_DestroySurface(surface);
}

/* The hardware shows the part of a cursor that it has room for. */
static void large_cursor(void)
{
    SDL_Window *window;

    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    Init(SWAP_DOUBLE_BUFFERED);
    window = CreateWindow(SDL_WINDOW_OPENGL);

    CheckCursorOfSize(32, 16);
    CheckCursorOfSize(64, 64);
    CHECK_INT(num_overflows, 0);

    CheckCursorOfSize(64, 66);
    CheckCursorOfSize(96, 64);
    CheckCursorOfSize(96, 66);
    CHECK_INT(num_overflows, 0);

    SDL_DestroyWindow(window);
    Quit();
    CHECK_INT(num_overflows, 0);
    CHECK_INT(fakekms.num_errors, 0);
}

static void windows_on_two_displays(void)
{
    int method;

    fakekms.num_displays = 2;
    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *windows[2];
        SDL_GLContext context;
        int first_frame;

        Init((SwapMethod)method);
        windows[0] = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, 0);
        context = CreateContext(windows[0]);
        CHECK(ShowFrame(windows[0], 0));
        first_frame = fakekms.num_frames;

        windows[1] = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, 1);
        CHECK(SDL_GL_MakeCurrent(windows[1], context));
        CHECK(ShowFrame(windows[1], 1));
        CHECK(ShowFrame(windows[1], 1));
        CHECK_INT(fakekms.screens[0].frame, first_frame);

        /* The text console returns with the last window. */
        SDL_DestroyWindow(windows[1]);
        CHECK_INT(fakekms.screens[0].frame, first_frame);
        CHECK_INT(fakekms.screens[1].frame, 0);

        /* A window on the second display doesn't need one on the first display. */
        SDL_DestroyWindow(windows[0]);
        SDL_GL_DestroyContext(context);
        windows[1] = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, 1);
        context = CreateContext(windows[1]);
        CHECK(ShowFrame(windows[1], 1));
        CHECK_INT(fakekms.screens[0].frame, 0);

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(windows[1]);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

/* The kernel reports a page flip with an event, which can be read after the window is gone. */
static void flip_of_destroyed_window(void)
{
    SDL_Window *window;
    SDL_WindowID destroyed_window;
    SDL_GLContext context;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    Init(SWAP_LEGACY);

    window = CreateWindow(SDL_WINDOW_OPENGL);
    destroyed_window = SDL_GetWindowID(window);
    context = CreateContext(window);
    CHECK(ShowFrame(window, 0));
    CHECK(ShowFrame(window, 0));
    SDL_GL_DestroyContext(context);

    keep_freed_blocks = true;
    SDL_DestroyWindow(window);

    window = CreateWindow(SDL_WINDOW_OPENGL);
    context = CreateContext(window);
    for (i = 0; i < 5; ++i) {
        CHECK(ShowFrame(window, 0));
    }
    CHECK_INT(CountChangedFreedBlocks(), 0);
    keep_freed_blocks = false;

    /* It doesn't belong to the windows that are still there. */
    CHECK(window->internal->waiting_for_flip);
    KMSDRM_FlipHandler(-1, 0, 0, 0, (void *)(uintptr_t)destroyed_window);
    CHECK(window->internal->waiting_for_flip);

    /* The event never comes if the display fails. */
    fakekms.lost_flips = true;
    CHECK(ShowFrame(window, 0));
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    CHECK_INT(fakekms.screens[0].frame, 0);

    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

static void vt_switch_with_plain_window(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *plain, *window;
        SDL_GLContext context;

        /* If nothing is drawn with GBM, the card stays free, for example for a Vulkan driver. */
        Init((SwapMethod)method);
        plain = CreateWindow(0);
        FakeKMS_LeaveVT();
        FakeKMS_EnterVT();
        CHECK_INT(fakekms.num_gbm_surfaces, 0);
        CHECK(!FakeKMS_IsMaster());

        /* An OpenGL window next to it gets its surface back. */
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));
        FakeKMS_LeaveVT();
        CHECK_INT(fakekms.num_gbm_surfaces, 0);
        FakeKMS_EnterVT();
        CHECK_INT(fakekms.num_gbm_surfaces, 1);
        CHECK(FakeKMS_IsMaster());
        CHECK(ShowFrame(window, 0));
        CHECK(ShowFrame(window, 0));

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        SDL_DestroyWindow(plain);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static void CheckCardIsUnused(void)
{
    CHECK_INT(fakekms.num_gbm_surfaces, 0);
    CHECK_INT(fakekms.num_cursor_bos, 0);
    CHECK_INT(fakekms.num_gbm_devices, 0);
    CHECK(!FakeKMS_IsMaster());
    CHECK_INT(fakekms.screens[0].frame, 0);
}

static void CheckFailedWindow(bool *failure)
{
    SDL_Window *window;
    SDL_GLContext context;

    *failure = true;
    SDL_ClearError();
    window = SDL_CreateWindow("", 640, 480, SDL_WINDOW_OPENGL);
    CHECK(window == NULL);
    CHECK(*SDL_GetError() != '\0');
    SDL_DestroyWindow(window);
    CheckCardIsUnused();

    /* SDL_CreateRenderer() does this. The window stays if it fails. */
    window = CreateWindow(0);
    CHECK(!SDL_ReconfigureWindow(window, SDL_WINDOW_OPENGL));
    CheckCardIsUnused();

    *failure = false;
    CHECK(SDL_ReconfigureWindow(window, SDL_WINDOW_OPENGL));
    context = CreateContext(window);
    CHECK(ShowFrame(window, 0));
    FakeKMS_LeaveVT();
    CHECK_INT(fakekms.num_gbm_surfaces, 0);
    FakeKMS_EnterVT();
    CHECK(ShowFrame(window, 0));

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    CheckCardIsUnused();
}

/* An app can try something else if it can't get an OpenGL window. */
static void failed_window_creation(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        Init((SwapMethod)method);
        CheckFailedWindow(&fakekms.no_egl_library);
        CheckFailedWindow(&fakekms.no_egl_display);
        CheckFailedWindow(&fakekms.no_gbm_device);
        CheckFailedWindow(&fakekms.no_gbm_surface);
        if (method != SWAP_LEGACY) {
            CheckFailedWindow(&fakekms.no_plane);
        }
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static void CheckCursorWorks(SDL_Window *window, int display)
{
    SDL_Surface *surface = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
    SDL_Cursor *cursor;

    REQUIRE(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, 0xFF00FF00));
    cursor = SDL_CreateColorCursor(surface, 0, 0);
    REQUIRE(cursor != NULL);
    CHECK(SDL_SetCursor(cursor));
    REQUIRE(fakekms.screens[display].cursor != NULL);
    CHECK_INT(FakeKMS_GetCursorPixel(display, 0, 0), 0xFF00FF00);

    SDL_WarpMouseInWindow(window, 100.0f, 50.0f);
    CHECK_INT(fakekms.screens[display].cursor_x, 100);
    CHECK_INT(fakekms.screens[display].cursor_y, 50);
    SDL_WarpMouseInWindow(window, 10.0f, 20.0f);
    CHECK_INT(fakekms.screens[display].cursor_x, 10);
    CHECK_INT(fakekms.screens[display].cursor_y, 20);

    SDL_DestroyCursor(cursor);
    SDL_DestroySurface(surface);
}

/* The mouse stays in the first window, which keeps its cursor if there are more windows. */
static void cursor_with_two_windows(void)
{
    SDL_Window *window, *second;
    int i;

    fakekms.num_displays = 2;
    Init(SWAP_DOUBLE_BUFFERED);
    window = CreateWindow(SDL_WINDOW_OPENGL);
    CheckCursorWorks(window, 0);

    for (i = 0; i < fakekms.num_displays; ++i) {
        second = CreateWindowOnDisplay(SDL_WINDOW_OPENGL | SDL_WINDOW_NOT_FOCUSABLE, i);
        CheckCursorWorks(window, 0);
        SDL_DestroyWindow(second);
        CheckCursorWorks(window, 0);
    }

    second = CreateWindow(SDL_WINDOW_OPENGL | SDL_WINDOW_NOT_FOCUSABLE);
    SDL_DestroyWindow(window);
    CHECK(fakekms.screens[0].cursor == NULL);
    SDL_DestroyWindow(second);
    CheckCardIsUnused();

    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

/* Some apps have a second OpenGL window just for another context and never show a frame in it. */
static void unshown_window(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window, *second;
        SDL_GLContext context;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].w, 640);

        second = CreateWindow(SDL_WINDOW_OPENGL);
        SDL_DestroyWindow(second);
        CHECK_INT(fakekms.screens[0].frame, fakekms.num_frames);
        CHECK_INT(fakekms.screens[0].w, 640);

        /* The first window has shown just one frame, but the text console returns after it. */
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.screens[0].frame, 0);
        CHECK_INT(fakekms.screens[0].w, FAKEKMS_CONSOLE_W);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

/* SDL remembers the current window, so an app can't fix it with SDL_GL_MakeCurrent() if EGL has another one. */
static void current_window_stays_current(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window, *second;
        SDL_GLContext context, second_context;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));

        second = CreateWindow(SDL_WINDOW_OPENGL);
        CHECK(SDL_GL_GetCurrentWindow() == window);
        CHECK(ShowFrame(window, 0));

        SDL_DestroyWindow(second);
        CHECK(SDL_GL_GetCurrentWindow() == window);
        CHECK(ShowFrame(window, 0));

        /* The current window gets a new surface for another video mode, also if it isn't the newest one. */
        second = CreateWindow(SDL_WINDOW_OPENGL);
        CHECK(SDL_SetWindowSize(window, 1280, 720));
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].w, 1280);
        CHECK(ShowFrame(window, 0));

        /* And if the user comes back from another terminal. */
        FakeKMS_LeaveVT();
        FakeKMS_EnterVT();
        CHECK(ShowFrame(window, 0));

        /* The current window can be destroyed first. */
        second_context = CreateContext(second);
        CHECK(SDL_GL_MakeCurrent(window, context));
        SDL_DestroyWindow(window);
        CHECK(SDL_GL_GetCurrentWindow() == NULL);
        CHECK(SDL_GL_MakeCurrent(second, second_context));
        CHECK(ShowFrame(second, 0));

        SDL_GL_DestroyContext(context);
        SDL_GL_DestroyContext(second_context);
        SDL_DestroyWindow(second);
        CHECK_INT(fakekms.num_egl_surfaces, 0);
        CheckCardIsUnused();
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static int CountOpenFiles(void)
{
    int result = 0;
    int fd;

    for (fd = 0; fd < 256; ++fd) {
        if (fcntl(fd, F_GETFD) >= 0) {
            ++result;
        }
    }
    return result;
}

static void CheckFailedFrames(SDL_Window *window, int *num_failures)
{
    const int visible_frame = fakekms.screens[0].frame;
    int i;

    /* More frames than there are buffers */
    *num_failures = 6;
    for (i = 0; i < 6; ++i) {
        CHECK(!ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].frame, visible_frame);
    }
    CHECK_INT(*num_failures, 0);
    for (i = 0; i < 6; ++i) {
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].w, 640);
    }
}

/* If a frame can't be shown, the previous one stays, and the app can go on with the next one. */
static void failed_frames(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window;
        SDL_GLContext context;
        int num_files;
        int i;

        Init((SwapMethod)method);
        num_files = CountOpenFiles();
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CheckFailedFrames(window, &fakekms.failing_mode_changes);
        CheckFailedFrames(window, &fakekms.failing_commits);
        CheckFailedFrames(window, &fakekms.failing_swaps);
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.screens[0].frame, 0);

        /* Every buffer needs a framebuffer when it is shown for the first time. */
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CheckFailedFrames(window, &fakekms.failing_framebuffers);
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);

        /* The first frame is on the display before the atomic commit. */
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        fakekms.failing_commits = 1;
        CHECK_INT(SDL_GL_SwapWindow(window), method == SWAP_LEGACY);
        fakekms.failing_commits = 0;
        for (i = 0; i < 6; ++i) {
            CHECK(ShowFrame(window, 0));
        }
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);

        CheckCardIsUnused();
        CHECK_INT(CountOpenFiles(), num_files);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

/* An app that doesn't notice that the user is on another terminal goes on slowly, without errors. */
static void frames_on_other_vt(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window;
        SDL_GLContext context;
        Uint64 start;
        int num_frames;
        int i;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));

        FakeKMS_LeaveVT();
        CHECK(SDL_SetWindowSize(window, 1280, 720));
        num_frames = fakekms.num_frames;
        start = SDL_GetTicks();
        for (i = 0; i < 5; ++i) {
            CHECK(SDL_GL_SwapWindow(window));
        }
        CHECK(SDL_GetTicks() - start >= 40);
        CHECK_INT(fakekms.num_frames, num_frames);
        CHECK_INT(fakekms.num_gbm_surfaces, 0);
        CHECK_INT(fakekms.screens[0].frame, 0);

        FakeKMS_EnterVT();
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].w, 1280);

        /* The app can also replace the window in the meantime. */
        FakeKMS_LeaveVT();
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(SDL_GL_SwapWindow(window));
        CHECK_INT(fakekms.screens[0].frame, 0);
        FakeKMS_EnterVT();
        CHECK(ShowFrame(window, 0));

        /* If there is no surface for another reason, it's an error, and the next frame tries again. */
        if (method != SWAP_FENCED) {
            CHECK(SDL_SetWindowSize(window, 1280, 720));
            fakekms.no_gbm_surface = true;
            CHECK(!SDL_GL_SwapWindow(window));
            CHECK(!SDL_GL_SwapWindow(window));
            fakekms.no_gbm_surface = false;
            CHECK(ShowFrame(window, 0));
            CHECK_INT(fakekms.screens[0].w, 1280);
        }

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static void fence_of_failed_swap(void)
{
    SDL_Window *window;
    SDL_GLContext context;
    int num_syncs;
    int i;

    Init(SWAP_FENCED);
    window = CreateWindow(SDL_WINDOW_OPENGL);
    context = CreateContext(window);
    CHECK(ShowFrame(window, 0));
    CHECK(ShowFrame(window, 0));
    num_syncs = fakekms.num_egl_syncs;

    fakekms.failing_swaps = 5;
    for (i = 0; i < 5; ++i) {
        CHECK(!SDL_GL_SwapWindow(window));
        CHECK(strstr(SDL_GetError(), "EGL_BAD_ALLOC") != NULL);
        CHECK_INT(fakekms.num_egl_syncs, num_syncs);
    }
    CHECK(ShowFrame(window, 0));
    CHECK_INT(fakekms.num_egl_syncs, num_syncs);

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    CHECK_INT(fakekms.num_egl_syncs, 0);
    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

static void panel_orientation(void)
{
    /* In the order of enum drm_panel_orientation: normal, bottom up, left side up and right side up */
    static const int rotations[] = { 0, 180, 90, 270 };
    int i;

    for (i = 0; i < SDL_arraysize(rotations); ++i) {
        SDL_PropertiesID props;

        fakekms.panel_orientation = i;
        Init(SWAP_DOUBLE_BUFFERED);
        props = SDL_GetDisplayProperties(SDL_GetPrimaryDisplay());
        CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_DISPLAY_KMSDRM_PANEL_ORIENTATION_NUMBER, -1), rotations[i]);
        Quit();
    }
}

/* The caller has to free most of what libdrm returns. */
static void drm_objects_are_freed(void)
{
    int method;

    fakekms.num_displays = 2;
    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        int num_drm_objects;
        int i;

        Init((SwapMethod)method);
        num_drm_objects = fakekms.num_drm_objects;
        for (i = 0; i < 3; ++i) {
            SDL_Window *window = CreateWindow(SDL_WINDOW_OPENGL);
            SDL_GLContext context = CreateContext(window);
            CHECK(ShowFrame(window, 0));
            CHECK(ShowFrame(window, 0));
            SDL_GL_DestroyContext(context);
            SDL_DestroyWindow(window);
            CHECK_INT(fakekms.num_drm_objects, num_drm_objects);
        }
        Quit();
        CHECK_INT(fakekms.num_drm_objects, 0);
    }
}

/* Atomic commits get the video mode as a blob, which stays in the kernel until it is destroyed. */
static void mode_blobs_are_destroyed(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window;
        SDL_GLContext context;
        int i;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));
        for (i = 0; i < 4; ++i) {
            const int w = (i & 1) ? 640 : 1280;
            const int h = (i & 1) ? 480 : 720;

            CHECK(SDL_SetWindowSize(window, w, h));
            if (i >= 2) {
                fakekms.failing_commits = 10;
                CHECK_INT(SDL_GL_SwapWindow(window), method == SWAP_LEGACY);
                fakekms.failing_commits = 0;
                CHECK_INT(fakekms.num_blobs, 0);
            }
            CHECK(ShowFrame(window, 0));
            CHECK_INT(fakekms.screens[0].w, w);
            CHECK_INT(fakekms.screens[0].h, h);
            CHECK_INT(fakekms.num_blobs, 0);
        }
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

/* The cursor is hidden on all displays, whatever their order is. */
static void hidden_cursor(void)
{
    SDL_DisplayID *displays;
    int display;

    fakekms.num_displays = 3;
    SDL_SetHint(SDL_HINT_VIDEO_DISPLAY_PRIORITY, "HDMI-A-2");
    Init(SWAP_LEGACY);

    /* The IDs grow with each display that SDL finds, so this has to be the first time. */
    displays = SDL_GetDisplays(NULL);
    REQUIRE(displays != NULL);
    CHECK_INT(displays[0], 2);
    CHECK_INT(displays[1], 1);
    CHECK_INT(displays[2], 3);
    SDL_free(displays);

    for (display = 0; display < fakekms.num_displays; ++display) {
        SDL_Window *window = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, display);
        int screen, num_cursors = 0;

        for (screen = 0; screen < fakekms.num_displays; ++screen) {
            num_cursors += (fakekms.screens[screen].cursor != NULL);
        }
        CHECK_INT(num_cursors, 1);

        CHECK(SDL_HideCursor());
        for (screen = 0; screen < fakekms.num_displays; ++screen) {
            CHECK(fakekms.screens[screen].cursor == NULL);
        }
        CHECK(SDL_ShowCursor());
        SDL_DestroyWindow(window);
    }
    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

static bool CreateVulkanSurface(SDL_Window *window)
{
    static int fake_instance;
    const VkInstance instance = (VkInstance)&fake_instance;
    VkSurfaceKHR surface = VK_NULL_HANDLE;

    if (!SDL_Vulkan_CreateSurface(window, instance, NULL, &surface)) {
        printf("SDL_Vulkan_CreateSurface: %s\n", SDL_GetError());
        return false;
    }
    CHECK(surface != VK_NULL_HANDLE);
    SDL_Vulkan_DestroySurface(instance, surface, NULL);
    return true;
}

/* The Vulkan driver can know fewer displays than SDL, for example because they belong to another graphics card. */
static void vulkan_displays(void)
{
    int display;

    SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree);
    fakekms.num_displays = 3;
    Init(SWAP_DOUBLE_BUFFERED);
    for (fakekms.num_vulkan_displays = 0; fakekms.num_vulkan_displays <= 3; ++fakekms.num_vulkan_displays) {
        for (display = 0; display < fakekms.num_displays; ++display) {
            SDL_Window *window = CreateWindowOnDisplay(SDL_WINDOW_VULKAN, display);

            SDL_ClearError();
            if (display < fakekms.num_vulkan_displays) {
                CHECK(CreateVulkanSurface(window));
            } else {
                CHECK(!CreateVulkanSurface(window));
                CHECK(*SDL_GetError() != '\0');
            }
            CHECK_INT(fakekms.num_errors, 0);
            SDL_DestroyWindow(window);
        }
    }
    Quit();
    CHECK_INT(fakekms.num_vulkan_surfaces, 0);
    CHECK_INT(num_overflows, 0);
}

static void vulkan_modes(void)
{
    Init(SWAP_DOUBLE_BUFFERED);
    SDL_Window *window = CreateWindow(SDL_WINDOW_VULKAN);
    REQUIRE(CreateVulkanSurface(window));
    CHECK_INT(fakekms.vulkan_surface_mode, 2);
    CHECK_INT(fakekms.vulkan_surface_w, 640);
    CHECK_INT(fakekms.vulkan_surface_h, 480);
    CHECK_INT(fakekms.custom_mode_attempts, 0);
    SDL_DestroyWindow(window);

    window = CreateWindow(SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN);
    REQUIRE(CreateVulkanSurface(window));
    CHECK_INT(fakekms.vulkan_surface_w, window->w);
    CHECK_INT(fakekms.vulkan_surface_h, window->h);
    CHECK_INT(fakekms.custom_mode_attempts, 0);
    SDL_DestroyWindow(window);

    window = SDL_CreateWindow("", 800, 600, SDL_WINDOW_VULKAN);
    REQUIRE(window != NULL);
    fakekms.allow_custom_mode = true;
    REQUIRE(CreateVulkanSurface(window));
    CHECK_INT(fakekms.custom_mode_attempts, 1);
    CHECK_INT(fakekms.vulkan_surface_mode, 3);
    CHECK_INT(fakekms.vulkan_surface_w, 800);
    CHECK_INT(fakekms.vulkan_surface_h, 600);

    fakekms.allow_custom_mode = false;
    REQUIRE(CreateVulkanSurface(window));
    CHECK_INT(fakekms.vulkan_surface_mode, 0);
    CHECK_INT(fakekms.vulkan_surface_w, FAKEKMS_CONSOLE_W);
    CHECK_INT(fakekms.vulkan_surface_h, FAKEKMS_CONSOLE_H);
    fakekms.max_plane_width = 800;
    CHECK(!CreateVulkanSurface(window));
    SDL_DestroyWindow(window);
    Quit();
}

/* A plane is good if it supports opaque surfaces, no matter what else it supports. */
static void vulkan_planes(void)
{
    const int opaque = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    const int global = VK_DISPLAY_PLANE_ALPHA_GLOBAL_BIT_KHR;
    const int per_pixel = VK_DISPLAY_PLANE_ALPHA_PER_PIXEL_BIT_KHR;
    SDL_Window *window;

    Init(SWAP_DOUBLE_BUFFERED);
    window = CreateWindow(SDL_WINDOW_VULKAN);

    CHECK(CreateVulkanSurface(window));
    CHECK_INT(fakekms.vulkan_surface_plane, 0);

    fakekms.vulkan_planes[0].supported_alpha = opaque | per_pixel;
    CHECK(CreateVulkanSurface(window));
    CHECK_INT(fakekms.vulkan_surface_plane, 0);

    fakekms.vulkan_planes[0].supported_alpha = global | per_pixel;
    CHECK(!CreateVulkanSurface(window));

    fakekms.num_vulkan_planes = 2;
    fakekms.vulkan_planes[1].display = -1;
    fakekms.vulkan_planes[1].supported_alpha = opaque | global | per_pixel;
    CHECK(CreateVulkanSurface(window));
    CHECK_INT(fakekms.vulkan_surface_plane, 1);

    SDL_DestroyWindow(window);
    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

/* Planes that belong to another display are skipped, without a leak. */
static void vulkan_planes_in_use(void)
{
    SDL_Window *window;
    int num_blocks_before;
    int i;

    SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree);
    fakekms.num_displays = 2;
    fakekms.num_vulkan_displays = 2;
    fakekms.num_vulkan_planes = 3;
    for (i = 0; i < 3; ++i) {
        fakekms.vulkan_planes[i].display = (i < 2) ? 1 : 0;
        fakekms.vulkan_planes[i].supported_alpha = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    }
    Init(SWAP_DOUBLE_BUFFERED);
    window = CreateWindow(SDL_WINDOW_VULKAN);

    CHECK(CreateVulkanSurface(window));
    num_blocks_before = num_blocks;
    for (i = 0; i < 4; ++i) {
        fakekms.vulkan_surface_plane = -1;
        CHECK(CreateVulkanSurface(window));
        CHECK_INT(fakekms.vulkan_surface_plane, 2);
    }
    CHECK_INT(num_blocks, num_blocks_before);

    SDL_DestroyWindow(window);
    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

/* Draws a frame that has to fill the display in the video mode of its window */
static void CheckFrameOfSize(SDL_Window *window, int w, int h)
{
    CHECK(ShowFrame(window, 0));
    CHECK_INT(fakekms.screens[0].w, w);
    CHECK_INT(fakekms.screens[0].h, h);
    CHECK_INT(fakekms.screens[0].picture_w, w);
    CHECK_INT(fakekms.screens[0].picture_h, h);
}

/* Each window has its own video mode, no matter which windows were created or shown after it. */
static void windows_of_different_sizes(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window, *second;
        SDL_GLContext context;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CheckFrameOfSize(window, 640, 480);

        second = SDL_CreateWindow("", 1280, 720, SDL_WINDOW_OPENGL);
        REQUIRE(second != NULL);
        CheckFrameOfSize(window, 640, 480);
        CheckFrameOfSize(window, 640, 480);

        CHECK(SDL_GL_MakeCurrent(second, context));
        CheckFrameOfSize(second, 1280, 720);
        CheckFrameOfSize(second, 1280, 720);
        CHECK(SDL_GL_MakeCurrent(window, context));
        CheckFrameOfSize(window, 640, 480);
        CheckFrameOfSize(window, 640, 480);

        /* The size of the second window is new for the first one. */
        CHECK(SDL_SetWindowSize(window, 1280, 720));
        CheckFrameOfSize(window, 1280, 720);
        CHECK(SDL_SetWindowSize(window, 640, 480));
        CheckFrameOfSize(window, 640, 480);

        /* The console has its own mode too, which returns with the end of a visible window. */
        CHECK(SDL_GL_MakeCurrent(second, context));
        CheckFrameOfSize(second, 1280, 720);
        SDL_DestroyWindow(second);
        CHECK_INT(fakekms.screens[0].w, FAKEKMS_CONSOLE_W);
        CHECK(SDL_GL_MakeCurrent(window, context));
        CheckFrameOfSize(window, 640, 480);
        CheckFrameOfSize(window, 640, 480);

        /* That's also right if the window has the mode of the console. */
        CHECK(SDL_SetWindowSize(window, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H));
        CheckFrameOfSize(window, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H);
        second = SDL_CreateWindow("", FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H, SDL_WINDOW_OPENGL);
        REQUIRE(second != NULL);
        CHECK(SDL_GL_MakeCurrent(second, context));
        CheckFrameOfSize(second, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H);
        SDL_DestroyWindow(second);
        CHECK_INT(fakekms.screens[0].frame, 0);
        CHECK(SDL_GL_MakeCurrent(window, context));
        CheckFrameOfSize(window, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H);
        CheckFrameOfSize(window, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H);

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.num_blobs, 0);
        CheckCardIsUnused();
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static SDL_Cursor *CreateCursorWithHotSpot(int hot_x, int hot_y)
{
    SDL_Surface *surface = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
    SDL_Cursor *cursor;

    REQUIRE(surface != NULL);
    cursor = SDL_CreateColorCursor(surface, hot_x, hot_y);
    REQUIRE(cursor != NULL);
    SDL_DestroySurface(surface);
    return cursor;
}

/* The kernel moves the top left corner of the cursor, but the mouse is at its hot spot. */
static void cursor_hot_spot(void)
{
    SDL_Window *window;
    SDL_Cursor *cursor, *crosshair;

    Init(SWAP_DOUBLE_BUFFERED);
    window = CreateWindow(SDL_WINDOW_OPENGL);
    cursor = CreateCursorWithHotSpot(0, 0);
    crosshair = CreateCursorWithHotSpot(7, 5);

    CHECK(SDL_SetCursor(crosshair));
    SDL_WarpMouseInWindow(window, 100.0f, 50.0f);
    CHECK_INT(fakekms.screens[0].cursor_x, 93);
    CHECK_INT(fakekms.screens[0].cursor_y, 45);
    SDL_SendMouseMotion(0, window, SDL_DEFAULT_MOUSE_ID, false, 3.0f, 2.0f);
    CHECK_INT(fakekms.screens[0].cursor_x, -4);
    CHECK_INT(fakekms.screens[0].cursor_y, -3);

    CHECK(SDL_SetCursor(cursor));
    CHECK_INT(fakekms.screens[0].cursor_x, 3);
    CHECK_INT(fakekms.screens[0].cursor_y, 2);
    SDL_WarpMouseInWindow(window, 100.0f, 50.0f);
    CHECK_INT(fakekms.screens[0].cursor_x, 100);
    CHECK_INT(fakekms.screens[0].cursor_y, 50);
    CHECK(SDL_SetCursor(crosshair));
    CHECK_INT(fakekms.screens[0].cursor_x, 93);
    CHECK_INT(fakekms.screens[0].cursor_y, 45);

    SDL_DestroyCursor(crosshair);
    SDL_DestroyCursor(cursor);
    SDL_DestroyWindow(window);
    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

static void cursor_after_vt_switch(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window;
        SDL_Cursor *cursor;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        CheckCursorWorks(window, 0);
        cursor = CreateCursorWithHotSpot(3, 4);
        CHECK(SDL_SetCursor(cursor));

        FakeKMS_LeaveVT();
        CHECK(fakekms.screens[0].cursor == NULL);
        SDL_SendMouseMotion(0, window, SDL_DEFAULT_MOUSE_ID, false, 60.0f, 40.0f);
        FakeKMS_EnterVT();
        CHECK(fakekms.screens[0].cursor != NULL);
        CHECK_INT(fakekms.screens[0].cursor_x, 57);
        CHECK_INT(fakekms.screens[0].cursor_y, 36);

        /* A cursor that the app has hidden stays hidden. */
        CHECK(SDL_HideCursor());
        FakeKMS_LeaveVT();
        FakeKMS_EnterVT();
        CHECK(fakekms.screens[0].cursor == NULL);
        CHECK(SDL_ShowCursor());
        CHECK(fakekms.screens[0].cursor != NULL);

        SDL_DestroyCursor(cursor);
        SDL_DestroyWindow(window);
        CheckCardIsUnused();
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static void CheckWindowProperties(SDL_Window *window, bool has_gbm)
{
    const SDL_VideoData *viddata = SDL_GetVideoDevice()->internal;
    const SDL_PropertiesID props = SDL_GetWindowProperties(window);

    CHECK((viddata->gbm_dev != NULL) == has_gbm);
    CHECK(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_KMSDRM_GBM_DEVICE_POINTER, NULL) == viddata->gbm_dev);
    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_KMSDRM_DRM_FD_NUMBER, -2), viddata->drm_fd);
    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_KMSDRM_DEVICE_INDEX_NUMBER, -2), 0);
}

/* SDL_CreateRenderer() makes an OpenGL window of a plain one. The device is opened only then on old kernels. */
static void reconfigured_window_properties(void)
{
    int old_kernel;

    for (old_kernel = 0; old_kernel <= 1; ++old_kernel) {
        SDL_Window *window;

        fakekms.cannot_drop_master = (old_kernel != 0);
        Init(SWAP_DOUBLE_BUFFERED);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        CheckWindowProperties(window, true);
        SDL_DestroyWindow(window);

        window = CreateWindow(0);
        CheckWindowProperties(window, false);
        CHECK(SDL_ReconfigureWindow(window, SDL_WINDOW_OPENGL));
        CheckWindowProperties(window, true);
        SDL_DestroyWindow(window);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

/* With some graphics chips, each plane works with all displays, but not with several at once. */
static void shared_planes(void)
{
    int method;

    fakekms.num_displays = 2;
    fakekms.shared_planes = true;
    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *windows[2];
        SDL_GLContext context;

        Init((SwapMethod)method);
        windows[0] = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, 0);
        windows[1] = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, 1);
        context = CreateContext(windows[1]);
        CHECK(ShowFrame(windows[1], 1));
        CHECK(ShowFrame(windows[1], 1));
        CHECK_INT(fakekms.screens[0].frame, 0);
        CHECK(SDL_GL_MakeCurrent(windows[0], context));
        CHECK(ShowFrame(windows[0], 0));
        CHECK(ShowFrame(windows[0], 0));

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(windows[1]);
        SDL_DestroyWindow(windows[0]);
        CHECK_INT(fakekms.screens[0].frame, 0);
        CHECK_INT(fakekms.screens[1].frame, 0);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

/* Starts and stops the video subsystem and returns how many blocks of memory are left */
static int FindDisplays(int expected_displays)
{
    int num_displays = 0;

    Init(SWAP_DOUBLE_BUFFERED);
    SDL_free(SDL_GetDisplays(&num_displays));
    CHECK_INT(num_displays, expected_displays);
    Quit();
    CHECK_INT(fakekms.num_drm_objects, 0);
    return num_blocks;
}

/* The driver skips displays that it can't use. */
static void unusable_displays(void)
{
    int num_blocks_before;

    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    SDL_SetError("The buffer for error messages is kept");
    fakekms.num_displays = 2;
    FindDisplays(2);
    num_blocks_before = FindDisplays(2);

    fakekms.no_encoder = true;
    CHECK_INT(FindDisplays(1), num_blocks_before);
    fakekms.no_encoder = false;
    fakekms.no_crtc = true;
    CHECK_INT(FindDisplays(1), num_blocks_before);
    CHECK_INT(fakekms.num_errors, 0);
}

/* A display can disappear while SDL looks at it, for example one that is connected to a docking station. */
static void missing_properties(void)
{
    int num_blocks_before;
    int method;

    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    SDL_SetError("The buffer for error messages is kept");
    fakekms.num_displays = 2;
    FindDisplays(2);
    num_blocks_before = FindDisplays(2);

    fakekms.no_properties = DRM_MODE_OBJECT_CONNECTOR;
    CHECK_INT(FindDisplays(1), num_blocks_before);
    fakekms.no_properties = DRM_MODE_OBJECT_CRTC;
    CHECK_INT(FindDisplays(1), num_blocks_before);

    /* The only plane for pictures. Without the atomic interface it isn't needed. */
    fakekms.num_displays = 1;
    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window;

        fakekms.no_properties = DRM_MODE_OBJECT_PLANE;
        Init((SwapMethod)method);
        window = SDL_CreateWindow("", 640, 480, SDL_WINDOW_OPENGL);
        CHECK((window != NULL) == (method == SWAP_LEGACY));
        SDL_DestroyWindow(window);
        fakekms.no_properties = 0;
        window = CreateWindow(SDL_WINDOW_OPENGL);
        SDL_DestroyWindow(window);
        Quit();
        CHECK_INT(fakekms.num_drm_objects, 0);
    }
    CHECK_INT(fakekms.num_errors, 0);
}

static void CheckFocus(SDL_Window *window)
{
    CHECK(SDL_GetKeyboardFocus() == window);
    CHECK(SDL_GetMouseFocus() == window);
}

/* There is no window manager that could give the focus to another window. */
static void focus_after_destroyed_window(void)
{
    SDL_Window *window, *second, *third;
    SDL_Event event;

    fakekms.num_displays = 2;
    Init(SWAP_DOUBLE_BUFFERED);
    window = CreateWindow(SDL_WINDOW_OPENGL);
    second = CreateWindow(0);
    CheckFocus(second);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_DestroyWindow(second);
    CheckFocus(window);
    CHECK_INT(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_WINDOW_FOCUS_GAINED, SDL_EVENT_WINDOW_FOCUS_GAINED), 1);
    CHECK_INT(event.window.windowID, SDL_GetWindowID(window));
    CheckCursorWorks(window, 0);

    /* The newest one is on top. */
    second = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, 1);
    third = CreateWindow(0);
    CheckFocus(third);
    SDL_DestroyWindow(third);
    CheckFocus(second);
    CheckCursorWorks(second, 1);

    /* The focus doesn't change if another window is destroyed, and some windows don't get it. */
    SDL_DestroyWindow(window);
    CheckFocus(second);
    third = CreateWindow(SDL_WINDOW_NOT_FOCUSABLE);
    CheckFocus(second);
    SDL_DestroyWindow(second);
    CheckFocus(NULL);
    SDL_DestroyWindow(third);
    CheckFocus(NULL);
    CheckCardIsUnused();

    /* SDL_Quit() destroys the windows too. */
    CreateWindow(0);
    CreateWindow(SDL_WINDOW_OPENGL);
    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

/* Displays that are off at the start don't take the CRTC of another display. */
static void displays_that_are_off(void)
{
    const int count = 3;
    int method, i;

    fakekms.num_displays = count;
    for (fakekms.num_displays_off = 1; fakekms.num_displays_off <= count; ++fakekms.num_displays_off) {
        for (method = 0; method < NUM_SWAP_METHODS; ++method) {
            SDL_Window *windows[3];
            int frames[3];
            SDL_GLContext context;

            FakeKMS_ShowConsole(); /* or the displays are still on from the last time */
            Init((SwapMethod)method);
            for (i = 0; i < count; ++i) {
                windows[i] = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, i);
            }
            context = CreateContext(windows[0]);
            for (i = 0; i < 2 * count; ++i) {
                CHECK(SDL_GL_MakeCurrent(windows[i % count], context));
                CHECK(ShowFrame(windows[i % count], i % count));
                frames[i % count] = fakekms.num_frames;
            }
            for (i = 0; i < count; ++i) {
                CHECK_INT(fakekms.screens[i].frame, frames[i]);
            }
            SDL_GL_DestroyContext(context);
            Quit();
            for (i = fakekms.num_displays_off; i < count; ++i) {
                CHECK_INT(fakekms.screens[i].frame, 0);
            }
        }
    }

    /* If there aren't enough CRTCs, the displays can still be used one after the other. */
    fakekms.num_displays = 2;
    fakekms.num_displays_off = 1;
    fakekms.one_crtc = true;
    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        FakeKMS_ShowConsole();
        Init((SwapMethod)method);
        for (i = 0; i < 2; ++i) {
            SDL_Window *window = CreateWindowOnDisplay(SDL_WINDOW_OPENGL, i);
            SDL_GLContext context = CreateContext(window);

            CHECK(ShowFrame(window, i));
            CHECK(ShowFrame(window, i));
            SDL_GL_DestroyContext(context);
            SDL_DestroyWindow(window);
        }
        Quit();
    }
    CHECK_INT(fakekms.num_drm_objects, 0);
    CHECK_INT(fakekms.num_errors, 0);
}

static void vulkan_surface_without_memory(void)
{
    SDL_Window *window;
    int num_failures = 0;

    Init(SWAP_DOUBLE_BUFFERED);
    window = CreateWindow(SDL_WINDOW_VULKAN);
    for (;;) {
        bool result;

        SDL_ClearError();
        FailAllocation(num_failures);
        result = CreateVulkanSurface(window);
        RestoreAllocations();
        if (result) {
            break;
        }
        CHECK(*SDL_GetError() != '\0');
        ++num_failures;
        REQUIRE(num_failures < 100);
    }
    CHECK(num_failures > 0);
    CHECK(CreateVulkanSurface(window));
    SDL_DestroyWindow(window);
    Quit();
    CHECK_INT(fakekms.num_vulkan_surfaces, 0);
    CHECK_INT(fakekms.num_errors, 0);
}

/* A window with a Vulkan surface has to keep the size of the surface. */
static void CheckVulkanWindowSize(SDL_Window *window)
{
    static const int sizes[][2] = { { 1280, 720 }, { 640, 480 } };
    size_t i;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        int w = 0, h = 0;

        SDL_SetWindowSize(window, sizes[i][0], sizes[i][1]);
        CHECK(SDL_GetWindowSize(window, &w, &h));
        CHECK_INT(w, fakekms.vulkan_surface_w);
        CHECK_INT(h, fakekms.vulkan_surface_h);
    }
}

/* What works for a window doesn't depend on the other windows. */
static void vulkan_and_other_windows(void)
{
    SDL_Window *vulkan, *other;
    SDL_GLContext context;

    Init(SWAP_DOUBLE_BUFFERED);
    vulkan = CreateWindow(SDL_WINDOW_VULKAN);
    CHECK(CreateVulkanSurface(vulkan));
    CheckVulkanWindowSize(vulkan);

    other = CreateWindow(SDL_WINDOW_VULKAN);
    CheckVulkanWindowSize(vulkan);
    SDL_DestroyWindow(other);
    CheckVulkanWindowSize(vulkan);
    other = CreateWindow(0);
    CheckVulkanWindowSize(vulkan);
    SDL_DestroyWindow(other);
    CheckVulkanWindowSize(vulkan);

    other = CreateWindow(SDL_WINDOW_OPENGL);
    CheckVulkanWindowSize(vulkan);
    SDL_DestroyWindow(vulkan);
    vulkan = CreateWindow(SDL_WINDOW_VULKAN);
    CheckVulkanWindowSize(vulkan);

    /* The OpenGL window is older than the Vulkan window here. */
    context = CreateContext(other);
    CheckFrameOfSize(other, 640, 480);
    CHECK(SDL_SetWindowSize(other, 1280, 720));
    CheckFrameOfSize(other, 1280, 720);
    CHECK(SDL_SetWindowFullscreen(other, true));
    CheckFrameOfSize(other, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H);
    CheckVulkanWindowSize(vulkan);
    SDL_GL_DestroyContext(context);

    SDL_DestroyWindow(vulkan);
    SDL_DestroyWindow(other);
    CheckCardIsUnused();
    Quit();
    CHECK_INT(fakekms.num_errors, 0);
}

/* Atomic KMSDRM hardware fullscreen plane scaling: aspect-ratio-preserving pillarbox &
 * letterbox scaling for non-native sizes and SDL_HINT_KMSDRM_ATOMIC_SCALING (#117). */
static void atomic_hardware_fullscreen_scaling(void)
{
    static const SwapMethod atomic_methods[] = { SWAP_DOUBLE_BUFFERED, SWAP_FENCED };
    size_t m;

    for (m = 0; m < SDL_arraysize(atomic_methods); ++m) {
        SDL_Window *window;
        SDL_GLContext context;
        int w = 0, h = 0;

        /* 1) Non-native 320x240 automatically scales on the 640x480 connector mode */
        Init(atomic_methods[m]);
        window = SDL_CreateWindow("scale_auto", 320, 240, SDL_WINDOW_OPENGL);
        REQUIRE(window != NULL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));
        SDL_GetWindowSize(window, &w, &h);
        CHECK_INT(w, 320);
        CHECK_INT(h, 240);
        CHECK_INT(fakekms.screens[0].w, 640);
        CHECK_INT(fakekms.screens[0].h, 480);
        CHECK_INT(fakekms.screens[0].src_w, 320);
        CHECK_INT(fakekms.screens[0].src_h, 240);
        CHECK_INT(fakekms.screens[0].picture_x, 0);
        CHECK_INT(fakekms.screens[0].picture_y, 0);
        CHECK_INT(fakekms.screens[0].picture_w, 640);
        CHECK_INT(fakekms.screens[0].picture_h, 480);
        /* Second swap exercises steady-state buffer release */
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].picture_w, 640);
        CHECK_INT(fakekms.screens[0].picture_h, 480);
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.num_blobs, 0);
        CheckCardIsUnused();
        Quit();

        /* 2) SDL_HINT_KMSDRM_ATOMIC_SCALING=1 keeps native 1920x1080 CRTC mode and
         * scales 4:3 pillarbox (640x480 -> 1440x1080 @ x=240), 21:9 letterbox
         * (1680x720 -> 1920x823 @ y=128), and full desktop fullscreen cleanly. */
        SDL_SetHint(SDL_HINT_KMSDRM_ATOMIC_SCALING, "1");
        Init(atomic_methods[m]);
        window = SDL_CreateWindow("scale_hint", 640, 480, SDL_WINDOW_OPENGL);
        REQUIRE(window != NULL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].w, FAKEKMS_CONSOLE_W);
        CHECK_INT(fakekms.screens[0].h, FAKEKMS_CONSOLE_H);
        CHECK_INT(fakekms.screens[0].src_w, 640);
        CHECK_INT(fakekms.screens[0].src_h, 480);
        CHECK_INT(fakekms.screens[0].picture_x, 240);
        CHECK_INT(fakekms.screens[0].picture_y, 0);
        CHECK_INT(fakekms.screens[0].picture_w, 1440);
        CHECK_INT(fakekms.screens[0].picture_h, 1080);

        /* Resize to ultrawide 1680x720 -> letterboxed on 1920x1080 without changing CRTC mode */
        CHECK(SDL_SetWindowSize(window, 1680, 720));
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].w, FAKEKMS_CONSOLE_W);
        CHECK_INT(fakekms.screens[0].h, FAKEKMS_CONSOLE_H);
        CHECK_INT(fakekms.screens[0].src_w, 1680);
        CHECK_INT(fakekms.screens[0].src_h, 720);
        CHECK_INT(fakekms.screens[0].picture_x, 0);
        CHECK_INT(fakekms.screens[0].picture_y, 128);
        CHECK_INT(fakekms.screens[0].picture_w, 1920);
        CHECK_INT(fakekms.screens[0].picture_h, 823);

        /* Fullscreen desktop switches to unscaled native 1920x1080 */
        CHECK(SDL_SetWindowFullscreen(window, true));
        CHECK(ShowFrame(window, 0));
        CHECK_INT(fakekms.screens[0].w, FAKEKMS_CONSOLE_W);
        CHECK_INT(fakekms.screens[0].h, FAKEKMS_CONSOLE_H);
        CHECK_INT(fakekms.screens[0].src_w, FAKEKMS_CONSOLE_W);
        CHECK_INT(fakekms.screens[0].src_h, FAKEKMS_CONSOLE_H);
        CHECK_INT(fakekms.screens[0].picture_x, 0);
        CHECK_INT(fakekms.screens[0].picture_y, 0);
        CHECK_INT(fakekms.screens[0].picture_w, FAKEKMS_CONSOLE_W);
        CHECK_INT(fakekms.screens[0].picture_h, FAKEKMS_CONSOLE_H);

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.num_blobs, 0);
        CheckCardIsUnused();
        Quit();
        SDL_ResetHint(SDL_HINT_KMSDRM_ATOMIC_SCALING);
    }
    CHECK_INT(fakekms.num_errors, 0);
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "second_window", second_window },
        { "large_cursor", large_cursor },
        { "windows_on_two_displays", windows_on_two_displays },
        { "flip_of_destroyed_window", flip_of_destroyed_window },
        { "vt_switch_with_plain_window", vt_switch_with_plain_window },
        { "failed_window_creation", failed_window_creation },
        { "cursor_with_two_windows", cursor_with_two_windows },
        { "unshown_window", unshown_window },
        { "current_window_stays_current", current_window_stays_current },
        { "failed_frames", failed_frames },
        { "frames_on_other_vt", frames_on_other_vt },
        { "fence_of_failed_swap", fence_of_failed_swap },
        { "panel_orientation", panel_orientation },
        { "drm_objects_are_freed", drm_objects_are_freed },
        { "mode_blobs_are_destroyed", mode_blobs_are_destroyed },
        { "hidden_cursor", hidden_cursor },
        { "vulkan_displays", vulkan_displays },
        { "vulkan_modes", vulkan_modes },
        { "vulkan_planes", vulkan_planes },
        { "vulkan_planes_in_use", vulkan_planes_in_use },
        { "windows_of_different_sizes", windows_of_different_sizes },
        { "cursor_hot_spot", cursor_hot_spot },
        { "cursor_after_vt_switch", cursor_after_vt_switch },
        { "reconfigured_window_properties", reconfigured_window_properties },
        { "shared_planes", shared_planes },
        { "unusable_displays", unusable_displays },
        { "focus_after_destroyed_window", focus_after_destroyed_window },
        { "displays_that_are_off", displays_that_are_off },
        { "vulkan_surface_without_memory", vulkan_surface_without_memory },
        { "vulkan_and_other_windows", vulkan_and_other_windows },
        { "missing_properties", missing_properties },
        { "atomic_hardware_fullscreen_scaling", atomic_hardware_fullscreen_scaling },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
