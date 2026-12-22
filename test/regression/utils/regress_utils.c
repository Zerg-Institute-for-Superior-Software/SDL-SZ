/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the internal functions in SDL_utils.c */

#include "SDL_internal.h"

#ifdef SDL_PLATFORM_WINDOWS
#include "core/windows/SDL_windows.h"
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <float.h>

/* The host name of the machine is not known here, so use one that the test can choose */
#if defined(HAVE_GETHOSTNAME) && !defined(SDL_PLATFORM_WINDOWS)
static const char *host_name = "box";

static int FakeGetHostname(char *name, size_t size)
{
    SDL_strlcpy(name, host_name, size);
    return 0;
}
#define gethostname FakeGetHostname
#define HAVE_FAKE_HOST_NAME
#endif

/* This fails if there is no memory for the thread-local storage */
static bool fail_set_tls = false;

static bool FakeSetTLS(SDL_TLSID *id, const void *value, SDL_TLSDestructorCallback destructor)
{
    return fail_set_tls ? SDL_OutOfMemory() : SDL_SetTLS(id, value, destructor);
}
#undef SDL_SetTLS
#define SDL_SetTLS FakeSetTLS

#include "SDL_utils.c"

#include "regression.h"

#define GUARD_SIZE 16
#define GUARD_BYTE 'G'

