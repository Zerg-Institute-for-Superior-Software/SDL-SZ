/*
 * Regression tests for the native menu bar API (PR #215 / Issue #83).
 */

#include <SDL3/SDL.h>

#ifdef SDL_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define ASSERT_TRUE(cond)                                                          \
    do {                                                                           \
        if (!(cond)) {                                                             \
            SDL_LogError(SDL_LOG_CATEGORY_TEST, "FAIL %s:%d: %s (err=%s)",         \
                         __FILE__, __LINE__, #cond, SDL_GetError());               \
            return 1;                                                              \
        }                                                                          \
    } while (0)

static int test_dummy_driver_and_validation(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

    SDL_Window *win = SDL_CreateWindow("MenuDummy", 160, 120, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(win != NULL);

    /* Dummy video driver does not support native menu bars. */
    ASSERT_TRUE(SDL_CreateMenuBar() == NULL);
    ASSERT_TRUE(SDL_GetWindowMenuBar(win) == NULL);
    ASSERT_TRUE(!SDL_SetWindowMenuBar(win, NULL));

    /* NULL and invalid parameter validation across all 17 menu functions. */
    bool out_checked = true;
    bool out_enabled = true;
    ASSERT_TRUE(SDL_GetWindowMenuBar(NULL) == NULL);
    ASSERT_TRUE(!SDL_SetWindowMenuBar(NULL, NULL));
    ASSERT_TRUE(SDL_CreateMenuItem(NULL, "A", SDL_MENUITEM_BUTTON, 1) == NULL);
    ASSERT_TRUE(SDL_CreateMenuItemAt(NULL, 0, "A", SDL_MENUITEM_BUTTON, 1) == NULL);
    ASSERT_TRUE(SDL_GetMenuBarAppMenu(NULL) == NULL);
    ASSERT_TRUE(SDL_GetMenuChildItems(NULL) == -1);
    ASSERT_TRUE(SDL_GetMenuChildItem(NULL, 0) == NULL);
    ASSERT_TRUE(SDL_GetMenuItemLabel(NULL) == NULL);
    ASSERT_TRUE(!SDL_SetMenuItemLabel(NULL, "X"));
    ASSERT_TRUE(SDL_GetMenuItemType(NULL) == SDL_MENUITEM_INVALID);
    ASSERT_TRUE(SDL_GetMenuItemEventType(NULL) == -1);
    ASSERT_TRUE(!SDL_GetMenuItemChecked(NULL, &out_checked));
    ASSERT_TRUE(!SDL_GetMenuItemChecked(NULL, NULL));
    ASSERT_TRUE(!SDL_SetMenuItemChecked(NULL, true));
    ASSERT_TRUE(!SDL_GetMenuItemEnabled(NULL, &out_enabled));
    ASSERT_TRUE(!SDL_GetMenuItemEnabled(NULL, NULL));
    ASSERT_TRUE(!SDL_SetMenuItemEnabled(NULL, false));
    ASSERT_TRUE(!SDL_DestroyMenuItem(NULL));

    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

static int test_native_menubar_lifecycle_and_dispatch(void)
{
#ifdef SDL_PLATFORM_WINDOWS
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
#else
    /* On headless Linux/non-desktop drivers, native menu bars are unsupported; skip cleanly. */
    const char *driver = SDL_getenv("SDL_VIDEO_DRIVER");
    if (driver && (SDL_strcmp(driver, "dummy") == 0 || SDL_strcmp(driver, "offscreen") == 0)) {
        return 77;
    }
#endif

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("Skipping native menubar test (video init failed: %s)", SDL_GetError());
        return 77;
    }

    SDL_MenuItem *bar1 = SDL_CreateMenuBar();
    if (!bar1) {
        SDL_Log("Skipping native menubar test (unsupported on driver %s: %s)",
                SDL_GetCurrentVideoDriver(), SDL_GetError());
        SDL_Quit();
        return 77;
    }

    ASSERT_TRUE(SDL_GetMenuItemType(bar1) == SDL_MENUITEM_MENUBAR);
    ASSERT_TRUE(SDL_strcmp(SDL_GetMenuItemLabel(bar1), "") == 0);
    ASSERT_TRUE(SDL_GetMenuItemEventType(bar1) == -1);
    ASSERT_TRUE(!SDL_SetMenuItemLabel(bar1, "Invalid"));
    ASSERT_TRUE(!SDL_SetMenuItemEnabled(bar1, false));
    ASSERT_TRUE(SDL_GetMenuChildItems(bar1) == 0);

    /* Reject invalid child creations. */
    ASSERT_TRUE(SDL_CreateMenuItem(bar1, "BadCheck", SDL_MENUITEM_CHECKABLE, 10) == NULL);
    ASSERT_TRUE(SDL_CreateMenuItem(bar1, NULL, SDL_MENUITEM_SUBMENU, 0) == NULL);
    ASSERT_TRUE(SDL_CreateMenuItem(bar1, "BadType", SDL_MENUITEM_INVALID, 0) == NULL);
    ASSERT_TRUE(SDL_CreateMenuItemAt(bar1, 1, "OutOfRange", SDL_MENUITEM_SUBMENU, 0) == NULL);

    /* Build submenus and insert at specific indices. */
    SDL_MenuItem *edit_menu = SDL_CreateMenuItem(bar1, "Edit", SDL_MENUITEM_SUBMENU, 0);
    ASSERT_TRUE(edit_menu != NULL);
    SDL_MenuItem *file_menu = SDL_CreateMenuItemAt(bar1, 0, "File", SDL_MENUITEM_SUBMENU, 0);
    ASSERT_TRUE(file_menu != NULL);
    SDL_MenuItem *empty_menu = SDL_CreateMenuItem(bar1, "Empty", SDL_MENUITEM_SUBMENU, 0);
    ASSERT_TRUE(empty_menu != NULL);

    ASSERT_TRUE(SDL_GetMenuChildItems(bar1) == 3);
    ASSERT_TRUE(SDL_GetMenuChildItem(bar1, 0) == file_menu);
    ASSERT_TRUE(SDL_GetMenuChildItem(bar1, 1) == edit_menu);
    ASSERT_TRUE(SDL_GetMenuChildItem(bar1, 2) == empty_menu);
    ASSERT_TRUE(SDL_GetMenuChildItem(bar1, 3) == NULL);

    /* Destroy an empty submenu (regression: must not dereference NULL children). */
    ASSERT_TRUE(SDL_DestroyMenuItem(empty_menu));
    ASSERT_TRUE(SDL_GetMenuChildItems(bar1) == 2);

    /* Populate File submenu: Open (101), Mid (102), Toggle (103). */
    SDL_MenuItem *open_btn = SDL_CreateMenuItem(file_menu, "Open", SDL_MENUITEM_BUTTON, 101);
    ASSERT_TRUE(open_btn != NULL);
    SDL_MenuItem *toggle_item = SDL_CreateMenuItem(file_menu, "Auto-Save", SDL_MENUITEM_CHECKABLE, 103);
    ASSERT_TRUE(toggle_item != NULL);
    SDL_MenuItem *mid_btn = SDL_CreateMenuItemAt(file_menu, 1, "Save", SDL_MENUITEM_BUTTON, 102);
    ASSERT_TRUE(mid_btn != NULL);

    /* Cannot add children under a button. */
    ASSERT_TRUE(SDL_CreateMenuItem(open_btn, "Invalid", SDL_MENUITEM_BUTTON, 104) == NULL);

    ASSERT_TRUE(SDL_GetMenuChildItems(file_menu) == 3);
    ASSERT_TRUE(SDL_GetMenuChildItem(file_menu, 0) == open_btn);
    ASSERT_TRUE(SDL_GetMenuChildItem(file_menu, 1) == mid_btn);
    ASSERT_TRUE(SDL_GetMenuChildItem(file_menu, 2) == toggle_item);
    ASSERT_TRUE(SDL_GetMenuItemEventType(open_btn) == 101);
    ASSERT_TRUE(SDL_GetMenuItemEventType(toggle_item) == 103);

    /* Label update including UTF-8. */
    ASSERT_TRUE(SDL_SetMenuItemLabel(edit_menu, "Editer - \xC3\x89" "dition"));
    ASSERT_TRUE(SDL_strcmp(SDL_GetMenuItemLabel(edit_menu), "Editer - \xC3\x89" "dition") == 0);

    /* Checked state out-param & type validation. */
    bool checked = true;
    ASSERT_TRUE(!SDL_GetMenuItemChecked(open_btn, &checked));
    ASSERT_TRUE(!SDL_GetMenuItemChecked(toggle_item, NULL));
    ASSERT_TRUE(SDL_GetMenuItemChecked(toggle_item, &checked));
    ASSERT_TRUE(checked == false);
    ASSERT_TRUE(SDL_SetMenuItemChecked(toggle_item, true));
    ASSERT_TRUE(SDL_GetMenuItemChecked(toggle_item, &checked));
    ASSERT_TRUE(checked == true);
    ASSERT_TRUE(SDL_SetMenuItemChecked(toggle_item, false));
    ASSERT_TRUE(SDL_GetMenuItemChecked(toggle_item, &checked));
    ASSERT_TRUE(checked == false);

    /* Enabled state out-param validation. */
    bool enabled = false;
    ASSERT_TRUE(!SDL_GetMenuItemEnabled(open_btn, NULL));
    ASSERT_TRUE(SDL_GetMenuItemEnabled(open_btn, &enabled));
    ASSERT_TRUE(enabled == true);
    ASSERT_TRUE(SDL_SetMenuItemEnabled(open_btn, false));
    ASSERT_TRUE(SDL_GetMenuItemEnabled(open_btn, &enabled));
    ASSERT_TRUE(enabled == false);
    ASSERT_TRUE(SDL_SetMenuItemEnabled(open_btn, true));
    ASSERT_TRUE(SDL_GetMenuItemEnabled(open_btn, &enabled));
    ASSERT_TRUE(enabled == true);

    /* Destroy non-first child (mid_btn) and verify num_children decrements cleanly. */
    ASSERT_TRUE(SDL_DestroyMenuItem(mid_btn));
    ASSERT_TRUE(SDL_GetMenuChildItems(file_menu) == 2);
    ASSERT_TRUE(SDL_GetMenuChildItem(file_menu, 0) == open_btn);
    ASSERT_TRUE(SDL_GetMenuChildItem(file_menu, 1) == toggle_item);

    /* Attach to win1, verify live native handle & event dispatch. */
    SDL_Window *win1 = SDL_CreateWindow("MenuWin1", 240, 160, SDL_WINDOW_HIDDEN);
    SDL_Window *win2 = SDL_CreateWindow("MenuWin2", 240, 160, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(win1 != NULL && win2 != NULL);

    /* Reject attaching a submenu as a window menu bar. */
    ASSERT_TRUE(!SDL_SetWindowMenuBar(win1, file_menu));

    ASSERT_TRUE(SDL_SetWindowMenuBar(win1, bar1));
    ASSERT_TRUE(SDL_GetWindowMenuBar(win1) == bar1);
    ASSERT_TRUE(SDL_GetWindowMenuBar(win2) == NULL);

#ifdef SDL_PLATFORM_WINDOWS
    {
        HWND hwnd1 = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win1),
                                                  SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
        ASSERT_TRUE(hwnd1 != NULL);
        HMENU hmenu1 = GetMenu(hwnd1);
        ASSERT_TRUE(hmenu1 != NULL);
        ASSERT_TRUE(GetMenuItemCount(hmenu1) == 2);

        /* Drain any pending window creation events first. */
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
        }

        /* Trigger button click (101), checkable click (103), and unknown command ID (9999). */
        SendMessageW(hwnd1, WM_COMMAND, MAKEWPARAM(101, 0), 0);
        SendMessageW(hwnd1, WM_COMMAND, MAKEWPARAM(103, 0), 0);
        SendMessageW(hwnd1, WM_COMMAND, MAKEWPARAM(9999, 0), 0);

        bool saw_button = false;
        bool saw_checkable = false;
        int unknown_menu_events = 0;
        const SDL_WindowID win1_id = SDL_GetWindowID(win1);

        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_MENU_BUTTON_CLICKED) {
                if (ev.menu.user_event_type == 101 && ev.menu.windowID == win1_id) {
                    saw_button = true;
                } else {
                    ++unknown_menu_events;
                }
            } else if (ev.type == SDL_EVENT_MENU_CHECKABLE_CLICKED) {
                if (ev.menu.user_event_type == 103 && ev.menu.windowID == win1_id) {
                    saw_checkable = true;
                } else {
                    ++unknown_menu_events;
                }
            }
        }

        ASSERT_TRUE(saw_button);
        ASSERT_TRUE(saw_checkable);
        ASSERT_TRUE(unknown_menu_events == 0);

        /* Disabled menu item MUST NOT dispatch click events even if WM_COMMAND arrives. */
        ASSERT_TRUE(SDL_SetMenuItemEnabled(open_btn, false));
        SendMessageW(hwnd1, WM_COMMAND, MAKEWPARAM(101, 0), 0);
        bool saw_disabled = false;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_MENU_BUTTON_CLICKED && ev.menu.user_event_type == 101) {
                saw_disabled = true;
            }
        }
        ASSERT_TRUE(!saw_disabled);
        ASSERT_TRUE(SDL_SetMenuItemEnabled(open_btn, true));
    }
