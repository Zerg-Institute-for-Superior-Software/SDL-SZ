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
#include "SDL_sysgpu.h"
#include "SDL_gpu_hotreload_c.h"
#include "../core/SDL_xray_c.h"

#define SDL_HOTRELOAD_MAX_SHADERS        128u
#define SDL_HOTRELOAD_MAX_PIPELINES      128u
#define SDL_HOTRELOAD_MAX_DEPS_PER_FILE  16u
#define SDL_HOTRELOAD_MAX_RETIRED        256u
#define SDL_HOTRELOAD_RETIRE_LATENCY     (MAX_FRAMES_IN_FLIGHT + 1u)
#define SDL_HOTRELOAD_POLL_MS            80u
#define SDL_HOTRELOAD_MAX_INCLUDE_DEPTH  8u

typedef struct SDL_WatchedFile
{
    char path[512];
    SDL_Time modify_time;
    Uint64 file_size;
    Uint64 content_hash;
    bool valid;
} SDL_WatchedFile;

typedef struct SDL_TrackedShader
{
    bool in_use;
    bool caller_released;
    bool is_compute;
    Uint64 slot_generation;
    SDL_GPUShader *original_handle;
    SDL_GPUShader *active_handle;

    /* Copy of create info for rebuilds */
    SDL_GPUShaderCreateInfo2 shader_info;
    SDL_GPUComputePipelineCreateInfo compute_info;
    char entrypoint[128];
    char source_path[512];
    char compile_command[512];
    char compile_flags[256];
    char include_dir[512];

    /* Primary file (index 0) + discovered #include dependencies */
    SDL_WatchedFile deps[SDL_HOTRELOAD_MAX_DEPS_PER_FILE];
    Uint32 dep_count;

    /* Pending compiled bytecode staged by background worker */
    bool has_pending_result;
    bool pending_compile_ok;
    Uint8 *pending_bytecode;
    size_t pending_bytecode_size;
    char pending_error[256];
} SDL_TrackedShader;

typedef struct SDL_TrackedPipeline
{
    bool in_use;
    bool is_compute;
    Uint64 slot_generation;
    void *original_handle;
    void *active_handle;

    /* For graphics pipelines */
    SDL_GPUShader *orig_vertex_shader;
    SDL_GPUShader *orig_fragment_shader;
    SDL_GPUGraphicsPipelineCreateInfo gfx_info;
    SDL_GPUColorTargetDescription *color_descs;
    SDL_GPUVertexBufferDescription *vb_descs;
    SDL_GPUVertexAttribute *va_descs;

    /* For compute pipelines: index in shaders[] holding compute source metadata */
    int compute_shader_index;
} SDL_TrackedPipeline;

typedef enum SDL_RetiredKind
{
    SDL_RETIRED_NONE = 0,
    SDL_RETIRED_SHADER = 1,
    SDL_RETIRED_GRAPHICS_PIPELINE = 2,
    SDL_RETIRED_COMPUTE_PIPELINE = 3
} SDL_RetiredKind;

typedef struct SDL_RetiredResource
{
    SDL_RetiredKind kind;
    void *handle;
    Uint64 retire_after_frame;
} SDL_RetiredResource;

typedef struct SDL_GPUHotReloadState
{
    SDL_GPUDevice *device;
    SDL_Mutex *lock;
    SDL_Condition *wake_cond;
    SDL_Thread *worker_thread;
    SDL_AtomicInt stop_requested;
    SDL_AtomicInt scan_requested;

    SDL_GPUShaderCompileCallback compiler_cb;
    void *compiler_userdata;
    SDL_GPUShaderHotReloadEventCallback event_cb;
    void *event_userdata;

    SDL_TrackedShader shaders[SDL_HOTRELOAD_MAX_SHADERS];
    SDL_TrackedPipeline pipelines[SDL_HOTRELOAD_MAX_PIPELINES];
    SDL_RetiredResource retired[SDL_HOTRELOAD_MAX_RETIRED];
    Uint32 retired_count;

    Uint64 frame_counter;
    Uint64 reload_generation;
    Uint64 next_slot_generation;
    Uint64 successful_swaps;
    Uint64 failed_compiles;
    char last_error[256];
} SDL_GPUHotReloadState;

/* ========================================================================= */
/* File Fingerprinting & Recursive #include Scanner                          */
/* ========================================================================= */

static void CopyStr(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    SDL_strlcpy(dst, src, dst_size);
}

