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

/**
 * # CategoryGPUTier2
 *
 * Opt-in SDL_GPU Tier 2 capability surface built into SDL-SZ for modern
 * GPU-driven rendering across Vulkan, Direct3D 12, and Metal 3:
 *
 * 1. Bindless resource descriptor handles (`SDL_GPUTextureHandle`,
 *    `SDL_GPUBufferHandle`, `SDL_GPUSamplerHandle`) with lifetime validation.
 * 2. Multi-Draw Indirect Count (`SDL_DrawGPUPrimitivesIndirectCount`,
 *    `SDL_DrawGPUIndexedPrimitivesIndirectCount`).
 * 3. Async Compute and Dedicated Transfer queues (`SDL_GPUQueueType`) with
 *    cross-queue Timeline Semaphores (`SDL_GPUTimelineSemaphore`).
 * 4. Mesh & Task shaders (`SDL_GPUMeshPipeline`, `SDL_DrawGPUMeshTasks`).
 * 5. Inline Ray Queries BLAS/TLAS acceleration structures
 *    (`SDL_GPUAccelerationStructure`).
 *
 * Classic Tier 1 SDL_GPU applications remain 100% drop-in compatible with zero
 * overhead; Tier 1 devices safely report unsupported Tier 2 feature bits via
 * `SDL_GetGPUTier2Capabilities()`.
 */

#ifndef SDL_gpu_tier2_h_
#define SDL_gpu_tier2_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_properties.h>

#include <SDL3/SDL_begin_code.h>
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Property enabling opt-in SDL_GPU Tier 2 capabilities at device creation time.
 *
 * \since This macro is available since SDL-SZ 3.6.0.
 */
#define SDL_PROP_GPU_DEVICE_CREATE_TIER2_ENABLE_BOOLEAN "SDL.gpu.device.create.tier2.enable"

/**
 * Bitmask of opt-in SDL_GPU Tier 2 capabilities supported by a GPU device.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_GPUTier2FeatureFlags;

#define SDL_GPU_TIER2_FEATURE_BINDLESS_RESOURCES        (1u << 0) /**< Stable Uint32 bindless texture/buffer/sampler handles. */
#define SDL_GPU_TIER2_FEATURE_MULTI_DRAW_INDIRECT_COUNT (1u << 1) /**< GPU-count Multi-Draw Indirect draw commands. */
#define SDL_GPU_TIER2_FEATURE_ASYNC_COMPUTE_QUEUE       (1u << 2) /**< Concurrent async compute queue submission. */
#define SDL_GPU_TIER2_FEATURE_DEDICATED_TRANSFER_QUEUE  (1u << 3) /**< Dedicated DMA transfer queue submission. */
#define SDL_GPU_TIER2_FEATURE_TIMELINE_SEMAPHORES       (1u << 4) /**< 64-bit monotonic timeline semaphores (ID3D12Fence / VK_KHR_timeline_semaphore / MTLSharedEvent). */
#define SDL_GPU_TIER2_FEATURE_MESH_SHADERS              (1u << 5) /**< Task/Amplification and Mesh shader pipelines. */
#define SDL_GPU_TIER2_FEATURE_INLINE_RAY_QUERIES        (1u << 6) /**< BLAS/TLAS acceleration structures for inline RayQuery. */

/**
 * Tier 2 hardware limits and capability bitmask reported by `SDL_GetGPUTier2Capabilities()`.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUTier2Capabilities
{
    SDL_GPUTier2FeatureFlags features;             /**< Bitmask of supported `SDL_GPU_TIER2_FEATURE_*` flags. */
    Uint32 max_bindless_textures;                  /**< Maximum concurrent bindless texture handles. */
    Uint32 max_bindless_buffers;                   /**< Maximum concurrent bindless buffer handles. */
    Uint32 max_bindless_samplers;                  /**< Maximum concurrent bindless sampler handles. */
    Uint32 max_mesh_workgroup_count_x;             /**< Maximum X mesh task dispatch count. */
    Uint32 max_mesh_workgroup_count_y;             /**< Maximum Y mesh task dispatch count. */
    Uint32 max_mesh_workgroup_count_z;             /**< Maximum Z mesh task dispatch count. */
    Uint32 max_mesh_output_vertices;               /**< Maximum vertices emitted per mesh shader workgroup. */
    Uint32 max_mesh_output_primitives;             /**< Maximum primitives emitted per mesh shader workgroup. */
    Uint32 acceleration_structure_scratch_alignment; /**< Required byte alignment for AS scratch buffers (typically 256). */
    bool has_native_bindless_heap;                 /**< True when backend exposes SM 6.6 / descriptor_indexing / Metal 3 heap directly. */
    bool has_native_async_compute;                 /**< True when backend exposes an independent hardware compute queue. */
    bool has_native_dedicated_transfer;            /**< True when backend exposes an independent hardware copy/DMA queue. */
} SDL_GPUTier2Capabilities;