/* Returns the end of a block of at least 1024 bytes. Accessing anything after it crashes. */
static char *GetGuardedEnd(void)
{
    static char *end;

    if (!end) {
#ifdef SDL_PLATFORM_WINDOWS
        SYSTEM_INFO info;
        DWORD old_protection;
        char *pages;

        GetSystemInfo(&info);
        pages = (char *)VirtualAlloc(NULL, 2 * (SIZE_T)info.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        REQUIRE(pages != NULL);
        end = pages + info.dwPageSize;
        REQUIRE(VirtualProtect(end, info.dwPageSize, PAGE_NOACCESS, &old_protection));
#else
        const size_t page_size = (size_t)sysconf(_SC_PAGESIZE);
        char *pages = (char *)mmap(NULL, 2 * page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

        REQUIRE(pages != (char *)MAP_FAILED);
        end = pages + page_size;
        REQUIRE(mprotect(end, page_size, PROT_NONE) == 0);
#endif
    }
    return end;
}

/* Converts a URI in a buffer that has exactly the size of the string.
 * If expected is NULL, the URI must be rejected and the buffer must stay as it is.
 */
static void CheckURI(const char *uri, const char *expected)
{
    const int failures = regression_failures;
    const size_t size = SDL_strlen(uri) + 1;
    char *text = GetGuardedEnd() - size;
    char *dst;
    int i;

    /* The drop handlers convert the string in place */
    SDL_memset(text - GUARD_SIZE, GUARD_BYTE, GUARD_SIZE);
    SDL_memcpy(text, uri, size);
    CHECK_INT(SDL_URIToLocal(text, text), expected ? (int)SDL_strlen(expected) : -1);
    CHECK(SDL_strcmp(text, expected ? expected : uri) == 0);
    for (i = 1; i <= GUARD_SIZE; ++i) {
        CHECK_INT(text[-i], GUARD_BYTE);
    }

    /* Others use a second buffer */
    SDL_memcpy(text, uri, size);
    dst = (char *)SDL_calloc(1, size);
    REQUIRE(dst != NULL);
    CHECK_INT(SDL_URIToLocal(text, dst), expected ? (int)SDL_strlen(expected) : -1);
    CHECK(SDL_strcmp(dst, expected ? expected : "") == 0);
    CHECK(SDL_strcmp(text, uri) == 0);
    SDL_free(dst);

    if (regression_failures != failures) {
        printf("... for the URI \"%s\"\n", uri);
        fflush(stdout);
    }
}

static void CheckLocalFiles(void)
{
    CheckURI("file:///tmp/one%20file.txt", "/tmp/one file.txt");
    CheckURI("file:/tmp/one%20file.txt", "/tmp/one file.txt");
    CheckURI("file://localhost/tmp/one%20file.txt", "/tmp/one file.txt");
    CheckURI("file:///", "/");
    CheckURI("file:/", "/");
    CheckURI("file://localhost/", "/");
}

static void uri_without_file_scheme(void)
{
    CheckLocalFiles();
    CheckURI("https://www.example.org/file", NULL);

    /* RFC 2483 allows comments and all kinds of URIs in a text/uri-list */
    CheckURI("# a comment", NULL);
    CheckURI("mailto:me@example.org", NULL);
    CheckURI("magnet:?xt=urn:btih:0123456789", NULL);
    CheckURI("file:name", NULL);
    CheckURI("relative/path", NULL);
}

static void uri_too_short(void)
{
    CheckLocalFiles();
    CheckURI("file://", NULL);
    CheckURI("file://h", NULL);
    CheckURI("file:", NULL);
    CheckURI("f", NULL);
    CheckURI("", NULL);
}

static void uri_with_host_and_two_slashes(void)
{
    CheckLocalFiles();
    CheckURI("file:////tmp/file.txt", "//tmp/file.txt");
    CheckURI("file://localhost//tmp/file.txt", "//tmp/file.txt");
    CheckURI("file://LOCALHOST//tmp/file.txt", "//tmp/file.txt");
    CheckURI("file://otherhost.invalid//tmp/file.txt", NULL);
#ifdef HAVE_FAKE_HOST_NAME
    CheckURI("file://box/tmp/file.txt", "/tmp/file.txt");
    CheckURI("file://box//tmp/file.txt", "//tmp/file.txt");
    CheckURI("file://BOX//tmp/file.txt", "//tmp/file.txt");
#endif
}

static void uri_with_short_host_name(void)
{
#ifdef HAVE_FAKE_HOST_NAME
    CheckLocalFiles();
    CheckURI("file://b/tmp/file.txt", NULL);

    host_name = "b";
    CheckURI("file://b/tmp/file.txt", "/tmp/file.txt");
    CheckURI("file://B/tmp/file.txt", "/tmp/file.txt");
    CheckURI("file://b/", "/");
    CheckURI("file://b", NULL);
    CheckURI("file://c/tmp/file.txt", NULL);
    CheckURI("file://box/tmp/file.txt", NULL);
#else
    SKIP("the host name is not used on this platform");
#endif
}

/* RFC 3986 section 3.1: "Although schemes are case-insensitive, the canonical form is lowercase" */
static void uri_with_uppercase_scheme(void)
{
    CheckLocalFiles();
    CheckURI("FILE:///tmp/one%20file.txt", "/tmp/one file.txt");
    CheckURI("File:/tmp/file.txt", "/tmp/file.txt");
    CheckURI("FILE://localhost/tmp/file.txt", "/tmp/file.txt");
    CheckURI("FILES:///tmp/file.txt", NULL);
    CheckURI("FILE://otherhost.invalid/tmp/file.txt", NULL);
    CheckURI("FILE:", NULL);
}

/* RFC 8089 appendix E.2: "file:///c:/path/to/file" is the file "c:\path\to\file" */
static void uri_with_drive(void)
{
    CheckLocalFiles();
#ifdef SDL_PLATFORM_WINDOWS
    CheckURI("file:///C:/one%20file.txt", "C:/one file.txt");
    CheckURI("file:///c%3A/file.txt", "c:/file.txt");
    CheckURI("file:/C:/file.txt", "C:/file.txt");
    CheckURI("file://localhost/C:/file.txt", "C:/file.txt");
    CheckURI("file:///C:", "C:");
#else
    CheckURI("file:///C:/one%20file.txt", "/C:/one file.txt");
    CheckURI("file://localhost/C:/file.txt", "/C:/file.txt");
#endif
    CheckURI("file:///C/file.txt", "/C/file.txt");
    CheckURI("file:///1:/file.txt", "/1:/file.txt");
    CheckURI("file:////C:/file.txt", "//C:/file.txt");
}

static void CheckFraction(float x, int expected_numerator, int expected_denominator)
{
    const int failures = regression_failures;
    int numerator = -1, denominator = -1;

    SDL_CalculateFraction(x, &numerator, &denominator);
    CHECK_INT(numerator, expected_numerator);
    CHECK_INT(denominator, expected_denominator);
    if (regression_failures != failures) {
        printf("... for %f\n", x);
        fflush(stdout);
    }
}

static void fraction_of_large_values(void)
{
    volatile float infinity = FLT_MAX;
    infinity *= 2.0f;

    CheckFraction(0.5f, 1, 2);
    CheckFraction(16.0f / 9.0f, 16, 9);
    CheckFraction(59.94f, 2997, 50);
    CheckFraction(60.0f, 60, 1);
    CheckFraction(100000.0f, 100000, 1);
    CheckFraction(8388607.5f, 16777215, 2);
    CheckFraction(8388608.0f, 8388608, 1);
    CheckFraction(8388609.0f, 8388609, 1);
    CheckFraction(16777218.0f, 16777218, 1);
    CheckFraction(1000000000.0f, 1000000000, 1);
    CheckFraction(2147483520.0f, 2147483520, 1); /* the largest float that fits into an int */
    CheckFraction(2147483648.0f, SDL_MAX_SINT32, 1);
    CheckFraction(1e30f, SDL_MAX_SINT32, 1);
    CheckFraction(FLT_MAX, SDL_MAX_SINT32, 1);
    CheckFraction(infinity, SDL_MAX_SINT32, 1);
}

static void fullscreen_with_huge_refresh_rate(void)
{
    SDL_DisplayMode mode;
    SDL_Window *window;

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);

    /* There are no such modes, so both calls must fail */
    SDL_zero(mode);
    mode.displayID = SDL_GetPrimaryDisplay();
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = 640;
    mode.h = 480;
    mode.refresh_rate = 12345.0f;
    CHECK(!SDL_SetWindowFullscreenMode(window, &mode));
    mode.refresh_rate = 1e30f;
    CHECK(!SDL_SetWindowFullscreenMode(window, &mode));

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static int num_allocations;

static void *SDLCALL CountingMalloc(size_t size)
{
    ++num_allocations;
    return malloc(size);
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    ++num_allocations;
    return calloc(nmemb, size);
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    if (!mem) {
        ++num_allocations;
    }
    return realloc(mem, size);
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        --num_allocations;
    }
    free(mem);
}

static void persistent_string_without_storage(void)
{
    const char *string;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));

    fail_set_tls = true;
    for (i = 0; i < 10; ++i) {
        SDL_GetPersistentString("string");
    }
    CHECK_INT(num_allocations, 0);

    fail_set_tls = false;
    string = SDL_GetPersistentString("string");
    CHECK(string && SDL_strcmp(string, "string") == 0);
    CHECK(SDL_GetPersistentString("string") == string);
    CHECK(num_allocations > 0);
    SDL_Quit();
    CHECK_INT(num_allocations, 0);
}

static const RegressionCase cases[] = {
    { "uri_without_file_scheme", uri_without_file_scheme },
    { "uri_too_short", uri_too_short },
    { "uri_with_host_and_two_slashes", uri_with_host_and_two_slashes },
    { "uri_with_short_host_name", uri_with_short_host_name },
    { "uri_with_uppercase_scheme", uri_with_uppercase_scheme },
    { "uri_with_drive", uri_with_drive },
    { "fraction_of_large_values", fraction_of_large_values },
    { "fullscreen_with_huge_refresh_rate", fullscreen_with_huge_refresh_rate },
    { "persistent_string_without_storage", persistent_string_without_storage },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
