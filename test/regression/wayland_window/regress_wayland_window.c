/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Windows and displays of the Wayland backend, driven by a compositor in this process */

#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>

#include "../../../src/video/SDL_sysvideo.h"
#include "compositor.h"
#include "regression.h"

/* Optional protocols, compiled into SDL */
extern const struct wl_interface wp_color_manager_v1_interface;
extern const struct wl_interface wp_viewporter_interface;
extern const struct wl_interface xdg_activation_v1_interface;
extern const struct wl_interface xdg_session_manager_v1_interface;
extern const struct wl_interface xdg_toplevel_icon_manager_v1_interface;
extern const struct wl_interface zxdg_output_manager_v1_interface;

/* libwayland doesn't free an object that is destroyed while an event with it is in a queue. Objects that wait
 * for an answer from the compositor aren't freed either when the connection ends. */
static bool objects_leak;

/* LeakSanitizer calls this, if the test is built with it. */
extern int __lsan_is_turned_off(void);

int __lsan_is_turned_off(void)
{
    return objects_leak;
}

static struct wl_display *get_display(void)
{
    return SDL_GetPointerProperty(SDL_GetGlobalProperties(), SDL_PROP_GLOBAL_VIDEO_WAYLAND_WL_DISPLAY_POINTER, NULL);
}

/* Returns when SDL has handled everything that the compositor has sent, and the compositor has handled all requests. */
static void settle(void)
{
    struct wl_display *display = get_display();
    struct wl_event_queue *queue = wl_display_create_queue(display);
    int i;

    for (i = 0; i < 3; ++i) {
        REQUIRE(wl_display_roundtrip_queue(display, queue) >= 0);
        SDL_PumpEvents();
    }
    wl_event_queue_destroy(queue);
}

/* Call this after the compositor has got its globals. */
static void start_video(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "wayland", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0", SDL_HINT_OVERRIDE);

    ConnectToCompositor();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("SDL_Init: %s\n", SDL_GetError());
        REQUIRE(!"SDL_Init() failed");
    }
    settle();
}

/* OpenGL windows don't need a graphics driver after this. */
static void use_fake_egl(void)
{
#ifndef SDL_VIDEO_OPENGL_EGL
    SKIP("SDL was built without EGL");
#endif
    SDL_SetHint(SDL_HINT_OPENGL_LIBRARY, FAKE_EGL);
    SDL_SetHint(SDL_HINT_EGL_LIBRARY, FAKE_EGL);
}

static void stop_video(void)
{
    settle();
    CHECK_INT(wl_display_get_error(get_display()), 0);
    SDL_Quit();
    StopCompositor();
}

static void draw(SDL_Window *window)
{
    REQUIRE(SDL_GetWindowSurface(window) != NULL);
    REQUIRE(SDL_UpdateWindowSurface(window));
    settle();
}

static SDL_Window *create_window(int w, int h)
{
    SDL_Window *window = SDL_CreateWindow("test", w, h, 0);

    REQUIRE(window != NULL);
    draw(window);
    return window;
}

static struct wl_resource *get_surface(SDL_Window *window)
{
    struct wl_proxy *surface = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);

    REQUIRE(surface != NULL);
    return FindObjectByID(wl_proxy_get_id(surface));
}

static int take_events(Uint32 type)
{
    SDL_Event events[8];
    return SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, type, type);
}

/* The displays are sorted from left to right. */
static SDL_DisplayID get_second_display(void)
{
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    const SDL_DisplayID result = (count >= 2) ? displays[1] : 0;

    SDL_free(displays);
    return result;
}

/* The user unplugs the monitor that a window is on. The compositor tells the window that it has left the output,
 * or that it has entered it, after it told the client that the output is gone. */
static void move_window_around_removal(bool enter_before, const char *event)
{
    CompositorGlobal *output;
    SDL_Window *window;

    objects_leak = true;
    output = AddOutput("TEST-2", OUTPUT_WIDTH, 0, 1280, 720, 1);
    start_video();
    window = create_window(320, 240);
    CHECK(get_second_display() != 0);

    LockCompositor();
    SendEvent(get_surface(window), "enter", FindObject("wl_output", 0));
    if (enter_before) {
        SendEvent(get_surface(window), "enter", FindObject("wl_output", 1));
    }
    UnlockCompositor();
    settle();
    CHECK(SDL_GetDisplayForWindow(window) == (enter_before ? get_second_display() : SDL_GetPrimaryDisplay()));

    LockCompositor();
    RemoveGlobal(output);
    SendEvent(get_surface(window), event, FindObject("wl_output", 1));
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_REMOVED), 1);
    CHECK_INT(get_second_display(), 0);
    CHECK_INT(SDL_GetDisplayForWindow(window), SDL_GetPrimaryDisplay());
    draw(window);

    stop_video();
}

static void leave_removed_output(void)
{
    move_window_around_removal(true, "leave");
}

static void enter_removed_output(void)
{
    move_window_around_removal(false, "enter");
}

/* The compositor doesn't move the window to another output at once, or not until it is restored if it's minimized. */
static void window_on_removed_output(void)
{
    CompositorGlobal *outputs[2];
    SDL_Window *window;

    objects_leak = true;
    outputs[0] = AddOutput("TEST-2", OUTPUT_WIDTH, 0, 1280, 720, 1);
    outputs[1] = AddOutput("TEST-3", OUTPUT_WIDTH + 1280, 0, 1280, 720, 1);
    start_video();
    window = create_window(320, 240);

    for (int i = 0; i < SDL_arraysize(outputs); ++i) {
        LockCompositor();
        SendEvent(get_surface(window), "enter", FindObject("wl_output", 1));
        UnlockCompositor();
        settle();
        CHECK_INT(SDL_GetDisplayForWindow(window), get_second_display());

        if (i == 1) {
            CHECK(SDL_MinimizeWindow(window));
            LockCompositor();
            SendEvent(get_surface(window), "leave", FindObject("wl_output", 1));
            UnlockCompositor();
            settle();
            CHECK_INT(SDL_GetDisplayForWindow(window), get_second_display());
        }

        LockCompositor();
        RemoveGlobal(outputs[i]);
        UnlockCompositor();
        settle();
        CHECK(SDL_GetDisplayName(SDL_GetDisplayForWindow(window)) != NULL);
    }
    CHECK_INT(SDL_GetDisplayForWindow(window), SDL_GetPrimaryDisplay());

    stop_video();
}

