/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of libctru that the tests need */
#ifndef fake_3ds_h_
#define fake_3ds_h_

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>

typedef Uint8 u8;
typedef Sint16 s16;
typedef Uint16 u16;
typedef Uint32 u32;
typedef Uint64 u64;
typedef Sint32 Result;

#define R_SUCCEEDED(result) ((result) >= 0)
#define R_FAILED(result)    ((result) < 0)

/* The system settings and the clock */

#define CFG_LANGUAGE_EN 1

typedef struct
{
    u8 country;
    u8 state;
    u16 reserved;
} CFG_CountryInfo;

#ifdef FAKE_LIBCTRU_CUSTOM_CFGU
extern Result cfguInit(void);
extern void cfguExit(void);
extern Result CFGU_GetSystemLanguage(u8 *language);
extern Result CFGU_GetSystemCountryInfo(CFG_CountryInfo *info);
extern Result CFGU_GetCountryCodeString(u16 code, char *string);
#else
static inline Result cfguInit(void) { return 0; }
static inline void cfguExit(void) {}

static inline Result CFGU_GetSystemLanguage(u8 *language)
{
    *language = CFG_LANGUAGE_EN;
    return 0;
}

static inline Result CFGU_GetSystemCountryInfo(CFG_CountryInfo *info)
{
    info->country = 0;
    info->state = 0;
    info->reserved = 0;
    return -1;
}

static inline Result CFGU_GetCountryCodeString(u16 code, char *string)
{
    (void)code;
    (void)string;
    return -1;
}
#endif

static inline Result CFGU_GetRegionCanadaUSA(u8 *value)
{
    *value = 0;
    return 0;
}

/* In milliseconds since 1900, this is January 1, 2000 */
static inline u64 osGetTime(void) { return SDL_UINT64_C(3155673600000); }

/* The screens. They are mounted sideways, so their width is the height for the user. */

#define GSP_SCREEN_WIDTH         240
#define GSP_SCREEN_HEIGHT_TOP    400
#define GSP_SCREEN_HEIGHT_BOTTOM 320

typedef enum
{
    GFX_TOP,
    GFX_BOTTOM
} gfxScreen_t;

typedef enum
{
    GFX_LEFT,
    GFX_RIGHT
} gfx3dSide_t;

typedef enum
{
    GSP_RGBA8_OES,
    GSP_BGR8_OES,
    GSP_RGB565_OES,
    GSP_RGB5_A1_OES,
    GSP_RGBA4_OES
} GSPGPU_FramebufferFormat;

typedef struct
{
    GSPGPU_FramebufferFormat format;
    u8 pixels[GSP_SCREEN_WIDTH * GSP_SCREEN_HEIGHT_TOP * 4];
    u8 right_pixels[GSP_SCREEN_WIDTH * GSP_SCREEN_HEIGHT_TOP * 4];
} FakeScreen;

extern FakeScreen fake_screens[2];
#ifdef FAKE_LIBCTRU_VIDEO
extern bool fake_is_3d;
extern int fake_flush_count;
extern u32 fake_last_flush_size;
extern int fake_swap_count;
extern gfxScreen_t fake_last_swap_screen;
extern bool fake_last_swap_stereo;
#endif

static inline int fake_bytes_per_pixel(GSPGPU_FramebufferFormat format)
{
    return (format == GSP_RGBA8_OES) ? 4 : (format == GSP_BGR8_OES) ? 3 : 2;
}

#define gfxInit(top, bottom, vram) (fake_screens[GFX_TOP].format = (top), fake_screens[GFX_BOTTOM].format = (bottom))
#define gfxExit()

#ifdef FAKE_LIBCTRU_VIDEO
static inline void gfxSet3D(bool enable) { fake_is_3d = enable; }
static inline bool gfxIs3D(void) { return fake_is_3d; }
#else
static inline void gfxSet3D(bool enable) { (void)enable; }
static inline bool gfxIs3D(void) { return false; }
#endif

#define gfxSetScreenFormat(screen, new_format) (fake_screens[screen].format = (new_format))
#define gfxGetFramebuffer(screen, side, width, height) \
    (*(width) = GSP_SCREEN_WIDTH, *(height) = ((screen) == GFX_TOP) ? GSP_SCREEN_HEIGHT_TOP : GSP_SCREEN_HEIGHT_BOTTOM, \
     ((screen) == GFX_TOP && (side) == GFX_RIGHT) ? fake_screens[GFX_TOP].right_pixels : fake_screens[screen].pixels)

static inline Result GSPGPU_FlushDataCache(const void *address, u32 size)
{
    (void)address;
#ifdef FAKE_LIBCTRU_VIDEO
    ++fake_flush_count;
    fake_last_flush_size = size;
#else
    (void)size;
#endif
    return 0;
}
static inline void gfxScreenSwapBuffers(gfxScreen_t screen, bool has_stereo)
{
#ifdef FAKE_LIBCTRU_VIDEO
    ++fake_swap_count;
    fake_last_swap_screen = screen;
    fake_last_swap_stereo = has_stereo;
#else
    (void)screen;
    (void)has_stereo;
#endif
}

/* The user's input */

typedef struct
{
    s16 x, y, z;
} accelVector;

typedef struct
{
    s16 x, z, y;
} angularRate;

extern accelVector fake_acceleration;
extern angularRate fake_rotation;

static inline Result hidInit(void) { return 0; }
static inline void hidExit(void) {}
static inline Result HIDUSER_EnableAccelerometer(void) { return 0; }
static inline Result HIDUSER_DisableAccelerometer(void) { return 0; }
static inline Result HIDUSER_EnableGyroscope(void) { return 0; }
static inline Result HIDUSER_DisableGyroscope(void) { return 0; }

#define hidAccelRead(vector) (*(vector) = fake_acceleration)
#define hidGyroRead(rate)    (*(rate) = fake_rotation)

/* Locks. There is only one real thread, so waiting for a lock would never end. */

extern int fake_thread; /* the thread that runs now, not 0 */

typedef struct
{
    int thread;
    int counter;
} RecursiveLock;

static inline void RecursiveLock_Init(RecursiveLock *lock)
{
    lock->thread = 0;
    lock->counter = 0;
}

/* Returns zero on success, non-zero on failure */
static inline int RecursiveLock_TryLock(RecursiveLock *lock)
{
    if (lock->counter > 0 && lock->thread != fake_thread) {
        return 1;
    }
    lock->thread = fake_thread;
    ++lock->counter;
    return 0;
}

static inline void RecursiveLock_Lock(RecursiveLock *lock)
{
    if (RecursiveLock_TryLock(lock) != 0) {
        printf("deadlock: thread %d waits for thread %d\n", fake_thread, lock->thread);
        exit(1);
    }
}

static inline void RecursiveLock_Unlock(RecursiveLock *lock)
{
    if (lock->counter == 0 || lock->thread != fake_thread) {
        printf("thread %d unlocks a lock that it doesn't own\n", fake_thread);
        exit(1);
    }
    --lock->counter;
}

#endif /* fake_3ds_h_ */
