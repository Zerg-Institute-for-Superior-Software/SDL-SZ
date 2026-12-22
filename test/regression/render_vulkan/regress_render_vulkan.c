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

/* Draws triangles that don't fit into the vertex buffers the renderer starts with */
static void DrawLargeGeometry(SDL_Renderer *renderer, float x, float y)
{
    static SDL_Vertex vertices[3000];
    int i;

    for (i = 0; i < SDL_arraysize(vertices); ++i) {
        vertices[i].position.x = x;
        vertices[i].position.y = y;
        vertices[i].color.a = 1.0f;
    }
    CHECK(SDL_RenderGeometry(renderer, NULL, vertices, SDL_arraysize(vertices), NULL, 0));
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

/* Frames that the queue hasn't finished yet must keep their vertices when the next one is drawn */
static void draws_of_unfinished_frames(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int frame, run;

    for (run = 0; run < 2; ++run) {
        fake_queue.busy = (run == 1);
        fake_render.num_draws = 0;
        for (frame = 0; frame < 12; ++frame) {
            /* Some frames replace a vertex buffer with a larger one */
            if (frame == 2 || frame == 9) {
                DrawLargeGeometry(renderer, 1.0f + frame, 2.0f);
            } else {
                DrawRect(renderer, NULL, 1.0f + frame, 2.0f);
            }
            CHECK(SDL_RenderPresent(renderer));
        }
        CHECK(fake_queue.busy == (fake_queue.num_submissions > 1));
        fake_vkQueueWaitIdle(VK_NULL_HANDLE);

        CHECK_INT(fake_render.num_draws, 12);
        for (frame = 0; frame < 12; ++frame) {
            CHECK_INT(fake_render.draws[frame].position[0], 1 + frame);
        }
    }

    DestroyRenderer(renderer);
}

/* If there is no memory for the vertices, the draws fail, and later ones work again */
static void out_of_memory_vertices(void)
{
    static const char *const functions[] = { "vkCreateBuffer", "vkAllocateMemory", "vkBindBufferMemory", "vkMapMemory" };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));

        DrawLargeGeometry(renderer, 3.0f, 4.0f);
        fake.failing_function = functions[i];
        SDL_ClearError();
        CHECK(!SDL_FlushRenderer(renderer));
        CHECK(SDL_strstr(SDL_GetError(), functions[i]) != NULL);
        fake.failing_function = NULL;

        fake_render.num_draws = 0;
        DrawRect(renderer, NULL, 5.0f, 6.0f);
        CHECK(SDL_FlushRenderer(renderer));
        DrawLargeGeometry(renderer, 7.0f, 8.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(fake_render.num_draws, 2);
        CHECK_INT(fake_render.draws[0].position[0], 5);
        CHECK_INT(fake_render.draws[1].position[0], 7);
        CHECK(SDL_RenderPresent(renderer));

        /* Start again with small vertex buffers */
        SDL_DestroyRenderer(renderer);
        renderer = SDL_CreateRenderer(window, "vulkan");
        REQUIRE(renderer != NULL);
    }

    DestroyRenderer(renderer);
}

static const RegressionCase cases[] = {
    { "draws_around_texture_update", draws_around_texture_update },
    { "out_of_memory_vertices", out_of_memory_vertices },
    { "draws_of_unfinished_frames", draws_of_unfinished_frames },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
