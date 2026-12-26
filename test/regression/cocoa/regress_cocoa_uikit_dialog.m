/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* UIKit native UIDocumentPickerViewController file & folder dialog regression tests (#161 / libsdl-org/SDL#9657) */

#include "SDL_internal.h"

#define SDL_PLATFORM_IOS 1
#undef SDL_PLATFORM_TVOS

#include <UIKit/UIKit.h>
#include <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

@interface UTType (FakeUIKitDialog)
+ (UTType *)typeWithFilenameExtension:(NSString *)ext;
@end

static UTType *g_uttype_item = nil;
static UTType *g_uttype_folder = nil;
#define UTTypeItem   g_uttype_item
#define UTTypeFolder g_uttype_folder

@implementation UTType
+ (UTType *)typeWithIdentifier:(NSString *)identifier
{
    (void)identifier;
    return nil;
}
@end

@implementation UTType (FakeUIKitDialog)
+ (UTType *)typeWithFilenameExtension:(NSString *)ext
{
    (void)ext;
    return [[UTType alloc] init];
}
@end

static NSString *NSTemporaryDirectory(void)
{
    return @"/tmp";
}

@interface NSString (FakePath)
- (NSString *)stringByAppendingPathComponent:(NSString *)comp;
@end

@implementation NSString (FakePath)
- (NSString *)stringByAppendingPathComponent:(NSString *)comp
{
    NSMutableString *s = [NSMutableString string];
    [s appendString:self];
    [s appendString:@"/"];
    [s appendString:comp];
    return s;
}
@end

@interface NSArray (FakeSubscript)
- (id)objectAtIndexedSubscript:(NSUInteger)idx;
@end

@implementation NSArray (FakeSubscript)
- (id)objectAtIndexedSubscript:(NSUInteger)idx
{
    return [self objectAtIndex:idx];
}
@end

@interface NSMutableArray (FakeRemove)
- (void)removeObject:(id)obj;
@end

@implementation NSMutableArray (FakeRemove)
- (void)removeObject:(id)obj
{
    NSUInteger out_idx = 0;
    for (NSUInteger i = 0; i < num_items; ++i) {
        if (items[i] == obj) {
            items[i] = nil;
        } else {
            if (out_idx != i) {
                items[out_idx] = items[i];
                items[i] = nil;
            }
            out_idx++;
        }
    }
    num_items = out_idx;
}
@end

@interface UIViewController (FakePresented)
@property(nonatomic, readonly) UIViewController *presentedViewController;
@end

@implementation UIViewController (FakePresented)
- (UIViewController *)presentedViewController
{
    return nil;
}
@end

@interface NSURL (FakeUIKitDialog)
+ (NSURL *)fileURLWithPath:(NSString *)path;
- (BOOL)startAccessingSecurityScopedResource;
- (void)stopAccessingSecurityScopedResource;
@property(nonatomic, readonly) NSString *path;
@end

static int g_scoped_starts = 0;
static int g_scoped_stops = 0;

@implementation NSURL (FakeUIKitDialog)
+ (NSURL *)fileURLWithPath:(NSString *)path
{
    return [NSURL URLWithString:path];
}
- (BOOL)startAccessingSecurityScopedResource
{
    g_scoped_starts++;
    return YES;
}
- (void)stopAccessingSecurityScopedResource
{
    g_scoped_stops++;
}
- (NSString *)path
{
    return self.absoluteString;
}
@end

@class UIDocumentPickerViewController;
@protocol UIDocumentPickerDelegate
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls;
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller;
@end

@interface UIDocumentPickerViewController : UIViewController
@property(strong) id<UIDocumentPickerDelegate> delegate;
@property(strong) NSArray *contentTypes;
@property(strong) NSArray<NSURL *> *exportURLs;
@property(strong) NSURL *directoryURL;
@property BOOL allowsMultipleSelection;
@property BOOL exportedAsCopy;
- (instancetype)initForOpeningContentTypes:(NSArray *)contentTypes;
- (instancetype)initForExportingURLs:(NSArray<NSURL *> *)urls asCopy:(BOOL)asCopy;
@end

static UIDocumentPickerViewController *g_last_presented_picker = nil;

@implementation UIDocumentPickerViewController
- (instancetype)initForOpeningContentTypes:(NSArray *)contentTypes
{
    self = [super init];
    self.contentTypes = contentTypes;
    return self;
}
- (instancetype)initForExportingURLs:(NSArray<NSURL *> *)urls asCopy:(BOOL)asCopy
{
    self = [super init];
    self.exportURLs = urls;
    self.exportedAsCopy = asCopy;
    return self;
}
@end

@interface UIWindowScene (FakeWindows)
@property(strong) NSArray<UIWindow *> *windows;
@end

@interface FakeDialogViewController : UIViewController
@property(strong) UIViewController *presentedViewController;
@end

@implementation FakeDialogViewController
- (void)presentViewController:(UIViewController *)controller animated:(BOOL)animated completion:(void (^)(void))completion
{
    (void)animated;
    g_last_presented_picker = (UIDocumentPickerViewController *)controller;
    if (completion) {
        completion();
    }
}
@end

@interface FakeDialogWindowScene : UIWindowScene
@property(strong) NSArray<UIWindow *> *windows;
@end

@implementation FakeDialogWindowScene
@end

/* Include the real UIKit dialog implementation under test */
#include "dialog/SDL_dialog_utils.c"
#include "dialog/uikit/SDL_uikitdialog.m"

#include "regression.h"

typedef struct DialogCapture
{
    int calls;
    bool was_null;
    int count;
    char paths[4][256];
} DialogCapture;

static void SDLCALL OnDialogResult(void *userdata, const char *const *filelist, int filter)
{
    (void)filter;
    DialogCapture *cap = (DialogCapture *)userdata;
    cap->calls++;
    if (!filelist) {
        cap->was_null = true;
        return;
    }
    cap->was_null = false;
    cap->count = 0;
    while (filelist[cap->count] && cap->count < 4) {
        SDL_strlcpy(cap->paths[cap->count], filelist[cap->count], sizeof(cap->paths[cap->count]));
        cap->count++;
    }
}

static void uikit_document_picker_open_save_folder_and_cancel(void)
{
    g_uttype_item = [[UTType alloc] init];
    g_uttype_folder = [[UTType alloc] init];

    FakeDialogViewController *vc = [[FakeDialogViewController alloc] init];
    UIWindow *win = [[UIWindow alloc] init];
    win.hidden = NO;
    win.rootViewController = vc;
    FakeDialogWindowScene *scene = [[FakeDialogWindowScene alloc] init];
    scene.windows = @[ win ];
    [UIApplication sharedApplication].connectedScenes = @[ scene ];

    /* 1. Open file with filters and multi-select */
    SDL_DialogFileFilter filters[1] = { { "Images", "png;jpg" } };
    SDL_PropertiesID props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, filters);
    SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 1);
    SDL_SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, "/Documents");

    DialogCapture cap;
    SDL_zero(cap);
    g_last_presented_picker = nil;
    g_scoped_starts = 0;
    g_scoped_stops = 0;

    SDL_SYS_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, OnDialogResult, &cap, props);
    SDL_DestroyProperties(props);
    REQUIRE(g_last_presented_picker != nil);
    CHECK(g_last_presented_picker.allowsMultipleSelection == YES);
    CHECK_INT((int)[g_last_presented_picker.contentTypes count], 2);

    NSURL *u1 = [NSURL fileURLWithPath:@"/Documents/a.png"];
    NSURL *u2 = [NSURL fileURLWithPath:@"/Documents/b.jpg"];
    [g_last_presented_picker.delegate documentPicker:g_last_presented_picker didPickDocumentsAtURLs:@[ u1, u2 ]];
    CHECK_INT(cap.calls, 1);
    CHECK(!cap.was_null);
    CHECK_INT(cap.count, 2);
    CHECK(SDL_strcmp(cap.paths[0], "/Documents/a.png") == 0);
    CHECK(SDL_strcmp(cap.paths[1], "/Documents/b.jpg") == 0);
    CHECK_INT(g_scoped_starts, 2);
    CHECK_INT(g_scoped_stops, 2);

    /* 2. Open folder uses UTTypeFolder and handles cancellation with empty list */
    props = SDL_CreateProperties();
    SDL_zero(cap);
    g_last_presented_picker = nil;
    SDL_SYS_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFOLDER, OnDialogResult, &cap, props);
    SDL_DestroyProperties(props);
    REQUIRE(g_last_presented_picker != nil);
    CHECK_INT((int)[g_last_presented_picker.contentTypes count], 1);
    CHECK(g_last_presented_picker.contentTypes[0] == g_uttype_folder);

    [g_last_presented_picker.delegate documentPickerWasCancelled:g_last_presented_picker];
    CHECK_INT(cap.calls, 1);
    CHECK(!cap.was_null);
    CHECK_INT(cap.count, 0);

    /* 3. Save file uses initForExportingURLs:asCopy:YES and cleans up temp export */
    props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, "/Documents/save_slot_1.dat");
    SDL_zero(cap);
    g_last_presented_picker = nil;
    SDL_SYS_ShowFileDialogWithProperties(SDL_FILEDIALOG_SAVEFILE, OnDialogResult, &cap, props);
    SDL_DestroyProperties(props);
    REQUIRE(g_last_presented_picker != nil);
    CHECK(g_last_presented_picker.exportedAsCopy == YES);
    CHECK_INT((int)[g_last_presented_picker.exportURLs count], 1);

    NSURL *saved = [NSURL fileURLWithPath:@"/iCloud/save_slot_1.dat"];
    [g_last_presented_picker.delegate documentPicker:g_last_presented_picker didPickDocumentsAtURLs:@[ saved ]];
    CHECK_INT(cap.calls, 1);
    CHECK(!cap.was_null);
    CHECK_INT(cap.count, 1);
    CHECK(SDL_strcmp(cap.paths[0], "/iCloud/save_slot_1.dat") == 0);
    CHECK_INT((int)[UIKit_ActiveDialogDelegates() count], 0);

    g_last_presented_picker = nil;
    [UIApplication sharedApplication].connectedScenes = @[];
    g_uttype_item = nil;
    g_uttype_folder = nil;
}

static const RegressionCase cases[] = {
    { "uikit_document_picker_open_save_folder_and_cancel", uikit_document_picker_open_save_folder_and_cancel },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
