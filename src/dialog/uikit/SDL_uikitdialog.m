/*
  Simple DirectMedia Layer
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
     be misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"
#include "../SDL_dialog.h"
#include "../SDL_dialog_utils.h"

#if (defined(SDL_PLATFORM_IOS) || defined(SDL_PLATFORM_VISIONOS)) && !defined(SDL_PLATFORM_TVOS)

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

static NSMutableArray *UIKit_ActiveDialogDelegates(void)
{
    static NSMutableArray *delegates = nil;
    if (!delegates) {
        delegates = [[NSMutableArray alloc] init];
    }
    return delegates;
}

@interface SDL_UIKitDocumentPickerDelegate : NSObject <UIDocumentPickerDelegate>
@property(nonatomic, assign) SDL_DialogFileCallback callback;
@property(nonatomic, assign) void *userdata;
@property(nonatomic, assign) BOOL finished;
@property(nonatomic, copy) NSString *tempExportPath;
- (void)finishWithURLs:(NSArray<NSURL *> *)urls cancelled:(BOOL)cancelled;
@end

@implementation SDL_UIKitDocumentPickerDelegate

- (void)cleanupTempExport
{
    if (self.tempExportPath) {
        const char *cpath = [self.tempExportPath UTF8String];
        if (cpath && *cpath) {
            SDL_RemovePath(cpath);
        }
        self.tempExportPath = nil;
    }
}

- (void)finishWithURLs:(NSArray<NSURL *> *)urls cancelled:(BOOL)cancelled
{
    if (self.finished) {
        return;
    }
    self.finished = YES;

    SDL_DialogFileCallback cb = self.callback;
    void *ud = self.userdata;

    if (cancelled || !urls || [urls count] == 0) {
        const char *empty_list[1] = { NULL };
        [self cleanupTempExport];
        [UIKit_ActiveDialogDelegates() removeObject:self];
        if (cb) {
            cb(ud, empty_list, -1);
        }
        return;
    }

    const NSUInteger count = [urls count];
    const char **filelist = (const char **)SDL_calloc(count + 1, sizeof(char *));
    if (!filelist) {
        [self cleanupTempExport];
        [UIKit_ActiveDialogDelegates() removeObject:self];
        if (cb) {
            cb(ud, NULL, -1);
        }
        return;
    }

    NSUInteger out_idx = 0;
    for (NSUInteger i = 0; i < count; ++i) {
        NSURL *url = urls[i];
        BOOL scoped = [url startAccessingSecurityScopedResource];
        NSString *path = [url path];
        if (!path || [path length] == 0) {
            path = [url absoluteString];
        }
        if (path) {
            const char *utf8 = [path UTF8String];
            if (utf8) {
                char *copy = SDL_strdup(utf8);
                if (copy) {
                    filelist[out_idx++] = copy;
                }
            }
        }
        if (scoped) {
            [url stopAccessingSecurityScopedResource];
        }
    }
    filelist[out_idx] = NULL;

    [self cleanupTempExport];
    [UIKit_ActiveDialogDelegates() removeObject:self];

    if (cb) {
        cb(ud, filelist, -1);
    }

    for (NSUInteger i = 0; i < out_idx; ++i) {
        SDL_free((void *)filelist[i]);
    }
    SDL_free((void *)filelist);
}

- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
    (void)controller;
    [self finishWithURLs:urls cancelled:NO];
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller
{
    (void)controller;
    [self finishWithURLs:nil cancelled:YES];
}

@end

static void UIKit_AddFilterExtensions(NSMutableArray *types, const char *pattern_ptr)
{
    if (!pattern_ptr || !*pattern_ptr) {
        return;
    }
    const char *dot = SDL_strrchr(pattern_ptr, '.');
    const char *ext = dot ? (dot + 1) : pattern_ptr;
    if (!*ext || SDL_strcmp(ext, "*") == 0) {
        return;
    }
    NSString *extstr = [NSString stringWithUTF8String:ext];
    if (!extstr) {
        return;
    }
    if (@available(iOS 14.0, *)) {
        UTType *ut = [UTType typeWithFilenameExtension:extstr];
        if (ut) {
            [types addObject:ut];
        }
    }
}

static NSArray *UIKit_BuildContentTypes(SDL_FileDialogType type, const SDL_DialogFileFilter *filters, int nfilters)
{
    if (@available(iOS 14.0, *)) {
        if (type == SDL_FILEDIALOG_OPENFOLDER) {
            UTType *folder = UTTypeFolder;
            return folder ? @[ folder ] : @[];
        }
        NSMutableArray *types = [[NSMutableArray alloc] init];
        bool has_wildcard = false;
        if (filters && nfilters > 0) {
            for (int i = 0; i < nfilters; ++i) {
                char *copy = SDL_strdup(filters[i].pattern ? filters[i].pattern : "");
                if (!copy) {
                    continue;
                }
                char *seg = copy;
                for (char *c = copy; *c; ++c) {
                    if (*c == ';') {
                        *c = '\0';
                        UIKit_AddFilterExtensions(types, seg);
                        seg = c + 1;
                    } else if (*c == '*') {
                        has_wildcard = true;
                    }
                }
                UIKit_AddFilterExtensions(types, seg);
                SDL_free(copy);
            }
        }
        if (has_wildcard || [types count] == 0) {
            UTType *item = UTTypeItem;
            return item ? @[ item ] : @[];
        }
        return types;
    }
    return @[];
}

static UIViewController *UIKit_FindPresentingViewController(SDL_Window *window)
{
    UIWindow *uiwindow = nil;
    if (window) {
        SDL_PropertiesID wprops = SDL_GetWindowProperties(window);
        if (wprops) {
            uiwindow = (__bridge UIWindow *)SDL_GetPointerProperty(wprops, SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
        }
    }
    if (!uiwindow) {
        if (@available(iOS 13.0, *)) {
            UIApplication *app = [UIApplication sharedApplication];
            for (UIScene *scene in app.connectedScenes) {
                if ([scene isKindOfClass:[UIWindowScene class]]) {
                    UIWindowScene *wscene = (UIWindowScene *)scene;
                    for (UIWindow *cand in wscene.windows) {
                        if (!cand.hidden && cand.rootViewController) {
                            uiwindow = cand;
                            break;
                        }
                    }
                    if (uiwindow) {
                        break;
                    }
                }
            }
        }
    }
    UIViewController *vc = uiwindow ? uiwindow.rootViewController : nil;
    while (vc && vc.presentedViewController) {
        vc = vc.presentedViewController;
    }
    return vc;
}

static void UIKit_PresentFileDialog(SDL_FileDialogType type, SDL_DialogFileCallback callback, void *userdata,
                                    SDL_Window *window, const SDL_DialogFileFilter *filters, int nfilters,
                                    bool allow_many, const char *default_location)
{
    @autoreleasepool {
        UIViewController *presenter = UIKit_FindPresentingViewController(window);
        if (!presenter) {
            SDL_SetError("No active UIKit view controller available to present file dialog");
            callback(userdata, NULL, -1);
            return;
        }

        SDL_UIKitDocumentPickerDelegate *delegate = [[SDL_UIKitDocumentPickerDelegate alloc] init];
        delegate.callback = callback;
        delegate.userdata = userdata;
        delegate.finished = NO;

        UIDocumentPickerViewController *picker = nil;
        if (@available(iOS 14.0, *)) {
            if (type == SDL_FILEDIALOG_SAVEFILE) {
                const char *fname = "untitled";
                if (default_location && *default_location) {
                    const char *slash = SDL_strrchr(default_location, '/');
                    if (slash && slash[1] != '\0') {
                        fname = slash + 1;
                    } else if (!slash) {
                        fname = default_location;
                    }
                }
                if (SDL_strcmp(fname, ".") == 0 || SDL_strcmp(fname, "..") == 0) {
                    fname = "untitled";
                }
                NSString *tempDir = NSTemporaryDirectory();
                NSString *tempPath = [tempDir stringByAppendingPathComponent:[NSString stringWithUTF8String:fname]];
                const char *temp_cpath = [tempPath UTF8String];
                if (temp_cpath) {
                    SDL_IOStream *io = SDL_IOFromFile(temp_cpath, "wb");
                    if (io) {
                        SDL_CloseIO(io);
                        delegate.tempExportPath = tempPath;
                        NSURL *exportURL = [NSURL fileURLWithPath:tempPath];
                        picker = [[UIDocumentPickerViewController alloc] initForExportingURLs:@[ exportURL ] asCopy:YES];
                    }
                }
            } else {
                NSArray *contentTypes = UIKit_BuildContentTypes(type, filters, nfilters);
                picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:contentTypes];
                picker.allowsMultipleSelection = allow_many ? YES : NO;
            }
        }

        if (!picker) {
            [delegate cleanupTempExport];
            SDL_SetError("Failed to create UIDocumentPickerViewController");
            callback(userdata, NULL, -1);
            return;
        }

        if (default_location && *default_location && type != SDL_FILEDIALOG_SAVEFILE) {
            if (@available(iOS 13.0, *)) {
                NSURL *dirURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:default_location]];
                if (dirURL) {
                    picker.directoryURL = dirURL;
                }
            }
        }

        picker.delegate = delegate;
        [UIKit_ActiveDialogDelegates() addObject:delegate];
        [presenter presentViewController:picker animated:YES completion:nil];
    }
}

void SDL_SYS_ShowFileDialogWithProperties(SDL_FileDialogType type, SDL_DialogFileCallback callback, void *userdata, SDL_PropertiesID props)
{
    SDL_Window *window = SDL_GetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, NULL);
    SDL_DialogFileFilter *filters = SDL_GetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, NULL);
    int nfilters = (int)SDL_GetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 0);
    bool allow_many = SDL_GetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, false);
    const char *default_location = SDL_GetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, NULL);

    if (filters) {
        const char *msg = validate_filters(filters, nfilters);
        if (msg) {
            SDL_SetError("%s", msg);
            callback(userdata, NULL, -1);
            return;
        }
    }

    UIKit_PresentFileDialog(type, callback, userdata, window, filters, nfilters, allow_many, default_location);
}

#endif /* (SDL_PLATFORM_IOS || SDL_PLATFORM_VISIONOS) && !SDL_PLATFORM_TVOS */
