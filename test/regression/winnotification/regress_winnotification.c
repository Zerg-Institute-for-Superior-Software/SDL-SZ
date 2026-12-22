/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* This only calls the functions that prepare a toast. InitToastSystem() and SDL_SYS_ShowNotification() are never
 * called, so the test doesn't change the registry and doesn't show a notification.
 */
#include "SDL_internal.h"

#include "../../../src/notification/windows/SDL_windowsnotification.c"

#include "regression.h"

#include <setjmp.h>

/* An allocator that notices writes past the end of a block and pointers that it didn't return */
#define BLOCK_MAGIC 0x5d1b10c5u
#define GUARD_BYTE  0xa5

typedef union BlockHeader
{
    struct
    {
        size_t size;
        size_t magic;
    } info;
    Uint8 padding[16];
} BlockHeader;

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int foreign_pointers;
static int overruns;
static int allocation_limit = -1; /* the allocation after this many jumps to allocation_limit_reached */
static jmp_buf allocation_limit_reached;

static void *SDLCALL checked_malloc(size_t size)
{
    BlockHeader *block;

    if (allocation_limit == 0) {
        longjmp(allocation_limit_reached, 1);
    } else if (allocation_limit > 0) {
        --allocation_limit;
    }

    block = (BlockHeader *)original_malloc(sizeof(*block) + size + sizeof(*block));
    if (!block) {
        return NULL;
    }
    block->info.size = size;
    block->info.magic = BLOCK_MAGIC;
    memset((Uint8 *)(block + 1) + size, GUARD_BYTE, sizeof(*block));
    return block + 1;
}

static void *SDLCALL checked_calloc(size_t nmemb, size_t size)
{
    void *mem = checked_malloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static bool check_block(void *mem)
{
    const BlockHeader *block = (const BlockHeader *)mem - 1;
    size_t i;

    if (block->info.magic != BLOCK_MAGIC) {
        ++foreign_pointers;
        return false;
    }
    for (i = 0; i < sizeof(*block); ++i) {
        if (((const Uint8 *)mem)[block->info.size + i] != GUARD_BYTE) {
            ++overruns;
            break;
        }
    }
    return true;
}

static void SDLCALL checked_free(void *mem)
{
    if (mem && check_block(mem)) {
        BlockHeader *block = (BlockHeader *)mem - 1;
        block->info.magic = 0;
        original_free(block);
    }
}

static void *SDLCALL checked_realloc(void *mem, size_t size)
{
    void *new_mem;

    if (mem && !check_block(mem)) {
        return NULL;
    }
    new_mem = checked_malloc(size);
    if (new_mem && mem) {
        const size_t old_size = ((const BlockHeader *)mem - 1)->info.size;
        memcpy(new_mem, mem, SDL_min(old_size, size));
        checked_free(mem);
    }
    return new_mem;
}

/* The XML of a notification, or NULL on failure. The message and the button are optional. */
static WCHAR *build_xml(const char *title, const char *message, const char *label, const char *action_id)
{
    SDL_NotificationAction action;
    SDL_PropertiesID props = SDL_CreateProperties();
    Uint32 len = 0;
    WCHAR *xml;

    SDL_zero(action);
    action.button.type = SDL_NOTIFICATION_ACTION_TYPE_BUTTON;
    action.button.action_id = action_id;
    action.button.action_label = label;

    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_TITLE_STRING, title);
    if (message) {
        SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_MESSAGE_STRING, message);
    }
    if (label) {
        SDL_SetPointerProperty(props, SDL_PROP_NOTIFICATION_ACTIONS_POINTER, &action);
        SDL_SetNumberProperty(props, SDL_PROP_NOTIFICATION_ACTION_COUNT_NUMBER, 1);
    }
    xml = BuildNotificationXml(props, L"C:\\icon.png", &len);
    SDL_DestroyProperties(props);

    if (xml) {
        CHECK_INT(len, SDL_wcslen(xml));
    }
    return xml;
}

static void check_long_action(size_t label_len)
{
    char label[2048];
    WCHAR expected[4096];
    WCHAR *xml;

    REQUIRE(label_len < sizeof(label));
    memset(label, 'L', label_len);
    label[label_len] = '\0';

    SDL_swprintf(expected, SDL_arraysize(expected), L"<action content=\"%hs\" activationType=\"foreground\" arguments=\"%hs\"/></actions></toast>", label, "ok");
    xml = build_xml("Title", "Message", label, "ok");
    CHECK(xml != NULL);
    if (xml) {
        CHECK(SDL_wcsstr(xml, expected) != NULL);
    }
    SDL_free(xml);

    SDL_swprintf(expected, SDL_arraysize(expected), L"<action content=\"%hs\" activationType=\"foreground\" arguments=\"%hs\"/></actions></toast>", "OK", label);
    xml = build_xml("Title", "Message", "OK", label);
    CHECK(xml != NULL);
    if (xml) {
        CHECK(SDL_wcsstr(xml, expected) != NULL);
    }
    SDL_free(xml);
}

static void long_action(void)
{
    size_t len;

    check_long_action(2);

    /* All lengths that give an element of around 512 characters */
    for (len = 430; len <= 460; ++len) {
        check_long_action(len);
    }
    check_long_action(2000);

    CHECK_INT(foreign_pointers, 0);
    CHECK_INT(overruns, 0);
}