/* A new window goes fullscreen on a monitor that the user has just unplugged. The event is still unread. */
static SDL_Window *enter_fullscreen_on_removed_output(bool exclusive)
{
    CompositorGlobal *output;
    SDL_Window *window;

    objects_leak = true;
    output = AddOutput("TEST-2", OUTPUT_WIDTH, 0, 1280, 720, 1);
    start_video();
    window = create_window(320, 240);
    if (exclusive) {
        CHECK(SDL_SetWindowFullscreenMode(window, SDL_GetDesktopDisplayMode(get_second_display())));
    } else {
        SDL_SetWindowPosition(window, OUTPUT_WIDTH, 0);
    }
    CHECK(SDL_HideWindow(window));
    CHECK(SDL_ShowWindow(window));

    LockCompositor();
    RemoveGlobal(output);
    UnlockCompositor();
    CHECK(get_second_display() != 0);
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_INT(get_second_display(), 0);
    CHECK(SDL_SyncWindow(window));
    settle();
    return window;
}

static void exclusive_fullscreen_on_removed_output(void)
{
    SDL_Window *window = enter_fullscreen_on_removed_output(true);

    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);

    CHECK(SDL_SetWindowFullscreenMode(window, SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())));
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(SDL_SyncWindow(window));
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0);
    stop_video();
}

static void desktop_fullscreen_on_removed_output(void)
{
    SDL_Window *window = enter_fullscreen_on_removed_output(false);
    int w = 0;

    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0);
    CHECK(SDL_GetWindowSize(window, &w, NULL));
    CHECK_INT(w, OUTPUT_WIDTH);
    stop_video();
}

/* Answers requests for an activation token, and ends the connection when the client makes one certain request. */
static const char *last_request;

static void handle_request(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (last_request && strcmp(request, last_request) == 0) {
        DisconnectClient();
    } else if (strcmp(interface, "xdg_activation_token_v1") == 0 && strcmp(request, "commit") == 0) {
        SendEvent(resource, "done", "token");
    }
}

static void disconnect_at_request(const char *request)
{
    LockCompositor();
    last_request = request;
    UnlockCompositor();
}

static SDL_Window *start_disconnect_test(void)
{
    alarm(10); /* Ends the test if a function doesn't return */
    objects_leak = true;
    SetRequestHook(handle_request);
    start_video();
    return create_window(320, 240);
}

/* The application is told to quit, and it must be able to do that. */
static void quit_after_disconnect(SDL_Window *window)
{
    SDL_Event event;

    do {
        REQUIRE(SDL_WaitEventTimeout(&event, 5000));
    } while (event.type != SDL_EVENT_QUIT);

    SDL_DestroyWindow(window);
    SDL_Quit();
    StopCompositor();
    alarm(0);
}

static void disconnect_with_pending_fullscreen(void)
{
    SDL_Window *window = start_disconnect_test();

    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(SDL_SyncWindow(window));
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0);

    disconnect_at_request("unset_fullscreen");
    CHECK(SDL_SetWindowFullscreen(window, false));
    quit_after_disconnect(window);
}

static void disconnect_before_sync(void)
{
    SDL_Window *window = start_disconnect_test();

    disconnect_at_request("set_fullscreen");
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(!SDL_SyncWindow(window));
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);
    quit_after_disconnect(window);
}

static void disconnect_before_show(void)
{
    SDL_Window *window = start_disconnect_test();

    CHECK(SDL_HideWindow(window));
    CHECK(SDL_ShowWindow(window));
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) == 0);

    CHECK(SDL_HideWindow(window));
    LockCompositor();
    DisconnectClient();
    UnlockCompositor();
    SDL_ShowWindow(window);
    quit_after_disconnect(window);
}

static void disconnect_before_open_url(void)
{
    SDL_Window *window;

    setenv("PATH", TEST_DIR, 1); /* Don't find a program that opens it */
    AddGlobal(&xdg_activation_v1_interface, 1);
    window = start_disconnect_test();
    CHECK(!SDL_OpenURL("https://localhost/"));
    settle();

    LockCompositor();
    CHECK_INT(CountObjects("xdg_activation_token_v1"), 0);
    DisconnectClient();
    UnlockCompositor();
    CHECK(!SDL_OpenURL("https://localhost/"));
    quit_after_disconnect(window);
}

static void disconnect_during_color_request(void)
{
    SDL_Window *window;

    AddGlobal(&wp_color_manager_v1_interface, 1);
    window = start_disconnect_test();

    LockCompositor();
    SendEvent(FindObject("wp_color_management_output_v1", 0), "image_description_changed");
    UnlockCompositor();
    settle();

    disconnect_at_request("get_information");
    LockCompositor();
    SendEvent(FindObject("wp_color_management_output_v1", 0), "image_description_changed");
    UnlockCompositor();
    quit_after_disconnect(window);
}

/* Counts the file descriptors of this process that refer to the same file. */
static int count_descriptors(int fd)
{
    struct stat file, other;
    int count = 0;

    REQUIRE(fstat(fd, &file) == 0);
    LockCompositor(); /* It closes its copies when it has sent them */
    for (int i = 0; i < 1024; ++i) {
        if (fstat(i, &other) == 0 && other.st_dev == file.st_dev && other.st_ino == file.st_ino) {
            ++count;
        }
    }
    UnlockCompositor();
    return count;
}

static void check_icc_profile(SDL_Window *window, const char *expected)
{
    size_t size = 0;
    void *profile = SDL_GetWindowICCProfile(window, &size);

    CHECK_INT(size, strlen(expected));
    CHECK(profile && size == strlen(expected) && memcmp(profile, expected, size) == 0);
    SDL_free(profile);
}