static Uint64 HashBytesFnv1a(const Uint8 *data, size_t len)
{
    Uint64 h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (Uint64)data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static bool SnapshotFile(const char *path, SDL_WatchedFile *out)
{
    SDL_PathInfo pi;
    SDL_zero(pi);
    if (!path || !*path || !SDL_GetPathInfo(path, &pi) || pi.type != SDL_PATHTYPE_FILE) {
        out->valid = false;
        return false;
    }
    size_t sz = 0;
    void *data = SDL_LoadFile(path, &sz);
    if (!data) {
        out->valid = false;
        return false;
    }
    CopyStr(out->path, sizeof(out->path), path);
    out->modify_time = pi.modify_time;
    out->file_size = (Uint64)sz;
    out->content_hash = HashBytesFnv1a((const Uint8 *)data, sz);
    out->valid = true;
    SDL_free(data);
    return true;
}

static void DirnameOf(const char *path, char *out_dir, size_t out_size)
{
    CopyStr(out_dir, out_size, path);
    char *s1 = SDL_strrchr(out_dir, '/');
    char *s2 = SDL_strrchr(out_dir, '\\');
    char *sep = (s1 > s2) ? s1 : s2;
    if (sep) {
        *sep = '\0';
    } else {
        out_dir[0] = '\0';
    }
}

static bool DepListContains(const SDL_TrackedShader *ts, const char *path)
{
    for (Uint32 i = 0; i < ts->dep_count; ++i) {
        if (SDL_strcmp(ts->deps[i].path, path) == 0) {
            return true;
        }
    }
    return false;
}

static void ScanIncludesRecursive(SDL_TrackedShader *ts, const char *file_path, Uint32 depth)
{
    if (depth >= SDL_HOTRELOAD_MAX_INCLUDE_DEPTH || ts->dep_count >= SDL_HOTRELOAD_MAX_DEPS_PER_FILE) {
        return;
    }
    size_t sz = 0;
    char *text = (char *)SDL_LoadFile(file_path, &sz);
    if (!text) {
        return;
    }

    char base_dir[512];
    DirnameOf(file_path, base_dir, sizeof(base_dir));

    const char *p = text;
    while (*p && ts->dep_count < SDL_HOTRELOAD_MAX_DEPS_PER_FILE) {
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (SDL_strncmp(p, "#include", 8) == 0) {
            p += 8;
            while (*p == ' ' || *p == '\t') {
                ++p;
            }
            if (*p == '"') {
                ++p;
                const char *start = p;
                while (*p && *p != '"' && *p != '\n' && *p != '\r') {
                    ++p;
                }
                if (*p == '"' && p > start) {
                    char rel[256];
                    const size_t rlen = (size_t)(p - start);
                    if (rlen < sizeof(rel)) {
                        SDL_memcpy(rel, start, rlen);
                        rel[rlen] = '\0';

                        char candidate[512];
                        SDL_WatchedFile wf;
                        SDL_zero(wf);
                        bool found = false;

                        if (base_dir[0] != '\0') {
                            SDL_snprintf(candidate, sizeof(candidate), "%s/%s", base_dir, rel);
                            found = SnapshotFile(candidate, &wf);
                        }
                        if (!found && ts->include_dir[0] != '\0') {
                            SDL_snprintf(candidate, sizeof(candidate), "%s/%s", ts->include_dir, rel);
                            found = SnapshotFile(candidate, &wf);
                        }
                        if (found && !DepListContains(ts, wf.path) && ts->dep_count < SDL_HOTRELOAD_MAX_DEPS_PER_FILE) {
                            ts->deps[ts->dep_count++] = wf;
                            ScanIncludesRecursive(ts, wf.path, depth + 1u);
                        }
                    }
                }
            }
        }
        while (*p && *p != '\n') {
            ++p;
        }
        if (*p == '\n') {
            ++p;
        }
    }

    SDL_free(text);
}

static void RefreshShaderDependencies(SDL_TrackedShader *ts)
{
    ts->dep_count = 0;
    if (ts->source_path[0] == '\0') {
        return;
    }
    SDL_WatchedFile primary;
    SDL_zero(primary);
    if (SnapshotFile(ts->source_path, &primary)) {
        ts->deps[ts->dep_count++] = primary;
        ScanIncludesRecursive(ts, primary.path, 0u);
    } else {
        /* Still keep primary path entry so file creation later triggers a reload */
        CopyStr(ts->deps[0].path, sizeof(ts->deps[0].path), ts->source_path);
        ts->deps[0].valid = false;
        ts->dep_count = 1;
    }
}

static bool HasShaderDependencyChanged(SDL_TrackedShader *ts)
{
    if (ts->dep_count == 0) {
        return false;
    }
    for (Uint32 i = 0; i < ts->dep_count; ++i) {
        SDL_WatchedFile cur;
        SDL_zero(cur);
        if (!SnapshotFile(ts->deps[i].path, &cur)) {
            continue;
        }
        if (!ts->deps[i].valid ||
            cur.modify_time != ts->deps[i].modify_time ||
            cur.file_size != ts->deps[i].file_size ||
            cur.content_hash != ts->deps[i].content_hash) {
            return true;
        }
    }
    return false;
}

/* ========================================================================= */
/* External Sidecar Compiler Execution (Zero Shell Injection)                */
/* ========================================================================= */

static const char *ShaderFormatName(SDL_GPUShaderFormat fmt)
{
    switch (fmt) {
    case SDL_GPU_SHADERFORMAT_SPIRV: return "spirv";
    case SDL_GPU_SHADERFORMAT_DXBC: return "dxbc";
    case SDL_GPU_SHADERFORMAT_DXIL: return "dxil";
    case SDL_GPU_SHADERFORMAT_MSL: return "msl";
    case SDL_GPU_SHADERFORMAT_METALLIB: return "metallib";
    default: return "unknown";
    }
}

static void ExpandPlaceholderToken(
    const char *tok,
    const SDL_GPUShaderHotReloadRequest *req,
    const char *out_path,
    char *dst,
    size_t dst_size)
{
    if (SDL_strcmp(tok, "{src}") == 0) {
        CopyStr(dst, dst_size, req->source_path);
    } else if (SDL_strcmp(tok, "{out}") == 0) {
        CopyStr(dst, dst_size, out_path);
    } else if (SDL_strcmp(tok, "{entry}") == 0) {
        CopyStr(dst, dst_size, req->entrypoint);
    } else if (SDL_strcmp(tok, "{stage}") == 0) {
        CopyStr(dst, dst_size, req->is_compute ? "compute" : (req->stage == SDL_GPU_SHADERSTAGE_VERTEX ? "vertex" : "fragment"));
    } else if (SDL_strcmp(tok, "{format}") == 0) {
        CopyStr(dst, dst_size, ShaderFormatName(req->format));
    } else if (SDL_strcmp(tok, "{flags}") == 0) {
        CopyStr(dst, dst_size, req->compile_flags ? req->compile_flags : "");
    } else {
        CopyStr(dst, dst_size, tok);
    }
}

static bool RunExternalSidecarCompiler(
    const char *cmd_template,
    const SDL_GPUShaderHotReloadRequest *req,
    Uint8 **out_bytecode,
    size_t *out_size,
    char *err_buf,
    size_t err_buf_size)
{
    char *tmp_dir = SDL_CreateTempDirectory();
    if (!tmp_dir) {
        CopyStr(err_buf, err_buf_size, "Failed to create temporary directory for shader sidecar compiler");
        return false;
    }

    char out_path[512];
    SDL_snprintf(out_path, sizeof(out_path), "%s/shader_hotreload.bin", tmp_dir);

    /* Tokenize command template safely into argv[] (no shell invocation!) */
    char *argv_storage[32];
    const char *argv[33];
    int argc = 0;
    bool oom = false;

    const char *p = cmd_template;
    while (*p && argc < 31) {
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (!*p) {
            break;
        }
        char raw_tok[512];
        size_t tlen = 0;
        if (*p == '"') {
            ++p;
            while (*p && *p != '"' && tlen + 1 < sizeof(raw_tok)) {
                raw_tok[tlen++] = *p++;
            }
            if (*p == '"') {
                ++p;
            }
        } else {
            while (*p && *p != ' ' && *p != '\t' && tlen + 1 < sizeof(raw_tok)) {
                raw_tok[tlen++] = *p++;
            }
        }
        raw_tok[tlen] = '\0';

        char expanded[512];
        ExpandPlaceholderToken(raw_tok, req, out_path, expanded, sizeof(expanded));
        if (SDL_strcmp(raw_tok, "{flags}") == 0) {
            /* Split {flags} on whitespace (respecting quoted segments) into separate argv[] entries */
            const char *fp = expanded;
            while (*fp && argc < 31) {
                while (*fp == ' ' || *fp == '\t') {
                    ++fp;
                }
                if (!*fp) {
                    break;
                }
                char ftok[256];
                size_t flen = 0;
                if (*fp == '"') {
                    ++fp;
                    while (*fp && *fp != '"' && flen + 1 < sizeof(ftok)) {
                        ftok[flen++] = *fp++;
                    }
                    if (*fp == '"') {
                        ++fp;
                    }
                } else {
                    while (*fp && *fp != ' ' && *fp != '\t' && flen + 1 < sizeof(ftok)) {
                        ftok[flen++] = *fp++;
                    }
                }
                ftok[flen] = '\0';
                char *dup = SDL_strdup(ftok);
                if (!dup) {
                    CopyStr(err_buf, err_buf_size, "Out of memory building shader compiler arguments");
                    oom = true;
                    break;
                }
                argv_storage[argc] = dup;
                argv[argc] = dup;
                argc++;
            }
            if (oom) {
                break;
            }
            continue;
        }
        char *dup = SDL_strdup(expanded);
        if (!dup) {
            CopyStr(err_buf, err_buf_size, "Out of memory building shader compiler arguments");
            oom = true;
            break;
        }
        argv_storage[argc] = dup;
        argv[argc] = dup;
        argc++;
    }
    if (!oom) {
        argv[argc] = NULL;
    }

    bool ok = false;
    if (!oom && argc > 0) {
        SDL_PropertiesID pprops = SDL_CreateProperties();
        if (!pprops) {
            CopyStr(err_buf, err_buf_size, "Out of memory creating shader compiler process properties");
        } else {
            SDL_SetPointerProperty(pprops, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)argv);
            SDL_SetNumberProperty(pprops, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
            SDL_SetNumberProperty(pprops, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);

            SDL_Process *proc = SDL_CreateProcessWithProperties(pprops);
            SDL_DestroyProperties(pprops);

            if (proc) {
                int exitcode = -1;
                size_t out_len = 0;
                char *proc_output = (char *)SDL_ReadProcess(proc, &out_len, &exitcode);
                SDL_DestroyProcess(proc);

                if (exitcode == 0) {
                    size_t bin_size = 0;
                    Uint8 *bin = (Uint8 *)SDL_LoadFile(out_path, &bin_size);
                    if (bin && bin_size > 0) {
                        *out_bytecode = bin;
                        *out_size = bin_size;
                        ok = true;
                    } else {
                        SDL_free(bin);
                        CopyStr(err_buf, err_buf_size, "Sidecar compiler exited 0 but produced no bytecode file");
                    }
                } else {
                    if (proc_output && out_len > 0) {
                        CopyStr(err_buf, err_buf_size, proc_output);
                    } else {
                        SDL_snprintf(err_buf, err_buf_size, "Sidecar compiler exited with status %d", exitcode);
                    }
                }
                SDL_free(proc_output);
            } else {
                SDL_snprintf(err_buf, err_buf_size, "Failed to launch sidecar compiler: %s", SDL_GetError());
            }
        }
    } else if (!oom && argc == 0) {
        CopyStr(err_buf, err_buf_size, "Empty shader sidecar compile command");
    }

    for (int i = 0; i < argc; ++i) {
        SDL_free(argv_storage[i]);
    }
    SDL_RemovePath(out_path);
    SDL_RemovePath(tmp_dir);
    SDL_free(tmp_dir);
    return ok;
}

/* ========================================================================= */
/* Background File Watcher & Async Recompilation Worker                      */
/* ========================================================================= */

typedef struct CompileJob
{
    int shader_index;
    Uint64 slot_generation;
    SDL_GPUShaderHotReloadRequest req;
    char source_path[512];
    char entrypoint[128];
    char compile_command[512];
    char compile_flags[256];
    char include_dir[512];
} CompileJob;

static int SDLCALL HotReloadWorkerThread(void *userdata)
{
    SDL_GPUHotReloadState *st = (SDL_GPUHotReloadState *)userdata;
    SDL_TrackedShader *snap = (SDL_TrackedShader *)SDL_malloc(sizeof(SDL_TrackedShader));
    if (!snap) {
        return 1;
    }

    while (SDL_GetAtomicInt(&st->stop_requested) == 0) {
        CompileJob job;
        bool have_job = false;
        SDL_GPUShaderCompileCallback compiler_cb = NULL;
        void *compiler_ud = NULL;

        /* Perform ALL filesystem stat/read/hash I/O strictly outside st->lock so render thread binds never stall */
        for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS && SDL_GetAtomicInt(&st->stop_requested) == 0; ++i) {
            bool candidate = false;

            SDL_LockMutex(st->lock);
            compiler_cb = st->compiler_cb;
            compiler_ud = st->compiler_userdata;
            SDL_TrackedShader *ts = &st->shaders[i];
            if (ts->in_use && ts->source_path[0] != '\0' && !ts->has_pending_result) {
                *snap = *ts;
                snap->pending_bytecode = NULL;
                candidate = true;
            }
            SDL_UnlockMutex(st->lock);

            if (!candidate) {
                continue;
            }

            if (HasShaderDependencyChanged(snap)) {
                RefreshShaderDependencies(snap);

                SDL_LockMutex(st->lock);
                ts = &st->shaders[i];
                if (ts->in_use && ts->slot_generation == snap->slot_generation && !ts->has_pending_result) {
                    SDL_memcpy(ts->deps, snap->deps, sizeof(ts->deps));
                    ts->dep_count = snap->dep_count;

                    SDL_zero(job);
                    job.shader_index = (int)i;
                    job.slot_generation = ts->slot_generation;
                    CopyStr(job.source_path, sizeof(job.source_path), ts->source_path);
                    CopyStr(job.entrypoint, sizeof(job.entrypoint), ts->entrypoint);
                    CopyStr(job.compile_command, sizeof(job.compile_command), ts->compile_command);
                    CopyStr(job.compile_flags, sizeof(job.compile_flags), ts->compile_flags);
                    CopyStr(job.include_dir, sizeof(job.include_dir), ts->include_dir);
                    job.req.source_path = job.source_path;
                    job.req.entrypoint = job.entrypoint;
                    job.req.compile_flags = job.compile_flags[0] ? job.compile_flags : NULL;
                    job.req.include_dir = job.include_dir[0] ? job.include_dir : NULL;
                    job.req.format = ts->is_compute ? ts->compute_info.format : ts->shader_info.format;
                    job.req.stage = ts->is_compute ? SDL_GPU_SHADERSTAGE_VERTEX : ts->shader_info.stage;
                    job.req.is_compute = ts->is_compute;
                    have_job = true;
                }
                SDL_UnlockMutex(st->lock);
                if (have_job) {
                    break;
                }
            }
        }

        if (have_job) {
            Uint8 *new_bytecode = NULL;
            size_t new_size = 0;
            char err_buf[256];
            err_buf[0] = '\0';
            bool ok = false;

            if (compiler_cb) {
                ok = compiler_cb(compiler_ud, &job.req, &new_bytecode, &new_size, err_buf, sizeof(err_buf));
                if (ok && (!new_bytecode || new_size == 0)) {
                    ok = false;
                    CopyStr(err_buf, sizeof(err_buf), "Compiler callback returned success with empty bytecode");
                }
            } else if (job.compile_command[0] != '\0') {
                ok = RunExternalSidecarCompiler(job.compile_command, &job.req, &new_bytecode, &new_size, err_buf, sizeof(err_buf));
            } else {
                /* Direct precompiled bytecode file reload fallback */
                new_bytecode = (Uint8 *)SDL_LoadFile(job.source_path, &new_size);
                if (new_bytecode && new_size > 0) {
                    ok = true;
                } else {
                    SDL_free(new_bytecode);
                    new_bytecode = NULL;
                    CopyStr(err_buf, sizeof(err_buf), "No shader compiler registered and file could not be loaded as bytecode");
                }
            }

            if (!ok) {
                SDL_free(new_bytecode);
                new_bytecode = NULL;
                new_size = 0;
                if (err_buf[0] == '\0') {
                    CopyStr(err_buf, sizeof(err_buf), "Shader compilation failed");
                }
            }

            SDL_LockMutex(st->lock);
            SDL_TrackedShader *ts = &st->shaders[job.shader_index];
            if (ts->in_use && ts->slot_generation == job.slot_generation) {
                SDL_free(ts->pending_bytecode);
                ts->pending_bytecode = new_bytecode;
                ts->pending_bytecode_size = new_size;
                ts->pending_compile_ok = ok;
                CopyStr(ts->pending_error, sizeof(ts->pending_error), err_buf);
                ts->has_pending_result = true;
            } else {
                SDL_free(new_bytecode);
            }
            SDL_UnlockMutex(st->lock);
            continue;
        }

        /* Sleep until stop, explicit scan trigger, or poll timeout */
        SDL_LockMutex(st->lock);
        if (SDL_GetAtomicInt(&st->stop_requested) == 0 && SDL_SetAtomicInt(&st->scan_requested, 0) == 0) {
            SDL_WaitConditionTimeout(st->wake_cond, st->lock, (Sint32)SDL_HOTRELOAD_POLL_MS);
        }
        SDL_UnlockMutex(st->lock);
    }

    SDL_free(snap);
    return 0;
}

