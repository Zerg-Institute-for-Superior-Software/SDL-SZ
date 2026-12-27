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
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#ifdef SDL_VIDEO_DRIVER_COCOA

#if !__has_feature(objc_arc)
#error SDL must be built with Objective-C ARC (automatic reference counting) enabled
#endif

#include "SDL_cocoavideo.h"
#include "SDL_cocoavulkan.h"
#include "SDL_cocoawgpu.h"
#include "SDL_cocoametalview.h"
#include "SDL_cocoaopengles.h"
#include "SDL_cocoamessagebox.h"
#include "SDL_cocoashape.h"

#include "../../events/SDL_keyboard_c.h"
#include "../../events/SDL_mouse_c.h"

@implementation SDL_CocoaVideoData

@end

// Initialization/Query functions
static bool Cocoa_VideoInit(SDL_VideoDevice *_this);
static void Cocoa_VideoQuit(SDL_VideoDevice *_this);
static bool Cocoa_GetSystemPreference(SDL_SystemPreference preference);
static bool Cocoa_GetSystemAccentColor(SDL_Color *color);
static float Cocoa_GetSystemTextScale(void);
static float Cocoa_GetSystemCursorScale(void);

// Cocoa driver bootstrap functions

static void Cocoa_DeleteDevice(SDL_VideoDevice *device)
{
    @autoreleasepool {
        CFBridgingRelease(device->internal);
        SDL_free(device);
    }
}