/* The compositor sends every ICC profile as a file descriptor that SDL has to close. */
static void icc_profile_files(void)
{
    static const char *const profiles[] = { "first profile", "second" };
    FILE *files[SDL_arraysize(profiles)];
    SDL_Window *window;

    for (int i = 0; i < SDL_arraysize(files); ++i) {
        files[i] = tmpfile();
        REQUIRE(files[i] != NULL);
        fputs(profiles[i], files[i]);
        fflush(files[i]);
    }

    AddGlobal(&wp_color_manager_v1_interface, 1);
    SetICCProfile(fileno(files[0]), (uint32_t)strlen(profiles[0]));
    start_video();
    window = create_window(320, 240);
    check_icc_profile(window, profiles[0]);
    CHECK_INT(take_events(SDL_EVENT_WINDOW_ICCPROF_CHANGED), 1);
    CHECK(count_descriptors(fileno(files[0])) <= 2); /* The one of this test, and one for the window */

    LockCompositor();
    SetICCProfile(fileno(files[1]), (uint32_t)strlen(profiles[1]));
    UnlockCompositor();
    for (int i = 0; i < 3; ++i) {
        LockCompositor();
        SendEvent(FindObject("wp_color_management_output_v1", 0), "image_description_changed");
        SendEvent(FindObject("wp_color_management_surface_feedback_v1", 0), "preferred_changed", 1u);
        UnlockCompositor();
        settle();
        CHECK_INT(take_events(SDL_EVENT_WINDOW_ICCPROF_CHANGED), 1);
        check_icc_profile(window, profiles[1]);
        CHECK_INT(count_descriptors(fileno(files[0])), 1);
        CHECK(count_descriptors(fileno(files[1])) <= 2);
    }

    SDL_DestroyWindow(window);
    settle();
    CHECK_INT(count_descriptors(fileno(files[1])), 1);

    stop_video();
    for (int i = 0; i < SDL_arraysize(files); ++i) {
        fclose(files[i]);
    }
}

/* Something that happens when the surface of a window is destroyed */
static void (*action)(void);
static CompositorGlobal *output;

static void handle_surface_destruction(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (action && strcmp(interface, "wl_surface") == 0 && strcmp(request, "destroy") == 0) {
        action();
        action = NULL;
    }
}

static void move_output(void)
{
    SendEvent(FindObject("wl_output", 1), "geometry", OUTPUT_WIDTH, 100, 600, 340, 0, "SDL", "test output", 0);
    SendEvent(FindObject("wl_output", 1), "done");
}

static void remove_output(void)
{
    RemoveGlobal(output);
}

static void scale_output(void)
{
    SendEvent(FindObject("wl_output", 1), "scale", 2);
    SendEvent(FindObject("wl_output", 1), "done");
}

static void replace_session(void)
{
    SendEvent(FindObject("xdg_session_v1", 0), "replaced");
}

static void resize_first_window(void)
{
    struct wl_array states;

    wl_array_init(&states);
    SendEvent(FindObject("xdg_toplevel", 0), "configure", 400, 300, &states);
    SendEvent(FindObject("xdg_surface", 0), "configure", NextSerial());
    wl_array_release(&states);
}

static void finish_frames(void)
{
    HoldFrames(false);
}

static SDL_Window *start_recreation_test(void)
{
    SDL_Window *window;

    objects_leak = true;
    use_fake_egl();
    output = AddOutput("TEST-2", OUTPUT_WIDTH, 0, 1280, 720, 1);
    start_video();
    window = create_window(320, 240);

    LockCompositor();
    SendEvent(get_surface(window), "enter", FindObject("wl_output", 1));
    UnlockCompositor();
    settle();
    CHECK_INT(SDL_GetDisplayForWindow(window), get_second_display());
    return window;
}

/* Renderers do this when they are created for a window without OpenGL. The events of the action are handled
 * while EGL is loaded, when the old window is gone and the new one doesn't exist yet. */
static void recreate_window(SDL_Window *window, void (*new_action)(void))
{
    SDL_GLContext context;

    LockCompositor();
    action = new_action;
    SetRequestHook(handle_surface_destruction);
    UnlockCompositor();
    CHECK(SDL_RecreateWindow(window, SDL_WINDOW_OPENGL));
    CHECK(action == NULL);

    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_OPENGL) != 0);
    context = SDL_GL_CreateContext(window);
    CHECK(context != NULL);
    CHECK(SDL_GL_SwapWindow(window));

    LockCompositor();
    SendEvent(get_surface(window), "enter", FindObject("wl_output", 0));
    UnlockCompositor();
    settle();
    CHECK_INT(SDL_GetDisplayForWindow(window), SDL_GetPrimaryDisplay());
    SDL_GL_DestroyContext(context);
}

static void move_output_during_recreation(void)
{
    SDL_Rect bounds = { 0, 0, 0, 0 };

    recreate_window(start_recreation_test(), move_output);
    CHECK(SDL_GetDisplayBounds(get_second_display(), &bounds));
    CHECK_INT(bounds.y, 100);
    stop_video();
}

static void remove_output_during_recreation(void)
{
    recreate_window(start_recreation_test(), remove_output);
    CHECK_INT(get_second_display(), 0);
    stop_video();
}

static void scale_output_during_recreation(void)
{
    SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_SCALE_TO_DISPLAY, "1");
    AddGlobal(&wp_viewporter_interface, 1);
    AddGlobal(&zxdg_output_manager_v1_interface, 3);
    recreate_window(start_recreation_test(), scale_output);
    CHECK(SDL_GetDisplayContentScale(get_second_display()) == 2.0f);
    stop_video();
}

static void replace_session_during_recreation(void)
{
    SDL_Window *window;

    AddGlobal(&xdg_session_manager_v1_interface, 1);
    SDL_SetStringProperty(SDL_GetGlobalProperties(), SDL_PROP_GLOBAL_VIDEO_WAYLAND_SESSION_ID_STRING, "session");
    window = start_recreation_test();
    SDL_SetStringProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_WINDOW_ID_STRING, "window");
    CHECK(SDL_HideWindow(window));
    CHECK(SDL_ShowWindow(window));
    draw(window);
    LockCompositor();
    CHECK_INT(CountObjects("xdg_session_v1"), 1);
    UnlockCompositor();

    recreate_window(window, replace_session);
    LockCompositor();
    CHECK_INT(CountObjects("xdg_session_v1"), 0);
    UnlockCompositor();
    stop_video();
}

static void resize_parent_during_recreation(void)
{
    SDL_Window *parent = start_recreation_test();
    SDL_Window *child = create_window(100, 100);
    int w = 0, h = 0;

    LockCompositor();
    HoldFrames(false); /* The parent has to be on the screen before the child can be shown */
    UnlockCompositor();
    settle();

    CHECK(SDL_SetWindowResizable(parent, true));
    CHECK(SDL_SetWindowParent(child, parent));
    recreate_window(child, resize_first_window);
    CHECK(SDL_GetWindowSize(parent, &w, &h));
    CHECK(w == 400 && h == 300);
    stop_video();
}