/* ========================================================================= */
/* Deferred Retirement Queue (Zero UAF Across In-Flight GPU Frames)          */
/* ========================================================================= */

static void DeferRetireResourceLocked(SDL_GPUHotReloadState *st, SDL_RetiredKind kind, void *handle)
{
    if (!handle) {
        return;
    }
    if (st->retired_count < SDL_HOTRELOAD_MAX_RETIRED) {
        SDL_RetiredResource *r = &st->retired[st->retired_count++];
        r->kind = kind;
        r->handle = handle;
        r->retire_after_frame = st->frame_counter + SDL_HOTRELOAD_RETIRE_LATENCY;
    } else {
        /* Queue full: flush oldest immediately after waiting idle would be risky under lock, so release directly */
        SDL_GPUDevice *dev = st->device;
        if (kind == SDL_RETIRED_SHADER && dev->ReleaseShader) {
            dev->ReleaseShader(dev->driverData, (SDL_GPUShader *)handle);
        } else if (kind == SDL_RETIRED_GRAPHICS_PIPELINE && dev->ReleaseGraphicsPipeline) {
            dev->ReleaseGraphicsPipeline(dev->driverData, (SDL_GPUGraphicsPipeline *)handle);
        } else if (kind == SDL_RETIRED_COMPUTE_PIPELINE && dev->ReleaseComputePipeline) {
            dev->ReleaseComputePipeline(dev->driverData, (SDL_GPUComputePipeline *)handle);
        }
    }
}

