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
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "SDL_internal.h"
#include "gpu/SDL_sysgpu.h"
#include "regression.h"

/* ========================================================================= */
/* Minimal White-Box Mock GPU Backend (Tier 1 & Tier 2 Configurable)         */
/* ========================================================================= */

typedef struct MockGPUState
{
    bool tier2_enabled;
    Uint32 draw_primitives_calls;
    Uint32 draw_indirect_count_calls;
    Uint32 draw_indexed_indirect_count_calls;
    Uint32 draw_mesh_tasks_calls;
    Uint32 draw_mesh_tasks_indirect_calls;
    Uint32 submit_calls;
    Uint32 cancel_calls;
    Uint32 last_max_draw_count;
    Uint32 last_mesh_x;
} MockGPUState;

typedef struct MockCommandBuffer
{
    CommandBufferCommonHeader common;
} MockCommandBuffer;

typedef struct MockBuffer
{
    BufferCommonHeader common;
} MockBuffer;

typedef struct MockTexture
{
    TextureCommonHeader common;
} MockTexture;

typedef struct MockSampler
{
    int dummy;
} MockSampler;

typedef struct MockPipeline
{
    int dummy;
} MockPipeline;

static void Mock_DestroyDevice(SDL_GPUDevice *device)
{
    SDL_free(device->driverData);
    SDL_free(device);
}

static SDL_GPUCommandBuffer *Mock_AcquireCommandBuffer(SDL_GPURenderer *driverData)
{
    MockCommandBuffer *cb = (MockCommandBuffer *)SDL_calloc(1, sizeof(MockCommandBuffer));
    (void)driverData;
    return (SDL_GPUCommandBuffer *)cb;
}

static void Mock_BeginRenderPass(SDL_GPUCommandBuffer *cb, const SDL_GPURenderPassInfo *info)
{
    (void)cb;
    (void)info;
}

static void Mock_EndRenderPass(SDL_GPUCommandBuffer *cb) { (void)cb; }
static void Mock_BeginComputePass(SDL_GPUCommandBuffer *cb, const SDL_GPUComputePassInfo *info) { (void)cb; (void)info; }
static void Mock_EndComputePass(SDL_GPUCommandBuffer *cb) { (void)cb; }
static void Mock_BeginCopyPass(SDL_GPUCommandBuffer *cb, const SDL_GPUCopyPassInfo *info) { (void)cb; (void)info; }
static void Mock_EndCopyPass(SDL_GPUCommandBuffer *cb) { (void)cb; }
static void Mock_BindGraphicsPipeline(SDL_GPUCommandBuffer *cb, SDL_GPUGraphicsPipeline *p) { (void)cb; (void)p; }

static void Mock_DrawPrimitives(SDL_GPUCommandBuffer *cb, Uint32 nv, Uint32 ni, Uint32 fv, Uint32 fi)
{
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cb;
    MockGPUState *st = (MockGPUState *)hdr->device->driverData;
    (void)nv; (void)ni; (void)fv; (void)fi;
    st->draw_primitives_calls++;
}

static void Mock_ReleaseTexture(SDL_GPURenderer *d, SDL_GPUTexture *t) { (void)d; SDL_free(t); }
static void Mock_ReleaseBuffer(SDL_GPURenderer *d, SDL_GPUBuffer *b) { (void)d; SDL_free(b); }
static void Mock_ReleaseSampler(SDL_GPURenderer *d, SDL_GPUSampler *s) { (void)d; SDL_free(s); }

static bool Mock_Submit(SDL_GPUCommandBuffer *cb)
{
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cb;
    MockGPUState *st = (MockGPUState *)hdr->device->driverData;
    st->submit_calls++;
    SDL_free(cb);
    return true;
}

static bool Mock_Cancel(SDL_GPUCommandBuffer *cb)
{
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cb;
    MockGPUState *st = (MockGPUState *)hdr->device->driverData;
    st->cancel_calls++;
    SDL_free(cb);
    return true;
}

static bool Mock_QueryTier2Capabilities(SDL_GPURenderer *driverData, SDL_GPUTier2Capabilities *caps)
{
    MockGPUState *st = (MockGPUState *)driverData;
    if (!st->tier2_enabled) {
        return true; /* Tier 1 device: leaves optional Tier 2 flags 0 */
    }
    caps->features =
        SDL_GPU_TIER2_FEATURE_BINDLESS_RESOURCES |
        SDL_GPU_TIER2_FEATURE_MULTI_DRAW_INDIRECT_COUNT |
        SDL_GPU_TIER2_FEATURE_ASYNC_COMPUTE_QUEUE |
        SDL_GPU_TIER2_FEATURE_DEDICATED_TRANSFER_QUEUE |
        SDL_GPU_TIER2_FEATURE_TIMELINE_SEMAPHORES |
        SDL_GPU_TIER2_FEATURE_MESH_SHADERS |
        SDL_GPU_TIER2_FEATURE_INLINE_RAY_QUERIES;
    caps->max_bindless_textures = 4096u;
    caps->max_bindless_buffers = 4096u;
    caps->max_bindless_samplers = 512u;
    caps->max_mesh_workgroup_count_x = 65535u;
    caps->max_mesh_workgroup_count_y = 65535u;
    caps->max_mesh_workgroup_count_z = 65535u;
    caps->max_mesh_output_vertices = 256u;
    caps->max_mesh_output_primitives = 256u;
    caps->acceleration_structure_scratch_alignment = 256u;
    caps->has_native_bindless_heap = true;
    caps->has_native_async_compute = true;
    caps->has_native_dedicated_transfer = true;
    return true;
}