static void show_parent_during_recreation(void)
{
    SDL_Window *parent = start_recreation_test();
    SDL_Window *child;

    CHECK(SDL_HideWindow(parent));
    LockCompositor();
    HoldFrames(true);
    UnlockCompositor();
    CHECK(SDL_ShowWindow(parent));
    draw(parent);
    child = SDL_CreateWindow("child", 100, 100, SDL_WINDOW_HIDDEN);
    REQUIRE(child != NULL);
    CHECK(SDL_SetWindowParent(child, parent));
    CHECK(SDL_ShowWindow(child));
    LockCompositor();
    CHECK_INT(CountObjects("xdg_toplevel"), 1); /* It waits for its parent */
    UnlockCompositor();

    recreate_window(child, finish_frames);
    LockCompositor();
    CHECK_INT(CountObjects("xdg_toplevel"), 2);
    UnlockCompositor();
    stop_video();
}

/* A compositor that wants the clients to draw the window decorations */
static struct wl_resource *surface;
static int frame_requests;

static void refuse_decorations(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(interface, "zxdg_toplevel_decoration_v1") == 0 && strcmp(request, "set_mode") == 0) {
        SendEvent(resource, "configure", 1u);
    } else if (resource == surface && strcmp(request, "frame") == 0) {
        ++frame_requests;
    }
}

static void client_side_decorations(void)
{
    SDL_Window *window;
    bool libdecor_loaded;

    objects_leak = true;
    SDL_SetHint("SDL_ENABLE_GTK", "0"); /* So that libdecor doesn't need a desktop */
    SetRequestHook(refuse_decorations);
    start_video();
    window = create_window(320, 240);

    LockCompositor();
    libdecor_loaded = CountObjects("xdg_wm_base") == 2;
    HoldFrames(true);
    UnlockCompositor();
    if (!libdecor_loaded) {
        SKIP("libdecor is not available");
    }
    settle();
    draw(window);

    /* SDL asks for the next frame each time it gets a frame callback, so there must be only one of them. */
    LockCompositor();
    surface = get_surface(window);
    HoldFrames(false);
    HoldFrames(true);
    UnlockCompositor();
    settle();
    LockCompositor();
    CHECK_INT(frame_requests, 1);
    UnlockCompositor();

    stop_video();
}

/* The sizes of the images in an icon, in the order that the compositor gets them */
static int icon_sizes[32];
static int icon_image_count;

static void record_icon_size(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(interface, "xdg_toplevel_icon_v1") == 0 && strcmp(request, "add_buffer") == 0) {
        struct wl_shm_buffer *buffer = wl_shm_buffer_get((struct wl_resource *)args[0].o);
        icon_sizes[icon_image_count++] = wl_shm_buffer_get_width(buffer);
    }
}

/* SDL sends the images of an icon from the smallest to the largest one. */
static void check_icon(SDL_Window *window, int count, int different_sizes)
{
    SDL_Surface *icon = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);

    REQUIRE(icon != NULL);
    for (int i = 1; i < count; ++i) {
        const int size = 16 * (1 + (different_sizes - 1) - i % different_sizes);
        SDL_Surface *image = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_ARGB8888);

        REQUIRE(image != NULL);
        CHECK(SDL_AddSurfaceAlternateImage(icon, image));
        SDL_DestroySurface(image);
    }

    icon_image_count = 0;
    CHECK(SDL_SetWindowIcon(window, icon));
    SDL_DestroySurface(icon);
    settle();

    CHECK_INT(icon_image_count, count);
    for (int i = 1; i < icon_image_count; ++i) {
        CHECK(icon_sizes[i - 1] <= icon_sizes[i]);
    }
}

static void icon_with_equal_sizes(void)
{
    SDL_Window *window;

    AddGlobal(&xdg_toplevel_icon_manager_v1_interface, 1);
    SetRequestHook(record_icon_size);
    start_video();
    window = create_window(320, 240);

    check_icon(window, 5, 5);
    check_icon(window, 12, 1);
    check_icon(window, 13, 1);
    check_icon(window, 20, 5);
    check_icon(window, 31, 2);

    stop_video();
}

/* The memory for the frames of a window can't be larger than 2 GB. The size of the first window wraps around to a small one. */
static void surface_of_huge_window(void)
{
    static const SDL_Point sizes[] = { { 20000, 18000 }, { 13400, 13400 } };
    SDL_Window *window;
    SDL_Surface *framebuffer;

    start_video();
    for (int i = 0; i < SDL_arraysize(sizes); ++i) {
        window = SDL_CreateWindow("test", sizes[i].x, sizes[i].y, SDL_WINDOW_HIDDEN);
        REQUIRE(window != NULL);
        SDL_ClearError();
        CHECK(SDL_GetWindowSurface(window) == NULL);
        CHECK(*SDL_GetError() != '\0');
        SDL_DestroyWindow(window);
    }

    window = create_window(1000, 800);
    framebuffer = SDL_GetWindowSurface(window);
    CHECK(framebuffer && framebuffer->w == 1000 && framebuffer->h == 800);
    stop_video();
}

static int fallocate_error;
static int leftover_errno;

/* This takes the place of the function in the C library, which returns the error. It isn't in errno, where some
 * older one can be. EOPNOTSUPP means that the file system can't do this, and some C libraries leave it to the caller. */
int posix_fallocate(int fd, off_t offset, off_t size)
{
    if (fallocate_error) {
        errno = leftover_errno;
        return fallocate_error;
    }
#ifdef SDL_PLATFORM_LINUX
    return fallocate(fd, 0, offset, size) == 0 ? 0 : errno;
#else
    struct stat st;
    if (fstat(fd, &st) != 0) {
        return errno;
    }
    if (offset + size > st.st_size) {
        return ftruncate(fd, offset + size) == 0 ? 0 : errno;
    }
    return 0;
#endif
}

