/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

/*
 * Security fortress regression suite for #294:
 * - Capability-based jailed SDL_Storage (quotas, capabilities, path bypasses,
 *   NTFS junctions, POSIX symlinks, hardlinks)
 * - Per-subsystem hard memory budgets (Surface, Audio, Clipboard, GPU IO, Storage)
 * - Sandboxed subprocess & guarded asset decoding (BMP, WAV, dimension bombs,
 *   Win32 Job Object / POSIX rlimit isolation, timeout kill)
 */

#include "SDL_internal.h"
#include "video/SDL_surface_c.h"
#include "regression.h"

#if defined(SDL_PLATFORM_WINDOWS)
#include "core/windows/SDL_windows.h"
#else
#include <unistd.h>
#endif

static const char *g_self_exe_path = NULL;

/* ============================================================================
 * Helpers: Synthetic BMP/WAV Builders & Temp Dir Utilities
 * ============================================================================ */

static void PutLE16(Uint8 *p, Uint16 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
}

static void PutLE32(Uint8 *p, Uint32 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
    p[2] = (Uint8)((v >> 16) & 0xFFu);
    p[3] = (Uint8)((v >> 24) & 0xFFu);
}

/* Creates a valid 24-bit bottom-up BMP in memory (caller frees via SDL_free) */
static Uint8 *BuildTestBMP24(Uint32 w, Uint32 h, size_t *out_size)
{
    Uint32 row_stride = ((w * 3u) + 3u) & ~3u;
    Uint32 pixel_bytes = row_stride * h;
    Uint32 file_bytes = 14u + 40u + pixel_bytes;

    Uint8 *buf = (Uint8 *)SDL_calloc(1, file_bytes);
    REQUIRE(buf != NULL);

    /* BITMAPFILEHEADER */
    buf[0] = 'B';
    buf[1] = 'M';
    PutLE32(buf + 2, file_bytes);
    PutLE32(buf + 10, 54u);

    /* BITMAPINFOHEADER */
    PutLE32(buf + 14, 40u);
    PutLE32(buf + 18, w);
    PutLE32(buf + 22, h);
    PutLE16(buf + 26, 1u);
    PutLE16(buf + 28, 24u);
    PutLE32(buf + 30, 0u); /* BI_RGB */
    PutLE32(buf + 34, pixel_bytes);

    /* Deterministic RGB pattern (stored BGR bottom-up) */
    for (Uint32 y = 0; y < h; ++y) {
        Uint8 *row = buf + 54u + (h - 1u - y) * row_stride;
        for (Uint32 x = 0; x < w; ++x) {
            row[x * 3u + 0u] = (Uint8)((x * 13u + y * 7u) & 0xFFu); /* B */
            row[x * 3u + 1u] = (Uint8)((x * 5u + y * 19u) & 0xFFu); /* G */
            row[x * 3u + 2u] = (Uint8)((x * 23u + y * 3u) & 0xFFu); /* R */
        }
    }

    *out_size = file_bytes;
    return buf;
}

/* Creates a tiny malicious BMP header claiming huge width x height (dimension bomb) */
static void BuildBMPDimensionBomb(Uint8 out[54], Uint32 fake_w, Uint32 fake_h)
{
    SDL_memset(out, 0, 54);
    out[0] = 'B';
    out[1] = 'M';
    PutLE32(out + 2, 54u);
    PutLE32(out + 10, 54u);
    PutLE32(out + 14, 40u);
    PutLE32(out + 18, fake_w);
    PutLE32(out + 22, fake_h);
    PutLE16(out + 26, 1u);
    PutLE16(out + 28, 24u);
}

/* Creates a valid 16-bit PCM WAV in memory (caller frees via SDL_free) */
static Uint8 *BuildTestWAV16(Uint32 freq, Uint16 channels, Uint32 sample_frames, size_t *out_size)
{
    Uint32 data_bytes = sample_frames * (Uint32)channels * 2u;
    Uint32 total_bytes = 44u + data_bytes;
    Uint8 *buf = (Uint8 *)SDL_calloc(1, total_bytes);
    REQUIRE(buf != NULL);

    SDL_memcpy(buf + 0, "RIFF", 4);
    PutLE32(buf + 4, total_bytes - 8u);
    SDL_memcpy(buf + 8, "WAVE", 4);
    SDL_memcpy(buf + 12, "fmt ", 4);
    PutLE32(buf + 16, 16u);
    PutLE16(buf + 20, 1u); /* PCM */
    PutLE16(buf + 22, channels);
    PutLE32(buf + 24, freq);
    PutLE32(buf + 28, freq * (Uint32)channels * 2u);
    PutLE16(buf + 32, (Uint16)(channels * 2u));
    PutLE16(buf + 34, 16u);
    SDL_memcpy(buf + 36, "data", 4);
    PutLE32(buf + 40, data_bytes);

    for (Uint32 i = 0; i < sample_frames * (Uint32)channels; ++i) {
        Sint16 s = (Sint16)((i * 137u) ^ 0x2A55u);
        PutLE16(buf + 44u + i * 2u, (Uint16)s);
    }

    *out_size = total_bytes;
    return buf;
}

static bool WriteRawFile(const char *path, const void *data, size_t len)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    if (!io) {
        return false;
    }
    bool ok = (len == 0) || (SDL_WriteIO(io, data, len) == len);
    if (!SDL_CloseIO(io)) {
        ok = false;
    }
    return ok;
}

static bool ReadRawFile(const char *path, void *dst, size_t len)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) {
        return false;
    }
    bool ok = (SDL_ReadIO(io, dst, len) == len);
    SDL_CloseIO(io);
    return ok;
}