static void FlushRetiredResourcesLocked(SDL_GPUHotReloadState *st, bool force_all)
{
    SDL_GPUDevice *dev = st->device;
    Uint32 dst = 0;
    for (Uint32 i = 0; i < st->retired_count; ++i) {
        SDL_RetiredResource *r = &st->retired[i];
        if (force_all || st->frame_counter >= r->retire_after_frame) {
            if (r->kind == SDL_RETIRED_SHADER && dev->ReleaseShader) {
                dev->ReleaseShader(dev->driverData, (SDL_GPUShader *)r->handle);
            } else if (r->kind == SDL_RETIRED_GRAPHICS_PIPELINE && dev->ReleaseGraphicsPipeline) {
                dev->ReleaseGraphicsPipeline(dev->driverData, (SDL_GPUGraphicsPipeline *)r->handle);
            } else if (r->kind == SDL_RETIRED_COMPUTE_PIPELINE && dev->ReleaseComputePipeline) {
                dev->ReleaseComputePipeline(dev->driverData, (SDL_GPUComputePipeline *)r->handle);
            }
        } else {
            if (dst != i) {
                st->retired[dst] = *r;
            }
            dst++;
        }
    }
    st->retired_count = dst;
}

static int FindTrackedShaderByOriginalLocked(SDL_GPUHotReloadState *st, SDL_GPUShader *orig)
{
    if (!orig) {
        return -1;
    }
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS; ++i) {
        if (st->shaders[i].in_use && !st->shaders[i].is_compute && st->shaders[i].original_handle == orig) {
            return (int)i;
        }
    }
    return -1;
}

static bool IsShaderReferencedByAnyPipelineLocked(SDL_GPUHotReloadState *st, SDL_GPUShader *orig)
{
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        if (st->pipelines[i].in_use && !st->pipelines[i].is_compute) {
            if (st->pipelines[i].orig_vertex_shader == orig || st->pipelines[i].orig_fragment_shader == orig) {
                return true;
            }
        }
    }
    return false;
}

static void FreeTrackedPipelineAuxLocked(SDL_TrackedPipeline *tp)
{
    SDL_free(tp->color_descs);
    SDL_free(tp->vb_descs);
    SDL_free(tp->va_descs);
    tp->color_descs = NULL;
    tp->vb_descs = NULL;
    tp->va_descs = NULL;
}

/* ========================================================================= */
/* Internal Hooks Called from SDL_gpu.c                                      */
/* ========================================================================= */

void SDL_GPU_HotReload_InitDeviceFromProps(SDL_GPUDevice *device, SDL_PropertiesID props)
{
    if (!device) {
        return;
    }
    bool enable = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_HOT_RELOAD_BOOLEAN, false);
    if (!enable) {
        enable = SDL_GetHintBoolean(SDL_HINT_SZ_GPU_SHADER_HOT_RELOAD, false);
    }
    if (enable) {
        (void)SDL_SetGPUShaderHotReloadEnabled(device, true);
    }
}

static SDL_GPUHotReloadState *GetHotReloadState(SDL_GPUDevice *device)
{
    return device ? (SDL_GPUHotReloadState *)SDL_GetAtomicPointer(&device->hot_reload_state) : NULL;
}

void SDL_GPU_HotReload_DestroyDeviceState(SDL_GPUDevice *device)
{
    if (!device) {
        return;
    }
    SDL_GPUHotReloadState *st = (SDL_GPUHotReloadState *)SDL_SetAtomicPointer(&device->hot_reload_state, NULL);
    if (!st) {
        return;
    }

    SDL_SetAtomicInt(&st->stop_requested, 1);
    SDL_LockMutex(st->lock);
    SDL_BroadcastCondition(st->wake_cond);
    SDL_UnlockMutex(st->lock);

    if (st->worker_thread) {
        SDL_WaitThread(st->worker_thread, NULL);
        st->worker_thread = NULL;
    }

    SDL_LockMutex(st->lock);
    /* Release any swapped active pipelines/shaders whose caller handles were still tracked */
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        SDL_TrackedPipeline *tp = &st->pipelines[i];
        if (tp->in_use) {
            if (tp->active_handle && tp->active_handle != tp->original_handle) {
                DeferRetireResourceLocked(st, tp->is_compute ? SDL_RETIRED_COMPUTE_PIPELINE : SDL_RETIRED_GRAPHICS_PIPELINE, tp->active_handle);
            }
            FreeTrackedPipelineAuxLocked(tp);
            SDL_zerop(tp);
        }
    }
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS; ++i) {
        SDL_TrackedShader *ts = &st->shaders[i];
        if (ts->in_use) {
            SDL_free(ts->pending_bytecode);
            if (!ts->is_compute) {
                if (ts->active_handle && (ts->caller_released || ts->active_handle != ts->original_handle)) {
                    DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, ts->active_handle);
                }
                if (ts->caller_released && ts->original_handle && ts->original_handle != ts->active_handle) {
                    DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, ts->original_handle);
                }
            }
            SDL_zerop(ts);
        }
    }
    FlushRetiredResourcesLocked(st, true);
    SDL_UnlockMutex(st->lock);

    SDL_DestroyCondition(st->wake_cond);
    SDL_DestroyMutex(st->lock);
    SDL_free(st);
}