/* The memory for the frames can also be there if the file system can't reserve it, but not if it's full. */
static void surface_without_fallocate(void)
{
    static const struct
    {
        int error;
        int leftover_errno;
        bool has_surface;
    } tests[] = {
        { 0, 0, true },
        { EINVAL, 0, true },
        { EOPNOTSUPP, 0, true },
        { EOPNOTSUPP, ENOENT, true },
        { EOPNOTSUPP, EOPNOTSUPP, true },
        { ENOSPC, 0, false },
        { ENOSPC, EOPNOTSUPP, false },
        { ENOSPC, EINVAL, false }
    };

    start_video();
    for (int i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *window = SDL_CreateWindow("test", 320, 240, 0);
        SDL_Surface *framebuffer;

        printf("posix_fallocate() returns %d, errno is %d\n", tests[i].error, tests[i].leftover_errno);
        REQUIRE(window != NULL);
        fallocate_error = tests[i].error;
        leftover_errno = tests[i].leftover_errno;
        framebuffer = SDL_GetWindowSurface(window);
        fallocate_error = 0;
        CHECK((framebuffer != NULL) == tests[i].has_surface);
        if (framebuffer) {
            CHECK(SDL_FillSurfaceRect(framebuffer, NULL, 0xFFFFFFFF));
            CHECK(SDL_UpdateWindowSurface(window));
        }
        SDL_DestroyWindow(window);
    }
    stop_video();
}

/* An output can have no mode, for example when it's disabled. */
static void output_without_size(void)
{
    SDL_DisplayMode **modes;
    int count = 0;

    alarm(10); /* Ends the test if SDL_Init() doesn't return */
    AddOutput("TEST-2", OUTPUT_WIDTH, 0, 0, 0, 1);
    AddGlobal(&wp_viewporter_interface, 1); /* With this, SDL adds modes that the output doesn't have */
    start_video();
    alarm(0);

    modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &count);
    CHECK(count > 5 && modes[0]->w == OUTPUT_WIDTH && modes[count - 1]->w == 640);
    SDL_free(modes);

    CHECK(get_second_display() != 0);
    modes = SDL_GetFullscreenDisplayModes(get_second_display(), &count);
    CHECK(count <= 1);
    SDL_free(modes);
    stop_video();
}

static int fullscreen_requests[4];
static int num_fullscreen_requests;

static void record_fullscreen(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(interface, "xdg_toplevel") == 0 && num_fullscreen_requests < 4) {
        if (strcmp(request, "unset_fullscreen") == 0) {
            fullscreen_requests[num_fullscreen_requests++] = -1;
        } else if (strcmp(request, "set_fullscreen") == 0) {
            fullscreen_requests[num_fullscreen_requests++] = (struct wl_resource *)args[0].o == FindObject("wl_output", 1) ? 2 : 1;
        }
    }
}

static void fullscreen_output_switch(void)
{
    AddGlobal(&wp_viewporter_interface, 1);
    AddOutput("TEST-2", OUTPUT_WIDTH, 0, 1280, 720, 1);
    SetRequestHook(record_fullscreen);
    start_video();
    SDL_Window *window = create_window(320, 240);
    SDL_DisplayID second = get_second_display();
    int count, w, h;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &count);
    REQUIRE(modes && count > 2);
    LockCompositor();
    SendEvent(get_surface(window), "enter", FindObject("wl_output", 0));
    UnlockCompositor();
    settle();
    REQUIRE(SDL_SetWindowFullscreenMode(window, modes[count - 1]));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(SDL_SyncWindow(window));
    settle();
    LockCompositor();
    num_fullscreen_requests = 0;
    UnlockCompositor();

    REQUIRE(SDL_SetWindowFullscreenMode(window, modes[count - 2]));
    settle();
    REQUIRE(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, modes[count - 2]->w);
    CHECK_INT(h, modes[count - 2]->h);
    LockCompositor();
    CHECK_INT(num_fullscreen_requests, 0);
    SkipNextFullscreenConfigure(); // Coalesce unset/set into the final configure.
    UnlockCompositor();

    REQUIRE(SDL_SetWindowFullscreenMode(window, SDL_GetDesktopDisplayMode(second)));
    REQUIRE(SDL_SyncWindow(window));
    settle();
    LockCompositor();
    CHECK_INT(num_fullscreen_requests, 2);
    CHECK_INT(fullscreen_requests[0], -1);
    CHECK_INT(fullscreen_requests[1], 2);
    SendEvent(get_surface(window), "leave", FindObject("wl_output", 0));
    SendEvent(get_surface(window), "enter", FindObject("wl_output", 1));
    UnlockCompositor();
    settle();
    CHECK_INT(SDL_GetDisplayForWindow(window), second);
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
    SDL_free(modes);
    SDL_DestroyWindow(window);
    stop_video();
}

static void emulated_fullscreen_mode(void)
{
    int count;
    AddGlobal(&wp_viewporter_interface, 1);
    start_video();
    SDL_DisplayID id = SDL_GetPrimaryDisplay();
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(id, &count);
    REQUIRE(modes && count > 1);
    const SDL_DisplayMode *small = modes[count - 1];
    SDL_Window *window = create_window(320, 240);

    REQUIRE(SDL_SetWindowFullscreenMode(window, small));
    CHECK_INT(SDL_GetCurrentDisplayMode(id)->w, OUTPUT_WIDTH);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(SDL_SyncWindow(window));
    settle();
    CHECK_INT(SDL_GetCurrentDisplayMode(id)->w, small->w);
    CHECK_INT(SDL_GetDesktopDisplayMode(id)->w, OUTPUT_WIDTH);
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED), 1);
    // No wl_surface.enter yet. The compositor already considers this window fullscreen.
    LockCompositor();
    SkipNextFullscreenConfigure();
    UnlockCompositor();
    small = modes[count - 2];
    REQUIRE(SDL_SetWindowFullscreenMode(window, small));
    settle();
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED), 1);
    CHECK_INT(SDL_GetCurrentDisplayMode(id)->w, small->w);
    REQUIRE(SDL_SetWindowFullscreenMode(window, small));
    settle();
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED), 0);
    int w, h;
    REQUIRE(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, small->w);
    CHECK_INT(h, small->h);

    REQUIRE(SDL_HideWindow(window));
    settle();
    CHECK_INT(SDL_GetCurrentDisplayMode(id)->w, OUTPUT_WIDTH);
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED), 1);
    REQUIRE(SDL_ShowWindow(window));
    REQUIRE(SDL_SyncWindow(window));
    settle();
    CHECK_INT(SDL_GetCurrentDisplayMode(id)->w, small->w);
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED), 1);
    REQUIRE(SDL_SetWindowFullscreen(window, false));
    REQUIRE(SDL_SyncWindow(window));
    settle();
    CHECK_INT(SDL_GetCurrentDisplayMode(id)->w, OUTPUT_WIDTH);
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED), 1);
    SDL_DestroyWindow(window);
    SDL_free(modes);
    stop_video();
}