/* ========================================================================= */
/* 1. Bindless Resource Handles                                              */
/* ========================================================================= */

/** Sentinel invalid bindless descriptor index. */
#define SDL_GPU_INVALID_BINDLESS_HANDLE 0xFFFFFFFFu

typedef Uint32 SDL_GPUTextureHandle;
typedef Uint32 SDL_GPUBufferHandle;
typedef Uint32 SDL_GPUSamplerHandle;
typedef Uint32 SDL_GPUAccelerationStructureHandle;

typedef enum SDL_GPUBindlessResourceType
{
    SDL_GPU_BINDLESS_TEXTURE = 0,
    SDL_GPU_BINDLESS_BUFFER = 1,
    SDL_GPU_BINDLESS_SAMPLER = 2,
    SDL_GPU_BINDLESS_ACCELERATION_STRUCTURE = 3
} SDL_GPUBindlessResourceType;

/* ========================================================================= */
/* 2. Async Queues & Timeline Semaphores                                     */
/* ========================================================================= */

typedef enum SDL_GPUQueueType
{
    SDL_GPU_QUEUE_GRAPHICS = 0, /**< Universal graphics + compute + copy queue. */
    SDL_GPU_QUEUE_COMPUTE = 1,  /**< Async compute + copy queue (no render passes). */
    SDL_GPU_QUEUE_TRANSFER = 2  /**< Dedicated DMA copy/transfer queue (copy passes only). */
} SDL_GPUQueueType;

typedef struct SDL_GPUTimelineSemaphore SDL_GPUTimelineSemaphore;

/* ========================================================================= */
/* 3. Mesh & Task Shaders                                                    */
/* ========================================================================= */

typedef struct SDL_GPUMeshPipeline SDL_GPUMeshPipeline;

typedef struct SDL_GPUMeshPipelineCreateInfo
{
    const Uint8 *task_shader_code;             /**< Optional Task/Amplification shader bytecode (NULL to omit). */
    size_t task_shader_code_size;              /**< Size of `task_shader_code` in bytes. */
    const char *task_shader_entrypoint;        /**< Entrypoint for task shader (NULL if no task shader). */
    const Uint8 *mesh_shader_code;             /**< Required Mesh shader bytecode. */
    size_t mesh_shader_code_size;              /**< Size of `mesh_shader_code` in bytes. */
    const char *mesh_shader_entrypoint;        /**< Entrypoint for mesh shader. */
    SDL_GPUShader *fragment_shader;            /**< Optional fragment shader (NULL for depth-only mesh passes). */
    SDL_GPUShaderFormat shader_format;         /**< Bytecode format (`SPIRV`, `DXIL`, `MSL`, etc.). */
    SDL_GPURasterizerState rasterizer_state;   /**< Rasterizer state. */
    SDL_GPUMultisampleState multisample_state; /**< Multisample state. */
    SDL_GPUDepthStencilState depth_stencil_state; /**< Depth/stencil state. */
    SDL_GPUGraphicsPipelineTargetInfo target_info; /**< Render target format & blend state description. */
    SDL_PropertiesID props;                    /**< Optional creation properties. */
} SDL_GPUMeshPipelineCreateInfo;

/* ========================================================================= */
/* 4. Inline Ray Queries (BLAS / TLAS Acceleration Structures)               */
/* ========================================================================= */

typedef struct SDL_GPUAccelerationStructure SDL_GPUAccelerationStructure;