static void Mock_DrawPrimitivesIndirectCount(SDL_GPUCommandBuffer *cb, SDL_GPUBuffer *b, Uint32 off, SDL_GPUBuffer *cnt, Uint32 coff, Uint32 maxDraw, Uint32 stride)
{
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cb;
    MockGPUState *st = (MockGPUState *)hdr->device->driverData;
    (void)b; (void)off; (void)cnt; (void)coff; (void)stride;
    st->draw_indirect_count_calls++;
    st->last_max_draw_count = maxDraw;
}

static void Mock_DrawIndexedPrimitivesIndirectCount(SDL_GPUCommandBuffer *cb, SDL_GPUBuffer *b, Uint32 off, SDL_GPUBuffer *cnt, Uint32 coff, Uint32 maxDraw, Uint32 stride)
{
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cb;
    MockGPUState *st = (MockGPUState *)hdr->device->driverData;
    (void)b; (void)off; (void)cnt; (void)coff; (void)stride;
    st->draw_indexed_indirect_count_calls++;
    st->last_max_draw_count = maxDraw;
}

static void Mock_DrawMeshTasks(SDL_GPUCommandBuffer *cb, Uint32 x, Uint32 y, Uint32 z)
{
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cb;
    MockGPUState *st = (MockGPUState *)hdr->device->driverData;
    (void)y; (void)z;
    st->draw_mesh_tasks_calls++;
    st->last_mesh_x = x;
}

static void Mock_DrawMeshTasksIndirect(SDL_GPUCommandBuffer *cb, SDL_GPUBuffer *b, Uint32 off, Uint32 count)
{
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cb;
    MockGPUState *st = (MockGPUState *)hdr->device->driverData;
    (void)b; (void)off; (void)count;
    st->draw_mesh_tasks_indirect_calls++;
}

static SDL_GPUDevice *CreateMockGPUDevice(bool tier2_enabled, bool debug_mode)
{
    SDL_GPUDevice *dev = (SDL_GPUDevice *)SDL_calloc(1, sizeof(SDL_GPUDevice));
    MockGPUState *st = (MockGPUState *)SDL_calloc(1, sizeof(MockGPUState));
    REQUIRE(dev != NULL && st != NULL);
    st->tier2_enabled = tier2_enabled;
    dev->driverData = (SDL_GPURenderer *)st;
    dev->backend = tier2_enabled ? "mock_tier2" : "mock_tier1";
    dev->shader_formats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL;
    dev->debug_mode = debug_mode;
    dev->DestroyDevice = Mock_DestroyDevice;
    dev->AcquireCommandBuffer = Mock_AcquireCommandBuffer;
    dev->BeginRenderPass = Mock_BeginRenderPass;
    dev->EndRenderPass = Mock_EndRenderPass;
    dev->BeginComputePass = Mock_BeginComputePass;
    dev->EndComputePass = Mock_EndComputePass;
    dev->BeginCopyPass = Mock_BeginCopyPass;
    dev->EndCopyPass = Mock_EndCopyPass;
    dev->BindGraphicsPipeline = Mock_BindGraphicsPipeline;
    dev->DrawPrimitives = Mock_DrawPrimitives;
    dev->ReleaseTexture = Mock_ReleaseTexture;
    dev->ReleaseBuffer = Mock_ReleaseBuffer;
    dev->ReleaseSampler = Mock_ReleaseSampler;
    dev->Submit = Mock_Submit;
    dev->Cancel = Mock_Cancel;
    dev->QueryTier2Capabilities = Mock_QueryTier2Capabilities;
    if (tier2_enabled) {
        dev->DrawPrimitivesIndirectCount = Mock_DrawPrimitivesIndirectCount;
        dev->DrawIndexedPrimitivesIndirectCount = Mock_DrawIndexedPrimitivesIndirectCount;
        dev->DrawMeshTasks = Mock_DrawMeshTasks;
        dev->DrawMeshTasksIndirect = Mock_DrawMeshTasksIndirect;
    }
    return dev;
}