typedef struct EnumCollect
{
    int count;
    bool saw_evil;
    bool saw_good;
} EnumCollect;

static SDL_EnumerationResult SDLCALL CollectEnumCb(void *userdata, const char *dirname, const char *fname)
{
    EnumCollect *c = (EnumCollect *)userdata;
    (void)dirname;
    c->count++;
    if (SDL_strcmp(fname, "escape_link") == 0 || SDL_strcmp(fname, "secret_link.txt") == 0) {
        c->saw_evil = true;
    }
    if (SDL_strcmp(fname, "safe.txt") == 0) {
        c->saw_good = true;
    }
    return SDL_ENUM_CONTINUE;
}

/* ============================================================================
 * Case 1: Jailed Storage Capabilities, Overwrite/Create Policies & Quotas
 * ============================================================================ */

static void jailed_storage_capabilities_and_quotas(void)
{
    char *root = SDL_CreateTempDirectory();
    REQUIRE(root != NULL);

    /* Non-jailed storage must be cleanly rejected by SDL_GetJailedStorageStats */
    {
        SDL_Storage *plain = SDL_OpenFileStorage(root);
        REQUIRE(plain != NULL);
        SDL_JailedStorageStats st;
        CHECK(!SDL_GetJailedStorageStats(plain, &st));
        SDL_CloseStorage(plain);
    }

    /* Seed one file outside via normal OS write */
    char seed_path[512];
    SDL_snprintf(seed_path, sizeof(seed_path), "%s/seed.txt", root);
    const char *seed_data = "HELLO_SEED";
    REQUIRE(WriteRawFile(seed_path, seed_data, 10));

    /* 1. Default NULL config = Read-Only (READ | ENUMERATE) */
    {
        SDL_Storage *ro = SDL_OpenJailedStorage(root, NULL);
        REQUIRE(ro != NULL);
        CHECK(SDL_StorageReady(ro));

        char read_buf[16];
        SDL_zeroa(read_buf);
        CHECK(SDL_ReadStorageFile(ro, "seed.txt", read_buf, 10));
        CHECK(SDL_memcmp(read_buf, seed_data, 10) == 0);

        /* Mutating operations must all be denied */
        CHECK(!SDL_WriteStorageFile(ro, "new.txt", "abc", 3));
        CHECK(!SDL_WriteStorageFile(ro, "seed.txt", "overwrite", 9));
        CHECK(!SDL_CreateStorageDirectory(ro, "sub"));
        CHECK(!SDL_RemoveStoragePath(ro, "seed.txt"));
        CHECK(!SDL_RenameStoragePath(ro, "seed.txt", "moved.txt"));
        CHECK(!SDL_CopyStorageFile(ro, "seed.txt", "copied.txt"));

        SDL_JailedStorageStats st;
        CHECK(SDL_GetJailedStorageStats(ro, &st));
        CHECK_INT(st.bytes_used, 10);
        CHECK_INT(st.file_count, 1);
        CHECK(st.denied_operations >= 6u);

        SDL_CloseStorage(ro);
    }

    /* 2. Write-once dropbox: CAP_CREATE without CAP_WRITE */
    {
        SDL_JailedStorageConfig cfg;
        SDL_zero(cfg);
        cfg.capabilities = SDL_STORAGE_CAP_READ | SDL_STORAGE_CAP_CREATE;
        SDL_Storage *dropbox = SDL_OpenJailedStorage(root, &cfg);
        REQUIRE(dropbox != NULL);

        CHECK(SDL_WriteStorageFile(dropbox, "drop1.bin", "1234", 4));
        CHECK(!SDL_WriteStorageFile(dropbox, "drop1.bin", "5678", 4)); /* Overwrite blocked! */
        CHECK(!SDL_WriteStorageFile(dropbox, "seed.txt", "xxxx", 4));  /* Overwrite blocked! */
        SDL_CloseStorage(dropbox);
    }

    /* 3. Update-only jail: CAP_WRITE without CAP_CREATE */
    {
        SDL_JailedStorageConfig cfg;
        SDL_zero(cfg);
        cfg.capabilities = SDL_STORAGE_CAP_READ | SDL_STORAGE_CAP_WRITE;
        SDL_Storage *upd = SDL_OpenJailedStorage(root, &cfg);
        REQUIRE(upd != NULL);

        CHECK(!SDL_WriteStorageFile(upd, "brand_new.bin", "abc", 3)); /* Create blocked! */
        CHECK(SDL_WriteStorageFile(upd, "drop1.bin", "ABCD", 4));     /* Update allowed! */
        SDL_CloseStorage(upd);
    }

    /* 4. Full capabilities with tight max_file_size, max_total_bytes, and max_files */
    {
        SDL_JailedStorageConfig cfg;
        SDL_zero(cfg);
        cfg.capabilities = SDL_STORAGE_CAP_ALL;
        cfg.max_file_size = 32;
        cfg.max_total_bytes = 64; /* seed(10) + drop1(4) = 14 already used! */
        cfg.max_files = 3;        /* 2 already exist -> room for 1 more file! */

        SDL_Storage *q = SDL_OpenJailedStorage(root, &cfg);
        REQUIRE(q != NULL);

        CHECK_INT(SDL_GetStorageSpaceRemaining(q), 50);

        Uint8 payload40[40];
        SDL_memset(payload40, 0x42, sizeof(payload40));
        CHECK(!SDL_WriteStorageFile(q, "too_big.bin", payload40, 40)); /* > max_file_size */

        CHECK(SDL_CreateStorageDirectory(q, "nested"));
        CHECK(SDL_WriteStorageFile(q, "nested/f3.bin", payload40, 30)); /* total = 44, files = 3 */
        CHECK_INT(SDL_GetStorageSpaceRemaining(q), 20);

        /* 4th file must fail max_files */
        CHECK(!SDL_WriteStorageFile(q, "f4.bin", "a", 1));

        /* Overwriting f3 with 21 extra bytes would total 65 > 64 -> must fail quota! */
        CHECK(!SDL_WriteStorageFile(q, "nested/f3.bin", payload40, 51));
        /* Overwriting f3 to shrink from 30 -> 10 must reclaim 20 bytes of quota! */
        CHECK(SDL_WriteStorageFile(q, "nested/f3.bin", payload40, 10));
        CHECK_INT(SDL_GetStorageSpaceRemaining(q), 40);

        /* Rename & remove must reclaim file_count and bytes_used */
        CHECK(SDL_RenameStoragePath(q, "nested/f3.bin", "nested/f3_renamed.bin"));
        CHECK(SDL_RemoveStoragePath(q, "nested/f3_renamed.bin"));
        CHECK_INT(SDL_GetStorageSpaceRemaining(q), 50);

        /* Now creating a new file succeeds again */
        CHECK(SDL_WriteStorageFile(q, "f4.bin", "OKAY", 4));

        SDL_JailedStorageStats st;
        CHECK(SDL_GetJailedStorageStats(q, &st));
        CHECK_INT(st.bytes_used, 18);
        CHECK_INT(st.file_count, 3);

        /* Clean up created entries */
        CHECK(SDL_RemoveStoragePath(q, "f4.bin"));
        CHECK(SDL_RemoveStoragePath(q, "nested"));
        CHECK(SDL_RemoveStoragePath(q, "drop1.bin"));
        CHECK(SDL_RemoveStoragePath(q, "seed.txt"));
        SDL_CloseStorage(q);
    }

    SDL_RemovePath(root);
    SDL_free(root);
}