typedef enum SDL_GPUAccelerationStructureType
{
    SDL_GPU_ACCELERATION_STRUCTURE_BOTTOM_LEVEL = 0, /**< Bottom-level triangle/AABB geometry BLAS. */
    SDL_GPU_ACCELERATION_STRUCTURE_TOP_LEVEL = 1     /**< Top-level scene instance TLAS. */
} SDL_GPUAccelerationStructureType;

typedef Uint32 SDL_GPUAccelerationStructureBuildFlags;

#define SDL_GPU_AS_BUILD_FLAG_PREFER_FAST_TRACE (1u << 0)
#define SDL_GPU_AS_BUILD_FLAG_PREFER_FAST_BUILD (1u << 1)
#define SDL_GPU_AS_BUILD_FLAG_ALLOW_UPDATE      (1u << 2)
#define SDL_GPU_AS_BUILD_FLAG_ALLOW_COMPACTION  (1u << 3)

typedef enum SDL_GPUAccelerationStructureGeometryType
{
    SDL_GPU_AS_GEOMETRY_TRIANGLES = 0,
    SDL_GPU_AS_GEOMETRY_INSTANCES = 1
} SDL_GPUAccelerationStructureGeometryType;

typedef struct SDL_GPUAccelerationStructureGeometryInfo
{
    SDL_GPUAccelerationStructureGeometryType type; /**< Triangles (BLAS) or Instances (TLAS). */
    bool opaque;                                   /**< Hint that geometry invokes no any-hit shaders. */
    SDL_GPUBuffer *vertex_buffer;                  /**< Triangle vertex buffer (BLAS) or instance descriptor buffer (TLAS). */
    Uint32 vertex_offset;                          /**< Byte offset into `vertex_buffer`. */
    Uint32 vertex_stride;                          /**< Stride in bytes per vertex or instance record. */
    Uint32 vertex_count;                           /**< Number of vertices (BLAS) or instances (TLAS). */
    SDL_GPUVertexElementFormat vertex_format;      /**< Position format (e.g. `SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3`). */
    SDL_GPUBuffer *index_buffer;                   /**< Optional triangle index buffer (NULL for non-indexed). */
    Uint32 index_offset;                           /**< Byte offset into `index_buffer`. */
    Uint32 index_count;                            /**< Number of indices (0 if non-indexed). */
    SDL_GPUIndexElementSize index_element_size;    /**< 16-bit or 32-bit index size. */
} SDL_GPUAccelerationStructureGeometryInfo;

typedef struct SDL_GPUAccelerationStructureBuildSizesInfo
{
    Uint64 acceleration_structure_size; /**< Required backing buffer size in bytes for the acceleration structure. */
    Uint64 build_scratch_size;          /**< Required scratch buffer size in bytes for initial build. */
    Uint64 update_scratch_size;         /**< Required scratch buffer size in bytes for in-place refit/update. */
    Uint32 scratch_alignment;           /**< Required byte alignment for scratch buffer offset. */
} SDL_GPUAccelerationStructureBuildSizesInfo;

typedef struct SDL_GPUAccelerationStructureCreateInfo
{
    SDL_GPUAccelerationStructureType type;        /**< BLAS or TLAS. */
    SDL_GPUAccelerationStructureBuildFlags flags; /**< Build flags used during creation/validation. */
    SDL_GPUBuffer *buffer;                        /**< Backing GPU storage buffer. */
    Uint64 offset;                                /**< Byte offset inside `buffer` (256-byte aligned). */
    Uint64 size;                                  /**< Byte size of acceleration structure storage. */
    SDL_PropertiesID props;                       /**< Optional properties. */
} SDL_GPUAccelerationStructureCreateInfo;

typedef struct SDL_GPUAccelerationStructureBuildInfo
{
    SDL_GPUAccelerationStructureType type;                /**< BLAS or TLAS. */
    SDL_GPUAccelerationStructureBuildFlags flags;         /**< Build flags. */
    bool update;                                          /**< True to refit/update an existing AS created with `ALLOW_UPDATE`. */
    SDL_GPUAccelerationStructure *src;                    /**< Source AS when `update == true` (may alias `dst`). */
    SDL_GPUAccelerationStructure *dst;                    /**< Destination AS to build or update. */
    SDL_GPUBuffer *scratch_buffer;                        /**< Scratch GPU buffer. */
    Uint64 scratch_offset;                                /**< Aligned byte offset into `scratch_buffer`. */
    const SDL_GPUAccelerationStructureGeometryInfo *geometries; /**< Array of geometry/instance descriptors. */
    Uint32 num_geometries;                                /**< Number of elements in `geometries`. */
} SDL_GPUAccelerationStructureBuildInfo;

