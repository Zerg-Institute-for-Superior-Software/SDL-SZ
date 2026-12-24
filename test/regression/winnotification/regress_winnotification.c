/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* This only calls the functions that prepare a toast, and SDL_SYS_ShowNotification() with objects that stand in for
 * the ones of Windows. InitToastSystem() can't change the registry, and always fails there. So the test never shows a
 * notification.
 */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"

static int registry_calls;

static LSTATUS WINAPI FakeRegSetKeyValueW(HKEY key, LPCWSTR subkey, LPCWSTR name, DWORD type, LPCVOID data, DWORD size)
{
    (void)key;
    (void)subkey;
    (void)name;
    (void)type;
    (void)data;
    (void)size;
    ++registry_calls;
    return ERROR_ACCESS_DENIED;
}

static LSTATUS WINAPI FakeRegDeleteKeyValueW(HKEY key, LPCWSTR subkey, LPCWSTR name)
{
    (void)key;
    (void)subkey;
    (void)name;
    return ERROR_FILE_NOT_FOUND;
}

#undef RegSetKeyValueW
#define RegSetKeyValueW FakeRegSetKeyValueW
#undef RegDeleteKeyValueW
#define RegDeleteKeyValueW FakeRegDeleteKeyValueW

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
static int allocations_until_failure = -1; /* the allocation after this many returns NULL */