/* ============================================================================
 * Case 2: Path Traversal, ADS, Reserved Device Names & Depth Bypasses
 * ============================================================================ */

static void jailed_storage_traversal_and_name_bypasses(void)
{
    char *root = SDL_CreateTempDirectory();
    REQUIRE(root != NULL);

    SDL_JailedStorageConfig cfg;
    SDL_zero(cfg);
    cfg.capabilities = SDL_STORAGE_CAP_ALL;
    cfg.max_path_depth = 3;

    SDL_Storage *jail = SDL_OpenJailedStorage(root, &cfg);
    REQUIRE(jail != NULL);

    static const char *const bad_paths[] = {
        "../outside.txt",
        "sub/../../outside.txt",
        "./sneaky.txt",
        "back\\slash.txt",
        "C:drive.txt",
        "file.txt:ads_stream",
        "CON",
        "NUL",
        "nul.txt",
        "COM1",
        "LPT9.dat",
        "trailing_dot.",
        "trailing_space ",
        "wild*card.txt",
        "a/b/c/too_deep.txt" /* depth 4 > max_path_depth 3 */
    };

    for (size_t i = 0; i < SDL_arraysize(bad_paths); ++i) {
        CHECK(!SDL_WriteStorageFile(jail, bad_paths[i], "X", 1));
        SDL_PathInfo pi;
        CHECK(!SDL_GetStoragePathInfo(jail, bad_paths[i], &pi));
    }

    SDL_JailedStorageStats st;
    CHECK(SDL_GetJailedStorageStats(jail, &st));
    /* Note: SDL_Storage frontend catches .. / . / \ early; jailed layer blocks ADS, reserved names, trailing dots, depth */
    CHECK(st.escape_attempts_blocked >= 10u);

    /* Valid depth-3 path must work cleanly */
    CHECK(SDL_CreateStorageDirectory(jail, "d1"));
    CHECK(SDL_CreateStorageDirectory(jail, "d1/d2"));
    CHECK(SDL_WriteStorageFile(jail, "d1/d2/ok.bin", "GOOD", 4));

    CHECK(SDL_RemoveStoragePath(jail, "d1/d2/ok.bin"));
    CHECK(SDL_RemoveStoragePath(jail, "d1/d2"));
    CHECK(SDL_RemoveStoragePath(jail, "d1"));
    SDL_CloseStorage(jail);
    SDL_RemovePath(root);
    SDL_free(root);
}

/* ============================================================================
 * Case 3: Real NTFS Junction (Windows) & Symlink (POSIX) Escape Blocking
 * ============================================================================ */