static SDL_GPUBuffer *CreateMockBuffer(SDL_GPUBufferUsageFlags usage, Uint32 size)
{
    MockBuffer *b = (MockBuffer *)SDL_calloc(1, sizeof(MockBuffer));
    REQUIRE(b != NULL);
    b->common.usage = usage;
    b->common.size = size;
    return (SDL_GPUBuffer *)b;
}

static SDL_GPUTexture *CreateMockTexture(Uint32 w, Uint32 h)
{
    MockTexture *t = (MockTexture *)SDL_calloc(1, sizeof(MockTexture));
    REQUIRE(t != NULL);
    t->common.info.type = SDL_GPU_TEXTURETYPE_2D;
    t->common.info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    t->common.info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    t->common.info.width = w;
    t->common.info.height = h;
    t->common.info.layer_count_or_depth = 1;
    t->common.info.num_levels = 1;
    return (SDL_GPUTexture *)t;
}

/* ========================================================================= */
/* Test Cases                                                                */
/* ========================================================================= */

static void test_tier2_capability_query_tier1_and_real_device(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Tier 1 mock device must never crash and must report mesh/rayquery/MDI-count unsupported */
    SDL_GPUDevice *t1 = CreateMockGPUDevice(false, true);
    SDL_GPUTier2Capabilities c1;
    CHECK(SDL_GetGPUTier2Capabilities(t1, &c1));
    CHECK((c1.features & SDL_GPU_TIER2_FEATURE_MESH_SHADERS) == 0u);
    CHECK((c1.features & SDL_GPU_TIER2_FEATURE_INLINE_RAY_QUERIES) == 0u);
    CHECK((c1.features & SDL_GPU_TIER2_FEATURE_MULTI_DRAW_INDIRECT_COUNT) == 0u);
    CHECK((c1.features & SDL_GPU_TIER2_FEATURE_TIMELINE_SEMAPHORES) != 0u);
    SDL_DestroyGPUDevice(t1);

    /* Tier 2 mock device reports full feature set */
    SDL_GPUDevice *t2 = CreateMockGPUDevice(true, true);
    SDL_GPUTier2Capabilities c2;
    CHECK(SDL_GetGPUTier2Capabilities(t2, &c2));
    CHECK((c2.features & SDL_GPU_TIER2_FEATURE_BINDLESS_RESOURCES) != 0u);
    CHECK((c2.features & SDL_GPU_TIER2_FEATURE_MULTI_DRAW_INDIRECT_COUNT) != 0u);
    CHECK((c2.features & SDL_GPU_TIER2_FEATURE_MESH_SHADERS) != 0u);
    CHECK((c2.features & SDL_GPU_TIER2_FEATURE_INLINE_RAY_QUERIES) != 0u);
    SDL_DestroyGPUDevice(t2);

    /* Also exercise REAL D3D12 / Vulkan hardware/WARP GPU device if available on this host */
    SDL_GPUDevice *real_dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_DXBC | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, false, NULL);
    if (real_dev) {
        SDL_GPUTier2Capabilities real_caps;
        CHECK(SDL_GetGPUTier2Capabilities(real_dev, &real_caps));
        CHECK((real_caps.features & SDL_GPU_TIER2_FEATURE_TIMELINE_SEMAPHORES) != 0u);
        CHECK(real_caps.max_bindless_textures >= 4096u);
        CHECK(real_caps.acceleration_structure_scratch_alignment == 256u);

        /* Exercise real native timeline semaphore on the live GPU device (e.g. D3D12 ID3D12Fence),
         * including timeout-then-lower-signal-then-wait-higher (regression for shared auto-reset event bug) */
        SDL_GPUTimelineSemaphore *real_sem = SDL_CreateGPUTimelineSemaphore(real_dev, 5ULL);
        REQUIRE(real_sem != NULL);
        CHECK_INT((Sint64)SDL_GetGPUTimelineSemaphoreValue(real_dev, real_sem), 5);
        CHECK(!SDL_WaitGPUTimelineSemaphore(real_dev, real_sem, 7ULL, 5000000ULL)); /* times out at 5ms */
        CHECK(SDL_SignalGPUTimelineSemaphore(real_dev, real_sem, 7ULL));            /* signals the earlier timed-out value */
        CHECK(!SDL_WaitGPUTimelineSemaphore(real_dev, real_sem, 10ULL, 5000000ULL)); /* MUST NOT return spurious early true! */
        CHECK(SDL_SignalGPUTimelineSemaphore(real_dev, real_sem, 10ULL));
        CHECK(SDL_WaitGPUTimelineSemaphore(real_dev, real_sem, 10ULL, 100000000ULL));
        CHECK_INT((Sint64)SDL_GetGPUTimelineSemaphoreValue(real_dev, real_sem), 10);
        SDL_ReleaseGPUTimelineSemaphore(real_dev, real_sem);

        SDL_DestroyGPUDevice(real_dev);
    }

    SDL_Quit();
}

