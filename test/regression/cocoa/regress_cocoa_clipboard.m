/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The clipboard on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1

#include "../../../src/video/cocoa/SDL_cocoaclipboard.m"

#include "../regression.h"

@implementation SDL_CocoaVideoData

@end

/* An application's data */
typedef struct Document
{
    char title[16];
    const char *text;
    size_t size;
    const char *requested;
} Document;

static const void *SDLCALL get_document(void *userdata, const char *mime_type, size_t *size)
{
    Document *document = (Document *)userdata;

    document->requested = mime_type;
    *size = document->size;
    return document->text;
}

static const void *SDLCALL get_static_text(void *userdata, const char *mime_type, size_t *size)
{
    CHECK(userdata == NULL);
    *size = 4;
    return "Text";
}

/* What SDL_SetClipboardData() does with the video driver */
static void set_clipboard(SDL_ClipboardDataCallback callback, void *userdata, const char *mime_type)
{
    static SDL_VideoDevice device;
    static SDL_CocoaVideoData *data;
    char *mime_types[1];

    if (!data) {
        data = [[SDL_CocoaVideoData alloc] init];
    }
    mime_types[0] = (char *)mime_type;
    device.internal = (__bridge SDL_VideoData *)data;
    device.clipboard_callback = callback;
    device.clipboard_userdata = userdata;
    device.clipboard_mime_types = mime_types;
    device.num_clipboard_mime_types = 1;
    CHECK(Cocoa_SetClipboardData(&device));
    CHECK_INT(data.clipboard_count, [[NSPasteboard generalPasteboard] changeCount]);
}

static void check_pasteboard_text(const char *expected)
{
    NSArray *items = [[NSPasteboard generalPasteboard] pasteboardItems];
    NSData *data;
    char text[64];

    REQUIRE([items count] == 1);
    data = [[items objectAtIndex:0] dataForType:NSPasteboardTypeString];
    REQUIRE(data != nil);
    REQUIRE([data length] < sizeof(text));
    [data getBytes:text length:[data length]];
    text[[data length]] = '\0';
    if (SDL_strcmp(text, expected) != 0) {
        printf("the text is \"%s\", expected \"%s\"\n", text, expected);
    }
    CHECK(SDL_strcmp(text, expected) == 0);
}

/* The callback provides the text, the userdata is only for the callback. */
static void test_text_userdata(void)
{
    static const char mime_type[] = "text/plain;charset=utf-8";
    static const char text[] = "Caf\xc3\xa9 au lait";
    Document document = { "A menu", text, 5, NULL };

    set_clipboard(get_document, &document, mime_type);
    check_pasteboard_text("Caf\xc3\xa9");
    REQUIRE(document.requested != NULL);
    CHECK(SDL_strcmp(document.requested, mime_type) == 0);

    document.size = SDL_strlen(text);
    set_clipboard(get_document, &document, mime_type);
    check_pasteboard_text(text);

    set_clipboard(get_static_text, NULL, mime_type);
    check_pasteboard_text("Text");

    /* The callback may have no data after all, or not what the type says */
    document.text = NULL;
    document.size = 0;
    set_clipboard(get_document, &document, mime_type);
    CHECK_INT([[[NSPasteboard generalPasteboard] pasteboardItems] count], 1);
    document.text = "Caf\xe9";
    document.size = 4;
    set_clipboard(get_document, &document, mime_type);
    CHECK_INT([[[NSPasteboard generalPasteboard] pasteboardItems] count], 1);
}

static NSArray *get_pasteboard_urls(void)
{
    return [[NSPasteboard generalPasteboard] readObjectsForClasses:@[ [NSURL class] ] options:nil];
}

/* The size says where the list of files ends, there may be no '\0' after it. */
static void test_uri_list_size(void)
{
    static const char files[] = "file:///tmp/a.txt\r\nfile:///tmp/b.txt\r\n";
    Document document = { "Some files", files, sizeof(files) - 1, NULL };
    NSArray *urls;

    set_clipboard(get_document, &document, "text/uri-list");
    urls = get_pasteboard_urls();
    REQUIRE([urls count] == 2);
    CHECK([[[urls objectAtIndex:0] absoluteString] isEqualToString:@"file:///tmp/a.txt"]);
    CHECK([[[urls objectAtIndex:1] absoluteString] isEqualToString:@"file:///tmp/b.txt"]);

    document.size = SDL_strlen("file:///tmp/a.txt\r\n");
    set_clipboard(get_document, &document, "text/uri-list");
    urls = get_pasteboard_urls();
    REQUIRE([urls count] == 1);
    CHECK([[[urls objectAtIndex:0] absoluteString] isEqualToString:@"file:///tmp/a.txt"]);

    document.size = SDL_strlen("file:///tmp/a.txt");
    set_clipboard(get_document, &document, "text/uri-list");
    urls = get_pasteboard_urls();
    REQUIRE([urls count] == 1);
    CHECK([[[urls objectAtIndex:0] absoluteString] isEqualToString:@"file:///tmp/a.txt"]);

    document.text = "file:///tmp/a.txt~";
    set_clipboard(get_document, &document, "text/uri-list");
    urls = get_pasteboard_urls();
    REQUIRE([urls count] == 1);
    CHECK([[[urls objectAtIndex:0] absoluteString] isEqualToString:@"file:///tmp/a.txt"]);
}

static void check_uri_list(const char *expected)
{
    size_t size = 0;
    char *list = (char *)Cocoa_GetClipboardData(NULL, "text/uri-list", &size);

    REQUIRE(list != NULL);
    CHECK(SDL_strcmp(list, expected) == 0);
    CHECK_INT(size, SDL_strlen(expected));
    SDL_free(list);
}