/* ========================================================================= */
/* Tier 2 Public Functions                                                   */
/* ========================================================================= */

/**
 * Query opt-in Tier 2 GPU capabilities supported by a GPU device.
 *
 * \param device a GPU context.
 * \param capabilities a pointer filled in with Tier 2 capability flags and limits.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetGPUTier2Capabilities(
    SDL_GPUDevice *device,
    SDL_GPUTier2Capabilities *capabilities);

/* Bindless Resource Heap API */

/**
 * Acquire a stable bindless descriptor handle for a GPU texture.
 *
 * \param device a GPU context.
 * \param texture the GPU texture to register in the bindless heap.
 * \returns a valid bindless texture handle, or SDL_GPU_INVALID_BINDLESS_HANDLE on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUTextureHandle SDLCALL SDL_AcquireGPUTextureBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUTexture *texture);

/**
 * Release a reference to a bindless texture handle.
 *
 * \param device a GPU context.
 * \param handle the bindless texture handle to release.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPUTextureBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUTextureHandle handle);

/**
 * Acquire a stable bindless descriptor handle for a GPU buffer.
 *
 * \param device a GPU context.
 * \param buffer the GPU buffer to register in the bindless heap.
 * \returns a valid bindless buffer handle, or SDL_GPU_INVALID_BINDLESS_HANDLE on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUBufferHandle SDLCALL SDL_AcquireGPUBufferBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUBuffer *buffer);

/**
 * Release a reference to a bindless buffer handle.
 *
 * \param device a GPU context.
 * \param handle the bindless buffer handle to release.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPUBufferBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUBufferHandle handle);

/**
 * Acquire a stable bindless descriptor handle for a GPU sampler.
 *
 * \param device a GPU context.
 * \param sampler the GPU sampler to register in the bindless heap.
 * \returns a valid bindless sampler handle, or SDL_GPU_INVALID_BINDLESS_HANDLE on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUSamplerHandle SDLCALL SDL_AcquireGPUSamplerBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUSampler *sampler);

/**
 * Release a reference to a bindless sampler handle.
 *
 * \param device a GPU context.
 * \param handle the bindless sampler handle to release.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPUSamplerBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUSamplerHandle handle);

/**
 * Check whether a bindless resource handle is currently valid and live.
 *
 * \param device a GPU context.
 * \param type the bindless resource table category.
 * \param handle the bindless descriptor index to validate.
 * \returns true if the handle refers to a live registered resource, false otherwise.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_IsGPUBindlessHandleValid(
    SDL_GPUDevice *device,
    SDL_GPUBindlessResourceType type,
    Uint32 handle);

/* Multi-Draw Indirect Count API */

/**
 * Draw non-indexed primitives using a GPU-driven indirect draw count buffer.
 *
 * \param render_pass a render pass handle.
 * \param buffer a buffer containing indirect draw commands.
 * \param offset the byte offset into the indirect draw buffer.
 * \param count_buffer a buffer containing a 32-bit unsigned draw count.
 * \param count_buffer_offset the 4-byte-aligned byte offset into `count_buffer`.
 * \param max_draw_count the maximum number of draws to execute.
 * \param stride the byte stride between indirect draw commands (0 for tightly packed).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_DrawGPUPrimitivesIndirectCount(
    SDL_GPURenderPass *render_pass,
    SDL_GPUBuffer *buffer,
    Uint32 offset,
    SDL_GPUBuffer *count_buffer,
    Uint32 count_buffer_offset,
    Uint32 max_draw_count,
    Uint32 stride);

/**
 * Draw indexed primitives using a GPU-driven indirect draw count buffer.
 *
 * \param render_pass a render pass handle.
 * \param buffer a buffer containing indexed indirect draw commands.
 * \param offset the byte offset into the indirect draw buffer.
 * \param count_buffer a buffer containing a 32-bit unsigned draw count.
 * \param count_buffer_offset the 4-byte-aligned byte offset into `count_buffer`.
 * \param max_draw_count the maximum number of draws to execute.
 * \param stride the byte stride between indexed indirect draw commands (0 for tightly packed).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_DrawGPUIndexedPrimitivesIndirectCount(
    SDL_GPURenderPass *render_pass,
    SDL_GPUBuffer *buffer,
    Uint32 offset,
    SDL_GPUBuffer *count_buffer,
    Uint32 count_buffer_offset,
    Uint32 max_draw_count,
    Uint32 stride);

/* Async Compute / Dedicated Transfer Queues & Timeline Semaphores API */