#endif

    /* Move bar1 from win1 to win2 (auto-detaches from win1). */
    ASSERT_TRUE(SDL_SetWindowMenuBar(win2, bar1));
    ASSERT_TRUE(SDL_GetWindowMenuBar(win1) == NULL);
    ASSERT_TRUE(SDL_GetWindowMenuBar(win2) == bar1);

    /* Detach bar1 from win2. */
    ASSERT_TRUE(SDL_SetWindowMenuBar(win2, NULL));
    ASSERT_TRUE(SDL_GetWindowMenuBar(win2) == NULL);
#ifdef SDL_PLATFORM_WINDOWS
    {
        HWND hwnd2 = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win2),
                                                  SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
        ASSERT_TRUE(hwnd2 != NULL);
        ASSERT_TRUE(GetMenu(hwnd2) == NULL);
    }
#endif

    /* Attach bar2 to win1, then destroy bar2 directly while attached: must auto-detach safely. */
    SDL_MenuItem *bar2 = SDL_CreateMenuBar();
    ASSERT_TRUE(bar2 != NULL);
    SDL_MenuItem *sub2 = SDL_CreateMenuItem(bar2, "Help", SDL_MENUITEM_SUBMENU, 0);
    ASSERT_TRUE(sub2 != NULL);
    ASSERT_TRUE(SDL_CreateMenuItem(sub2, "About", SDL_MENUITEM_BUTTON, 201) != NULL);
    ASSERT_TRUE(SDL_SetWindowMenuBar(win1, bar2));
    ASSERT_TRUE(SDL_DestroyMenuItem(bar2));
    ASSERT_TRUE(SDL_GetWindowMenuBar(win1) == NULL);

    /* Stale destroyed menu bar handle must be rejected safely via SDL_ObjectValid without UAF. */
    ASSERT_TRUE(!SDL_SetWindowMenuBar(win1, bar2));
    ASSERT_TRUE(SDL_GetMenuBarAppMenu(bar2) == NULL);

    /* Attach bar1 to win2 so SDL_DestroyWindow(win2) owns and destroys bar1 cleanly. */
    ASSERT_TRUE(SDL_SetWindowMenuBar(win2, bar1));
    SDL_DestroyWindow(win1);
    SDL_DestroyWindow(win2);

    /* Leave an unattached menu bar alive to verify SDL_Quit() cleans it up with zero leaks. */
    SDL_MenuItem *bar_orphan = SDL_CreateMenuBar();
    ASSERT_TRUE(bar_orphan != NULL);
    ASSERT_TRUE(SDL_CreateMenuItem(bar_orphan, "Tools", SDL_MENUITEM_SUBMENU, 0) != NULL);

    SDL_Quit();
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        SDL_LogError(SDL_LOG_CATEGORY_TEST, "Usage: %s <case>", argv[0]);
        return 1;
    }

    if (SDL_strcmp(argv[1], "dummy_driver_and_validation") == 0) {
        return test_dummy_driver_and_validation();
    }
    if (SDL_strcmp(argv[1], "native_menubar_lifecycle_and_dispatch") == 0) {
        return test_native_menubar_lifecycle_and_dispatch();
    }

    SDL_LogError(SDL_LOG_CATEGORY_TEST, "Unknown test case: %s", argv[1]);
    return 1;
}