static void *SDLCALL checked_malloc(size_t size)
{
    BlockHeader *block;

    if (allocation_limit == 0) {
        longjmp(allocation_limit_reached, 1);
    } else if (allocation_limit > 0) {
        --allocation_limit;
    }
    if (allocations_until_failure >= 0 && allocations_until_failure-- == 0) {
        return NULL;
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

DEFINE_GUID(IID_IXmlNodeSelector,
            0x63dbba8b, 0xd0db, 0x4fe1, 0xb7, 0x45, 0xf9, 0x43, 0x3a, 0xfd, 0xc2, 0x5b);

DEFINE_GUID(IID_IXmlNodeSerializer,
            0x5cc5b382, 0xe6dd, 0x4991, 0xab, 0xef, 0x06, 0xd8, 0xd2, 0xe7, 0xbd, 0x0c);

typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlDocumentIO XmlDocumentIO;
typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlNode XmlNode;
typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlNodeList XmlNodeList;
typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlNodeSelector XmlNodeSelector;
typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlNodeSerializer XmlNodeSerializer;

static void init_windows_runtime(void)
{
    WIN_RoActivateInstance = (RoActivateInstance_t)WIN_LoadComBaseFunction("RoActivateInstance");
    WIN_WindowsCreateString = (WindowsCreateString_t)WIN_LoadComBaseFunction("WindowsCreateString");
    WIN_WindowsDeleteString = (WindowsDeleteString_t)WIN_LoadComBaseFunction("WindowsDeleteString");
    WIN_WindowsGetStringRawBuffer = (WindowsGetStringRawBuffer_t)WIN_LoadComBaseFunction("WindowsGetStringRawBuffer");
    if (!WIN_RoActivateInstance || !WIN_WindowsCreateString || !WIN_WindowsDeleteString || !WIN_WindowsGetStringRawBuffer || FAILED(WIN_RoInitialize())) {
        SKIP("the Windows Runtime is not available");
    }
}

static HSTRING create_hstring(const WCHAR *str)
{
    HSTRING hs = NULL;
    REQUIRE(SUCCEEDED(WIN_WindowsCreateString(str, (UINT32)SDL_wcslen(str), &hs)));
    return hs;
}

/* Parses XML with the class that SDL_SYS_ShowNotification() uses. Returns NULL if it isn't well-formed. */
static XmlNodeSelector *parse_xml(const WCHAR *xml)
{
    HSTRING hs_class = create_hstring(RuntimeClass_Windows_Data_Xml_Dom_XmlDocument);
    HSTRING hs_xml = create_hstring(xml);
    IInspectable *document = NULL;
    XmlDocumentIO *io = NULL;
    XmlNodeSelector *selector = NULL;

    if (FAILED(WIN_RoActivateInstance(hs_class, &document))) {
        SKIP("Windows.Data.Xml.Dom.XmlDocument is not available");
    }
    REQUIRE(SUCCEEDED(document->lpVtbl->QueryInterface(document, &IID_IXmlDocumentIO, (void **)&io)));
    if (SUCCEEDED(io->lpVtbl->LoadXml(io, hs_xml))) {
        REQUIRE(SUCCEEDED(document->lpVtbl->QueryInterface(document, &IID_IXmlNodeSelector, (void **)&selector)));
    }
    io->lpVtbl->Release(io);
    document->lpVtbl->Release(document);
    WIN_WindowsDeleteString(hs_xml);
    WIN_WindowsDeleteString(hs_class);
    return selector;
}

static int count_nodes(XmlNodeSelector *document, const WCHAR *xpath)
{
    HSTRING hs_xpath = create_hstring(xpath);
    XmlNodeList *list = NULL;
    UINT32 length = 0;

    REQUIRE(SUCCEEDED(document->lpVtbl->SelectNodes(document, hs_xpath, &list)));
    REQUIRE(SUCCEEDED(list->lpVtbl->get_Length(list, &length)));
    list->lpVtbl->Release(list);
    WIN_WindowsDeleteString(hs_xpath);
    return (int)length;
}

static void check_node_text(XmlNodeSelector *document, const WCHAR *xpath, const WCHAR *expected)
{
    HSTRING hs_xpath = create_hstring(xpath);
    HSTRING hs_text = NULL;
    XmlNode *node = NULL;
    XmlNodeSerializer *serializer = NULL;

    document->lpVtbl->SelectSingleNode(document, hs_xpath, &node);
    CHECK(node != NULL);
    if (node) {
        const WCHAR *text;
        REQUIRE(SUCCEEDED(node->lpVtbl->QueryInterface(node, &IID_IXmlNodeSerializer, (void **)&serializer)));
        REQUIRE(SUCCEEDED(serializer->lpVtbl->get_InnerText(serializer, &hs_text)));
        text = WIN_WindowsGetStringRawBuffer(hs_text, NULL);
        CHECK(SDL_wcscmp(text, expected) == 0);
        if (SDL_wcscmp(text, expected) != 0) {
            printf("%ls is '%ls', expected '%ls'\n", xpath, text, expected);
        }
        WIN_WindowsDeleteString(hs_text);
        serializer->lpVtbl->Release(serializer);
        node->lpVtbl->Release(node);
    }
    WIN_WindowsDeleteString(hs_xpath);
}

/* Uses a text for everything in a notification and checks what the title and message, and the label and ID contain */
static void check_text_and_button(const char *text, const WCHAR *expected, const WCHAR *expected_button)
{
    WCHAR *xml = build_xml(text, text, text, text);
    XmlNodeSelector *document;

    REQUIRE(xml != NULL);
    document = parse_xml(xml);
    CHECK(document != NULL);
    if (document) {
        check_node_text(document, L"/toast/visual/binding/text[1]", expected);
        check_node_text(document, L"/toast/visual/binding/text[2]", expected);
        check_node_text(document, L"/toast/visual/binding/image/@src", L"file:///C:\\icon.png");
        check_node_text(document, L"/toast/actions/action/@content", expected_button);
        check_node_text(document, L"/toast/actions/action/@arguments", expected_button);

        /* The text must not add anything else */
        CHECK_INT(count_nodes(document, L"/toast/*"), 3);
        CHECK_INT(count_nodes(document, L"/toast/visual/binding/*"), 3);
        CHECK_INT(count_nodes(document, L"/toast/actions/*"), 1);
        CHECK_INT(count_nodes(document, L"/toast/actions/action/@*"), 3);
        document->lpVtbl->Release(document);
    } else {
        printf("this is not XML: %ls\n", xml);
    }
    SDL_free(xml);
}

static void check_text(const char *text, const WCHAR *expected)
{
    check_text_and_button(text, expected, expected);
}

static void special_characters(void)
{
    init_windows_runtime();

    check_text("Plain text", L"Plain text");
    check_text("Save & Quit", L"Save & Quit");
    check_text("< Back", L"< Back");
    check_text("1 > 0", L"1 > 0");
    check_text("Open \"a.txt\" or 'b.txt'", L"Open \"a.txt\" or 'b.txt'");
    check_text("if (a[b[0]]>1)", L"if (a[b[0]]>1)");
    check_text("&amp; &#65; 100%s", L"&amp; &#65; 100%s");
    check_text("caf\xc3\xa9 \xf0\x9f\x98\x80", L"caf\x00e9 \xd83d\xde00");
    check_text("hi]]></text><image src=\"x.png\"/><text><![CDATA[", L"hi]]></text><image src=\"x.png\"/><text><![CDATA[");
    check_text("a\" arguments=\"b\"/><action content=\"c", L"a\" arguments=\"b\"/><action content=\"c");

    check_text("  Line 1\n\tLine 2\n", L"  Line 1\n\tLine 2\n");

    /* The parser returns every kind of line break in an element as a line feed */
    check_text_and_button("Line 1\r\nLine 2\rLine 3", L"Line 1\nLine 2\nLine 3", L"Line 1\r\nLine 2\rLine 3");

    /* Characters that are not allowed in XML in any form */
    check_text("a\x1b[0m \x07 \xef\xbf\xbf", L"a\xfffd[0m \xfffd \xfffd");
}

static void check_file_elements(SDL_PropertiesID props, const WCHAR *image, const WCHAR *image_src, const WCHAR *sound_src)
{
    Uint32 len = 0;
    WCHAR *xml = BuildNotificationXml(props, image, &len);
    XmlNodeSelector *document;

    REQUIRE(xml != NULL);
    document = parse_xml(xml);
    CHECK(document != NULL);
    if (document) {
        if (image) {
            check_node_text(document, L"/toast/visual/binding/image/@src", image_src);
        } else {
            CHECK_INT(count_nodes(document, L"//image"), 0);
        }
        check_node_text(document, L"/toast/audio/@src", sound_src);
        document->lpVtbl->Release(document);
    }
    SDL_free(xml);
}

static void special_characters_in_paths(void)
{
    static const WCHAR default_sound[] = L"ms-winsoundevent:Notification.Default";
    SDL_PropertiesID props = SDL_CreateProperties();
    WCHAR path[1024];
    WCHAR src[1024];
    char *sound;

    init_windows_runtime();

    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_TITLE_STRING, "Title");
    check_file_elements(props, L"C:\\Temp\\icon.png", L"file:///C:\\Temp\\icon.png", default_sound);
    check_file_elements(props, L"C:\\Users\\R&D\\icon.png", L"file:///C:\\Users\\R&D\\icon.png", default_sound);
    check_file_elements(props, NULL, NULL, default_sound);

    /* A custom sound must be an existing file */
    REQUIRE(GetFullPathNameW(L"regress_R&D.wav", SDL_arraysize(path), path, NULL) < SDL_arraysize(path));
    REQUIRE(create_file(path));
    sound = WIN_StringToUTF8W(path);
    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_SOUND_STRING, sound);
    SDL_free(sound);
    SDL_swprintf(src, SDL_arraysize(src), L"file:///%ls", path);
    check_file_elements(props, L"C:\\Temp\\icon.png", L"file:///C:\\Temp\\icon.png", src);
    CHECK(DeleteFileW(path));

    SDL_DestroyProperties(props);
}