static void check_long_image_path(size_t path_len)
{
    SDL_IOStream *dst = SDL_IOFromDynamicMem();
    WCHAR path[2048];
    WCHAR expected[4096];
    const WCHAR *xml;

    REQUIRE(dst != NULL);
    REQUIRE(path_len < SDL_arraysize(path));
    for (size_t i = 0; i < path_len; ++i) {
        path[i] = L'p';
    }
    path[path_len] = L'\0';

    CHECK(AppendXmlImage(dst, path));
    CHECK_INT(SDL_WriteIO(dst, L"", sizeof(WCHAR)), sizeof(WCHAR));
    SDL_swprintf(expected, SDL_arraysize(expected), L"<image id=\"1\" placement=\"appLogoOverride\" src=\"file:///%ls\"></image>", path);
    xml = (const WCHAR *)SDL_GetPointerProperty(SDL_GetIOProperties(dst), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
    CHECK(xml && SDL_wcscmp(xml, expected) == 0);
    SDL_CloseIO(dst);
}

static void long_image_path(void)
{
    size_t len;

    check_long_image_path(20);
    for (len = 430; len <= 460; ++len) {
        check_long_image_path(len);
    }
    check_long_image_path(2000);

    CHECK_INT(foreign_pointers, 0);
    CHECK_INT(overruns, 0);
}

/* The element for a sound that is an existing file */
static void check_sound_file(const WCHAR *path)
{
    static WCHAR expected[2048];
    static bool finished;
    SDL_IOStream *dst = SDL_IOFromDynamicMem();
    char *sound = WIN_StringToUTF8W(path);
    const WCHAR *xml;

    REQUIRE(dst != NULL);
    REQUIRE(sound != NULL);

    finished = false;
    allocation_limit = 2000; /* plenty, the first log message reads the whole environment */
    if (setjmp(allocation_limit_reached) == 0) {
        CHECK(AppendXmlAudio(dst, sound));
        finished = true;
    }
    allocation_limit = -1;
    CHECK(finished);

    if (finished) {
        CHECK_INT(SDL_WriteIO(dst, L"", sizeof(WCHAR)), sizeof(WCHAR));
        SDL_swprintf(expected, SDL_arraysize(expected), L"<audio src=\"file:///%ls\" loop=\"false\" silent=\"false\"/>", path);
        xml = (const WCHAR *)SDL_GetPointerProperty(SDL_GetIOProperties(dst), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
        CHECK(xml && SDL_wcscmp(xml, expected) == 0);
    }
    SDL_free(sound);
    SDL_CloseIO(dst);
}

static bool create_file(const WCHAR *path)
{
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(file);
    return true;
}

static void long_sound_path(void)
{
    static WCHAR path[1024];
    size_t len, base_len, i;
    int checked = 0;

    /* The prefix allows paths that are longer than MAX_PATH */
    SDL_wcslcpy(path, L"\\\\?\\", SDL_arraysize(path));
    len = SDL_wcslen(path);
    base_len = len + GetCurrentDirectoryW((DWORD)(400 - len), path + len);
    REQUIRE(base_len > len && base_len < 400);

    SDL_wcslcpy(path + base_len, L"\\regress_sound.wav", 100);
    REQUIRE(create_file(path));
    check_sound_file(path);
    CHECK(DeleteFileW(path));

    /* Make nested directories until the path has 440 characters */
    len = base_len;
    while (len < 440) {
        const size_t component = SDL_clamp(440 - len, 2, 100);
        path[len] = L'\\';
        for (i = 1; i < component; ++i) {
            path[len + i] = L'd';
        }
        len += component;
        path[len] = L'\0';
        if (!CreateDirectoryW(path, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
            break;
        }
    }

    /* All lengths that give an element of around 512 characters, and a much longer one */
    for (i = 1; len >= 440 && i <= 200; i += (i < 30) ? 1 : 170) {
        path[len] = L'\\';
        for (size_t j = 1; j <= i; ++j) {
            path[len + j] = L'f';
        }
        path[len + i + 1] = L'\0';
        if (create_file(path)) {
            check_sound_file(path);
            CHECK(DeleteFileW(path));
            ++checked;
        }
    }
    CHECK_INT(checked, 31);

    path[len] = L'\0';
    while (len > base_len) {
        CHECK(RemoveDirectoryW(path) || len < 440);
        while (path[--len] != L'\\') {
        }
        path[len] = L'\0';
    }

    CHECK_INT(foreign_pointers, 0);
    CHECK_INT(overruns, 0);
}

static int count_text_elements(const WCHAR *xml)
{
    int count = 0;

    while ((xml = SDL_wcsstr(xml, L"<text>")) != NULL) {
        ++count;
        ++xml;
    }
    return count;
}

static void no_message(void)
{
    WCHAR *xml = build_xml("Only a title", "A message", NULL, NULL);
    CHECK(xml != NULL);
    if (xml) {
        CHECK(SDL_wcsstr(xml, L"Only a title") != NULL);
        CHECK(SDL_wcsstr(xml, L"A message") != NULL);
        CHECK_INT(count_text_elements(xml), 2);
    }
    SDL_free(xml);

    xml = build_xml("Only a title", NULL, NULL, NULL);
    CHECK(xml != NULL);
    if (xml) {
        CHECK(SDL_wcsstr(xml, L"Only a title") != NULL);
        CHECK_INT(count_text_elements(xml), 1);
    }
    SDL_free(xml);
}

static const RegressionCase cases[] = {
    { "long_action", long_action },
    { "long_image_path", long_image_path },
    { "long_sound_path", long_sound_path },
    { "no_message", no_message },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(checked_malloc, checked_calloc, checked_realloc, checked_free);

    return RunRegressionCases(argc, argv, cases);
}