static void jailed_storage_junction_and_symlink_escapes(void)
{
    char *outer = SDL_CreateTempDirectory();
    char *root = SDL_CreateTempDirectory();
    REQUIRE(outer && root);

    char secret_path[512];
    char safe_path[512];
    char link_path[512];
    SDL_snprintf(secret_path, sizeof(secret_path), "%s/secret.txt", outer);
    SDL_snprintf(safe_path, sizeof(safe_path), "%s/safe.txt", root);
    SDL_snprintf(link_path, sizeof(link_path), "%s/escape_link", root);

    const char *secret_orig = "TOP_SECRET_OUTSIDE_JAIL";
    REQUIRE(WriteRawFile(secret_path, secret_orig, SDL_strlen(secret_orig)));
    REQUIRE(WriteRawFile(safe_path, "SAFE", 4));

    bool link_created = false;
#if defined(SDL_PLATFORM_WINDOWS)
    {
        /* mklink /J creates an NTFS Directory Junction WITHOUT needing Admin privileges! */
        char win_link[512];
        char win_outer[512];
        SDL_strlcpy(win_link, link_path, sizeof(win_link));
        SDL_strlcpy(win_outer, outer, sizeof(win_outer));
        for (char *p = win_link; *p; ++p) {
            if (*p == '/') {
                *p = '\\';
            }
        }
        for (char *p = win_outer; *p; ++p) {
            if (*p == '/') {
                *p = '\\';
            }
        }
        const char *args[] = { "cmd.exe", "/c", "mklink", "/J", win_link, win_outer, NULL };
        SDL_Process *p = SDL_CreateProcess(args, false);
        if (p) {
            int rc = 1;
            SDL_WaitProcess(p, true, &rc);
            SDL_DestroyProcess(p);
            link_created = (rc == 0);
        }
    }
#else
    link_created = (symlink(outer, link_path) == 0);
#endif
    REQUIRE(link_created);

    /* Opening a jail whose root_path ITSELF is a junction/symlink must be rejected! */
    CHECK(SDL_OpenJailedStorage(link_path, NULL) == NULL);

    SDL_JailedStorageConfig cfg;
    SDL_zero(cfg);
    cfg.capabilities = SDL_STORAGE_CAP_ALL;
    SDL_Storage *jail = SDL_OpenJailedStorage(root, &cfg);
    REQUIRE(jail != NULL);

    /* Reading through junction/symlink MUST fail */
    char buf[64];
    CHECK(!SDL_ReadStorageFile(jail, "escape_link/secret.txt", buf, SDL_strlen(secret_orig)));

    /* Writing through junction/symlink MUST fail and leave external secret untouched! */
    CHECK(!SDL_WriteStorageFile(jail, "escape_link/secret.txt", "PWNED", 5));
    CHECK(!SDL_WriteStorageFile(jail, "escape_link/injected.txt", "PWNED", 5));

    /* Stat & remove on junction/symlink MUST fail */
    SDL_PathInfo pi;
    CHECK(!SDL_GetStoragePathInfo(jail, "escape_link", &pi));
    CHECK(!SDL_GetStoragePathInfo(jail, "escape_link/secret.txt", &pi));
    CHECK(!SDL_RemoveStoragePath(jail, "escape_link/secret.txt"));
    CHECK(!SDL_RemoveStoragePath(jail, "escape_link"));

    /* Enumerate MUST hide the junction/symlink while showing safe.txt */
    EnumCollect ec;
    SDL_zero(ec);
    CHECK(SDL_EnumerateStorageDirectory(jail, "", CollectEnumCb, &ec));
    CHECK(ec.saw_good);
    CHECK(!ec.saw_evil);

    SDL_JailedStorageStats st;
    CHECK(SDL_GetJailedStorageStats(jail, &st));
    CHECK(st.escape_attempts_blocked >= 6u);

    /* Confirm external secret file is 100% intact! */
    char verify[64];
    SDL_zeroa(verify);
    CHECK(ReadRawFile(secret_path, verify, SDL_strlen(secret_orig)));
    CHECK(SDL_strcmp(verify, secret_orig) == 0);

    SDL_CloseStorage(jail);

    /* Clean up junction/symlink & temp dirs */
    SDL_RemovePath(link_path);
    SDL_RemovePath(safe_path);
    SDL_RemovePath(root);
    SDL_RemovePath(secret_path);
    SDL_RemovePath(outer);
    SDL_free(root);
    SDL_free(outer);
}

/* ============================================================================
 * Case 4: Hardlink Escape Blocking (SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS)
 * ============================================================================ */

static void jailed_storage_hardlink_blocking(void)
{
    char *outer = SDL_CreateTempDirectory();
    char *root = SDL_CreateTempDirectory();
    REQUIRE(outer && root);

    char secret_path[512];
    char hardlink_path[512];
    SDL_snprintf(secret_path, sizeof(secret_path), "%s/outside_secret.txt", outer);
    SDL_snprintf(hardlink_path, sizeof(hardlink_path), "%s/hardlink.txt", root);

    const char *orig = "HARDLINK_SECRET_DATA";
    REQUIRE(WriteRawFile(secret_path, orig, SDL_strlen(orig)));

    bool hl_ok = false;
#if defined(SDL_PLATFORM_WINDOWS)
    {
        WCHAR *wnew = WIN_UTF8ToStringW(hardlink_path);
        WCHAR *wold = WIN_UTF8ToStringW(secret_path);
        if (wnew && wold) {
            hl_ok = (CreateHardLinkW(wnew, wold, NULL) != 0);
        }
        SDL_free(wnew);
        SDL_free(wold);
    }
#else
    hl_ok = (link(secret_path, hardlink_path) == 0);
#endif
    REQUIRE(hl_ok);

    SDL_JailedStorageConfig cfg;
    SDL_zero(cfg);
    cfg.capabilities = SDL_STORAGE_CAP_ALL;
    cfg.flags = SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS;

    SDL_Storage *jail = SDL_OpenJailedStorage(root, &cfg);
    REQUIRE(jail != NULL);

    char buf[32];
    SDL_PathInfo pi;
    CHECK(!SDL_ReadStorageFile(jail, "hardlink.txt", buf, SDL_strlen(orig)));
    CHECK(!SDL_WriteStorageFile(jail, "hardlink.txt", "CLOBBER", 7));
    CHECK(!SDL_GetStoragePathInfo(jail, "hardlink.txt", &pi));

    SDL_JailedStorageStats st;
    CHECK(SDL_GetJailedStorageStats(jail, &st));
    CHECK(st.escape_attempts_blocked >= 3u);

    /* Verify outside file was NOT truncated or modified */
    char verify[32];
    SDL_zeroa(verify);
    CHECK(ReadRawFile(secret_path, verify, SDL_strlen(orig)));
    CHECK(SDL_strcmp(verify, orig) == 0);

    SDL_CloseStorage(jail);
    SDL_RemovePath(hardlink_path);
    SDL_RemovePath(root);
    SDL_RemovePath(secret_path);
    SDL_RemovePath(outer);
    SDL_free(root);
    SDL_free(outer);
}