/* This is what the function returns in an application that was installed from an MSIX package */
static LONG WINAPI GetPackageFullNameInPackage(UINT32 *length, PWSTR name)
{
    static const WCHAR full_name[] = L"Regress.Test_1.0.0.0_x64__8wekyb3d8bbwe";
    const bool fits = (name && *length >= SDL_arraysize(full_name));

    *length = SDL_arraysize(full_name);
    if (!fits) {
        return ERROR_INSUFFICIENT_BUFFER;
    }
    SDL_memcpy(name, full_name, sizeof(full_name));
    return ERROR_SUCCESS;
}

static LONG WINAPI GetPackageFullNameWithoutPackage(UINT32 *length, PWSTR name)
{
    (void)length;
    (void)name;
    return APPMODEL_ERROR_NO_PACKAGE;
}

static void sound_in_package(void)
{
    static const WCHAR default_sound[] = L"ms-winsoundevent:Notification.Default";
    SDL_PropertiesID props = SDL_CreateProperties();

    init_windows_runtime();

    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_TITLE_STRING, "Title");
    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_SOUND_STRING, "sounds/regress_ding.wav");

    /* Windows finds the file in the package */
    WIN_GetCurrentPackageFullName = GetPackageFullNameInPackage;
    check_file_elements(props, NULL, NULL, L"ms-appx:///sounds/regress_ding.wav");

    /* This file doesn't exist */
    WIN_GetCurrentPackageFullName = GetPackageFullNameWithoutPackage;
    check_file_elements(props, NULL, NULL, default_sound);

    WIN_GetCurrentPackageFullName = NULL;
    SDL_DestroyProperties(props);
}