static int buffer_scale = 1;
static int buffer_scale_changes;

static void record_buffer_scale(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(interface, "wl_surface") == 0 && strcmp(request, "set_buffer_scale") == 0) {
        buffer_scale = args[0].i;
        ++buffer_scale_changes;
    }
}

static void check_buffer_scale(SDL_Window *window, int expected, int expected_changes)
{
    CHECK(SDL_SyncWindow(window));
    draw(window);
    LockCompositor();
    CHECK_INT(buffer_scale, expected);
    CHECK_INT(buffer_scale_changes, expected_changes);
    UnlockCompositor();
}

/* Without viewports, the compositor has to be told to show the pixels of an exclusive fullscreen window unscaled. */
static void buffer_scale_after_fullscreen(void)
{
    /* The second window has the size of the mode. */
    static const SDL_Point sizes[] = { { 320, 240 }, { 1280, 720 } };
    SDL_DisplayMode **modes;

    AddOutput("TEST-2", OUTPUT_WIDTH, 0, 1280, 720, 2);
    SetRequestHook(record_buffer_scale);
    start_video();
    modes = SDL_GetFullscreenDisplayModes(get_second_display(), NULL);
    REQUIRE(modes && modes[0] && modes[0]->w == 1280);

    for (int i = 0; i < SDL_arraysize(sizes); ++i) {
        SDL_Window *window = create_window(sizes[i].x, sizes[i].y);

        LockCompositor();
        HoldFrames(false); /* The first frame is on the screen */
        UnlockCompositor();
        settle();

        buffer_scale_changes = 0;
        CHECK(SDL_SetWindowFullscreenMode(window, modes[0]));
        CHECK(SDL_SetWindowFullscreen(window, true));
        check_buffer_scale(window, 2, 1);
        SDL_FlushEvent(SDL_EVENT_WINDOW_EXPOSED);
        CHECK(SDL_SetWindowFullscreen(window, false));
        CHECK(SDL_SyncWindow(window));
        CHECK(SDL_HasEvent(SDL_EVENT_WINDOW_EXPOSED)); /* The new scale is used for the next frame */
        check_buffer_scale(window, 1, 2);

        /* SDL leaves the scale to the application now. */
        CHECK(SDL_SetWindowSize(window, 200, 100));
        check_buffer_scale(window, 1, 2);
        SDL_DestroyWindow(window);
    }

    SDL_free(modes);
    stop_video();
}

/* EGL is loaded for the window, and unloaded when it's destroyed. */
static void check_tearing_hint(int swap_interval, const char *expected)
{
    SDL_Window *window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_OPENGL);
    SDL_GLContext context = SDL_GL_CreateContext(window);
    const char *hint;

    REQUIRE(window && context);
    CHECK(SDL_GL_SetSwapInterval(swap_interval));
    hint = SDL_GetHint(SDL_HINT_VIDEO_EGL_SWAP_TEARING_HINT);
    printf("interval %d: %s\n", swap_interval, hint ? hint : "no hint");
    CHECK(hint && strcmp(hint, expected) == 0);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
}

/* SDL sets the hint to what fits the swap interval, unless the application has set it. */
static void tearing_hint_of_second_window(void)
{
    use_fake_egl();
    start_video();
    check_tearing_hint(1, "vsync");
    check_tearing_hint(0, "async");
    check_tearing_hint(1, "vsync");

    CHECK(SDL_SetHint(SDL_HINT_VIDEO_EGL_SWAP_TEARING_HINT, "async"));
    check_tearing_hint(1, "async");
    check_tearing_hint(1, "async");

    CHECK(SDL_ResetHint(SDL_HINT_VIDEO_EGL_SWAP_TEARING_HINT));
    check_tearing_hint(1, "vsync");
    stop_video();
}

/* Draws a frame. The frame callback for the next one is received, but SDL handles it when it swaps again. */
static void swap(SDL_Window *window)
{
    CHECK(SDL_GL_SwapWindow(window));
    wl_surface_commit(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL));
    settle();
    LockCompositor();
    HoldFrames(false); /* Send those that are due now */
    UnlockCompositor();
    settle();
}

static void disconnect_before_swap(void)
{
    SDL_Window *window;
    SDL_GLContext context;

    alarm(10); /* Ends the test if a function doesn't return */
    objects_leak = true;
    use_fake_egl();
    start_video();
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_OPENGL);
    context = SDL_GL_CreateContext(window);
    REQUIRE(window && context);
    CHECK(SDL_GL_SetSwapInterval(1));
    for (int i = 0; i < 4; ++i) {
        swap(window);
    }

    LockCompositor();
    DisconnectClient();
    UnlockCompositor();
    while (!SDL_HasEvent(SDL_EVENT_QUIT)) {
        SDL_PumpEvents();
    }
    SDL_GL_SwapWindow(window); /* The application finishes the frame that it was drawing */
    SDL_GL_DestroyContext(context);
    quit_after_disconnect(window);
}

/* An application can use a context without a window, for example to load textures in another thread. */
static void context_without_window(void)
{
    SDL_Window *window;
    SDL_GLContext context;
    void *(*get_current_context)(void);
    void *(*get_current_surface)(int readdraw);

    use_fake_egl();
    start_video();
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_OPENGL);
    context = SDL_GL_CreateContext(window);
    REQUIRE(window && context);
    get_current_context = (void *(*)(void))SDL_GL_GetProcAddress("eglGetCurrentContext");
    get_current_surface = (void *(*)(int))SDL_GL_GetProcAddress("eglGetCurrentSurface");
    REQUIRE(get_current_context && get_current_surface);

    CHECK(SDL_GL_MakeCurrent(NULL, context));
    CHECK(get_current_context() == context);
    CHECK(get_current_surface(0) == NULL);

    CHECK(SDL_GL_MakeCurrent(window, context));
    CHECK(get_current_context() == context);
    CHECK(get_current_surface(0) != NULL);

    CHECK(SDL_GL_MakeCurrent(NULL, NULL));
    CHECK(get_current_context() == NULL);
    CHECK(get_current_surface(0) == NULL);

    SDL_GL_DestroyContext(context);
    stop_video();
}