void SDL_GPU_HotReload_TrackShader(SDL_GPUDevice *device, SDL_GPUShader *shader, const SDL_GPUShaderCreateInfo2 *createinfo)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !shader || !createinfo) {
        return;
    }
    const char *src_path = createinfo->props ? SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_SOURCE_PATH_STRING, NULL) : NULL;

    SDL_LockMutex(st->lock);
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS; ++i) {
        if (!st->shaders[i].in_use) {
            SDL_TrackedShader *ts = &st->shaders[i];
            SDL_zerop(ts);
            ts->in_use = true;
            ts->is_compute = false;
            ts->slot_generation = ++st->next_slot_generation;
            ts->original_handle = shader;
            ts->active_handle = shader;
            ts->shader_info = *createinfo;
            ts->shader_info.code = NULL;
            ts->shader_info.code_size = 0;
            ts->shader_info.props = 0;
            CopyStr(ts->entrypoint, sizeof(ts->entrypoint), createinfo->entrypoint ? createinfo->entrypoint : "main");
            ts->shader_info.entrypoint = ts->entrypoint;
            if (src_path && *src_path) {
                CopyStr(ts->source_path, sizeof(ts->source_path), src_path);
                CopyStr(ts->compile_command, sizeof(ts->compile_command),
                        SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_COMPILE_COMMAND_STRING, NULL));
                CopyStr(ts->compile_flags, sizeof(ts->compile_flags),
                        SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_COMPILE_FLAGS_STRING, NULL));
                CopyStr(ts->include_dir, sizeof(ts->include_dir),
                        SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_INCLUDE_DIR_STRING, NULL));
                RefreshShaderDependencies(ts);
            }
            break;
        }
    }
    SDL_UnlockMutex(st->lock);
}

void SDL_GPU_HotReload_TrackGraphicsPipeline(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline, const SDL_GPUGraphicsPipelineCreateInfo *createinfo)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !pipeline || !createinfo) {
        return;
    }

    SDL_LockMutex(st->lock);
    const int vs_idx = FindTrackedShaderByOriginalLocked(st, createinfo->vertex_shader);
    const int fs_idx = createinfo->fragment_shader ? FindTrackedShaderByOriginalLocked(st, createinfo->fragment_shader) : -1;
    const bool watches_vs = (vs_idx >= 0 && st->shaders[vs_idx].source_path[0] != '\0');
    const bool watches_fs = (fs_idx >= 0 && st->shaders[fs_idx].source_path[0] != '\0');
    if (!watches_vs && !watches_fs) {
        SDL_UnlockMutex(st->lock);
        return;
    }

    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        if (!st->pipelines[i].in_use) {
            SDL_TrackedPipeline *tp = &st->pipelines[i];
            SDL_zerop(tp);
            tp->in_use = true;
            tp->is_compute = false;
            tp->slot_generation = ++st->next_slot_generation;
            tp->original_handle = pipeline;
            tp->active_handle = pipeline;
            tp->orig_vertex_shader = createinfo->vertex_shader;
            tp->orig_fragment_shader = createinfo->fragment_shader;
            tp->gfx_info = *createinfo;
            tp->gfx_info.props = 0;
            tp->gfx_info.target_info.color_target_descriptions = NULL;
            tp->gfx_info.vertex_input_state.vertex_buffer_descriptions = NULL;
            tp->gfx_info.vertex_input_state.vertex_attributes = NULL;
            tp->compute_shader_index = -1;

            bool alloc_ok = true;
            if (createinfo->target_info.num_color_targets > 0 && createinfo->target_info.color_target_descriptions) {
                const size_t n = (size_t)createinfo->target_info.num_color_targets;
                tp->color_descs = (SDL_GPUColorTargetDescription *)SDL_malloc(n * sizeof(SDL_GPUColorTargetDescription));
                if (tp->color_descs) {
                    SDL_memcpy(tp->color_descs, createinfo->target_info.color_target_descriptions, n * sizeof(SDL_GPUColorTargetDescription));
                    tp->gfx_info.target_info.color_target_descriptions = tp->color_descs;
                } else {
                    alloc_ok = false;
                }
            }
            if (alloc_ok && createinfo->vertex_input_state.num_vertex_buffers > 0 && createinfo->vertex_input_state.vertex_buffer_descriptions) {
                const size_t n = (size_t)createinfo->vertex_input_state.num_vertex_buffers;
                tp->vb_descs = (SDL_GPUVertexBufferDescription *)SDL_malloc(n * sizeof(SDL_GPUVertexBufferDescription));
                if (tp->vb_descs) {
                    SDL_memcpy(tp->vb_descs, createinfo->vertex_input_state.vertex_buffer_descriptions, n * sizeof(SDL_GPUVertexBufferDescription));
                    tp->gfx_info.vertex_input_state.vertex_buffer_descriptions = tp->vb_descs;
                } else {
                    alloc_ok = false;
                }
            }
            if (alloc_ok && createinfo->vertex_input_state.num_vertex_attributes > 0 && createinfo->vertex_input_state.vertex_attributes) {
                const size_t n = (size_t)createinfo->vertex_input_state.num_vertex_attributes;
                tp->va_descs = (SDL_GPUVertexAttribute *)SDL_malloc(n * sizeof(SDL_GPUVertexAttribute));
                if (tp->va_descs) {
                    SDL_memcpy(tp->va_descs, createinfo->vertex_input_state.vertex_attributes, n * sizeof(SDL_GPUVertexAttribute));
                    tp->gfx_info.vertex_input_state.vertex_attributes = tp->va_descs;
                } else {
                    alloc_ok = false;
                }
            }
            if (!alloc_ok) {
                SDL_free(tp->color_descs);
                SDL_free(tp->vb_descs);
                SDL_free(tp->va_descs);
                SDL_zerop(tp);
            }
            break;
        }
    }
    SDL_UnlockMutex(st->lock);
}

void SDL_GPU_HotReload_TrackComputePipeline(SDL_GPUDevice *device, SDL_GPUComputePipeline *pipeline, const SDL_GPUComputePipelineCreateInfo *createinfo)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !pipeline || !createinfo || !createinfo->props) {
        return;
    }
    const char *src_path = SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_SOURCE_PATH_STRING, NULL);
    if (!src_path || !*src_path) {
        return;
    }

    SDL_LockMutex(st->lock);
    int sidx = -1;
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS; ++i) {
        if (!st->shaders[i].in_use) {
            sidx = (int)i;
            break;
        }
    }
    int pidx = -1;
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        if (!st->pipelines[i].in_use) {
            pidx = (int)i;
            break;
        }
    }

    if (sidx >= 0 && pidx >= 0) {
        SDL_TrackedShader *ts = &st->shaders[sidx];
        SDL_zerop(ts);
        ts->in_use = true;
        ts->is_compute = true;
        ts->slot_generation = ++st->next_slot_generation;
        ts->compute_info = *createinfo;
        ts->compute_info.code = NULL;
        ts->compute_info.code_size = 0;
        ts->compute_info.props = 0;
        CopyStr(ts->entrypoint, sizeof(ts->entrypoint), createinfo->entrypoint ? createinfo->entrypoint : "main");
        ts->compute_info.entrypoint = ts->entrypoint;
        CopyStr(ts->source_path, sizeof(ts->source_path), src_path);
        CopyStr(ts->compile_command, sizeof(ts->compile_command),
                SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_COMPILE_COMMAND_STRING, NULL));
        CopyStr(ts->compile_flags, sizeof(ts->compile_flags),
                SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_COMPILE_FLAGS_STRING, NULL));
        CopyStr(ts->include_dir, sizeof(ts->include_dir),
                SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_INCLUDE_DIR_STRING, NULL));
        RefreshShaderDependencies(ts);

        SDL_TrackedPipeline *tp = &st->pipelines[pidx];
        SDL_zerop(tp);
        tp->in_use = true;
        tp->is_compute = true;
        tp->slot_generation = ++st->next_slot_generation;
        tp->original_handle = pipeline;
        tp->active_handle = pipeline;
        tp->compute_shader_index = sidx;
    }
    SDL_UnlockMutex(st->lock);
}