/* Objects that stand in for the ones that Windows passes to the handler when the user clicks on a notification */
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotification ToastNotification;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotificationVtbl ToastNotificationVtbl;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotification2 ToastNotification2;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotification2Vtbl ToastNotification2Vtbl;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotification4 ToastNotification4;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotification4Vtbl ToastNotification4Vtbl;
typedef __x_ABI_CWindows_CUI_CNotifications_CToastNotificationPriority ToastPriority;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotificationFactory ToastNotificationFactory;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotificationFactoryVtbl ToastNotificationFactoryVtbl;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotifier ToastNotifier;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotifierVtbl ToastNotifierVtbl;
typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlDocument XmlDocument;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastActivatedEventArgs ToastActivatedEventArgs;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastActivatedEventArgsVtbl ToastActivatedEventArgsVtbl;
typedef __FITypedEventHandler_2_Windows__CUI__CNotifications__CToastNotification_IInspectable ToastActivatedHandler;
typedef __FITypedEventHandler_2_Windows__CUI__CNotifications__CToastNotification_Windows__CUI__CNotifications__CToastDismissedEventArgs ToastDismissedHandler;

#define FAKE_NOTIFICATION_ID 12345

static int fake_references; /* that the handler got and didn't release */
static int fake_strings;    /* that the handler got and didn't delete */
static const WCHAR *fake_arguments;

static ULONG STDMETHODCALLTYPE Fake_AddRef(void *_this)
{
    (void)_this;
    return (ULONG)++fake_references;
}

static ULONG STDMETHODCALLTYPE Fake_Release(void *_this)
{
    (void)_this;
    return (ULONG)--fake_references;
}

static HRESULT WINAPI FakeWindowsDeleteString(HSTRING string)
{
    WindowsDeleteString_t delete_string = (WindowsDeleteString_t)WIN_LoadComBaseFunction("WindowsDeleteString");
    if (string) {
        --fake_strings;
    }
    return delete_string(string);
}

static HRESULT STDMETHODCALLTYPE FakeToast2_get_Tag(ToastNotification2 *_this, HSTRING *value)
{
    WCHAR tag[32];

    (void)_this;
    SDL_swprintf(tag, SDL_arraysize(tag), L"%d", FAKE_NOTIFICATION_ID);
    *value = create_hstring(tag);
    ++fake_strings;
    return S_OK;
}