/* ============================================================================
 * Case 5: Per-Subsystem Memory Budgets (SDL_Surface & OOM Accounting)
 * ============================================================================ */

static void memory_budgets_surface_and_oom(void)
{
    CHECK(!SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_COUNT, 1024));
    CHECK(!SDL_SetSubsystemMemoryBudget((SDL_MemorySubsystem)-1, 1024));
    CHECK_INT(SDL_GetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_COUNT), 0);

    Uint64 baseline = SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_SURFACE);
    const Uint64 cap = baseline + 32768u; /* Room for exactly two 64x64 RGBA32 surfaces (16384 B each) */
    CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_SURFACE, cap));
    CHECK_INT(SDL_GetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_SURFACE), cap);

    SDL_Surface *s1 = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(s1 != NULL);
    CHECK_INT(SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_SURFACE), baseline + 16384u);

    SDL_Surface *s2 = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(s2 != NULL);
    CHECK_INT(SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_SURFACE), baseline + 32768u);

    /* Third surface MUST fail cleanly with OOM instead of allocating */
    SDL_SubsystemMemoryStats before_rej;
    CHECK(SDL_GetSubsystemMemoryStats(SDL_MEM_SUBSYSTEM_SURFACE, &before_rej));
    SDL_Surface *s3 = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    CHECK(s3 == NULL);

    SDL_SubsystemMemoryStats after_rej;
    CHECK(SDL_GetSubsystemMemoryStats(SDL_MEM_SUBSYSTEM_SURFACE, &after_rej));
    CHECK_INT(after_rej.rejected_count, before_rej.rejected_count + 1u);
    CHECK_INT(after_rej.rejected_bytes, before_rej.rejected_bytes + 16384u);
    CHECK(after_rej.peak_bytes >= baseline + 32768u);

    /* Destroying s1 must release 16384 bytes so a new 64x64 surface succeeds */
    SDL_DestroySurface(s1);
    CHECK_INT(SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_SURFACE), baseline + 16384u);

    SDL_Surface *s4 = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    CHECK(s4 != NULL);
    SDL_DestroySurface(s4);
    SDL_DestroySurface(s2);
    CHECK_INT(SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_SURFACE), baseline);

    /* Custom bucket overflow & underflow clamp test */
    CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_CUSTOM, 1024));
    CHECK(SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_CUSTOM, 512));
    CHECK(!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_CUSTOM, SDL_MAX_UINT64));
    CHECK(!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_CUSTOM, 513));
    SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_CUSTOM, 99999); /* Must clamp to 0 */
    CHECK_INT(SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_CUSTOM), 0);

    /* Reset budgets to unlimited */
    CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_SURFACE, 0));
    CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_CUSTOM, 0));
}

/* ============================================================================
 * Case 6: Per-Subsystem Memory Budgets (Audio WAV & Clipboard)
 * ============================================================================ */

static void memory_budgets_audio_and_clipboard(void)
{
    size_t small_wav_sz = 0, big_wav_sz = 0;
    Uint8 *small_wav = BuildTestWAV16(44100, 1, 32, &small_wav_sz);  /* 64 bytes PCM */
    Uint8 *big_wav = BuildTestWAV16(44100, 2, 1024, &big_wav_sz);    /* 4096 bytes PCM */

    CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_AUDIO, 256));

    SDL_AudioSpec spec;
    Uint8 *pcm = NULL;
    Uint32 pcm_len = 0;

    /* Small WAV fits budget */
    CHECK(SDL_LoadWAV_IO(SDL_IOFromConstMem(small_wav, small_wav_sz), true, &spec, &pcm, &pcm_len));
    CHECK_INT(pcm_len, 64);
    SDL_free(pcm);
    pcm = NULL;

    /* Big WAV rejected cleanly by audio budget */
    CHECK(!SDL_LoadWAV_IO(SDL_IOFromConstMem(big_wav, big_wav_sz), true, &spec, &pcm, &pcm_len));
    CHECK(pcm == NULL);

    /* Reset budget -> big WAV loads cleanly */
    CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_AUDIO, 0));
    CHECK(SDL_LoadWAV_IO(SDL_IOFromConstMem(big_wav, big_wav_sz), true, &spec, &pcm, &pcm_len));
    CHECK_INT(pcm_len, 4096);
    SDL_free(pcm);

    SDL_free(small_wav);
    SDL_free(big_wav);

    /* Clipboard budget check under dummy video driver */
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (SDL_Init(SDL_INIT_VIDEO)) {
        CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_CLIPBOARD, 32));
        CHECK(SDL_SetClipboardText("hello"));
        char *ok_txt = SDL_GetClipboardText();
        CHECK(ok_txt != NULL && SDL_strcmp(ok_txt, "hello") == 0);
        SDL_free(ok_txt);

        char big_txt[256];
        SDL_memset(big_txt, 'A', sizeof(big_txt) - 1u);
        big_txt[sizeof(big_txt) - 1u] = '\0';
        CHECK(SDL_SetClipboardText(big_txt));
        size_t got_sz = 0;
        void *blocked = SDL_GetClipboardData("text/plain;charset=utf-8", &got_sz);
        CHECK(blocked == NULL);
        CHECK_INT(got_sz, 0);

        CHECK(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_CLIPBOARD, 0));
        SDL_Quit();
    }
}

/* ============================================================================
 * Case 7: Sandboxed In-Process Guarded BMP & WAV Decoding + Bomb Rejection
 * ============================================================================ */