static void test_bindless_handle_lifecycle_and_debug_validation(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_GPUDevice *dev = CreateMockGPUDevice(true, true);

    SDL_GPUTexture *tex1 = CreateMockTexture(64, 64);
    SDL_GPUTexture *tex2 = CreateMockTexture(128, 128);
    SDL_GPUBuffer *buf = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 4096);
    SDL_GPUSampler *smp = (SDL_GPUSampler *)SDL_calloc(1, sizeof(MockSampler));
    REQUIRE(smp != NULL);

    /* Acquire stable handles */
    SDL_GPUTextureHandle ht1 = SDL_AcquireGPUTextureBindlessHandle(dev, tex1);
    SDL_GPUTextureHandle ht1_dup = SDL_AcquireGPUTextureBindlessHandle(dev, tex1);
    SDL_GPUTextureHandle ht2 = SDL_AcquireGPUTextureBindlessHandle(dev, tex2);
    SDL_GPUBufferHandle hb = SDL_AcquireGPUBufferBindlessHandle(dev, buf);
    SDL_GPUSamplerHandle hs = SDL_AcquireGPUSamplerBindlessHandle(dev, smp);

    CHECK(ht1 != SDL_GPU_INVALID_BINDLESS_HANDLE);
    CHECK_INT(ht1, ht1_dup); /* same resource returns identical stable descriptor index */
    CHECK(ht2 != ht1 && ht2 != SDL_GPU_INVALID_BINDLESS_HANDLE);
    CHECK(hb != SDL_GPU_INVALID_BINDLESS_HANDLE);
    CHECK(hs != SDL_GPU_INVALID_BINDLESS_HANDLE);

    CHECK(SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_TEXTURE, ht1));
    CHECK(SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_BUFFER, hb));
    CHECK(SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_SAMPLER, hs));

    /* Refcounted release: first release keeps ht1 valid, second frees it */
    SDL_ReleaseGPUTextureBindlessHandle(dev, ht1);
    CHECK(SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_TEXTURE, ht1));
    SDL_ReleaseGPUTextureBindlessHandle(dev, ht1);
    CHECK(!SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_TEXTURE, ht1));

    /* Releasing underlying GPU resource while handle is still live auto-invalidates it cleanly */
    SDL_ReleaseGPUTexture(dev, tex2);
    CHECK(!SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_TEXTURE, ht2));

    SDL_ReleaseGPUBuffer(dev, buf);
    CHECK(!SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_BUFFER, hb));

    SDL_ReleaseGPUSampler(dev, smp);
    CHECK(!SDL_IsGPUBindlessHandleValid(dev, SDL_GPU_BINDLESS_SAMPLER, hs));

    SDL_ReleaseGPUTexture(dev, tex1);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
}

static void test_multi_draw_indirect_count_validation_and_dispatch(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_GPUDevice *dev = CreateMockGPUDevice(true, true);
    MockGPUState *st = (MockGPUState *)dev->driverData;

    SDL_GPUTexture *rt = CreateMockTexture(64, 64);
    SDL_GPUBuffer *draw_buf = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_INDIRECT, 1024);
    SDL_GPUBuffer *count_buf = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_INDIRECT, 16);
    SDL_GPUBuffer *bad_usage = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, 1024);
    MockPipeline fake_pipe;
    SDL_zero(fake_pipe);

    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(dev);
    REQUIRE(cb != NULL);

    SDL_GPUColorTargetInfo cti;
    SDL_zero(cti);
    cti.texture = rt;
    cti.load_op = SDL_GPU_LOADOP_CLEAR;
    cti.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &cti, 1, NULL);
    REQUIRE(rp != NULL);
    SDL_BindGPUGraphicsPipeline(rp, (SDL_GPUGraphicsPipeline *)&fake_pipe);

    /* Reject invalid usage, unaligned offset, and overflowed draw range */
    SDL_DrawGPUPrimitivesIndirectCount(rp, bad_usage, 0, count_buf, 0, 10, 0);
    CHECK_INT(st->draw_indirect_count_calls, 0);

    SDL_DrawGPUPrimitivesIndirectCount(rp, draw_buf, 0, count_buf, 2, 10, 0); /* misaligned count offset */
    CHECK_INT(st->draw_indirect_count_calls, 0);

    SDL_DrawGPUPrimitivesIndirectCount(rp, draw_buf, 0, count_buf, 0, 1000000u, 16); /* exceeds buffer size */
    CHECK_INT(st->draw_indirect_count_calls, 0);

    /* Valid non-indexed and indexed Multi-Draw Indirect Count calls */
    SDL_DrawGPUPrimitivesIndirectCount(rp, draw_buf, 0, count_buf, 0, 32, sizeof(SDL_GPUIndirectDrawCommand));
    CHECK_INT(st->draw_indirect_count_calls, 1);
    CHECK_INT(st->last_max_draw_count, 32);

    SDL_DrawGPUIndexedPrimitivesIndirectCount(rp, draw_buf, 0, count_buf, 4, 24, sizeof(SDL_GPUIndexedIndirectDrawCommand));
    CHECK_INT(st->draw_indexed_indirect_count_calls, 1);
    CHECK_INT(st->last_max_draw_count, 24);

    SDL_EndGPURenderPass(rp);
    CHECK(SDL_SubmitGPUCommandBuffer(cb));

    SDL_ReleaseGPUBuffer(dev, bad_usage);
    SDL_ReleaseGPUBuffer(dev, count_buf);
    SDL_ReleaseGPUBuffer(dev, draw_buf);
    SDL_ReleaseGPUTexture(dev, rt);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
}