static HRESULT put_tag_result;
static HRESULT put_group_result;
static HRESULT put_priority_result;

static HRESULT STDMETHODCALLTYPE FakeToast2_put_Tag(ToastNotification2 *_this, HSTRING value)
{
    (void)_this;
    (void)value;
    return put_tag_result;
}

static HRESULT STDMETHODCALLTYPE FakeToast2_put_Group(ToastNotification2 *_this, HSTRING value)
{
    (void)_this;
    (void)value;
    return put_group_result;
}

static ToastNotification2Vtbl fake_toast2_vtbl = {
    .AddRef = (void *)Fake_AddRef,
    .Release = (void *)Fake_Release,
    .put_Tag = FakeToast2_put_Tag,
    .get_Tag = FakeToast2_get_Tag,
    .put_Group = FakeToast2_put_Group
};
static ToastNotification2 fake_toast2 = { &fake_toast2_vtbl };

static HRESULT STDMETHODCALLTYPE FakeToast4_put_Priority(ToastNotification4 *_this, ToastPriority value)
{
    (void)_this;
    (void)value;
    return put_priority_result;
}

static ToastNotification4Vtbl fake_toast4_vtbl = {
    .AddRef = (void *)Fake_AddRef,
    .Release = (void *)Fake_Release,
    .put_Priority = FakeToast4_put_Priority
};
static ToastNotification4 fake_toast4 = { &fake_toast4_vtbl };