static SDL_VideoDevice *Cocoa_CreateDevice(void)
{
    @autoreleasepool {
        SDL_VideoDevice *device;
        SDL_CocoaVideoData *data;

        if (![NSThread isMainThread]) {
            return NULL;  // this doesn't SDL_SetError() because SDL_InitVideo is just going to overwrite it.
        }

        Cocoa_RegisterApp();

        // Initialize all variables that we clean on shutdown
        device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(SDL_VideoDevice));
        if (device) {
            data = [[SDL_CocoaVideoData alloc] init];
        } else {
            data = nil;
        }
        if (!data) {
            SDL_free(device);
            return NULL;
        }
        device->internal = (SDL_VideoData *)CFBridgingRetain(data);
        device->system_theme = Cocoa_GetSystemTheme();

        // Set the function pointers
        device->VideoInit = Cocoa_VideoInit;
        device->VideoQuit = Cocoa_VideoQuit;
        device->GetDisplayBounds = Cocoa_GetDisplayBounds;
        device->GetDisplayUsableBounds = Cocoa_GetDisplayUsableBounds;
        device->GetDisplayModes = Cocoa_GetDisplayModes;
        device->SetDisplayMode = Cocoa_SetDisplayMode;
        device->PumpEvents = Cocoa_PumpEvents;
        device->WaitEventTimeout = Cocoa_WaitEventTimeout;
        device->SendWakeupEvent = Cocoa_SendWakeupEvent;
        device->SuspendScreenSaver = Cocoa_SuspendScreenSaver;

        device->CreateSDLWindow = Cocoa_CreateWindow;
        device->SetWindowTitle = Cocoa_SetWindowTitle;
        device->SetWindowIcon = Cocoa_SetWindowIcon;
        device->SetWindowPosition = Cocoa_SetWindowPosition;
        device->SetWindowSize = Cocoa_SetWindowSize;
        device->SetWindowMinimumSize = Cocoa_SetWindowMinimumSize;
        device->SetWindowMaximumSize = Cocoa_SetWindowMaximumSize;
        device->SetWindowAspectRatio = Cocoa_SetWindowAspectRatio;
        device->SetWindowOpacity = Cocoa_SetWindowOpacity;
        device->SetWindowMousePassthrough = Cocoa_SetWindowMousePassthrough;
        device->GetWindowSizeInPixels = Cocoa_GetWindowSizeInPixels;
        device->ShowWindow = Cocoa_ShowWindow;
        device->HideWindow = Cocoa_HideWindow;
        device->RaiseWindow = Cocoa_RaiseWindow;
        device->MaximizeWindow = Cocoa_MaximizeWindow;
        device->MinimizeWindow = Cocoa_MinimizeWindow;
        device->RestoreWindow = Cocoa_RestoreWindow;
        device->SetWindowBordered = Cocoa_SetWindowBordered;
        device->SetWindowResizable = Cocoa_SetWindowResizable;
        device->SetWindowAlwaysOnTop = Cocoa_SetWindowAlwaysOnTop;
        device->SetWindowFullscreen = Cocoa_SetWindowFullscreen;
        device->GetWindowICCProfile = Cocoa_GetWindowICCProfile;
        device->GetDisplayForWindow = Cocoa_GetDisplayForWindow;
        device->SetWindowMouseRect = Cocoa_SetWindowMouseRect;
        device->SetWindowMouseGrab = Cocoa_SetWindowMouseGrab;
        device->SetWindowKeyboardGrab = Cocoa_SetWindowKeyboardGrab;
        device->DestroyWindow = Cocoa_DestroyWindow;
        device->SetWindowHitTest = Cocoa_SetWindowHitTest;
        device->AcceptDragAndDrop = Cocoa_AcceptDragAndDrop;
        device->UpdateWindowShape = Cocoa_UpdateWindowShape;
        device->FlashWindow = Cocoa_FlashWindow;
        device->SetWindowFocusable = Cocoa_SetWindowFocusable;
        device->SetWindowParent = Cocoa_SetWindowParent;
        device->SetWindowModal = Cocoa_SetWindowModal;
        device->SyncWindow = Cocoa_SyncWindow;

#ifdef SDL_VIDEO_OPENGL_CGL
        device->GL_LoadLibrary = Cocoa_GL_LoadLibrary;
        device->GL_GetProcAddress = Cocoa_GL_GetProcAddress;
        device->GL_UnloadLibrary = Cocoa_GL_UnloadLibrary;
        device->GL_CreateContext = Cocoa_GL_CreateContext;
        device->GL_MakeCurrent = Cocoa_GL_MakeCurrent;
        device->GL_SetSwapInterval = Cocoa_GL_SetSwapInterval;
        device->GL_GetSwapInterval = Cocoa_GL_GetSwapInterval;
        device->GL_SwapWindow = Cocoa_GL_SwapWindow;
        device->GL_DestroyContext = Cocoa_GL_DestroyContext;
        device->GL_GetEGLSurface = NULL;
#endif
#ifdef SDL_VIDEO_OPENGL_EGL
#ifdef SDL_VIDEO_OPENGL_CGL
        if (SDL_GetHintBoolean(SDL_HINT_VIDEO_FORCE_EGL, false)) {
#endif
            device->GL_LoadLibrary = Cocoa_GLES_LoadLibrary;
            device->GL_GetProcAddress = Cocoa_GLES_GetProcAddress;
            device->GL_UnloadLibrary = Cocoa_GLES_UnloadLibrary;
            device->GL_CreateContext = Cocoa_GLES_CreateContext;
            device->GL_MakeCurrent = Cocoa_GLES_MakeCurrent;
            device->GL_SetSwapInterval = Cocoa_GLES_SetSwapInterval;
            device->GL_GetSwapInterval = Cocoa_GLES_GetSwapInterval;
            device->GL_SwapWindow = Cocoa_GLES_SwapWindow;
            device->GL_DestroyContext = Cocoa_GLES_DestroyContext;
            device->GL_GetEGLSurface = Cocoa_GLES_GetEGLSurface;
#ifdef SDL_VIDEO_OPENGL_CGL
        }
#endif
#endif

#ifdef SDL_VIDEO_VULKAN
        device->Vulkan_LoadLibrary = Cocoa_Vulkan_LoadLibrary;
        device->Vulkan_UnloadLibrary = Cocoa_Vulkan_UnloadLibrary;
        device->Vulkan_GetInstanceExtensions = Cocoa_Vulkan_GetInstanceExtensions;
        device->Vulkan_CreateSurface = Cocoa_Vulkan_CreateSurface;
        device->Vulkan_DestroySurface = Cocoa_Vulkan_DestroySurface;
#endif

#ifdef SDL_VIDEO_METAL
        device->Metal_CreateView = Cocoa_Metal_CreateView;
        device->Metal_DestroyView = Cocoa_Metal_DestroyView;
        device->Metal_GetLayer = Cocoa_Metal_GetLayer;
#endif

#ifdef SDL_VIDEO_WEBGPU
        device->WGPU_CreateSurface = Cocoa_WGPU_CreateSurface;
        device->WGPU_DestroySurface = Cocoa_WGPU_DestroySurface;
#endif

        device->StartTextInput = Cocoa_StartTextInput;
        device->StopTextInput = Cocoa_StopTextInput;
        device->UpdateTextInputArea = Cocoa_UpdateTextInputArea;

        device->RefreshClipboardMimeTypes = Cocoa_RefreshClipboardMimeTypes;
        device->SetClipboardData = Cocoa_SetClipboardData;
        device->GetClipboardData = Cocoa_GetClipboardData;
        device->HasClipboardData = Cocoa_HasClipboardData;

        device->free = Cocoa_DeleteDevice;

        device->device_caps = VIDEO_DEVICE_CAPS_HAS_POPUP_WINDOW_SUPPORT |
                              VIDEO_DEVICE_CAPS_SENDS_FULLSCREEN_DIMENSIONS;

        device->GetSystemPreference = Cocoa_GetSystemPreference;
        device->GetSystemAccentColor = Cocoa_GetSystemAccentColor;
        device->GetSystemTextScale = Cocoa_GetSystemTextScale;
        device->GetSystemCursorScale = Cocoa_GetSystemCursorScale;
        device->CreateMenuBar = Cocoa_CreateMenuBar;
        device->SetWindowMenuBar = Cocoa_SetWindowMenuBar;
        device->CreateMenuItemAt = Cocoa_CreateMenuItemAt;
        device->SetMenuItemLabel = Cocoa_SetMenuItemLabel;
        device->SetMenuItemChecked = Cocoa_SetMenuItemChecked;
        device->SetMenuItemEnabled = Cocoa_SetMenuItemEnabled;
        device->DestroyMenuItem = Cocoa_DestroyMenuItem;
        return device;
    }
}

