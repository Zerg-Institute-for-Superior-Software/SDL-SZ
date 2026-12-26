/*
 * Regression tests for SDL_SetmacOSAnimationCallback (PR #220 / Issue #91).
 */

#include <SDL3/SDL.h>

#ifndef SDL_PLATFORM_MACOS
typedef void (SDLCALL *SDL_macOSAnimationCallback)(void *userdata);
extern SDL_DECLSPEC bool SDLCALL SDL_SetmacOSAnimationCallback(SDL_Window *window, int interval, SDL_macOSAnimationCallback callback, void *callbackParam);
#endif

#define ASSERT_TRUE(cond)                                                          \
    do {                                                                           \
        if (!(cond)) {                                                             \
            SDL_LogError(SDL_LOG_CATEGORY_TEST, "FAIL %s:%d: %s (err=%s)",         \
                         __FILE__, __LINE__, #cond, SDL_GetError());               \
            return 1;                                                              \
        }                                                                          \
    } while (0)

static void SDLCALL noop_anim_callback(void *userdata)
{
    int *counter = (int *)userdata;
    if (counter) {
        ++(*counter);
    }
}

static int test_validation_and_lifecycle(void)
{
    int count = 0;

#ifndef SDL_PLATFORM_MACOS
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

    SDL_Window *win = SDL_CreateWindow("MacAnimStub", 128, 128, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(win != NULL);

    SDL_ClearError();
    ASSERT_TRUE(!SDL_SetmacOSAnimationCallback(NULL, 1, noop_anim_callback, &count));
    ASSERT_TRUE(SDL_strstr(SDL_GetError(), "not supported") != NULL);

    SDL_ClearError();
    ASSERT_TRUE(!SDL_SetmacOSAnimationCallback(win, 1, noop_anim_callback, &count));
    ASSERT_TRUE(SDL_strstr(SDL_GetError(), "not supported") != NULL);
    ASSERT_TRUE(count == 0);

    SDL_DestroyWindow(win);
    SDL_Quit();
#else
    /* 1. Verify dummy video driver on macOS safely reports unsupported instead of crashing. */
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window *dummy_win = SDL_CreateWindow("MacAnimDummy", 128, 128, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(dummy_win != NULL);
    ASSERT_TRUE(!SDL_SetmacOSAnimationCallback(dummy_win, 1, noop_anim_callback, &count));
    SDL_DestroyWindow(dummy_win);
    SDL_Quit();

    /* 2. Verify live Cocoa lifecycle if Cocoa can initialize in this session. */
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
    if (SDL_Init(SDL_INIT_VIDEO)) {
        ASSERT_TRUE(!SDL_SetmacOSAnimationCallback(NULL, 1, noop_anim_callback, &count));

        SDL_Window *win = SDL_CreateWindow("MacAnimLive", 128, 128, SDL_WINDOW_HIDDEN);
        if (win) {
            /* Stop when none is active is a valid no-op. */
            ASSERT_TRUE(SDL_SetmacOSAnimationCallback(win, 0, NULL, NULL));

            /* Start (interval <= 0 clamped to 1), replace (interval = 2), stop (NULL). */
            if (SDL_SetmacOSAnimationCallback(win, 0, noop_anim_callback, &count)) {
                ASSERT_TRUE(SDL_SetmacOSAnimationCallback(win, 2, noop_anim_callback, &count));
                ASSERT_TRUE(SDL_SetmacOSAnimationCallback(win, 1, NULL, NULL));
                /* Leave active across SDL_DestroyWindow to verify clean teardown. */
                (void)SDL_SetmacOSAnimationCallback(win, 1, noop_anim_callback, &count);
            }
            SDL_DestroyWindow(win);
            /* Stale destroyed window handle must be rejected safely via SDL_ObjectValid without UAF. */
            ASSERT_TRUE(!SDL_SetmacOSAnimationCallback(win, 1, noop_anim_callback, &count));
        }
        SDL_Quit();
    }
#endif

    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        SDL_LogError(SDL_LOG_CATEGORY_TEST, "Usage: %s <case>", argv[0]);
        return 1;
    }

    if (SDL_strcmp(argv[1], "validation_and_lifecycle") == 0) {
        return test_validation_and_lifecycle();
    }

    SDL_LogError(SDL_LOG_CATEGORY_TEST, "Unknown test case: %s", argv[1]);
    return 1;
}