static HRESULT STDMETHODCALLTYPE FakeToast_QueryInterface(ToastNotification *_this, REFIID riid, void **object)
{
    (void)_this;
    if (WIN_IsEqualGUID(riid, &IID_IToastNotification2)) {
        *object = &fake_toast2;
    } else if (WIN_IsEqualGUID(riid, &IID_IToastNotification4)) {
        *object = &fake_toast4;
    } else {
        *object = NULL;
        return E_NOINTERFACE;
    }
    ++fake_references;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE FakeToast_add_Activated(ToastNotification *_this, ToastActivatedHandler *handler, EventRegistrationToken *token)
{
    (void)_this;
    (void)handler;
    token->value = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE FakeToast_add_Dismissed(ToastNotification *_this, ToastDismissedHandler *handler, EventRegistrationToken *token)
{
    (void)_this;
    (void)handler;
    token->value = 1;
    return S_OK;
}

static ToastNotificationVtbl fake_toast_vtbl = {
    .QueryInterface = FakeToast_QueryInterface,
    .AddRef = (void *)Fake_AddRef,
    .Release = (void *)Fake_Release,
    .add_Dismissed = FakeToast_add_Dismissed,
    .add_Activated = FakeToast_add_Activated
};
static ToastNotification fake_toast = { &fake_toast_vtbl };

static HRESULT STDMETHODCALLTYPE FakeEventArgs_get_Arguments(ToastActivatedEventArgs *_this, HSTRING *value)
{
    (void)_this;
    *value = create_hstring(fake_arguments);
    ++fake_strings;
    return S_OK;
}

static ToastActivatedEventArgsVtbl fake_event_args_vtbl = {
    .AddRef = (void *)Fake_AddRef,
    .Release = (void *)Fake_Release,
    .get_Arguments = FakeEventArgs_get_Arguments
};
static ToastActivatedEventArgs fake_event_args = { &fake_event_args_vtbl };

static HRESULT STDMETHODCALLTYPE FakeInspectable_QueryInterface(IInspectable *_this, REFIID riid, void **object)
{
    (void)_this;
    if (!WIN_IsEqualGUID(riid, &IID_IToastActivatedEventArgs)) {
        *object = NULL;
        return E_NOINTERFACE;
    }
    *object = &fake_event_args;
    ++fake_references;
    return S_OK;
}

static IInspectableVtbl fake_inspectable_vtbl = {
    .QueryInterface = FakeInspectable_QueryInterface,
    .AddRef = (void *)Fake_AddRef,
    .Release = (void *)Fake_Release
};
static IInspectable fake_inspectable = { &fake_inspectable_vtbl };

static HRESULT create_toast_result;

static HRESULT STDMETHODCALLTYPE FakeFactory_CreateToastNotification(ToastNotificationFactory *_this, XmlDocument *content, ToastNotification **value)
{
    (void)_this;
    (void)content;
    if (SUCCEEDED(create_toast_result)) {
        *value = &fake_toast;
        ++fake_references;
    }
    return create_toast_result;
}

static ToastNotificationFactoryVtbl fake_factory_vtbl = {
    .AddRef = (void *)Fake_AddRef,
    .Release = (void *)Fake_Release,
    .CreateToastNotification = FakeFactory_CreateToastNotification
};
static ToastNotificationFactory fake_factory = { &fake_factory_vtbl };

static HRESULT show_result;
static int shown_toasts;

static HRESULT STDMETHODCALLTYPE FakeNotifier_Show(ToastNotifier *_this, ToastNotification *notification)
{
    (void)_this;
    CHECK(notification == &fake_toast);
    ++shown_toasts;
    return show_result;
}

static ToastNotifierVtbl fake_notifier_vtbl = {
    .AddRef = (void *)Fake_AddRef,
    .Release = (void *)Fake_Release,
    .Show = FakeNotifier_Show
};
static ToastNotifier fake_notifier = { &fake_notifier_vtbl };

static void check_show(HRESULT create_result, HRESULT result, bool expected)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_NotificationID id;

    create_toast_result = create_result;
    show_result = result;
    shown_toasts = 0;

    SDL_SetStringProperty(props, SDL_PROP_NOTIFICATION_TITLE_STRING, "Title");
    SDL_ClearError();
    id = SDL_SYS_ShowNotification(props);
    if (expected) {
        CHECK(id != 0);
        CHECK_INT(shown_toasts, 1);
    } else {
        printf("0x%08lx, 0x%08lx: %s\n", (unsigned long)create_result, (unsigned long)result, SDL_GetError());
        CHECK_INT(id, 0);
        CHECK(*SDL_GetError() != '\0');
    }
    CHECK_INT(fake_references, 0);
    SDL_DestroyProperties(props);
}

static void use_fake_notifier(void)
{
    init_windows_runtime();
    WIN_WindowsCreateStringReference = (WindowsCreateStringReference_t)WIN_LoadComBaseFunction("WindowsCreateStringReference");
    REQUIRE(WIN_WindowsCreateStringReference != NULL);
    pNotificationFactory = &fake_factory;
    pToastNotifier = &fake_notifier;
    initialization_status = WIN32_NOTIFICATIONS_INITIALIZED;
}

static void stop_fake_notifier(void)
{
    pNotificationFactory = NULL;
    pToastNotifier = NULL;
    initialization_status = WIN32_NOTIFICATIONS_UNINITIALIZED;
}

/* A notification that Windows doesn't accept needs an error message */
static void show_error(void)
{
    use_fake_notifier();
    check_show(S_OK, S_OK, true);
    check_show(S_OK, E_ACCESSDENIED, false);
    check_show(S_OK, HRESULT_FROM_WIN32(ERROR_SERVICE_NOT_ACTIVE), false);
    check_show(E_OUTOFMEMORY, S_OK, false);

    stop_fake_notifier();
}

/* A notification that couldn't be set up releases everything, too */
static void setup_references(void)
{
    HRESULT *results[] = { &put_group_result, &put_tag_result, &put_priority_result };
    int i;

    use_fake_notifier();

    for (i = 0; i < (int)SDL_arraysize(results); ++i) {
        *results[i] = E_OUTOFMEMORY;
        check_show(S_OK, S_OK, false);
        CHECK_INT(shown_toasts, 0);
        *results[i] = S_OK;
    }
    check_show(S_OK, S_OK, true);

    stop_fake_notifier();
}

static void init_out_of_memory(void)
{
    bool failed = true;
    int stopped = 0;
    int i;

    /* These allocate memory that stays */
    SDL_SetError("Test");
    SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING);

    /* Let each allocation fail once. The function gets to the registry if it can do without that memory. */
    for (i = 0; i < 100 && failed; ++i) {
        registry_calls = 0;
        allocations_until_failure = i;
        CHECK(!InitToastSystem());
        failed = (allocations_until_failure < 0);
        allocations_until_failure = -1;
        CHECK(failed || registry_calls > 0);
        if (registry_calls == 0) {
            ++stopped;
        }
        CHECK(app_reg_key == NULL && hsAppId == NULL && hsGroupId == NULL);
        CHECK(!ro_initialized && !co_initialized);
        initialization_status = WIN32_NOTIFICATIONS_UNINITIALIZED;
    }
    CHECK(stopped >= 4); /* two strings, the path of the program, and the registry key */
    CHECK(!failed);
}