VideoBootStrap COCOA_bootstrap = {
    "cocoa", "SDL Cocoa video driver",
    Cocoa_CreateDevice,
    Cocoa_ShowMessageBox,
    false
};

static bool Cocoa_VideoInit(SDL_VideoDevice *_this)
{
    @autoreleasepool {
        SDL_CocoaVideoData *data = (__bridge SDL_CocoaVideoData *)_this->internal;

        Cocoa_InitModes(_this);
        Cocoa_InitKeyboard(_this);
        if (!Cocoa_InitMouse(_this)) {
            return false;
        }
        if (!Cocoa_InitPen(_this)) {
            return false;
        }

        // Initialize GCMouse for raw input on macOS 11.0+
        Cocoa_InitGCMouse();

        // Add default keyboard and mouse if GCMouse didn't provide any
        SDL_AddKeyboard(SDL_DEFAULT_KEYBOARD_ID, NULL);
        if (!Cocoa_HasGCMouse()) {
            SDL_AddMouse(SDL_DEFAULT_MOUSE_ID, NULL);
        }

        data.allow_spaces = SDL_GetHintBoolean(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, true);
        data.trackpad_is_touch_only = SDL_GetHintBoolean(SDL_HINT_TRACKPAD_IS_TOUCH_ONLY, false);
        SDL_AddHintCallback(SDL_HINT_VIDEO_MAC_FULLSCREEN_MENU_VISIBILITY, Cocoa_MenuVisibilityCallback, NULL);

        data.swaplock = SDL_CreateMutex();
        if (!data.swaplock) {
            return false;
        }

        return true;
    }
}

void Cocoa_VideoQuit(SDL_VideoDevice *_this)
{
    @autoreleasepool {
        SDL_CocoaVideoData *data = (__bridge SDL_CocoaVideoData *)_this->internal;

        // Run the CFRunLoop a little, so last-minute window animations can run, etc, but we hopefully don't change any significant state.
        // This needs to run multiple times over a time period, it's not enough to give it a longer timeout and use "false" for returnAfterSourceHandled.
        const Uint64 start = SDL_GetTicks();
        do {
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.0, false);
        } while ((SDL_GetTicks() - start) <= 20);

        Cocoa_QuitModes(_this);
        Cocoa_QuitKeyboard(_this);
        Cocoa_QuitGCMouse();
        Cocoa_QuitMouse(_this);
        Cocoa_QuitPen(_this);
        if (data.has_saved_default_menu) {
            [NSApp setMainMenu:data.default_main_menu];
            data.default_main_menu = nil;
            data.has_saved_default_menu = false;
        }
        SDL_DestroyMutex(data.swaplock);
        data.swaplock = NULL;
    }
}

// This function assumes that it's called from within an autorelease pool
SDL_SystemTheme Cocoa_GetSystemTheme(void)
{
    if (@available(macOS 10.14, *)) {
        NSAppearance *appearance = [[NSApplication sharedApplication] effectiveAppearance];

        if ([appearance.name containsString: @"Dark"]) {
            return SDL_SYSTEM_THEME_DARK;
        }
    }
    return SDL_SYSTEM_THEME_LIGHT;
}

