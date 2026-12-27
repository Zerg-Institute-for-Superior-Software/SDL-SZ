/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A Metal device that keeps buffers in memory and doesn't draw. Copies are
 * done at once, but a command buffer is only completed when somebody waits for
 * it. The device has the features of a Mac with a GPU that is not from Apple.
 */
#ifndef fake_metal_h_
#define fake_metal_h_

#include <Metal/Metal.h>

typedef struct FakeMetal
{
    /* What the test can change */
    NSUInteger max_buffer_length; /* larger buffers can't be created */
    BOOL fail_textures;           /* textures can't be created */
    BOOL has_timestamps;
    BOOL apple_gpu_family;        /* device supports MTLGPUFamilyApple1 (Apple Silicon / TBDR) */
    void (*wait_hook)(void);      /* called at the end of a wait for a command buffer, which is completed then */

    /* What the driver did */
    int num_errors; /* things that a real device doesn't allow */
    int num_draws;
    int num_dispatches;
    MTLStorageMode last_texture_storage_mode;
    MTLVertexStepFunction vertex_step[2];
    NSUInteger vertex_rate[2];
    NSUInteger vertex_stride[2];
    const uint8_t *compute_buffers[31]; /* what the last dispatch had in the buffer argument table */
} FakeMetal;

extern FakeMetal fake_metal;

/* The descriptor of the last render pass */
extern MTLRenderPassDescriptor *FakeMetal_GetRenderPass(void);

/* A copy from a texture fills the block of texels (x, y, z) with this byte */
extern uint8_t FakeMetal_GetTexel(NSUInteger x, NSUInteger y, NSUInteger z);

/* The number of objects of the driver that are still alive */
extern int FakeMetal_CountObjects(void);

/* Fires all queued MTLDrawable presented handlers */
extern void FakeMetal_CompletePresentedHandlers(void);

/* Returns the number of queued MTLDrawable presented handlers */
extern int FakeMetal_CountPendingPresentedHandlers(void);

/* Triggers the active fake CVDisplayLink callback once */
extern void FakeMetal_TickDisplayLink(void);

/* Stops the active fake CVDisplayLink without releasing it */
extern void FakeMetal_StopActiveDisplayLink(void);

/* Returns the number of live CVDisplayLink instances */
extern int FakeMetal_CountDisplayLinks(void);

#endif /* fake_metal_h_ */