typedef struct SurfacelessWorkerData
{
    SDL_Window *window;
    SDL_GLContext worker_context;
    void *(*get_current_context)(void);
    void *(*get_current_surface)(int);
    bool surface_bind_failed;
    bool no_surface_api_ok;
    bool no_surface_unbind_ok;
    bool make_current_null_ok;
    bool final_unbind_ok;
} SurfacelessWorkerData;

static int SDLCALL surfaceless_gl_worker(void *userdata)
{
    SurfacelessWorkerData *d = (SurfacelessWorkerData *)userdata;

    /* Mesa 25+ on Wayland rejects binding a window surface owned by another thread with EGL_BAD_ACCESS. */
    d->surface_bind_failed = !SDL_GL_MakeCurrent(d->window, d->worker_context);

    /* Surfaceless make-current must succeed on the worker thread without touching the window surface. */
    if (SDL_GL_MakeContextCurrentNoSurface(d->worker_context)) {
        d->no_surface_api_ok =
            (SDL_GL_GetCurrentContext() == d->worker_context) &&
            (SDL_GL_GetCurrentWindow() == NULL) &&
            (d->get_current_context() == d->worker_context) &&
            (d->get_current_surface(0) == NULL);
    }

    if (SDL_GL_MakeContextCurrentNoSurface(NULL)) {
        d->no_surface_unbind_ok =
            (SDL_GL_GetCurrentContext() == NULL) &&
            (SDL_GL_GetCurrentWindow() == NULL) &&
            (d->get_current_context() == NULL);
    }

    if (SDL_GL_MakeCurrent(NULL, d->worker_context)) {
        d->make_current_null_ok =
            (SDL_GL_GetCurrentContext() == d->worker_context) &&
            (SDL_GL_GetCurrentWindow() == NULL) &&
            (d->get_current_context() == d->worker_context) &&
            (d->get_current_surface(0) == NULL);
    }

    if (SDL_GL_MakeCurrent(NULL, NULL)) {
        d->final_unbind_ok =
            (SDL_GL_GetCurrentContext() == NULL) &&
            (d->get_current_context() == NULL);
    }

    return 0;
}

static void surfaceless_worker_thread(void)
{
    SDL_Window *window;
    SDL_GLContext main_context;
    SDL_GLContext worker_context;
    SDL_Thread *thread;
    SurfacelessWorkerData data;
    int (*bad_swap_interval_calls)(void);
    int (*bad_bind_api_calls)(void);
    SDL_VideoDevice *video;

    use_fake_egl();
    start_video();
    window = SDL_CreateWindow("surfaceless_worker", 100, 100, SDL_WINDOW_OPENGL);
    REQUIRE(window != NULL);

    main_context = SDL_GL_CreateContext(window);
    REQUIRE(main_context != NULL);

    CHECK(SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1));
    worker_context = SDL_GL_CreateContext(window);
    REQUIRE(worker_context != NULL);
    REQUIRE(worker_context != main_context);

    /* Rebind the main context to the window on the main thread before spawning the worker. */
    REQUIRE(SDL_GL_MakeCurrent(window, main_context));

    SDL_zero(data);
    data.window = window;
    data.worker_context = worker_context;
    data.get_current_context = (void *(*)(void))SDL_GL_GetProcAddress("eglGetCurrentContext");
    data.get_current_surface = (void *(*)(int))SDL_GL_GetProcAddress("eglGetCurrentSurface");
    bad_swap_interval_calls = (int (*)(void))SDL_GL_GetProcAddress("fake_egl_bad_swap_interval_calls");
    bad_bind_api_calls = (int (*)(void))SDL_GL_GetProcAddress("fake_egl_bad_bind_api_calls");
    REQUIRE(data.get_current_context && data.get_current_surface && bad_swap_interval_calls && bad_bind_api_calls);

    thread = SDL_CreateThread(surfaceless_gl_worker, "gl_worker", &data);
    REQUIRE(thread != NULL);
    SDL_WaitThread(thread, NULL);

    CHECK(data.surface_bind_failed);
    CHECK(data.no_surface_api_ok);
    CHECK(data.no_surface_unbind_ok);
    CHECK(data.make_current_null_ok);
    CHECK(data.final_unbind_ok);

    /* Main thread state and swap-interval handling must remain completely undisturbed. */
    video = SDL_GetVideoDevice();
    CHECK(SDL_GL_GetCurrentWindow() == window);
    CHECK(SDL_GL_GetCurrentContext() == main_context);
    CHECK(video->current_glwin == window);
    CHECK(video->current_glctx == main_context);
    CHECK_INT(bad_swap_interval_calls(), 0);
    CHECK_INT(bad_bind_api_calls(), 0);

    SDL_GL_DestroyContext(worker_context);
    SDL_GL_DestroyContext(main_context);
    stop_video();
}

/* The compositor only configures toplevel windows itself. */
static void configure_popup(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    static bool configured;

    if (!configured && strcmp(interface, "wl_surface") == 0 && strcmp(request, "commit") == 0 && CountObjects("xdg_popup") == 1) {
        configured = true;
        SendEvent(FindObject("xdg_popup", 0), "configure", 10, 10, 100, 100);
        SendEvent(FindObject("xdg_surface", 1), "configure", NextSerial());
    }
}

static void set_app_active(SDL_Window *window, bool active)
{
    struct wl_array keys;

    wl_array_init(&keys);
    LockCompositor();
    if (active) {
        SendEvent(FindObject("wl_keyboard", 0), "enter", NextSerial(), get_surface(window), &keys);
    } else {
        SendEvent(FindObject("wl_keyboard", 0), "leave", NextSerial(), get_surface(window));
    }
    UnlockCompositor();
    settle();
}

static void show_first_frame(SDL_Window *window)
{
    draw(window);
    LockCompositor();
    HoldFrames(false);
    UnlockCompositor();
    settle();
}