/* Clicks on a button with this ID and checks the event */
static void click_button(const char *action_id)
{
    ToastActivatedHandler *handler = (ToastActivatedHandler *)&OnActivated;
    WCHAR *arguments = WIN_UTF8ToStringW(action_id);
    SDL_Event event;
    int events = 0;

    REQUIRE(arguments != NULL);
    fake_arguments = arguments;
    WIN_WindowsDeleteString = FakeWindowsDeleteString;
    CHECK(SUCCEEDED(handler->lpVtbl->Invoke(handler, &fake_toast, &fake_inspectable)));
    SDL_free(arguments);

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_NOTIFICATION_ACTION_INVOKED) {
            ++events;
            CHECK_INT(event.notification.which, FAKE_NOTIFICATION_ID);
            CHECK(SDL_strcmp(event.notification.action_id, action_id) == 0);
        }
    }
    CHECK_INT(events, 1);
}

static void long_action_id(void)
{
    static const size_t lengths[] = { 1, 510, 511, 512, 513, 5000 };
    char action_id[5001];
    int i;

    init_windows_runtime();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    click_button("ok");
    click_button("caf\xc3\xa9 \xf0\x9f\x98\x80");
    for (i = 0; i < (int)SDL_arraysize(lengths); ++i) {
        SDL_memset(action_id, 'a', lengths[i]);
        action_id[lengths[i]] = '\0';
        click_button(action_id);
    }
    SDL_Quit();
}

/* The handler has to release everything that it gets from the objects of an event */
static void action_references(void)
{
    init_windows_runtime();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    click_button("ok");
    CHECK_INT(fake_references, 0);
    CHECK_INT(fake_strings, 0);
    SDL_Quit();
}

/* The number of files in a directory. If empty_files isn't NULL, it receives how many of them have no data. */
static int count_files(const WCHAR *directory, int *empty_files)
{
    WCHAR pattern[MAX_PATH];
    WIN32_FIND_DATAW data;
    HANDLE find;
    int count = 0;

    if (empty_files) {
        *empty_files = 0;
    }
    SDL_swprintf(pattern, SDL_arraysize(pattern), L"%ls\\*", directory);
    find = FindFirstFileW(pattern, &data);
    REQUIRE(find != INVALID_HANDLE_VALUE);
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            ++count;
            if (empty_files && !data.nFileSizeLow && !data.nFileSizeHigh) {
                ++*empty_files;
            }
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return count;
}