static void sandbox_decode_in_process_bmp_and_wav(void)
{
    size_t bmp_sz = 0;
    Uint8 *bmp = BuildTestBMP24(16, 12, &bmp_sz);

    SDL_SandboxDecodeConfig cfg;
    SDL_zero(cfg);
    cfg.flags = SDL_SANDBOX_DECODE_IN_PROCESS;
    cfg.max_width = 64;
    cfg.max_height = 64;
    cfg.max_output_bytes = 65536;

    SDL_Surface *s = SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(bmp, bmp_sz), true, &cfg);
    REQUIRE(s != NULL);
    CHECK_INT(s->w, 16);
    CHECK_INT(s->h, 12);
    SDL_DestroySurface(s);

    /* Dimension bomb (10000 x 10000 in 54 bytes!) MUST be rejected before allocation */
    Uint8 bomb[54];
    BuildBMPDimensionBomb(bomb, 10000, 10000);
    CHECK(SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(bomb, sizeof(bomb)), true, &cfg) == NULL);

    /* Input size cap rejection */
    cfg.max_input_bytes = 32;
    CHECK(SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(bmp, bmp_sz), true, &cfg) == NULL);
    SDL_free(bmp);

    /* WAV channel limit & output limit rejection */
    size_t wav_sz = 0;
    Uint8 *wav4 = BuildTestWAV16(48000, 4, 128, &wav_sz);

    SDL_zero(cfg);
    cfg.flags = SDL_SANDBOX_DECODE_IN_PROCESS;
    cfg.max_audio_channels = 2;
    SDL_AudioSpec spec;
    Uint8 *pcm = NULL;
    Uint32 pcm_len = 0;
    CHECK(!SDL_LoadWAVSandboxed_IO(SDL_IOFromConstMem(wav4, wav_sz), true, &spec, &pcm, &pcm_len, &cfg));

    cfg.max_audio_channels = 4;
    cfg.max_output_bytes = 128; /* 128*4*2 = 1024 > 128 -> must fail! */
    CHECK(!SDL_LoadWAVSandboxed_IO(SDL_IOFromConstMem(wav4, wav_sz), true, &spec, &pcm, &pcm_len, &cfg));

    cfg.max_output_bytes = 8192;
    CHECK(SDL_LoadWAVSandboxed_IO(SDL_IOFromConstMem(wav4, wav_sz), true, &spec, &pcm, &pcm_len, &cfg));
    CHECK_INT(spec.channels, 4);
    CHECK_INT(spec.freq, 48000);
    CHECK_INT(pcm_len, 1024);
    SDL_free(pcm);
    SDL_free(wav4);
}

/* ============================================================================
 * Case 8: Real OS-Isolated Subprocess BMP & WAV Decoding (Job Object / rlimit)
 * ============================================================================ */

static void sandbox_decode_subprocess_bmp_and_wav(void)
{
    REQUIRE(g_self_exe_path != NULL);

    size_t bmp_sz = 0;
    Uint8 *bmp = BuildTestBMP24(24, 18, &bmp_sz);

    /* Reference direct decode for pixel-exact comparison */
    SDL_Surface *ref_s = SDL_LoadBMP_IO(SDL_IOFromConstMem(bmp, bmp_sz), true);
    REQUIRE(ref_s != NULL);

    SDL_SandboxDecodeConfig cfg;
    SDL_zero(cfg);
    cfg.flags = SDL_SANDBOX_DECODE_REQUIRE_SUBPROCESS;
    cfg.helper_path = g_self_exe_path;
    cfg.max_worker_memory_bytes = 128ULL * 1024ULL * 1024ULL;
    cfg.timeout_ms = 5000;

    SDL_Surface *iso_s = SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(bmp, bmp_sz), true, &cfg);
    REQUIRE(iso_s != NULL);
    CHECK_INT(iso_s->w, ref_s->w);
    CHECK_INT(iso_s->h, ref_s->h);
    CHECK_INT(iso_s->format, ref_s->format);

    for (int y = 0; y < ref_s->h; ++y) {
        size_t row_bytes = (size_t)ref_s->w * (size_t)SDL_BYTESPERPIXEL(ref_s->format);
        CHECK(SDL_memcmp((const Uint8 *)iso_s->pixels + (size_t)y * (size_t)iso_s->pitch,
                         (const Uint8 *)ref_s->pixels + (size_t)y * (size_t)ref_s->pitch,
                         row_bytes) == 0);
    }
    SDL_DestroySurface(iso_s);
    SDL_DestroySurface(ref_s);

    /* Dimension bomb sent to subprocess must fail cleanly */
    Uint8 bomb[54];
    BuildBMPDimensionBomb(bomb, 20000, 20000);
    CHECK(SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(bomb, sizeof(bomb)), true, &cfg) == NULL);

    /* Truncated/corrupt BMP sent to subprocess must fail cleanly */
    const Uint8 corrupt_bmp[30] = { 'B', 'M', 30, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 8, 0, 0, 0, 8, 0, 0, 0, 1, 0, 24, 0 };
    CHECK(SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(corrupt_bmp, sizeof(corrupt_bmp)), true, &cfg) == NULL);
    SDL_free(bmp);

    /* Real subprocess WAV decode & byte-for-byte PCM verification */
    size_t wav_sz = 0;
    Uint8 *wav = BuildTestWAV16(44100, 2, 256, &wav_sz);

    SDL_AudioSpec ref_spec, iso_spec;
    Uint8 *ref_pcm = NULL, *iso_pcm = NULL;
    Uint32 ref_len = 0, iso_len = 0;
    REQUIRE(SDL_LoadWAV_IO(SDL_IOFromConstMem(wav, wav_sz), true, &ref_spec, &ref_pcm, &ref_len));
    CHECK(SDL_LoadWAVSandboxed_IO(SDL_IOFromConstMem(wav, wav_sz), true, &iso_spec, &iso_pcm, &iso_len, &cfg));
    CHECK_INT(iso_spec.format, ref_spec.format);
    CHECK_INT(iso_spec.channels, ref_spec.channels);
    CHECK_INT(iso_spec.freq, ref_spec.freq);
    CHECK_INT(iso_len, ref_len);
    if (iso_pcm && ref_pcm && iso_len == ref_len) {
        CHECK(SDL_memcmp(iso_pcm, ref_pcm, ref_len) == 0);
    }
    SDL_free(ref_pcm);
    SDL_free(iso_pcm);
    SDL_free(wav);
}