static void test_async_queues_and_timeline_semaphores(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_GPUDevice *dev = CreateMockGPUDevice(true, true);

    SDL_GPUTexture *rt = CreateMockTexture(64, 64);
    SDL_GPUColorTargetInfo cti;
    SDL_zero(cti);
    cti.texture = rt;
    cti.load_op = SDL_GPU_LOADOP_LOAD;
    cti.store_op = SDL_GPU_STOREOP_STORE;

    /* COMPUTE queue forbids RenderPass, allows ComputePass & CopyPass */
    SDL_GPUCommandBuffer *comp_cb = SDL_AcquireGPUCommandBufferOnQueue(dev, SDL_GPU_QUEUE_COMPUTE);
    REQUIRE(comp_cb != NULL);
    CHECK(SDL_BeginGPURenderPass(comp_cb, &cti, 1, NULL) == NULL);
    SDL_GPUComputePass *cp = SDL_BeginGPUComputePass(comp_cb, NULL, 0, NULL, 0);
    REQUIRE(cp != NULL);
    SDL_EndGPUComputePass(cp);

    /* TRANSFER queue forbids both RenderPass and ComputePass, allows CopyPass */
    SDL_GPUCommandBuffer *xfer_cb = SDL_AcquireGPUCommandBufferOnQueue(dev, SDL_GPU_QUEUE_TRANSFER);
    REQUIRE(xfer_cb != NULL);
    CHECK(SDL_BeginGPURenderPass(xfer_cb, &cti, 1, NULL) == NULL);
    CHECK(SDL_BeginGPUComputePass(xfer_cb, NULL, 0, NULL, 0) == NULL);
    SDL_GPUCopyPass *copyp = SDL_BeginGPUCopyPass(xfer_cb);
    REQUIRE(copyp != NULL);
    SDL_EndGPUCopyPass(copyp);

    /* Cross-queue timeline semaphore: TRANSFER (signals 1) -> COMPUTE (waits 1, signals 2) -> GRAPHICS (waits 2, signals 3) */
    SDL_GPUTimelineSemaphore *sem = SDL_CreateGPUTimelineSemaphore(dev, 0ULL);
    REQUIRE(sem != NULL);
    CHECK_INT((Sint64)SDL_GetGPUTimelineSemaphoreValue(dev, sem), 0);
    CHECK(!SDL_WaitGPUTimelineSemaphore(dev, sem, 1ULL, 0ULL)); /* non-blocking poll returns false */

    CHECK(SDL_AddGPUCommandBufferSignalSemaphore(xfer_cb, sem, 1ULL));
    CHECK(SDL_SubmitGPUCommandBuffer(xfer_cb));
    CHECK_INT((Sint64)SDL_GetGPUTimelineSemaphoreValue(dev, sem), 1);

    /* Monotonic guard rejects decreasing value */
    CHECK(!SDL_SignalGPUTimelineSemaphore(dev, sem, 0ULL));

    CHECK(SDL_AddGPUCommandBufferWaitSemaphore(comp_cb, sem, 1ULL));
    CHECK(SDL_AddGPUCommandBufferSignalSemaphore(comp_cb, sem, 2ULL));
    CHECK(SDL_SubmitGPUCommandBuffer(comp_cb));
    CHECK_INT((Sint64)SDL_GetGPUTimelineSemaphoreValue(dev, sem), 2);

    SDL_GPUCommandBuffer *gfx_cb = SDL_AcquireGPUCommandBufferOnQueue(dev, SDL_GPU_QUEUE_GRAPHICS);
    REQUIRE(gfx_cb != NULL);
    CHECK(SDL_AddGPUCommandBufferWaitSemaphore(gfx_cb, sem, 2ULL));
    CHECK(SDL_AddGPUCommandBufferSignalSemaphore(gfx_cb, sem, 3ULL));
    CHECK(SDL_SubmitGPUCommandBuffer(gfx_cb));
    CHECK(SDL_WaitGPUTimelineSemaphore(dev, sem, 3ULL, 100000000ULL));

    /* Cancelled command buffer cleans up pending semaphores cleanly */
    SDL_GPUCommandBuffer *cancel_cb = SDL_AcquireGPUCommandBufferOnQueue(dev, SDL_GPU_QUEUE_COMPUTE);
    REQUIRE(cancel_cb != NULL);
    CHECK(SDL_AddGPUCommandBufferSignalSemaphore(cancel_cb, sem, 99ULL));
    CHECK(SDL_CancelGPUCommandBuffer(cancel_cb));
    CHECK_INT((Sint64)SDL_GetGPUTimelineSemaphoreValue(dev, sem), 3);

    SDL_ReleaseGPUTimelineSemaphore(dev, sem);
    SDL_ReleaseGPUTexture(dev, rt);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
}