static bool Cocoa_GetSystemPreference(SDL_SystemPreference preference)
{
    @autoreleasepool {
        switch (preference) {
        case SDL_SYSTEM_PREFERENCE_REDUCED_MOTION:
            return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion] != NO;
        case SDL_SYSTEM_PREFERENCE_REDUCED_TRANSPARENCY:
            return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency] != NO;
        case SDL_SYSTEM_PREFERENCE_HIGH_CONTRAST:
            return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast] != NO;
        case SDL_SYSTEM_PREFERENCE_COLORBLIND:
            return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldDifferentiateWithoutColor] != NO;
        case SDL_SYSTEM_PREFERENCE_PERSIST_SCROLLBARS: {
            NSString *val = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleShowScrollBars"];
            return val != nil && [val isEqualToString:@"Always"];
        }
        case SDL_SYSTEM_PREFERENCE_SCREEN_READER:
            return [[NSWorkspace sharedWorkspace] isVoiceOverEnabled] != NO;
        default:
            return SDL_Unsupported();
        }
    }
}

static bool Cocoa_GetSystemAccentColor(SDL_Color *color)
{
    if (!color) {
        return SDL_InvalidParamError("color");
    }

    @autoreleasepool {
        if (@available(macOS 10.14, *)) {
            NSColor *accent = [NSColor controlAccentColor];
            NSColor *rgbAccent = accent ? [accent colorUsingColorSpace:[NSColorSpace deviceRGBColorSpace]] : nil;
            if (!rgbAccent) {
                return SDL_Unsupported();
            }

            CGFloat r = 0.0, g = 0.0, b = 0.0, a = 1.0;
            [rgbAccent getRed:&r green:&g blue:&b alpha:&a];
            color->r = (Uint8)(SDL_clamp(r, 0.0, 1.0) * 255.0 + 0.5);
            color->g = (Uint8)(SDL_clamp(g, 0.0, 1.0) * 255.0 + 0.5);
            color->b = (Uint8)(SDL_clamp(b, 0.0, 1.0) * 255.0 + 0.5);
            color->a = (Uint8)(SDL_clamp(a, 0.0, 1.0) * 255.0 + 0.5);
            return true;
        }
        return SDL_Unsupported();
    }
}

static float Cocoa_GetSystemTextScale(void)
{
    return 1.0f;
}

static float Cocoa_GetSystemCursorScale(void)
{
    return 1.0f;
}

@implementation SDL_CocoaPlatformMenuData

- (void)cocoaMenuItemClicked:(id)sender
{
    (void)sender;
    if (menu_item && ![menu_item isEnabled]) {
        return;
    }
    const SDL_EventType ev_type = (item_type == SDL_MENUITEM_CHECKABLE)
                                      ? SDL_EVENT_MENU_CHECKABLE_CLICKED
                                      : SDL_EVENT_MENU_BUTTON_CLICKED;
    if (SDL_EventEnabled(ev_type)) {
        SDL_Event event;
        SDL_zero(event);
        event.type = ev_type;
        event.menu.timestamp = 0;
        event.menu.user_event_type = user_event_type;
        event.menu.windowID = (menu_bar && menu_bar->window) ? menu_bar->window->id : 0;
        SDL_PushEvent(&event);
    }
}

@end