/* ============================================================================
 * Case 9: Transparent Routing via SDL_HINT_SZ_SANDBOX_DECODERS=1
 * ============================================================================ */

static void sandbox_decode_hint_transparent_routing(void)
{
    REQUIRE(g_self_exe_path != NULL);

    size_t bmp_sz = 0, wav_sz = 0;
    Uint8 *bmp = BuildTestBMP24(8, 8, &bmp_sz);
    Uint8 *wav = BuildTestWAV16(22050, 1, 64, &wav_sz);

    SDL_SetHint(SDL_HINT_SZ_SANDBOX_HELPER_PATH, g_self_exe_path);
    SDL_SetHint(SDL_HINT_SZ_SANDBOX_DECODERS, "1");

    /* Standard SDL_LoadBMP_IO & SDL_LoadWAV_IO transparently run inside child worker! */
    SDL_Surface *s = SDL_LoadBMP_IO(SDL_IOFromConstMem(bmp, bmp_sz), true);
    REQUIRE(s != NULL);
    CHECK_INT(s->w, 8);
    CHECK_INT(s->h, 8);
    SDL_DestroySurface(s);

    SDL_AudioSpec spec;
    Uint8 *pcm = NULL;
    Uint32 pcm_len = 0;
    CHECK(SDL_LoadWAV_IO(SDL_IOFromConstMem(wav, wav_sz), true, &spec, &pcm, &pcm_len));
    CHECK_INT(pcm_len, 128);
    SDL_free(pcm);

    /* Dimension bomb rejected through transparent hint path too */
    Uint8 bomb[54];
    BuildBMPDimensionBomb(bomb, 16384, 16384);
    CHECK(SDL_LoadBMP_IO(SDL_IOFromConstMem(bomb, sizeof(bomb)), true) == NULL);

    SDL_SetHint(SDL_HINT_SZ_SANDBOX_DECODERS, "0");
    SDL_SetHint(SDL_HINT_SZ_SANDBOX_HELPER_PATH, "");
    SDL_free(bmp);
    SDL_free(wav);
}

/* ============================================================================
 * Case 10: Subprocess Hang Watchdog & Forceful Kill Verification
 * ============================================================================ */

static void sandbox_decode_subprocess_timeout_kill(void)
{
    REQUIRE(g_self_exe_path != NULL);

    size_t bmp_sz = 0;
    Uint8 *bmp = BuildTestBMP24(8, 8, &bmp_sz);

    /* Instruct child worker to hang before responding */
    SDL_setenv_unsafe("SDL_SZ_TEST_WORKER_HANG", "1", 1);

    SDL_SandboxDecodeConfig cfg;
    SDL_zero(cfg);
    cfg.flags = SDL_SANDBOX_DECODE_REQUIRE_SUBPROCESS;
    cfg.helper_path = g_self_exe_path;
    cfg.timeout_ms = 120;

    Uint64 t0 = SDL_GetTicksNS();
    SDL_Surface *s = SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(bmp, bmp_sz), true, &cfg);
    Uint64 elapsed_ms = (SDL_GetTicksNS() - t0) / 1000000ULL;

    SDL_unsetenv_unsafe("SDL_SZ_TEST_WORKER_HANG");
    SDL_free(bmp);

    CHECK(s == NULL);
    CHECK(elapsed_ms >= 100u && elapsed_ms < 4000u);
}