SDL_GPUShader *SDL_GPU_HotReload_ResolveShader(SDL_GPUDevice *device, SDL_GPUShader *shader)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !shader) {
        return shader;
    }
    SDL_GPUShader *resolved = shader;
    SDL_LockMutex(st->lock);
    const int idx = FindTrackedShaderByOriginalLocked(st, shader);
    if (idx >= 0 && st->shaders[idx].active_handle) {
        resolved = st->shaders[idx].active_handle;
    }
    SDL_UnlockMutex(st->lock);
    return resolved;
}

SDL_GPUGraphicsPipeline *SDL_GPU_HotReload_ResolveGraphicsPipeline(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !pipeline) {
        return pipeline;
    }
    SDL_GPUGraphicsPipeline *resolved = pipeline;
    SDL_LockMutex(st->lock);
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        if (st->pipelines[i].in_use && !st->pipelines[i].is_compute && st->pipelines[i].original_handle == pipeline) {
            resolved = (SDL_GPUGraphicsPipeline *)st->pipelines[i].active_handle;
            break;
        }
    }
    SDL_UnlockMutex(st->lock);
    return resolved;
}

SDL_GPUComputePipeline *SDL_GPU_HotReload_ResolveComputePipeline(SDL_GPUDevice *device, SDL_GPUComputePipeline *pipeline)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !pipeline) {
        return pipeline;
    }
    SDL_GPUComputePipeline *resolved = pipeline;
    SDL_LockMutex(st->lock);
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        if (st->pipelines[i].in_use && st->pipelines[i].is_compute && st->pipelines[i].original_handle == pipeline) {
            resolved = (SDL_GPUComputePipeline *)st->pipelines[i].active_handle;
            break;
        }
    }
    SDL_UnlockMutex(st->lock);
    return resolved;
}

bool SDL_GPU_HotReload_OnReleaseShader(SDL_GPUDevice *device, SDL_GPUShader *shader)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !shader) {
        return false;
    }
    bool intercepted = false;

    SDL_LockMutex(st->lock);
    const int idx = FindTrackedShaderByOriginalLocked(st, shader);
    if (idx >= 0) {
        SDL_TrackedShader *ts = &st->shaders[idx];
        const bool had_unreleased_orig = (!ts->caller_released && ts->original_handle && ts->original_handle != ts->active_handle);
        ts->caller_released = true;
        if (had_unreleased_orig) {
            DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, ts->original_handle);
        }
        if (IsShaderReferencedByAnyPipelineLocked(st, shader)) {
            /* Keep live backend shader alive until dependent pipelines are released so future hot-reloads can rebuild! */
            intercepted = true;
        } else {
            SDL_free(ts->pending_bytecode);
            if (ts->active_handle) {
                DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, ts->active_handle);
            }
            SDL_zerop(ts);
            intercepted = true;
        }
    }
    SDL_UnlockMutex(st->lock);
    return intercepted;
}

static void CleanupOrphanedShadersLocked(SDL_GPUHotReloadState *st)
{
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS; ++i) {
        SDL_TrackedShader *ts = &st->shaders[i];
        if (ts->in_use && !ts->is_compute && ts->caller_released && !IsShaderReferencedByAnyPipelineLocked(st, ts->original_handle)) {
            SDL_free(ts->pending_bytecode);
            if (ts->active_handle) {
                DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, ts->active_handle);
            }
            SDL_zerop(ts);
        }
    }
}

bool SDL_GPU_HotReload_OnReleaseGraphicsPipeline(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !pipeline) {
        return false;
    }
    bool intercepted = false;

    SDL_LockMutex(st->lock);
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        SDL_TrackedPipeline *tp = &st->pipelines[i];
        if (tp->in_use && !tp->is_compute && tp->original_handle == pipeline) {
            if (tp->active_handle) {
                DeferRetireResourceLocked(st, SDL_RETIRED_GRAPHICS_PIPELINE, tp->active_handle);
            }
            FreeTrackedPipelineAuxLocked(tp);
            SDL_zerop(tp);
            CleanupOrphanedShadersLocked(st);
            intercepted = true;
            break;
        }
    }
    SDL_UnlockMutex(st->lock);
    return intercepted;
}

bool SDL_GPU_HotReload_OnReleaseComputePipeline(SDL_GPUDevice *device, SDL_GPUComputePipeline *pipeline)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st || !pipeline) {
        return false;
    }
    bool intercepted = false;

    SDL_LockMutex(st->lock);
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        SDL_TrackedPipeline *tp = &st->pipelines[i];
        if (tp->in_use && tp->is_compute && tp->original_handle == pipeline) {
            if (tp->active_handle) {
                DeferRetireResourceLocked(st, SDL_RETIRED_COMPUTE_PIPELINE, tp->active_handle);
            }
            if (tp->compute_shader_index >= 0 && tp->compute_shader_index < (int)SDL_HOTRELOAD_MAX_SHADERS) {
                SDL_TrackedShader *ts = &st->shaders[tp->compute_shader_index];
                SDL_free(ts->pending_bytecode);
                SDL_zerop(ts);
            }
            SDL_zerop(tp);
            intercepted = true;
            break;
        }
    }
    SDL_UnlockMutex(st->lock);
    return intercepted;
}

void SDL_GPU_HotReload_OnFrameSubmitted(SDL_GPUDevice *device)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st) {
        return;
    }
    SDL_LockMutex(st->lock);
    st->frame_counter++;
    FlushRetiredResourcesLocked(st, false);
    SDL_UnlockMutex(st->lock);

    (void)SDL_PollGPUShaderHotReload(device);
}

void SDL_GPU_HotReload_OnWaitIdle(SDL_GPUDevice *device)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st) {
        return;
    }
    SDL_LockMutex(st->lock);
    FlushRetiredResourcesLocked(st, true);
    SDL_UnlockMutex(st->lock);
}

/* ========================================================================= */
/* Public Hot-Reload API                                                     */
/* ========================================================================= */

bool SDL_SetGPUShaderHotReloadEnabled(SDL_GPUDevice *device, bool enabled)
{
    if (!device) {
        return SDL_InvalidParamError("device");
    }
    if (!enabled) {
        SDL_GPU_HotReload_DestroyDeviceState(device);
        return true;
    }
    if (GetHotReloadState(device)) {
        return true;
    }

    SDL_GPUHotReloadState *st = (SDL_GPUHotReloadState *)SDL_calloc(1, sizeof(SDL_GPUHotReloadState));
    if (!st) {
        return SDL_OutOfMemory();
    }
    st->device = device;
    st->lock = SDL_CreateMutex();
    st->wake_cond = SDL_CreateCondition();
    if (!st->lock || !st->wake_cond) {
        SDL_DestroyCondition(st->wake_cond);
        SDL_DestroyMutex(st->lock);
        SDL_free(st);
        return false;
    }

    SDL_SetAtomicPointer(&device->hot_reload_state, st);
    st->worker_thread = SDL_CreateThread(HotReloadWorkerThread, "SDLGPUHotReload", st);
    if (!st->worker_thread) {
        SDL_SetAtomicPointer(&device->hot_reload_state, NULL);
        SDL_DestroyCondition(st->wake_cond);
        SDL_DestroyMutex(st->lock);
        SDL_free(st);
        return false;
    }
    return true;
}

bool SDL_IsGPUShaderHotReloadEnabled(SDL_GPUDevice *device)
{
    return (GetHotReloadState(device) != NULL);
}

bool SDL_SetGPUShaderHotReloadCompiler(SDL_GPUDevice *device, SDL_GPUShaderCompileCallback compiler, void *userdata)
{
    if (!device) {
        return SDL_InvalidParamError("device");
    }
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st) {
        return SDL_SetError("Shader hot-reload is not enabled on this GPU device");
    }
    SDL_LockMutex(st->lock);
    st->compiler_cb = compiler;
    st->compiler_userdata = userdata;
    SDL_UnlockMutex(st->lock);
    return true;
}