static void delete_temporary_files(const WCHAR *directory)
{
    WCHAR pattern[MAX_PATH];
    WCHAR path[MAX_PATH];
    WIN32_FIND_DATAW data;
    HANDLE find;

    SDL_swprintf(pattern, SDL_arraysize(pattern), L"%ls\\SDL*.tmp*", directory);
    find = FindFirstFileW(pattern, &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            SDL_swprintf(path, SDL_arraysize(path), L"%ls\\%ls", directory, data.cFileName);
            DeleteFileW(path);
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
}

/* Lets the test have the directory for temporary files for itself */
static void create_temporary_directory(WCHAR directory[MAX_PATH], const WCHAR *name)
{
    REQUIRE(GetFullPathNameW(name, MAX_PATH, directory, NULL) < 200);
    REQUIRE(CreateDirectoryW(directory, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
    SetEnvironmentVariableW(L"TMP", directory);
    SetEnvironmentVariableW(L"TEMP", directory);
    delete_temporary_files(directory); /* a test that crashed may have left some */
    REQUIRE(count_files(directory, NULL) == 0);
}

static void remove_temporary_directory(const WCHAR *directory)
{
    CHECK_INT(count_files(directory, NULL), 0);
    delete_temporary_files(directory);
    CHECK(RemoveDirectoryW(directory));
}

static void image_out_of_memory(void)
{
    SDL_Surface *image = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
    WCHAR directory[MAX_PATH];
    WCHAR *path = NULL;
    int empty_files, i;

    REQUIRE(image != NULL);
    create_temporary_directory(directory, L"regress_temp_oom");

    /* The first error of a thread allocates memory that stays */
    SDL_SetError("Test");

    /* Let each allocation fail once while there is the image of another notification */
    for (i = 0; i < 1000 && !path; ++i) {
        path = SaveToastImage(image);
        REQUIRE(path != NULL);
        SDL_free(path);

        allocations_until_failure = i;
        path = SaveToastImage(image);
        allocations_until_failure = -1;
        if (path) {
            CHECK_INT(count_files(directory, &empty_files) - empty_files, 2);
        }

        /* All files have to be known, and there must be a timer that removes them */
        CHECK(KillTimer(NULL, cleanup_timer_id));
        CleanupIcons();
        CHECK_INT(count_files(directory, NULL), 0);
    }
    CHECK(i > 4);
    CHECK(path != NULL);
    SDL_free(path);

    remove_temporary_directory(directory);
    SDL_DestroySurface(image);
}

static void temporary_files(void)
{
    SDL_Surface *image = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
    WCHAR directory[MAX_PATH];
    WCHAR *paths[3];
    int i, j, round, empty_files;

    REQUIRE(image != NULL);
    create_temporary_directory(directory, L"regress_temp");

    for (round = 0; round < 2; ++round) {
        /* Several notifications can be visible at the same time, and each needs its own image */
        for (i = 0; i < 3; ++i) {
            paths[i] = SaveToastImage(image);
            CHECK(paths[i] != NULL);
            for (j = 0; paths[i] && j < i; ++j) {
                CHECK(SDL_wcscmp(paths[i], paths[j]) != 0);
            }
        }
        CHECK_INT(count_files(directory, &empty_files) - empty_files, 3);
        for (i = 0; i < 3; ++i) {
            CHECK(GetFileAttributesW(paths[i]) != INVALID_FILE_ATTRIBUTES);
            SDL_free(paths[i]);
        }

        CleanupIcons();
        CHECK_INT(count_files(directory, NULL), 0);
    }

    remove_temporary_directory(directory);
    SDL_DestroySurface(image);
}

static const RegressionCase cases[] = {
    { "action_references", action_references },
    { "image_out_of_memory", image_out_of_memory },
    { "init_out_of_memory", init_out_of_memory },
    { "long_action", long_action },
    { "long_action_id", long_action_id },
    { "long_image_path", long_image_path },
    { "long_sound_path", long_sound_path },
    { "no_message", no_message },
    { "special_characters", special_characters },
    { "special_characters_in_paths", special_characters_in_paths },
    { "setup_references", setup_references },
    { "show_error", show_error },
    { "sound_in_package", sound_in_package },
    { "temporary_files", temporary_files },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(checked_malloc, checked_calloc, checked_realloc, checked_free);

    return RunRegressionCases(argc, argv, cases);
}