/* Files that another program copied, the size of the list doesn't include the terminator. */
static void test_file_urls(void)
{
    NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
    size_t size = 1;

    [pasteboard clearContents];
    CHECK(Cocoa_GetClipboardData(NULL, "text/uri-list", &size) == NULL);
    CHECK_INT(size, 0);

    [pasteboard writeObjects:@[ [NSURL URLWithString:@"file:///tmp/a.txt"] ]];
    check_uri_list("file:///tmp/a.txt");
    [pasteboard writeObjects:@[ [NSURL URLWithString:@"file:///tmp/b.txt"] ]];
    check_uri_list("file:///tmp/a.txt\r\nfile:///tmp/b.txt");
}

#ifdef SDL_VIDEO_DRIVER_DUMMY

static void test_windowless_mime_types(void)
{
    SDL_CocoaVideoData *data = [SDL_CocoaVideoData new];
    NSPasteboard *board = [NSPasteboard generalPasteboard];
    [board declareTypes:@[ NSPasteboardTypeString ] owner:nil];
    [board setString:@"text" forType:NSPasteboardTypeString];
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_VideoDevice *device = SDL_GetVideoDevice();
    SDL_VideoData *saved = device->internal;
    device->internal = (__bridge SDL_VideoData *)data;
    device->RefreshClipboardMimeTypes = Cocoa_RefreshClipboardMimeTypes;
    SDL_FlushEvent(SDL_EVENT_CLIPBOARD_UPDATE);

    for (int i = 0; i < 2; ++i) {
        size_t count;
        char **types = SDL_GetClipboardMimeTypes(&count);
        CHECK(types && count && SDL_strcmp(types[count - 1], "public.utf8-plain-text") == 0);
        SDL_free(types);
    }
    Cocoa_CheckClipboardUpdate(data);
    CHECK(!SDL_HasEvent(SDL_EVENT_CLIPBOARD_UPDATE));

    [board clearContents];
    size_t count;
    char **types = SDL_GetClipboardMimeTypes(&count);
    CHECK(types && !types[0] && count == 0);
    SDL_free(types);
    Cocoa_CheckClipboardUpdate(data);
    SDL_Event events[2];
    CHECK_INT(SDL_PeepEvents(events, 2, SDL_GETEVENT, SDL_EVENT_CLIPBOARD_UPDATE, SDL_EVENT_CLIPBOARD_UPDATE), 1);

    // A fresh observation of an empty pasteboard also starts silently.
    data.clipboard_initialized = false;
    types = SDL_GetClipboardMimeTypes(&count);
    CHECK(types && !types[0] && count == 0);
    SDL_free(types);
    [board declareTypes:@[ NSPasteboardTypeString ] owner:nil];
    [board setString:@"new" forType:NSPasteboardTypeString];
    Cocoa_CheckClipboardUpdate(data);
    types = SDL_GetClipboardMimeTypes(&count);
    CHECK(types && count && SDL_strcmp(types[count - 1], "public.utf8-plain-text") == 0);
    SDL_free(types);
    CHECK_INT(SDL_PeepEvents(events, 2, SDL_GETEVENT, SDL_EVENT_CLIPBOARD_UPDATE, SDL_EVENT_CLIPBOARD_UPDATE), 1);
    device->internal = saved;
    device->RefreshClipboardMimeTypes = NULL;
    SDL_Quit();
}

static int num_cleanups;

static void SDLCALL pump_events(void *userdata)
{
    ++num_cleanups;
    SDL_PumpEvents();
}

/* Another program copies a text, and the cleanup callback for the data of the application pumps events. */
static void test_pump_in_cleanup(void)
{
    static const char *const mime_types[] = { "text/own", "text/other" };
    SDL_CocoaVideoData *data = [[SDL_CocoaVideoData alloc] init];
    Document document = { "Own data", "text", 4, NULL };
    SDL_Event event;

    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CHECK(SDL_SetClipboardData(get_document, pump_events, &document, mime_types, SDL_arraysize(mime_types)));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    [[NSPasteboard generalPasteboard] declareTypes:@[ NSPasteboardTypeString ] owner:nil];
    [[NSPasteboard generalPasteboard] setString:@"text" forType:NSPasteboardTypeString];
    Cocoa_CheckClipboardUpdate(data);
    CHECK_INT(num_cleanups, 1);
    REQUIRE(SDL_PollEvent(&event));
    CHECK_INT(event.type, SDL_EVENT_CLIPBOARD_UPDATE);
    CHECK(!event.clipboard.owner);
    REQUIRE(event.clipboard.num_mime_types >= 1);
    CHECK(SDL_strcmp(event.clipboard.mime_types[event.clipboard.num_mime_types - 1], "public.utf8-plain-text") == 0);
    CHECK(SDL_HasClipboardData("public.utf8-plain-text"));
    CHECK(!SDL_HasClipboardData("text/own"));

    /* Nothing has changed since then */
    Cocoa_CheckClipboardUpdate(data);
    CHECK(!SDL_PollEvent(&event));
    SDL_Quit();
    CHECK_INT(num_cleanups, 1);
}

#endif /* SDL_VIDEO_DRIVER_DUMMY */

static const RegressionCase cases[] = {
    { "text_userdata", test_text_userdata },
    { "uri_list_size", test_uri_list_size },
    { "file_urls", test_file_urls },
#ifdef SDL_VIDEO_DRIVER_DUMMY
    { "windowless_mime_types", test_windowless_mime_types },
    { "pump_in_cleanup", test_pump_in_cleanup },
#endif
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