/**
 * Acquire a command buffer targeting a specific GPU queue family.
 *
 * \param device a GPU context.
 * \param queue_type the desired queue family (graphics, async compute, or transfer).
 * \returns a command buffer handle, or NULL on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUCommandBuffer *SDLCALL SDL_AcquireGPUCommandBufferOnQueue(
    SDL_GPUDevice *device,
    SDL_GPUQueueType queue_type);

/**
 * Create a monotonic 64-bit GPU timeline semaphore.
 *
 * \param device a GPU context.
 * \param initial_value the initial counter value of the timeline semaphore.
 * \returns a timeline semaphore handle, or NULL on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUTimelineSemaphore *SDLCALL SDL_CreateGPUTimelineSemaphore(
    SDL_GPUDevice *device,
    Uint64 initial_value);

/**
 * Destroy a GPU timeline semaphore.
 *
 * \param device a GPU context.
 * \param semaphore the timeline semaphore to destroy.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPUTimelineSemaphore(
    SDL_GPUDevice *device,
    SDL_GPUTimelineSemaphore *semaphore);

/**
 * Query the current completed counter value of a GPU timeline semaphore.
 *
 * \param device a GPU context.
 * \param semaphore the timeline semaphore to query.
 * \returns the current completed 64-bit timeline value.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC Uint64 SDLCALL SDL_GetGPUTimelineSemaphoreValue(
    SDL_GPUDevice *device,
    SDL_GPUTimelineSemaphore *semaphore);

/**
 * Signal a GPU timeline semaphore from the host to a monotonically non-decreasing value.
 *
 * \param device a GPU context.
 * \param semaphore the timeline semaphore to signal.
 * \param value the target monotonic 64-bit value.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SignalGPUTimelineSemaphore(
    SDL_GPUDevice *device,
    SDL_GPUTimelineSemaphore *semaphore,
    Uint64 value);

/**
 * Wait on the host until a GPU timeline semaphore reaches at least `value`.
 *
 * \param device a GPU context.
 * \param semaphore the timeline semaphore to wait on.
 * \param value the target 64-bit value to wait for.
 * \param timeout_ns maximum wait duration in nanoseconds (0 to poll, SDL_MAX_UINT64 to wait indefinitely).
 * \returns true if the semaphore reached `value`, or false on timeout or error.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_WaitGPUTimelineSemaphore(
    SDL_GPUDevice *device,
    SDL_GPUTimelineSemaphore *semaphore,
    Uint64 value,
    Uint64 timeout_ns);

/**
 * Attach a timeline semaphore wait dependency to a command buffer before submission.
 *
 * \param command_buffer a command buffer handle.
 * \param semaphore the timeline semaphore to wait on.
 * \param wait_value the timeline value that must be reached before execution.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AddGPUCommandBufferWaitSemaphore(
    SDL_GPUCommandBuffer *command_buffer,
    SDL_GPUTimelineSemaphore *semaphore,
    Uint64 wait_value);

/**
 * Attach a timeline semaphore signal operation to a command buffer upon submission.
 *
 * \param command_buffer a command buffer handle.
 * \param semaphore the timeline semaphore to signal.
 * \param signal_value the timeline value to signal upon completion.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AddGPUCommandBufferSignalSemaphore(
    SDL_GPUCommandBuffer *command_buffer,
    SDL_GPUTimelineSemaphore *semaphore,
    Uint64 signal_value);

/* Mesh & Task Shader Pipeline API */