/* A popup menu loses the keyboard focus while another application is active. */
static void unfocusable_popup_of_inactive_app(void)
{
    SDL_Window *window;
    SDL_Window *popup;

    AddSeat("seat0", SEAT_KEYBOARD, 8);
    SetRequestHook(configure_popup);
    start_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    show_first_frame(window);
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == window);

    popup = SDL_CreatePopupWindow(window, 10, 10, 100, 100, SDL_WINDOW_POPUP_MENU);
    REQUIRE(popup != NULL);
    show_first_frame(popup);
    CHECK(SDL_GetKeyboardFocus() == popup);

    /* The popup gets the focus back, as long as it's focusable. */
    set_app_active(window, false);
    CHECK(SDL_GetKeyboardFocus() == NULL);
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == popup);

    set_app_active(window, false);
    CHECK(SDL_SetWindowFocusable(popup, false));
    CHECK(SDL_GetKeyboardFocus() == NULL);
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == window);

    CHECK(SDL_SetWindowFocusable(popup, true));
    CHECK(SDL_GetKeyboardFocus() == popup);
    CHECK(SDL_SetWindowFocusable(popup, false));
    CHECK(SDL_GetKeyboardFocus() == window);

    stop_video();
}

/* During interactive resize, Wayland defers applying the new geometry until the next frame callback
 * so the compositor does not stretch old-sized frames into the new viewport, and emits EXPOSED so
 * the application commits a frame to trigger the callback. */
static void interactive_resize_defers_geometry_until_frame(void)
{
    SDL_Window *window;
    struct wl_array states;
    int w = 0, h = 0;

    start_video();
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    show_first_frame(window);
    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, 320);
    CHECK_INT(h, 240);

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    /* Hold frame callbacks and send an interactive resize configure */
    LockCompositor();
    HoldFrames(true);
    wl_array_init(&states);
    *(uint32_t *)wl_array_add(&states, sizeof(uint32_t)) = 3u; /* XDG_TOPLEVEL_STATE_RESIZING */
    *(uint32_t *)wl_array_add(&states, sizeof(uint32_t)) = 4u; /* XDG_TOPLEVEL_STATE_ACTIVATED */
    SendEvent(FindObject("xdg_toplevel", 0), "configure", 500, 400, &states);
    SendEvent(FindObject("xdg_surface", 0), "configure", NextSerial());
    wl_array_release(&states);
    UnlockCompositor();
    settle();

    /* Geometry must remain deferred at 320x240 until the frame callback fires, and EXPOSED is sent */
    CHECK(take_events(SDL_EVENT_WINDOW_EXPOSED) >= 1);
    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, 320);
    CHECK_INT(h, 240);

    /* Commit a frame and release held callbacks -> deferred geometry applies */
    draw(window);
    LockCompositor();
    HoldFrames(false);
    UnlockCompositor();
    settle();
    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, 500);
    CHECK_INT(h, 400);

    /* Ending interactive resize (no RESIZING state) applies geometry immediately */
    LockCompositor();
    HoldFrames(true);
    wl_array_init(&states);
    *(uint32_t *)wl_array_add(&states, sizeof(uint32_t)) = 4u; /* XDG_TOPLEVEL_STATE_ACTIVATED */
    SendEvent(FindObject("xdg_toplevel", 0), "configure", 420, 310, &states);
    SendEvent(FindObject("xdg_surface", 0), "configure", NextSerial());
    wl_array_release(&states);
    UnlockCompositor();
    settle();
    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, 420);
    CHECK_INT(h, 310);

    LockCompositor();
    HoldFrames(false);
    UnlockCompositor();
    stop_video();
}

static const RegressionCase cases[] = {
    { "leave_removed_output", leave_removed_output },
    { "enter_removed_output", enter_removed_output },
    { "window_on_removed_output", window_on_removed_output },
    { "exclusive_fullscreen_on_removed_output", exclusive_fullscreen_on_removed_output },
    { "desktop_fullscreen_on_removed_output", desktop_fullscreen_on_removed_output },
    { "disconnect_with_pending_fullscreen", disconnect_with_pending_fullscreen },
    { "disconnect_before_sync", disconnect_before_sync },
    { "disconnect_before_show", disconnect_before_show },
    { "disconnect_before_open_url", disconnect_before_open_url },
    { "disconnect_during_color_request", disconnect_during_color_request },
    { "icc_profile_files", icc_profile_files },
    { "move_output_during_recreation", move_output_during_recreation },
    { "remove_output_during_recreation", remove_output_during_recreation },
    { "scale_output_during_recreation", scale_output_during_recreation },
    { "replace_session_during_recreation", replace_session_during_recreation },
    { "resize_parent_during_recreation", resize_parent_during_recreation },
    { "show_parent_during_recreation", show_parent_during_recreation },
    { "client_side_decorations", client_side_decorations },
    { "icon_with_equal_sizes", icon_with_equal_sizes },
    { "surface_of_huge_window", surface_of_huge_window },
    { "surface_without_fallocate", surface_without_fallocate },
    { "output_without_size", output_without_size },
    { "fullscreen_output_switch", fullscreen_output_switch },
    { "emulated_fullscreen_mode", emulated_fullscreen_mode },
    { "buffer_scale_after_fullscreen", buffer_scale_after_fullscreen },
    { "tearing_hint_of_second_window", tearing_hint_of_second_window },
    { "disconnect_before_swap", disconnect_before_swap },
    { "context_without_window", context_without_window },
    { "surfaceless_worker_thread", surfaceless_worker_thread },
    { "unfocusable_popup_of_inactive_app", unfocusable_popup_of_inactive_app },
    { "interactive_resize_defers_geometry_until_frame", interactive_resize_defers_geometry_until_frame },
    { NULL, NULL }
};

/* Keeps the user's session and settings out of the test. This is for libraries too, so it changes the real environment. */
static void set_environment(void)
{
    setenv("WAYLAND_DISPLAY", "regression", 1);
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=" TEST_DIR "/none", 1);
    setenv("XCURSOR_PATH", TEST_DIR, 1);
    setenv("LC_ALL", "C", 1);
    unsetenv("SDL_IM_MODULE");
    unsetenv("XCURSOR_SIZE");
    unsetenv("XCURSOR_THEME");
    unsetenv("XDG_ACTIVATION_TOKEN");
    unsetenv("XDG_CURRENT_DESKTOP");
    unsetenv("XMODIFIERS");
}

int main(int argc, char *argv[])
{
    set_environment();
    StartCompositor();
    return RunRegressionCases(argc, argv, cases);
}
