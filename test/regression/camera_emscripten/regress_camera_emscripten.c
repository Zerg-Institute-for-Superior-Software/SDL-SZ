/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Emscripten camera backend, with a fake browser. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#define SDL_CAMERA_DRIVER_EMSCRIPTEN 1
#define EMSCRIPTENCAMERA_bootstrap DUMMYCAMERA_bootstrap

#include "../../../src/camera/emscripten/SDL_camera_emscripten.c"

#include "../checkedmemory.h"
#include "../regression.h"

#define CAMERA_W 16
#define CAMERA_H 8

static SDL_Camera *asking; /* the browser asks the user for permission to use the camera for this */
static bool recording;     /* the browser shows that the camera is in use */

static int RunJavaScript(const char *code, ...)
{
    int result = 0;
    va_list ap;

    va_start(ap, code);
    if (SDL_strstr(code, "getUserMedia")) {
        CHECK(asking == NULL);
        asking = va_arg(ap, SDL_Camera *);
    } else if (SDL_strstr(code, "getTracks")) {
        recording = false;
    } else if (SDL_strstr(code, "getImageData")) {
        const int w = va_arg(ap, int);
        const int h = va_arg(ap, int);
        Uint8 *pixels = va_arg(ap, Uint8 *);
        if (recording) {
            CHECK_INT(w, CAMERA_W);
            CHECK_INT(h, CAMERA_H);
            SDL_memset(pixels, 0x50, (size_t)w * h * 4);
            result = 1;
        }
    } else if (SDL_strstr(code, "navigator.mediaDevices === undefined")) {
        result = 1;
    } else { /* otherwise it only prepares or removes its variables */
        CHECK(SDL_strstr(code, "camera = {}") != NULL || SDL_strstr(code, "camera = undefined") != NULL);
    }
    va_end(ap);
    return result;
}

static void Approve(void)
{
    SDL_Camera *device = asking;

    REQUIRE(device != NULL);
    asking = NULL;
    REQUIRE(SDLEmscriptenCameraPermissionOutcome(device, 1, CAMERA_W, CAMERA_H, 30));
    recording = true;
}

static void CheckCapture(SDL_Camera *camera)
{
    SDL_Surface *frame;
    int i;

    for (i = 0; i < 2; ++i) { /* SDL drops the first one */
        CHECK(SDLEmscriptenThreadIterate(camera));
    }
    frame = SDL_AcquireCameraFrame(camera, NULL);
    REQUIRE(frame != NULL);
    CHECK_INT(frame->w, CAMERA_W);
    CHECK_INT(frame->h, CAMERA_H);
    CHECK_INT(*(const Uint8 *)frame->pixels, 0x50);
    SDL_ReleaseCameraFrame(camera, frame);
    CHECK(SDLEmscriptenThreadIterate(camera)); /* the app doesn't take this one */
}

/* The camera has to be off after the app has closed it, and it can be used again */
static void close_and_reopen(void)
{
    int allocations = 0;
    int i;

    REQUIRE(InstallCheckedMemory());

    for (i = 0; i < 3; ++i) {
        SDL_CameraID *ids;
        SDL_Camera *camera;
        int count = 0;

        SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "emscripten", SDL_HINT_OVERRIDE);
        REQUIRE(SDL_Init(SDL_INIT_CAMERA));
        ids = SDL_GetCameras(&count);
        REQUIRE(ids != NULL && count == 1);

        camera = SDL_OpenCamera(ids[0], NULL);
        REQUIRE(camera != NULL);
        CHECK_INT(SDL_GetCameraPermissionState(camera), SDL_CAMERA_PERMISSION_STATE_PENDING);
        Approve();
        CHECK_INT(SDL_GetCameraPermissionState(camera), SDL_CAMERA_PERMISSION_STATE_APPROVED);
        CheckCapture(camera);
        SDL_CloseCamera(camera);
        REQUIRE(!recording);

        camera = SDL_OpenCamera(ids[0], NULL);
        REQUIRE(camera != NULL);
        CHECK_INT(SDL_GetCameraPermissionState(camera), SDL_CAMERA_PERMISSION_STATE_PENDING);
        Approve();
        CheckCapture(camera);
        CHECK(SDL_OpenCamera(ids[0], NULL) == NULL); /* it's open already */
        CHECK(asking == NULL);
        SDL_free(ids);
        SDL_Quit(); /* this closes it, too */
        CHECK(!recording);

        if (i == 0) {
            allocations = GetNumCheckedBlocks();
        }
        CHECK_INT(GetNumCheckedBlocks(), allocations);
    }
}

static const RegressionCase cases[] = {
    { "close_and_reopen", close_and_reopen },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