/**
 * Create a Mesh/Task shader graphics pipeline.
 *
 * \param device a GPU context.
 * \param createinfo a struct describing the mesh, optional task, and fragment shader stages.
 * \returns a mesh pipeline handle, or NULL on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUMeshPipeline *SDLCALL SDL_CreateGPUMeshPipeline(
    SDL_GPUDevice *device,
    const SDL_GPUMeshPipelineCreateInfo *createinfo);

/**
 * Destroy a Mesh/Task shader graphics pipeline.
 *
 * \param device a GPU context.
 * \param pipeline the mesh pipeline to release.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPUMeshPipeline(
    SDL_GPUDevice *device,
    SDL_GPUMeshPipeline *pipeline);

/**
 * Bind a Mesh/Task shader pipeline within an active render pass.
 *
 * \param render_pass a render pass handle.
 * \param pipeline the mesh pipeline to bind.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_BindGPUMeshPipeline(
    SDL_GPURenderPass *render_pass,
    SDL_GPUMeshPipeline *pipeline);

/**
 * Dispatch mesh/task shader workgroups within an active render pass.
 *
 * \param render_pass a render pass handle.
 * \param groupcount_x the number of workgroups along X.
 * \param groupcount_y the number of workgroups along Y.
 * \param groupcount_z the number of workgroups along Z.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_DrawGPUMeshTasks(
    SDL_GPURenderPass *render_pass,
    Uint32 groupcount_x,
    Uint32 groupcount_y,
    Uint32 groupcount_z);

/**
 * Dispatch mesh/task shader workgroups indirectly from a GPU buffer.
 *
 * \param render_pass a render pass handle.
 * \param buffer a buffer containing indirect mesh task dispatch commands.
 * \param offset the byte offset into `buffer`.
 * \param draw_count the number of indirect dispatches to execute.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_DrawGPUMeshTasksIndirect(
    SDL_GPURenderPass *render_pass,
    SDL_GPUBuffer *buffer,
    Uint32 offset,
    Uint32 draw_count);

/* Inline Ray Queries (BLAS / TLAS Acceleration Structure) API */

/**
 * Compute required buffer and scratch sizes for building or updating an acceleration structure.
 *
 * \param device a GPU context.
 * \param build_info geometry and build flag description.
 * \param sizes_out a pointer filled in with aligned AS and scratch byte sizes.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetGPUAccelerationStructureBuildSizes(
    SDL_GPUDevice *device,
    const SDL_GPUAccelerationStructureBuildInfo *build_info,
    SDL_GPUAccelerationStructureBuildSizesInfo *sizes_out);

/**
 * Create a BLAS or TLAS acceleration structure backed by a GPU buffer slice.
 *
 * \param device a GPU context.
 * \param createinfo a struct specifying the AS type, flags, backing buffer, offset, and size.
 * \returns an acceleration structure handle, or NULL on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUAccelerationStructure *SDLCALL SDL_CreateGPUAccelerationStructure(
    SDL_GPUDevice *device,
    const SDL_GPUAccelerationStructureCreateInfo *createinfo);

/**
 * Destroy an acceleration structure and invalidate any associated bindless handle.
 *
 * \param device a GPU context.
 * \param acceleration_structure the acceleration structure to release.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPUAccelerationStructure(
    SDL_GPUDevice *device,
    SDL_GPUAccelerationStructure *acceleration_structure);

/**
 * Record an acceleration structure build or in-place update on a command buffer.
 *
 * \param command_buffer a graphics or compute command buffer handle.
 * \param build_info destination AS, scratch buffer, and geometry/instance inputs.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_BuildGPUAccelerationStructure(
    SDL_GPUCommandBuffer *command_buffer,
    const SDL_GPUAccelerationStructureBuildInfo *build_info);

/**
 * Acquire a bindless descriptor handle for an acceleration structure for inline ray queries.
 *
 * \param device a GPU context.
 * \param acceleration_structure the acceleration structure to register.
 * \returns a valid bindless AS handle, or SDL_GPU_INVALID_BINDLESS_HANDLE on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_GPUAccelerationStructureHandle SDLCALL SDL_GetGPUAccelerationStructureBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUAccelerationStructure *acceleration_structure);

#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_gpu_tier2_h_ */