static void test_mesh_pipeline_and_ray_query_as_validation(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Tier 1 device gracefully refuses Mesh Pipeline creation */
    SDL_GPUDevice *t1 = CreateMockGPUDevice(false, true);
    const Uint8 dummy_shader[16] = { 1, 2, 3, 4 };
    SDL_GPUMeshPipelineCreateInfo mpci;
    SDL_zero(mpci);
    mpci.mesh_shader_code = dummy_shader;
    mpci.mesh_shader_code_size = sizeof(dummy_shader);
    mpci.mesh_shader_entrypoint = "main";
    mpci.shader_format = SDL_GPU_SHADERFORMAT_SPIRV;
    CHECK(SDL_CreateGPUMeshPipeline(t1, &mpci) == NULL);
    SDL_DestroyGPUDevice(t1);

    /* Tier 2 device creates Mesh Pipeline & dispatches mesh tasks */
    SDL_GPUDevice *t2 = CreateMockGPUDevice(true, true);
    MockGPUState *st = (MockGPUState *)t2->driverData;

    SDL_GPUMeshPipeline *mp = SDL_CreateGPUMeshPipeline(t2, &mpci);
    REQUIRE(mp != NULL);

    SDL_GPUTexture *rt = CreateMockTexture(64, 64);
    SDL_GPUBuffer *mesh_indirect = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_INDIRECT, 128);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(t2);
    REQUIRE(cb != NULL);
    SDL_GPUColorTargetInfo cti;
    SDL_zero(cti);
    cti.texture = rt;
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &cti, 1, NULL);
    REQUIRE(rp != NULL);
    SDL_BindGPUMeshPipeline(rp, mp);
    SDL_DrawGPUMeshTasks(rp, 64, 1, 1);
    SDL_DrawGPUMeshTasksIndirect(rp, mesh_indirect, 0, 4);
    CHECK_INT(st->draw_mesh_tasks_calls, 1);
    CHECK_INT(st->last_mesh_x, 64);
    CHECK_INT(st->draw_mesh_tasks_indirect_calls, 1);
    SDL_EndGPURenderPass(rp);

    /* Regression: mesh_pipeline MUST be reset after SDL_EndGPURenderPass so next pass rejects draw without bind */
    SDL_GPURenderPass *rp2 = SDL_BeginGPURenderPass(cb, &cti, 1, NULL);
    REQUIRE(rp2 != NULL);
    SDL_DrawGPUMeshTasks(rp2, 4, 1, 1);
    CHECK_INT(st->draw_mesh_tasks_calls, 1); /* Must NOT have incremented without re-binding mesh pipeline */
    SDL_EndGPURenderPass(rp2);

    /* BLAS + TLAS Inline Ray Query Acceleration Structure sizing, alignment, and update validation */
    SDL_GPUAccelerationStructureGeometryInfo tri_geom;
    SDL_zero(tri_geom);
    tri_geom.type = SDL_GPU_AS_GEOMETRY_TRIANGLES;
    tri_geom.opaque = true;
    tri_geom.vertex_count = 300; /* 100 triangles */
    tri_geom.vertex_stride = 12;
    tri_geom.vertex_format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;

    SDL_GPUAccelerationStructureBuildInfo binfo;
    SDL_zero(binfo);
    binfo.type = SDL_GPU_ACCELERATION_STRUCTURE_BOTTOM_LEVEL;
    binfo.flags = SDL_GPU_AS_BUILD_FLAG_PREFER_FAST_TRACE | SDL_GPU_AS_BUILD_FLAG_ALLOW_UPDATE;
    binfo.geometries = &tri_geom;
    binfo.num_geometries = 1;

    SDL_GPUAccelerationStructureBuildSizesInfo sizes;
    REQUIRE(SDL_GetGPUAccelerationStructureBuildSizes(t2, &binfo, &sizes));
    CHECK(sizes.acceleration_structure_size >= 4096ULL);
    CHECK(sizes.build_scratch_size >= 4096ULL);
    CHECK_INT(sizes.scratch_alignment, 256);

    SDL_GPUBuffer *as_buf = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, (Uint32)sizes.acceleration_structure_size + 512u);
    SDL_GPUBuffer *scratch_small = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 512u);
    SDL_GPUBuffer *scratch_ok = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, (Uint32)sizes.build_scratch_size + 256u);

    /* Unaligned offset rejected */
    SDL_GPUAccelerationStructureCreateInfo asci;
    SDL_zero(asci);
    asci.type = SDL_GPU_ACCELERATION_STRUCTURE_BOTTOM_LEVEL;
    asci.flags = binfo.flags;
    asci.buffer = as_buf;
    asci.offset = 128; /* misaligned! */
    asci.size = sizes.acceleration_structure_size;
    CHECK(SDL_CreateGPUAccelerationStructure(t2, &asci) == NULL);

    /* Valid 256-byte aligned BLAS */
    asci.offset = 256;
    SDL_GPUAccelerationStructure *blas = SDL_CreateGPUAccelerationStructure(t2, &asci);
    REQUIRE(blas != NULL);

    /* Undersized scratch buffer rejected cleanly */
    binfo.dst = blas;
    binfo.scratch_buffer = scratch_small;
    CHECK(!SDL_BuildGPUAccelerationStructure(cb, &binfo));

    /* Valid initial build + valid in-place refit/update */
    binfo.scratch_buffer = scratch_ok;
    CHECK(SDL_BuildGPUAccelerationStructure(cb, &binfo));
    binfo.update = true;
    binfo.src = blas;
    CHECK(SDL_BuildGPUAccelerationStructure(cb, &binfo));

    SDL_GPUAccelerationStructureHandle as_handle = SDL_GetGPUAccelerationStructureBindlessHandle(t2, blas);
    CHECK(as_handle != SDL_GPU_INVALID_BINDLESS_HANDLE);
    CHECK(SDL_IsGPUBindlessHandleValid(t2, SDL_GPU_BINDLESS_ACCELERATION_STRUCTURE, as_handle));

    CHECK(SDL_SubmitGPUCommandBuffer(cb));

    SDL_ReleaseGPUAccelerationStructure(t2, blas);
    CHECK(!SDL_IsGPUBindlessHandleValid(t2, SDL_GPU_BINDLESS_ACCELERATION_STRUCTURE, as_handle));

    SDL_ReleaseGPUBuffer(t2, scratch_ok);
    SDL_ReleaseGPUBuffer(t2, scratch_small);
    SDL_ReleaseGPUBuffer(t2, as_buf);
    SDL_ReleaseGPUBuffer(t2, mesh_indirect);
    SDL_ReleaseGPUMeshPipeline(t2, mp);
    SDL_ReleaseGPUTexture(t2, rt);
    SDL_DestroyGPUDevice(t2);
    SDL_Quit();
}