bool SDL_SetGPUShaderHotReloadEventCallback(SDL_GPUDevice *device, SDL_GPUShaderHotReloadEventCallback callback, void *userdata)
{
    if (!device) {
        return SDL_InvalidParamError("device");
    }
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st) {
        return SDL_SetError("Shader hot-reload is not enabled on this GPU device");
    }
    SDL_LockMutex(st->lock);
    st->event_cb = callback;
    st->event_userdata = userdata;
    SDL_UnlockMutex(st->lock);
    return true;
}

bool SDL_TriggerGPUShaderHotReloadCheck(SDL_GPUDevice *device)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st) {
        return false;
    }
    SDL_SetAtomicInt(&st->scan_requested, 1);
    SDL_LockMutex(st->lock);
    SDL_BroadcastCondition(st->wake_cond);
    SDL_UnlockMutex(st->lock);
    return true;
}

Uint32 SDL_PollGPUShaderHotReload(SDL_GPUDevice *device)
{
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st) {
        return 0u;
    }
    Uint32 total_swapped = 0u;

    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS; ++i) {
        bool has_pending = false;
        bool compile_ok = false;
        bool is_compute = false;
        Uint64 shader_gen = 0;
        Uint8 *bytecode = NULL;
        size_t bytecode_size = 0;
        char err_msg[256];
        char src_path[512];
        char entry_copy[128];
        SDL_GPUShaderCreateInfo2 sinfo;
        SDL_GPUComputePipelineCreateInfo cinfo;
        SDL_GPUShader *orig_shader = NULL;
        SDL_GPUShaderHotReloadEventCallback ev_cb = NULL;
        void *ev_ud = NULL;

        SDL_LockMutex(st->lock);
        SDL_TrackedShader *ts = &st->shaders[i];
        if (ts->in_use && ts->has_pending_result) {
            has_pending = true;
            compile_ok = ts->pending_compile_ok;
            is_compute = ts->is_compute;
            shader_gen = ts->slot_generation;
            bytecode = ts->pending_bytecode;
            bytecode_size = ts->pending_bytecode_size;
            CopyStr(err_msg, sizeof(err_msg), ts->pending_error);
            CopyStr(src_path, sizeof(src_path), ts->source_path);
            CopyStr(entry_copy, sizeof(entry_copy), ts->entrypoint);
            sinfo = ts->shader_info;
            cinfo = ts->compute_info;
            sinfo.entrypoint = entry_copy;
            cinfo.entrypoint = entry_copy;
            orig_shader = ts->original_handle;
            ev_cb = st->event_cb;
            ev_ud = st->event_userdata;

            ts->pending_bytecode = NULL;
            ts->pending_bytecode_size = 0;
            ts->has_pending_result = false;
        }
        SDL_UnlockMutex(st->lock);

        if (!has_pending) {
            continue;
        }

        if (!compile_ok) {
            SDL_LockMutex(st->lock);
            st->failed_compiles++;
            st->reload_generation++;
            const Uint64 gen = st->reload_generation;
            CopyStr(st->last_error, sizeof(st->last_error), err_msg);
            SDL_UnlockMutex(st->lock);

            SDL_LogError(SDL_LOG_CATEGORY_GPU, "Shader hot-reload failed for '%s': %s", src_path, err_msg);

            /* Surface live error banner in SDL-SZ X-Ray HUD (#291 integration) */
            char banner[128];
            SDL_snprintf(banner, sizeof(banner), "SHADER ERR: %.110s", err_msg);
            SDL_XRaySetBannerMessage(banner);

            if (ev_cb) {
                SDL_GPUShaderHotReloadEvent ev;
                ev.status = SDL_GPU_HOTRELOAD_STATUS_COMPILE_FAILED;
                ev.source_path = src_path;
                ev.diagnostic = err_msg;
                ev.pipelines_swapped = 0u;
                ev.reload_generation = gen;
                ev_cb(ev_ud, &ev);
            }
            SDL_free(bytecode);
            continue;
        }

        Uint32 swapped_this_shader = 0u;
        bool rebuild_failed = false;
        char rebuild_err[256];
        rebuild_err[0] = '\0';

        if (is_compute) {
            cinfo.code = bytecode;
            cinfo.code_size = bytecode_size;
            SDL_GPUComputePipeline *new_cp = device->CreateComputePipeline ? device->CreateComputePipeline(device->driverData, &cinfo) : NULL;
            if (!new_cp) {
                rebuild_failed = true;
                CopyStr(rebuild_err, sizeof(rebuild_err), SDL_GetError());
            } else {
                SDL_LockMutex(st->lock);
                if (st->shaders[i].in_use && st->shaders[i].slot_generation == shader_gen) {
                    for (Uint32 p = 0; p < SDL_HOTRELOAD_MAX_PIPELINES; ++p) {
                        SDL_TrackedPipeline *tp = &st->pipelines[p];
                        if (tp->in_use && tp->is_compute && tp->compute_shader_index == (int)i) {
                            void *old_cp = tp->active_handle;
                            tp->active_handle = new_cp;
                            DeferRetireResourceLocked(st, SDL_RETIRED_COMPUTE_PIPELINE, old_cp);
                            swapped_this_shader++;
                        }
                    }
                }
                SDL_UnlockMutex(st->lock);
                if (swapped_this_shader == 0u && device->ReleaseComputePipeline) {
                    device->ReleaseComputePipeline(device->driverData, new_cp);
                }
            }
        } else {
            sinfo.code = bytecode;
            sinfo.code_size = bytecode_size;
            SDL_GPUShader *new_shader = device->CreateShader ? device->CreateShader(device->driverData, &sinfo) : NULL;
            if (!new_shader) {
                rebuild_failed = true;
                CopyStr(rebuild_err, sizeof(rebuild_err), SDL_GetError());
            } else {
                /* Rebuild all dependent graphics pipelines using new_shader locally BEFORE
                 * publishing st->shaders[i].active_handle so concurrent release cannot double-free. */
                SDL_LockMutex(st->lock);
                if (!st->shaders[i].in_use || st->shaders[i].slot_generation != shader_gen) {
                    SDL_UnlockMutex(st->lock);
                    if (device->ReleaseShader) {
                        device->ReleaseShader(device->driverData, new_shader);
                    }
                    SDL_free(bytecode);
                    continue;
                }

                for (Uint32 p = 0; p < SDL_HOTRELOAD_MAX_PIPELINES; ++p) {
                    SDL_TrackedPipeline *tp = &st->pipelines[p];
                    if (!tp->in_use || tp->is_compute) {
                        continue;
                    }
                    if (tp->orig_vertex_shader != orig_shader && tp->orig_fragment_shader != orig_shader) {
                        continue;
                    }

                    const Uint64 pipe_gen = tp->slot_generation;
                    SDL_GPUGraphicsPipelineCreateInfo gpci = tp->gfx_info;
                    const int vs_idx = FindTrackedShaderByOriginalLocked(st, tp->orig_vertex_shader);
                    const int fs_idx = tp->orig_fragment_shader ? FindTrackedShaderByOriginalLocked(st, tp->orig_fragment_shader) : -1;
                    gpci.vertex_shader = (tp->orig_vertex_shader == orig_shader)
                                             ? new_shader
                                             : ((vs_idx >= 0) ? st->shaders[vs_idx].active_handle : tp->orig_vertex_shader);
                    gpci.fragment_shader = (tp->orig_fragment_shader == NULL)
                                               ? NULL
                                               : ((tp->orig_fragment_shader == orig_shader)
                                                      ? new_shader
                                                      : ((fs_idx >= 0) ? st->shaders[fs_idx].active_handle : tp->orig_fragment_shader));

                    /* Deep-copy descriptor arrays before unlocking so concurrent pipeline release cannot UAF */
                    SDL_GPUColorTargetDescription *tmp_color = NULL;
                    SDL_GPUVertexBufferDescription *tmp_vb = NULL;
                    SDL_GPUVertexAttribute *tmp_va = NULL;
                    bool copy_ok = (gpci.vertex_shader != NULL && (tp->orig_fragment_shader == NULL || gpci.fragment_shader != NULL));
                    if (gpci.target_info.num_color_targets > 0 && tp->color_descs) {
                        const size_t sz = (size_t)gpci.target_info.num_color_targets * sizeof(SDL_GPUColorTargetDescription);
                        tmp_color = (SDL_GPUColorTargetDescription *)SDL_malloc(sz);
                        if (tmp_color) {
                            SDL_memcpy(tmp_color, tp->color_descs, sz);
                            gpci.target_info.color_target_descriptions = tmp_color;
                        } else {
                            copy_ok = false;
                        }
                    }
                    if (copy_ok && gpci.vertex_input_state.num_vertex_buffers > 0 && tp->vb_descs) {
                        const size_t sz = (size_t)gpci.vertex_input_state.num_vertex_buffers * sizeof(SDL_GPUVertexBufferDescription);
                        tmp_vb = (SDL_GPUVertexBufferDescription *)SDL_malloc(sz);
                        if (tmp_vb) {
                            SDL_memcpy(tmp_vb, tp->vb_descs, sz);
                            gpci.vertex_input_state.vertex_buffer_descriptions = tmp_vb;
                        } else {
                            copy_ok = false;
                        }
                    }
                    if (copy_ok && gpci.vertex_input_state.num_vertex_attributes > 0 && tp->va_descs) {
                        const size_t sz = (size_t)gpci.vertex_input_state.num_vertex_attributes * sizeof(SDL_GPUVertexAttribute);
                        tmp_va = (SDL_GPUVertexAttribute *)SDL_malloc(sz);
                        if (tmp_va) {
                            SDL_memcpy(tmp_va, tp->va_descs, sz);
                            gpci.vertex_input_state.vertex_attributes = tmp_va;
                        } else {
                            copy_ok = false;
                        }
                    }

                    SDL_UnlockMutex(st->lock);
                    SDL_GPUGraphicsPipeline *new_gp = (copy_ok && device->CreateGraphicsPipeline)
                                                          ? device->CreateGraphicsPipeline(device->driverData, &gpci)
                                                          : NULL;
                    SDL_free(tmp_color);
                    SDL_free(tmp_vb);
                    SDL_free(tmp_va);
                    SDL_LockMutex(st->lock);

                    if (new_gp && tp->in_use && tp->slot_generation == pipe_gen) {
                        void *old_gp = tp->active_handle;
                        tp->active_handle = new_gp;
                        DeferRetireResourceLocked(st, SDL_RETIRED_GRAPHICS_PIPELINE, old_gp);
                        swapped_this_shader++;
                    } else {
                        if (new_gp && device->ReleaseGraphicsPipeline) {
                            device->ReleaseGraphicsPipeline(device->driverData, new_gp);
                        }
                        if (!copy_ok || (tp->in_use && tp->slot_generation == pipe_gen)) {
                            rebuild_failed = true;
                            CopyStr(rebuild_err, sizeof(rebuild_err), copy_ok ? SDL_GetError() : "Out of memory copying pipeline descriptors");
                        }
                    }
                }

                if (st->shaders[i].in_use && st->shaders[i].slot_generation == shader_gen) {
                    if (rebuild_failed && swapped_this_shader == 0u) {
                        DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, new_shader);
                    } else {
                        SDL_GPUShader *old_shader = st->shaders[i].active_handle;
                        st->shaders[i].active_handle = new_shader;
                        /* Do not destroy original_handle while the caller still owns it */
                        if (old_shader && (st->shaders[i].caller_released || old_shader != st->shaders[i].original_handle)) {
                            DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, old_shader);
                        }
                    }
                } else {
                    DeferRetireResourceLocked(st, SDL_RETIRED_SHADER, new_shader);
                }
                SDL_UnlockMutex(st->lock);
            }
        }

        SDL_free(bytecode);

        SDL_LockMutex(st->lock);
        st->reload_generation++;
        const Uint64 gen = st->reload_generation;
        if (rebuild_failed && swapped_this_shader == 0u) {
            st->failed_compiles++;
            CopyStr(st->last_error, sizeof(st->last_error), rebuild_err);
        } else {
            st->successful_swaps += swapped_this_shader;
            st->last_error[0] = '\0';
        }
        SDL_UnlockMutex(st->lock);

        if (rebuild_failed && swapped_this_shader == 0u) {
            char banner[128];
            SDL_snprintf(banner, sizeof(banner), "PIPELINE ERR: %.108s", rebuild_err);
            SDL_XRaySetBannerMessage(banner);
            if (ev_cb) {
                SDL_GPUShaderHotReloadEvent ev;
                ev.status = SDL_GPU_HOTRELOAD_STATUS_PIPELINE_FAILED;
                ev.source_path = src_path;
                ev.diagnostic = rebuild_err;
                ev.pipelines_swapped = 0u;
                ev.reload_generation = gen;
                ev_cb(ev_ud, &ev);
            }
        } else {
            /* Clear any previous compile error banner on clean recovery */
            SDL_XRaySetBannerMessage(NULL);
            total_swapped += swapped_this_shader;
            if (ev_cb) {
                SDL_GPUShaderHotReloadEvent ev;
                ev.status = SDL_GPU_HOTRELOAD_STATUS_SUCCESS;
                ev.source_path = src_path;
                ev.diagnostic = "";
                ev.pipelines_swapped = swapped_this_shader;
                ev.reload_generation = gen;
                ev_cb(ev_ud, &ev);
            }
        }
    }

    return total_swapped;
}

bool SDL_GetGPUShaderHotReloadStats(SDL_GPUDevice *device, SDL_GPUHotReloadStats *stats)
{
    if (!device || !stats) {
        return SDL_InvalidParamError(!device ? "device" : "stats");
    }
    SDL_zerop(stats);
    SDL_GPUHotReloadState *st = GetHotReloadState(device);
    if (!st) {
        return true;
    }

    SDL_LockMutex(st->lock);
    stats->enabled = true;
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_SHADERS; ++i) {
        if (st->shaders[i].in_use && st->shaders[i].source_path[0] != '\0') {
            stats->tracked_shaders++;
            stats->watched_files += st->shaders[i].dep_count;
        }
    }
    for (Uint32 i = 0; i < SDL_HOTRELOAD_MAX_PIPELINES; ++i) {
        if (st->pipelines[i].in_use) {
            stats->tracked_pipelines++;
        }
    }
    stats->pending_retired_pipelines = st->retired_count;
    stats->successful_swaps = st->successful_swaps;
    stats->failed_compiles = st->failed_compiles;
    CopyStr(stats->last_error, sizeof(stats->last_error), st->last_error);
    SDL_UnlockMutex(st->lock);
    return true;
}
