/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The GPU renderer with SDL_GPU's Vulkan backend, on a Vulkan driver that draws nothing */
#include "SDL_internal.h"

#include "regression.h"

#include "../render_vulkan/fake_render_vulkan.h"

static SDL_Renderer *CreateRenderer(void)
{
    return CreateRendererWithDriver("gpu");
}

/* The vertices need a buffer for the GPU and one for the upload, this lets one of them fail */
static void FailToDrawLargeGeometry(SDL_Renderer *renderer, int num_created_buffers)
{
    DrawLargeGeometry(renderer, 1.0f, 2.0f);
    fake.failing_function = "vkCreateBuffer";
    fake.failing_after = num_created_buffers;
    CHECK(!SDL_FlushRenderer(renderer));
    fake.failing_function = NULL;
}

/* If there is no memory for the vertices, the draws fail, and later ones work again */
static void out_of_memory_vertices(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < 2; ++i) {
        SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);

        FailToDrawLargeGeometry(renderer, i);
        fake.num_draws = 0;
        DrawRect(renderer, texture, 3.0f, 4.0f);
        CHECK(SDL_FlushRenderer(renderer));
        DrawLargeGeometry(renderer, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(fake.num_draws, 2);
        CHECK(SDL_RenderPresent(renderer));
        SDL_DestroyRenderer(renderer);

        renderer = SDL_CreateRenderer(window, "gpu");
        REQUIRE(renderer != NULL);
        FailToDrawLargeGeometry(renderer, i);
        SDL_DestroyRenderer(renderer);

        renderer = SDL_CreateRenderer(window, "gpu");
        REQUIRE(renderer != NULL);
    }

    DestroyRenderer(renderer);
}

static const RegressionCase cases[] = {
    { "out_of_memory_vertices", out_of_memory_vertices },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