static void test_draw_call_scaling_50k_instances_benchmark(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_GPUDevice *dev = CreateMockGPUDevice(true, false);
    MockGPUState *st = (MockGPUState *)dev->driverData;

    const Uint32 NUM_INSTANCES = 50000u;
    SDL_GPUTexture *rt = CreateMockTexture(64, 64);
    SDL_GPUBuffer *indirect_buf = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_INDIRECT, NUM_INSTANCES * (Uint32)sizeof(SDL_GPUIndirectDrawCommand));
    SDL_GPUBuffer *count_buf = CreateMockBuffer(SDL_GPU_BUFFERUSAGE_INDIRECT, 16u);
    MockPipeline fake_pipe;
    SDL_zero(fake_pipe);

    SDL_GPUColorTargetInfo cti;
    SDL_zero(cti);
    cti.texture = rt;

    /* 1. Classic Tier 1 CPU submission loop: 50,000 individual draw calls */
    SDL_GPUCommandBuffer *cb1 = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPURenderPass *rp1 = SDL_BeginGPURenderPass(cb1, &cti, 1, NULL);
    SDL_BindGPUGraphicsPipeline(rp1, (SDL_GPUGraphicsPipeline *)&fake_pipe);
    const Uint64 t1_start = SDL_GetTicksNS();
    for (Uint32 i = 0; i < NUM_INSTANCES; ++i) {
        SDL_DrawGPUPrimitives(rp1, 36, 1, 0, i);
    }
    const Uint64 t1_ns = SDL_GetTicksNS() - t1_start;
    SDL_EndGPURenderPass(rp1);
    CHECK(SDL_SubmitGPUCommandBuffer(cb1));
    CHECK_INT(st->draw_primitives_calls, NUM_INSTANCES);

    /* 2. Tier 2 GPU-driven Multi-Draw Indirect Count submission: 1 CPU call for all 50,000 instances */
    SDL_GPUCommandBuffer *cb2 = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPURenderPass *rp2 = SDL_BeginGPURenderPass(cb2, &cti, 1, NULL);
    SDL_BindGPUGraphicsPipeline(rp2, (SDL_GPUGraphicsPipeline *)&fake_pipe);
    const Uint64 t2_start = SDL_GetTicksNS();
    SDL_DrawGPUPrimitivesIndirectCount(rp2, indirect_buf, 0, count_buf, 0, NUM_INSTANCES, sizeof(SDL_GPUIndirectDrawCommand));
    const Uint64 t2_ns = SDL_GetTicksNS() - t2_start;
    SDL_EndGPURenderPass(rp2);
    CHECK(SDL_SubmitGPUCommandBuffer(cb2));
    CHECK_INT(st->draw_indirect_count_calls, 1);
    CHECK_INT(st->last_max_draw_count, NUM_INSTANCES);

    printf("  [50k Draw-Call Scaling] Tier1 (50k draws): %.3f ms vs Tier2 MDI-Count (1 draw): %.4f ms\n",
           (double)t1_ns * 1e-6, (double)t2_ns * 1e-6);
    CHECK(t2_ns < t1_ns || t2_ns < 50000ULL);

    SDL_ReleaseGPUBuffer(dev, count_buf);
    SDL_ReleaseGPUBuffer(dev, indirect_buf);
    SDL_ReleaseGPUTexture(dev, rt);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
}

