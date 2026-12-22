/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Vulkan renderer on a Vulkan driver that draws nothing */
#include "SDL_internal.h"

#include "regression.h"

#include "fake_render_vulkan.h"

static SDL_Window *window;

static void CreateWindowForRenderer(void)
{
    bool found = false;
    int i;

    for (i = 0; i < SDL_GetNumRenderDrivers(); ++i) {
        if (SDL_strcmp(SDL_GetRenderDriver(i), "vulkan") == 0) {
            found = true;
        }
    }
    if (!found) {
        SKIP("SDL was built without the Vulkan renderer");
    }

    FakeRender_Init();
    window = SDL_CreateWindow("regression", 64, 64, 0);
    REQUIRE(window != NULL);
}

static SDL_Renderer *CreateRenderer(void)
{
    SDL_Renderer *renderer;

    CreateWindowForRenderer();
    renderer = SDL_CreateRenderer(window, "vulkan");
    if (!renderer) {
        printf("SDL_CreateRenderer: %s\n", SDL_GetError());
    }
    REQUIRE(renderer != NULL);
    REQUIRE(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR) == 1);
    return renderer;
}

/* The renderer must have used the API correctly, and must have destroyed everything */
static void DestroyRenderer(SDL_Renderer *renderer)
{
    SDL_DestroyRenderer(renderer);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static SDL_Texture *CreateTexture(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_TextureAccess access, int w, int h)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, access, w, h);
    if (!texture) {
        printf("SDL_CreateTexture: %s\n", SDL_GetError());
    }
    REQUIRE(texture != NULL);
    return texture;
}

static void DrawRect(SDL_Renderer *renderer, SDL_Texture *texture, float x, float y)
{
    SDL_FRect rect;
    rect.x = x;
    rect.y = y;
    rect.w = 4.0f;
    rect.h = 4.0f;
    if (texture) {
        CHECK(SDL_RenderTexture(renderer, texture, NULL, &rect));
    } else {
        CHECK(SDL_RenderFillRect(renderer, &rect));
    }
}

/* Draws in the same frame must keep their vertices if a texture update flushes the first one */
static void draws_around_texture_update(void)
{
    static const Uint32 pixels[4 * 4];
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);
    int frame, i;

    /* The number of updates changes between the frames */
    for (frame = 0; frame < 4; ++frame) {
        fake_render.num_draws = 0;
        for (i = 0; i <= frame; ++i) {
            DrawRect(renderer, texture, 10.0f * frame, 1.0f + i);
            CHECK(SDL_UpdateTexture(texture, NULL, pixels, 4 * sizeof(*pixels)));
        }
        DrawRect(renderer, texture, 10.0f * frame, 1.0f + i);
        CHECK(SDL_RenderPresent(renderer));

        CHECK_INT(fake_render.num_draws, frame + 2);
        for (i = 0; i < fake_render.num_draws; ++i) {
            CHECK_INT(fake_render.draws[i].position[0], 10 * frame);
            CHECK_INT(fake_render.draws[i].position[1], 1 + i);
        }
    }

    DestroyRenderer(renderer);
}

static const RegressionCase cases[] = {
    { "draws_around_texture_update", draws_around_texture_update },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