static void hardened_prevalidation_copy_budget_and_rename_depth(void)
{
    /* 1. 24-bit BMP whose pixel count (64*64=4096) <= max_output_bytes (6000),
     *    but true decoded byte size (64*64*3=12288) > max_output_bytes must be rejected! */
    {
        size_t bmp_sz = 0;
        Uint8 *bmp = BuildTestBMP24(64u, 64u, &bmp_sz);
        SDL_SandboxDecodeConfig cfg;
        SDL_zero(cfg);
        cfg.flags = SDL_SANDBOX_DECODE_IN_PROCESS;
        cfg.max_width = 256u;
        cfg.max_height = 256u;
        cfg.max_output_bytes = 6000u; /* > 4096 pixels, < 12288 decoded bytes */
        SDL_Surface *s = SDL_LoadBMPSandboxed_IO(SDL_IOFromConstMem(bmp, bmp_sz), true, &cfg);
        CHECK(s == NULL);
        SDL_free(bmp);
    }

    /* 2. Jailed storage CopyFile must not double-count SDL_MEM_SUBSYSTEM_STORAGE budget,
     *    and directory rename must enforce max_path_depth on moved subtrees. */
    {
        char *tmp = SDL_CreateTempDirectory();
        REQUIRE(tmp != NULL);

        SDL_JailedStorageConfig jcfg;
        SDL_zero(jcfg);
        jcfg.capabilities = SDL_STORAGE_CAP_ALL;
        jcfg.max_path_depth = 3u;
        jcfg.max_total_bytes = 1024u * 1024u;
        jcfg.max_files = 64u;

        SDL_Storage *st = SDL_OpenJailedStorage(tmp, &jcfg);
        REQUIRE(st != NULL);

        /* Exact storage budget = 256 bytes: CopyFile of a 256-byte file must succeed! */
        Uint8 payload[256];
        SDL_memset(payload, 0x5Au, sizeof(payload));
        REQUIRE(SDL_WriteStorageFile(st, "src.bin", payload, sizeof(payload)));

        REQUIRE(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_STORAGE, sizeof(payload)));
        CHECK(SDL_CopyStorageFile(st, "src.bin", "dst.bin"));
        REQUIRE(SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_STORAGE, 0));

        Uint8 verify[256];
        SDL_zeroa(verify);
        REQUIRE(SDL_ReadStorageFile(st, "dst.bin", verify, sizeof(verify)));
        CHECK(SDL_memcmp(payload, verify, sizeof(payload)) == 0);

        /* Subtree depth enforcement on directory rename:
         * max_path_depth = 3. Create "a/b/leaf.txt" (depth 3) and "x/y" (depth 2).
         * Renaming "a" -> "x/y/a" would put leaf.txt at depth 5 (> 3) -> MUST FAIL! */
        REQUIRE(SDL_CreateStorageDirectory(st, "a"));
        REQUIRE(SDL_CreateStorageDirectory(st, "a/b"));
        REQUIRE(SDL_WriteStorageFile(st, "a/b/leaf.txt", "hi", 2));
        REQUIRE(SDL_CreateStorageDirectory(st, "x"));
        REQUIRE(SDL_CreateStorageDirectory(st, "x/y"));
        CHECK(!SDL_RenameStoragePath(st, "a", "x/y/a"));

        /* Renaming "a" -> "a2" preserves depth 3 <= 3 -> MUST SUCCEED! */
        CHECK(SDL_RenameStoragePath(st, "a", "a2"));

        REQUIRE(SDL_CloseStorage(st));
        SDL_RemovePath(tmp);
        SDL_free(tmp);
    }
}

static void storage_path_hardening_ads_reserved_and_ctrl(void)
{
    char *tmp = SDL_CreateTempDirectory();
    REQUIRE(tmp != NULL);

    SDL_Storage *st = SDL_OpenFileStorage(tmp);
    REQUIRE(st != NULL);

    static const char *const forbidden[] = {
        "file.txt:ads",
        "sub/file:stream",
        "bad\x01name.txt",
        "bad\x7fname.txt",
        "trailing_dot.",
        "trailing_space ",
        "CON .txt",
        "CONIN$",
        "CONOUT$",
        "COM0",
        "LPT0",
        "sub/PRN .dat"
    };

    for (size_t i = 0; i < SDL_arraysize(forbidden); ++i) {
        CHECK(!SDL_WriteStorageFile(st, forbidden[i], "X", 1));
        SDL_PathInfo info;
        CHECK(!SDL_GetStoragePathInfo(st, forbidden[i], &info));
    }

    /* Normal paths still work cleanly */
    CHECK(SDL_WriteStorageFile(st, "normal_ok.bin", "ABCD", 4));
    Uint64 sz = 0;
    CHECK(SDL_GetStorageFileSize(st, "normal_ok.bin", &sz));
    CHECK_INT(sz, 4);
    CHECK(SDL_RemoveStoragePath(st, "normal_ok.bin"));

    CHECK(SDL_CloseStorage(st));
    SDL_RemovePath(tmp);
    SDL_free(tmp);
}

/* ============================================================================
 * Main Entry Point (Also Acts as Its Own Isolated Sandbox Worker!)
 * ============================================================================ */

int main(int argc, char *argv[])
{
    /* Simulated hang hook for timeout_kill verification */
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && SDL_strcmp(argv[i], "--sdl-sz-sandbox-worker") == 0) {
            const char *hang = SDL_getenv_unsafe("SDL_SZ_TEST_WORKER_HANG");
            if (hang && hang[0] == '1') {
                SDL_Delay(10000);
                return 0;
            }
            break;
        }
    }

    int sandbox_rc = 0;
    if (SDL_RunSandboxDecoderWorker(argc, argv, &sandbox_rc)) {
        return sandbox_rc;
    }

    g_self_exe_path = (argc > 0) ? argv[0] : NULL;

    static const RegressionCase cases[] = {
        { "jailed_storage_capabilities_and_quotas", jailed_storage_capabilities_and_quotas },
        { "jailed_storage_traversal_and_name_bypasses", jailed_storage_traversal_and_name_bypasses },
        { "jailed_storage_junction_and_symlink_escapes", jailed_storage_junction_and_symlink_escapes },
        { "jailed_storage_hardlink_blocking", jailed_storage_hardlink_blocking },
        { "memory_budgets_surface_and_oom", memory_budgets_surface_and_oom },
        { "memory_budgets_audio_and_clipboard", memory_budgets_audio_and_clipboard },
        { "sandbox_decode_in_process_bmp_and_wav", sandbox_decode_in_process_bmp_and_wav },
        { "sandbox_decode_subprocess_bmp_and_wav", sandbox_decode_subprocess_bmp_and_wav },
        { "sandbox_decode_hint_transparent_routing", sandbox_decode_hint_transparent_routing },
        { "sandbox_decode_subprocess_timeout_kill", sandbox_decode_subprocess_timeout_kill },
        { "hardened_prevalidation_copy_budget_and_rename_depth", hardened_prevalidation_copy_budget_and_rename_depth },
        { "storage_path_hardening_ads_reserved_and_ctrl", storage_path_hardening_ads_reserved_and_ctrl },
        { NULL, NULL }
    };

    return RunRegressionCases(argc, argv, cases);
}