bool Cocoa_CreateMenuBar(SDL_MenuBar *menu_bar)
{
    @autoreleasepool {
        SDL_MenuItem *app_menu = (SDL_MenuItem *)SDL_calloc(1, sizeof(SDL_MenuItem));
        if (!app_menu) {
            return false;
        }
        app_menu->common.type = SDL_MENUITEM_SUBMENU;
        app_menu->common.enabled = true;
        app_menu->common.parent = (SDL_MenuItem *)menu_bar;
        app_menu->common.menu_bar = menu_bar;

        SDL_CocoaPlatformMenuData *bar_data = [SDL_CocoaPlatformMenuData new];
        bar_data->menu_bar = menu_bar;
        bar_data->item_type = SDL_MENUITEM_MENUBAR;
        bar_data->menu = [NSMenu new];
        [bar_data->menu setAutoenablesItems:NO];

        SDL_CocoaPlatformMenuData *app_data = [SDL_CocoaPlatformMenuData new];
        app_data->menu_bar = menu_bar;
        app_data->item_type = SDL_MENUITEM_SUBMENU;
        app_data->menu = [NSMenu new];
        app_data->menu_item = [[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];
        [app_data->menu setAutoenablesItems:NO];
        [app_data->menu_item setSubmenu:app_data->menu];
        [bar_data->menu addItem:app_data->menu_item];

        app_menu->common.platform_data = (void *)CFBridgingRetain(app_data);
        menu_bar->common.item_common.platform_data = (void *)CFBridgingRetain(bar_data);
        menu_bar->app_menu = app_menu;
        return true;
    }
}

bool Cocoa_SetWindowMenuBar(SDL_Window *window, SDL_MenuBar *menu_bar)
{
    @autoreleasepool {
        if (!window) {
            return SDL_InvalidParamError("window");
        }
        SDL_VideoDevice *device = SDL_GetVideoDevice();
        SDL_CocoaVideoData *vdata = (device && device->internal) ? (__bridge SDL_CocoaVideoData *)device->internal : nil;
        if (menu_bar == NULL) {
            if (window->flags & SDL_WINDOW_INPUT_FOCUS) {
                [NSApp setMainMenu:(vdata && vdata.has_saved_default_menu) ? vdata.default_main_menu : nil];
            }
            return true;
        }
        if (!(window->flags & SDL_WINDOW_INPUT_FOCUS)) {
            return true;
        }
        SDL_CocoaPlatformMenuData *bar_data = (__bridge SDL_CocoaPlatformMenuData *)menu_bar->common.item_common.platform_data;
        if (!bar_data) {
            return SDL_SetError("Invalid Cocoa menu bar data");
        }
        if (vdata && !vdata.has_saved_default_menu) {
            vdata.default_main_menu = [NSApp mainMenu];
            vdata.has_saved_default_menu = true;
        }
        [NSApp setMainMenu:bar_data->menu];
        return true;
    }
}

bool Cocoa_CreateMenuItemAt(SDL_MenuItem *menu_item, size_t index, const char *name, Uint16 event_type)
{
    @autoreleasepool {
        if (menu_item->common.parent->common.type == SDL_MENUITEM_MENUBAR &&
            menu_item->common.type != SDL_MENUITEM_SUBMENU) {
            return SDL_SetError("Top-level menu bar items on macOS must be submenus");
        }

        SDL_CocoaPlatformMenuData *parent_data = (__bridge SDL_CocoaPlatformMenuData *)menu_item->common.parent->common.platform_data;
        if (!parent_data || !parent_data->menu) {
            return SDL_SetError("Invalid Cocoa parent menu");
        }

        NSString *name_ns = [NSString stringWithUTF8String:name];
        if (!name_ns) {
            name_ns = @"";
        }

        SDL_CocoaPlatformMenuData *item_data = [SDL_CocoaPlatformMenuData new];
        item_data->menu_bar = menu_item->common.menu_bar;
        item_data->item_type = menu_item->common.type;
        item_data->user_event_type = event_type;

        // Offset index by +1 on top-level menu bar to preserve app_menu at index 0.
        NSInteger ns_index = (NSInteger)index;
        if (menu_item->common.parent->common.type == SDL_MENUITEM_MENUBAR &&
            menu_item->common.parent->menu_bar.app_menu != NULL) {
            ns_index += 1;
        }
        const NSInteger max_idx = [parent_data->menu numberOfItems];
        if (ns_index > max_idx) {
            ns_index = max_idx;
        }

        if (menu_item->common.type == SDL_MENUITEM_SUBMENU) {
            item_data->menu = [[NSMenu alloc] initWithTitle:name_ns];
            [item_data->menu setAutoenablesItems:NO];
            item_data->menu_item = [[NSMenuItem alloc] initWithTitle:name_ns action:nil keyEquivalent:@""];
            [item_data->menu_item setSubmenu:item_data->menu];
            [parent_data->menu insertItem:item_data->menu_item atIndex:ns_index];
        } else {
            item_data->menu_item = [[NSMenuItem alloc] initWithTitle:name_ns
                                                              action:@selector(cocoaMenuItemClicked:)
                                                       keyEquivalent:@""];
            [item_data->menu_item setTarget:item_data];
            [item_data->menu_item setEnabled:YES];
            [parent_data->menu insertItem:item_data->menu_item atIndex:ns_index];
        }

        menu_item->common.platform_data = (void *)CFBridgingRetain(item_data);
        return true;
    }
}

bool Cocoa_SetMenuItemLabel(SDL_MenuItem *menu_item, const char *label)
{
    @autoreleasepool {
        SDL_CocoaPlatformMenuData *item_data = (__bridge SDL_CocoaPlatformMenuData *)menu_item->common.platform_data;
        if (!item_data || !item_data->menu_item) {
            return SDL_SetError("Invalid Cocoa menu item");
        }
        NSString *label_ns = [NSString stringWithUTF8String:label];
        if (!label_ns) {
            label_ns = @"";
        }
        [item_data->menu_item setTitle:label_ns];
        if (item_data->menu) {
            [item_data->menu setTitle:label_ns];
        }
        return true;
    }
}

bool Cocoa_SetMenuItemChecked(SDL_MenuItem *menu_item, bool checked)
{
    @autoreleasepool {
        SDL_CocoaPlatformMenuData *item_data = (__bridge SDL_CocoaPlatformMenuData *)menu_item->common.platform_data;
        if (!item_data || !item_data->menu_item) {
            return SDL_SetError("Invalid Cocoa menu item");
        }
        [item_data->menu_item setState:(checked ? NSControlStateValueOn : NSControlStateValueOff)];
        if (item_data->menu_item.menu) {
            [item_data->menu_item.menu update];
        }
        return true;
    }
}

bool Cocoa_SetMenuItemEnabled(SDL_MenuItem *menu_item, bool enabled)
{
    @autoreleasepool {
        SDL_CocoaPlatformMenuData *item_data = (__bridge SDL_CocoaPlatformMenuData *)menu_item->common.platform_data;
        if (!item_data || !item_data->menu_item) {
            return SDL_SetError("Invalid Cocoa menu item");
        }
        [item_data->menu_item setEnabled:(enabled ? YES : NO)];
        if (item_data->menu_item.menu) {
            [item_data->menu_item.menu update];
        }
        return true;
    }
}

bool Cocoa_DestroyMenuItem(SDL_MenuItem *menu_item)
{
    @autoreleasepool {
        if (menu_item->common.type == SDL_MENUITEM_MENUBAR && menu_item->menu_bar.app_menu) {
            SDL_MenuItem *app_menu = menu_item->menu_bar.app_menu;
            (void)SDL_DestroyMenuItem(app_menu);
            if (app_menu->common.platform_data) {
                SDL_CocoaPlatformMenuData *app_data = CFBridgingRelease(app_menu->common.platform_data);
                app_menu->common.platform_data = NULL;
                if (menu_item->common.platform_data && app_data->menu_item) {
                    SDL_CocoaPlatformMenuData *bar_data = (__bridge SDL_CocoaPlatformMenuData *)menu_item->common.platform_data;
                    if (bar_data->menu && [bar_data->menu indexOfItem:app_data->menu_item] != -1) {
                        [bar_data->menu removeItem:app_data->menu_item];
                    }
                }
            }
            SDL_free(app_menu->common.label);
            SDL_free(app_menu);
            menu_item->menu_bar.app_menu = NULL;
        }

        if (menu_item->common.platform_data) {
            SDL_CocoaPlatformMenuData *item_data = CFBridgingRelease(menu_item->common.platform_data);
            menu_item->common.platform_data = NULL;
            item_data->menu_bar = NULL;
            if (item_data->menu_item) {
                [item_data->menu_item setTarget:nil];
                [item_data->menu_item setAction:nil];
            }
            if (menu_item->common.parent && menu_item->common.parent->common.platform_data && item_data->menu_item) {
                SDL_CocoaPlatformMenuData *parent_data = (__bridge SDL_CocoaPlatformMenuData *)menu_item->common.parent->common.platform_data;
                if (parent_data->menu && [parent_data->menu indexOfItem:item_data->menu_item] != -1) {
                    [parent_data->menu removeItem:item_data->menu_item];
                }
            }
        }

        return true;
    }
}

/*
 * macOS log support.
 *
 * This doesn't really have anything to do with the interfaces of the SDL video
 *  subsystem, but we need to stuff this into an Objective-C source code file.
 *
 * NOTE: This is copypasted in src/video/uikit/SDL_uikitvideo.m! Be sure both
 *  versions remain identical!
 */

void SDL_NSLog(const char *prefix, const char *text)
{
    @autoreleasepool {
        NSString *nsText = [NSString stringWithUTF8String:text];
        if (prefix && *prefix) {
            NSString *nsPrefix = [NSString stringWithUTF8String:prefix];
            NSLog(@"%@%@", nsPrefix, nsText);
        } else {
            NSLog(@"%@", nsText);
        }
    }
}

#endif // SDL_VIDEO_DRIVER_COCOA