typedef struct TimelineWaiterCtx
{
    SDL_GPUDevice *dev;
    SDL_GPUTimelineSemaphore *sem;
    Uint64 target;
    Uint64 timeout_ns;
    SDL_AtomicInt started;
    SDL_AtomicInt done;
    bool result;
} TimelineWaiterCtx;

static int SDLCALL TimelineWaiterThread(void *userdata)
{
    TimelineWaiterCtx *ctx = (TimelineWaiterCtx *)userdata;
    SDL_SetAtomicInt(&ctx->started, 1);
    ctx->result = SDL_WaitGPUTimelineSemaphore(ctx->dev, ctx->sem, ctx->target, ctx->timeout_ns);
    SDL_SetAtomicInt(&ctx->done, 1);
    return 0;
}

static void test_concurrent_native_timeline_waiters_no_lost_wakeup(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    SDL_GPUDevice *dev = SDL_CreateGPUDevice(
        SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_DXBC | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL,
        false, NULL);
    if (!dev) {
        dev = CreateMockGPUDevice(true, false);
    }

    SDL_GPUTimelineSemaphore *sem = SDL_CreateGPUTimelineSemaphore(dev, 0ULL);
    REQUIRE(sem != NULL);

    TimelineWaiterCtx w1;
    TimelineWaiterCtx w2;
    SDL_zero(w1);
    SDL_zero(w2);
    w1.dev = dev;
    w1.sem = sem;
    w1.target = 1ULL;
    w1.timeout_ns = 3000000000ULL;
    w2.dev = dev;
    w2.sem = sem;
    w2.target = 2ULL;
    w2.timeout_ns = 3000000000ULL;

    SDL_Thread *t1 = SDL_CreateThread(TimelineWaiterThread, "tl_wait1", &w1);
    SDL_Thread *t2 = SDL_CreateThread(TimelineWaiterThread, "tl_wait2", &w2);
    REQUIRE(t1 != NULL && t2 != NULL);

    while (!SDL_GetAtomicInt(&w1.started) || !SDL_GetAtomicInt(&w2.started)) {
        SDL_Delay(1);
    }
    /* Let both threads enter the kernel wait concurrently */
    SDL_Delay(20);

    /* Signal 1: waiter 1 MUST wake up promptly even while waiter 2 is still blocked on 2 */
    CHECK(SDL_SignalGPUTimelineSemaphore(dev, sem, 1ULL));
    Uint64 deadline = SDL_GetTicksNS() + 1500000000ULL;
    while (!SDL_GetAtomicInt(&w1.done) && SDL_GetTicksNS() < deadline) {
        SDL_Delay(1);
    }
    CHECK(SDL_GetAtomicInt(&w1.done) == 1);
    CHECK(SDL_GetAtomicInt(&w2.done) == 0);

    /* Signal 2: waiter 2 wakes up cleanly */
    CHECK(SDL_SignalGPUTimelineSemaphore(dev, sem, 2ULL));
    SDL_WaitThread(t1, NULL);
    SDL_WaitThread(t2, NULL);
    CHECK(w1.result);
    CHECK(w2.result);

    SDL_ReleaseGPUTimelineSemaphore(dev, sem);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "tier2_capability_query_tier1_and_real_device", test_tier2_capability_query_tier1_and_real_device },
    { "bindless_handle_lifecycle_and_debug_validation", test_bindless_handle_lifecycle_and_debug_validation },
    { "multi_draw_indirect_count_validation_and_dispatch", test_multi_draw_indirect_count_validation_and_dispatch },
    { "async_queues_and_timeline_semaphores", test_async_queues_and_timeline_semaphores },
    { "mesh_pipeline_and_ray_query_as_validation", test_mesh_pipeline_and_ray_query_as_validation },
    { "draw_call_scaling_50k_instances_benchmark", test_draw_call_scaling_50k_instances_benchmark },
    { "concurrent_native_timeline_waiters_no_lost_wakeup", test_concurrent_native_timeline_waiters_no_lost_wakeup },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
