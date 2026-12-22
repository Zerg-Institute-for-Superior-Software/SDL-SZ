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

static const RegressionCase cases[] = {
    { "uri_without_file_scheme", uri_without_file_scheme },
    { "uri_too_short", uri_too_short },
    { "uri_with_host_and_two_slashes", uri_with_host_and_two_slashes },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
