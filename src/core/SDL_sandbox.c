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
#include "SDL_sandbox_c.h"
#include "../timer/SDL_timer_c.h"
#include "../video/SDL_surface_c.h"

#if defined(SDL_PLATFORM_WINDOWS)
#include "windows/SDL_windows.h"
#if defined(SDL_PLATFORM_CYGWIN)
#include <errno.h>
#include <sys/cygwin.h>
#include <unistd.h>
#endif
#elif defined(SDL_PLATFORM_UNIX) || defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_ANDROID)
#define SDL_SANDBOX_POSIX 1
#include <errno.h>
#include <sys/resource.h>
#include <unistd.h>
#if defined(SDL_PLATFORM_LINUX)
#include <sys/prctl.h>
#endif
#endif

/* ============================================================================
 * 1. Per-Subsystem Memory Budgets
 * ============================================================================ */

typedef struct SubsystemBudgetState
{
    Uint64 budget_bytes;
    Uint64 current_bytes;
    Uint64 peak_bytes;
    Uint64 rejected_count;
    Uint64 rejected_bytes;
} SubsystemBudgetState;

static SDL_SpinLock g_budget_lock = 0;
static SubsystemBudgetState g_budgets[SDL_MEM_SUBSYSTEM_COUNT];

static bool Sandbox_IsValidSubsystem(SDL_MemorySubsystem subsystem)
{
    return (subsystem >= 0 && subsystem < SDL_MEM_SUBSYSTEM_COUNT);
}

bool SDL_SetSubsystemMemoryBudget(SDL_MemorySubsystem subsystem, Uint64 max_bytes)
{
    if (!Sandbox_IsValidSubsystem(subsystem)) {
        return SDL_InvalidParamError("subsystem");
    }

    SDL_LockSpinlock(&g_budget_lock);
    g_budgets[subsystem].budget_bytes = max_bytes;
    SDL_UnlockSpinlock(&g_budget_lock);
    return true;
}

Uint64 SDL_GetSubsystemMemoryBudget(SDL_MemorySubsystem subsystem)
{
    if (!Sandbox_IsValidSubsystem(subsystem)) {
        return 0;
    }

    SDL_LockSpinlock(&g_budget_lock);
    Uint64 val = g_budgets[subsystem].budget_bytes;
    SDL_UnlockSpinlock(&g_budget_lock);
    return val;
}

Uint64 SDL_GetSubsystemMemoryUsage(SDL_MemorySubsystem subsystem)
{
    if (!Sandbox_IsValidSubsystem(subsystem)) {
        return 0;
    }

    SDL_LockSpinlock(&g_budget_lock);
    Uint64 val = g_budgets[subsystem].current_bytes;
    SDL_UnlockSpinlock(&g_budget_lock);
    return val;
}

bool SDL_GetSubsystemMemoryStats(SDL_MemorySubsystem subsystem, SDL_SubsystemMemoryStats *stats)
{
    if (!Sandbox_IsValidSubsystem(subsystem)) {
        return SDL_InvalidParamError("subsystem");
    }
    CHECK_PARAM(stats == NULL) {
        return SDL_InvalidParamError("stats");
    }

    SDL_LockSpinlock(&g_budget_lock);
    const SubsystemBudgetState *st = &g_budgets[subsystem];
    stats->budget_bytes = st->budget_bytes;
    stats->current_bytes = st->current_bytes;
    stats->peak_bytes = st->peak_bytes;
    stats->rejected_count = st->rejected_count;
    stats->rejected_bytes = st->rejected_bytes;
    SDL_UnlockSpinlock(&g_budget_lock);
    return true;
}

static SDL_INLINE Uint64 Sandbox_SaturatingAddU64(Uint64 a, Uint64 b)
{
    return (a > SDL_MAX_UINT64 - b) ? SDL_MAX_UINT64 : (a + b);
}

bool SDL_TryReserveSubsystemMemory(SDL_MemorySubsystem subsystem, Uint64 bytes)
{
    if (!Sandbox_IsValidSubsystem(subsystem)) {
        return SDL_InvalidParamError("subsystem");
    }
    if (bytes == 0) {
        return true;
    }

    SDL_LockSpinlock(&g_budget_lock);
    SubsystemBudgetState *st = &g_budgets[subsystem];
    if (st->current_bytes > SDL_MAX_UINT64 - bytes) {
        st->rejected_count = Sandbox_SaturatingAddU64(st->rejected_count, 1u);
        st->rejected_bytes = Sandbox_SaturatingAddU64(st->rejected_bytes, bytes);
        SDL_UnlockSpinlock(&g_budget_lock);
        return SDL_OutOfMemory();
    }
    Uint64 next_usage = st->current_bytes + bytes;
    if (st->budget_bytes > 0 && next_usage > st->budget_bytes) {
        st->rejected_count = Sandbox_SaturatingAddU64(st->rejected_count, 1u);
        st->rejected_bytes = Sandbox_SaturatingAddU64(st->rejected_bytes, bytes);
        SDL_UnlockSpinlock(&g_budget_lock);
        return SDL_OutOfMemory();
    }
    st->current_bytes = next_usage;
    if (next_usage > st->peak_bytes) {
        st->peak_bytes = next_usage;
    }
    SDL_UnlockSpinlock(&g_budget_lock);
    return true;
}

void SDL_ReleaseSubsystemMemory(SDL_MemorySubsystem subsystem, Uint64 bytes)
{
    if (!Sandbox_IsValidSubsystem(subsystem) || bytes == 0) {
        return;
    }

    SDL_LockSpinlock(&g_budget_lock);
    SubsystemBudgetState *st = &g_budgets[subsystem];
    st->current_bytes = (st->current_bytes >= bytes) ? (st->current_bytes - bytes) : 0u;
    SDL_UnlockSpinlock(&g_budget_lock);
}

bool SDL_CheckSubsystemMemoryBudget(SDL_MemorySubsystem subsystem, Uint64 bytes)
{
    if (!Sandbox_IsValidSubsystem(subsystem) || bytes == 0) {
        return true;
    }

    SDL_LockSpinlock(&g_budget_lock);
    SubsystemBudgetState *st = &g_budgets[subsystem];
    if (st->budget_bytes > 0 &&
        (bytes > st->budget_bytes || st->current_bytes > st->budget_bytes - bytes)) {
        st->rejected_count = Sandbox_SaturatingAddU64(st->rejected_count, 1u);
        st->rejected_bytes = Sandbox_SaturatingAddU64(st->rejected_bytes, bytes);
        SDL_UnlockSpinlock(&g_budget_lock);
        return SDL_OutOfMemory();
    }
    SDL_UnlockSpinlock(&g_budget_lock);
    return true;
}

/* ============================================================================
 * 2. Sandboxed Subprocess & Guarded Asset Decoding
 * ============================================================================ */

#define SANDBOX_DEFAULT_MAX_INPUT_BYTES   (32ULL * 1024ULL * 1024ULL)
#define SANDBOX_DEFAULT_MAX_OUTPUT_BYTES  (64ULL * 1024ULL * 1024ULL)
#define SANDBOX_DEFAULT_MAX_WORKER_MEM    (128ULL * 1024ULL * 1024ULL)
#define SANDBOX_DEFAULT_TIMEOUT_MS        5000u
#define SANDBOX_DEFAULT_MAX_WIDTH         8192u
#define SANDBOX_DEFAULT_MAX_HEIGHT        8192u
#define SANDBOX_DEFAULT_MAX_CHANNELS      8u

#define SANDBOX_WORKER_FLAG               "--sdl-sz-sandbox-worker"

#define SANDBOX_REQ_MAGIC                 0x52535A53u /* "SZSR" */
#define SANDBOX_RESP_MAGIC                0x4F535A53u /* "SZSO" */
#define SANDBOX_IPC_VERSION               1u
#define SANDBOX_KIND_BMP                  1u
#define SANDBOX_KIND_WAV                  2u
#define SANDBOX_REQ_HDR_SIZE              36u
#define SANDBOX_RESP_HDR_SIZE             32u

static Uint32 Sandbox_ReadLE32(const Uint8 *p)
{
    return ((Uint32)p[0]) |
           ((Uint32)p[1] << 8) |
           ((Uint32)p[2] << 16) |
           ((Uint32)p[3] << 24);
}

static Uint64 Sandbox_ReadLE64(const Uint8 *p)
{
    return ((Uint64)Sandbox_ReadLE32(p)) |
           (((Uint64)Sandbox_ReadLE32(p + 4)) << 32);
}

static void Sandbox_WriteLE32(Uint8 *p, Uint32 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
    p[2] = (Uint8)((v >> 16) & 0xFFu);
    p[3] = (Uint8)((v >> 24) & 0xFFu);
}

static void Sandbox_WriteLE64(Uint8 *p, Uint64 v)
{
    Sandbox_WriteLE32(p, (Uint32)(v & 0xFFFFFFFFULL));
    Sandbox_WriteLE32(p + 4, (Uint32)(v >> 32));
}

bool SDL_ShouldUseSandboxDecoders(void)
{
    return SDL_GetHintBoolean(SDL_HINT_SZ_SANDBOX_DECODERS, false);
}

static void Sandbox_ResolveConfig(const SDL_SandboxDecodeConfig *in_cfg, SDL_SandboxDecodeConfig *out)
{
    if (in_cfg) {
        *out = *in_cfg;
    } else {
        SDL_zero(*out);
    }

    if (out->flags == 0) {
        out->flags = SDL_SANDBOX_DECODE_PREFER_SUBPROCESS;
    }
    if (!out->helper_path || out->helper_path[0] == '\0') {
        const char *hint_helper = SDL_GetHint(SDL_HINT_SZ_SANDBOX_HELPER_PATH);
        if (hint_helper && hint_helper[0] != '\0') {
            out->helper_path = hint_helper;
        }
    }
    if (out->max_input_bytes == 0) {
        out->max_input_bytes = SANDBOX_DEFAULT_MAX_INPUT_BYTES;
    }
    if (out->max_output_bytes == 0) {
        out->max_output_bytes = SANDBOX_DEFAULT_MAX_OUTPUT_BYTES;
    }
    if (out->max_worker_memory_bytes == 0) {
        out->max_worker_memory_bytes = SANDBOX_DEFAULT_MAX_WORKER_MEM;
    }
    if (out->timeout_ms == 0) {
        out->timeout_ms = SANDBOX_DEFAULT_TIMEOUT_MS;
    }
    if (out->max_width == 0) {
        out->max_width = SANDBOX_DEFAULT_MAX_WIDTH;
    }
    if (out->max_height == 0) {
        out->max_height = SANDBOX_DEFAULT_MAX_HEIGHT;
    }
    if (out->max_audio_channels == 0) {
        out->max_audio_channels = SANDBOX_DEFAULT_MAX_CHANNELS;
    }
}

static Uint8 *Sandbox_ReadBoundedInput(SDL_IOStream *src, Uint64 max_input_bytes, size_t *out_size)
{
    *out_size = 0;
    if (max_input_bytes > (Uint64)SDL_SIZE_MAX - 1u) {
        max_input_bytes = (Uint64)SDL_SIZE_MAX - 1u;
    }

    Sint64 stream_sz = SDL_GetIOSize(src);
    Sint64 cur_pos = SDL_TellIO(src);
    if (stream_sz >= 0 && cur_pos >= 0 && stream_sz >= cur_pos) {
        Uint64 avail = (Uint64)(stream_sz - cur_pos);
        if (avail > max_input_bytes) {
            SDL_SetError("Untrusted input size (%" SDL_PRIu64 ") exceeds sandbox max_input_bytes (%" SDL_PRIu64 ")",
                         avail, max_input_bytes);
            return NULL;
        }
    }

    size_t cap = 4096u;
    if (stream_sz >= 0 && cur_pos >= 0 && stream_sz > cur_pos) {
        Uint64 avail = (Uint64)(stream_sz - cur_pos);
        if (avail < (Uint64)cap) {
            cap = (size_t)avail;
        } else if (avail <= max_input_bytes) {
            cap = (size_t)avail;
        }
    }
    if (cap == 0) {
        cap = 64u;
    }

    Uint8 *buf = (Uint8 *)SDL_malloc(cap);
    if (!buf) {
        return NULL;
    }

    size_t total = 0;
    for (;;) {
        if (total == cap) {
            if ((Uint64)total >= max_input_bytes) {
                /* Probe one extra byte to detect overflow past max_input_bytes */
                Uint8 extra = 0;
                for (;;) {
                    size_t probe = SDL_ReadIO(src, &extra, 1u);
                    if (probe > 0) {
                        SDL_free(buf);
                        SDL_SetError("Untrusted input exceeds sandbox max_input_bytes (%" SDL_PRIu64 ")", max_input_bytes);
                        return NULL;
                    }
                    SDL_IOStatus pst = SDL_GetIOStatus(src);
                    if (pst == SDL_IO_STATUS_NOT_READY) {
                        SDL_Delay(1);
                        continue;
                    }
                    if (pst == SDL_IO_STATUS_ERROR) {
                        SDL_free(buf);
                        SDL_SetError("I/O error reading untrusted stream");
                        return NULL;
                    }
                    break;
                }
                break;
            }
            size_t next_cap = (cap <= (size_t)(max_input_bytes / 2u)) ? (cap * 2u) : (size_t)max_input_bytes;
            if (next_cap <= cap) {
                next_cap = (size_t)max_input_bytes;
            }
            Uint8 *grown = (Uint8 *)SDL_realloc(buf, next_cap);
            if (!grown) {
                SDL_free(buf);
                return NULL;
            }
            buf = grown;
            cap = next_cap;
        }

        size_t to_read = cap - total;
        size_t got = SDL_ReadIO(src, buf + total, to_read);
        if (got == 0) {
            SDL_IOStatus st = SDL_GetIOStatus(src);
            if (st == SDL_IO_STATUS_NOT_READY) {
                SDL_Delay(1);
                continue;
            }
            if (st == SDL_IO_STATUS_ERROR) {
                SDL_free(buf);
                SDL_SetError("I/O error reading untrusted stream");
                return NULL;
            }
            break;
        }
        total += got;
    }

    *out_size = total;
    return buf;
}

/* Pre-validate BMP dimensions before allocating pixels (stops header dimension bombs!) */
static bool Sandbox_PrevalidateBMPHeader(const Uint8 *data, size_t size, const SDL_SandboxDecodeConfig *cfg)
{
    if (size < 26u || data[0] != 'B' || data[1] != 'M') {
        return SDL_SetError("Invalid or truncated BMP header");
    }
    Uint32 bi_size = Sandbox_ReadLE32(data + 14);
    Uint32 w = 0, h = 0, bpp = 0;
    if (bi_size == 12u) {
        /* OS/2 BITMAPCOREHEADER */
        w = (Uint32)data[18] | ((Uint32)data[19] << 8);
        h = (Uint32)data[20] | ((Uint32)data[21] << 8);
        bpp = (Uint32)data[24] | ((Uint32)data[25] << 8);
    } else if (bi_size >= 40u && size >= 30u) {
        Sint32 sw = (Sint32)Sandbox_ReadLE32(data + 18);
        Sint32 sh = (Sint32)Sandbox_ReadLE32(data + 22);
        if (sw <= 0 || sh == 0 || sh == SDL_MIN_SINT32) {
            return SDL_SetError("Invalid BMP dimensions");
        }
        w = (Uint32)sw;
        h = (sh < 0) ? (Uint32)(-sh) : (Uint32)sh;
        bpp = (Uint32)data[28] | ((Uint32)data[29] << 8);
    } else {
        return SDL_SetError("Unsupported BMP DIB header size (%" SDL_PRIu32 ")", bi_size);
    }

    if (w == 0 || h == 0 || w > cfg->max_width || h > cfg->max_height) {
        return SDL_SetError("BMP dimensions (%" SDL_PRIu32 "x%" SDL_PRIu32 ") exceed sandbox limits (%" SDL_PRIu32 "x%" SDL_PRIu32 ")",
                            w, h, cfg->max_width, cfg->max_height);
    }

    Uint64 min_bytes_per_pixel = 1ULL;
    if (bpp > 24u) {
        min_bytes_per_pixel = 4ULL;
    } else if (bpp > 16u) {
        min_bytes_per_pixel = 3ULL;
    } else if (bpp > 8u) {
        min_bytes_per_pixel = 2ULL;
    }
    const Uint64 pixel_count = (Uint64)w * (Uint64)h;
    if (pixel_count > SDL_MAX_UINT64 / min_bytes_per_pixel ||
        pixel_count * min_bytes_per_pixel > cfg->max_output_bytes) {
        return SDL_SetError("BMP decoded size (%" SDL_PRIu32 "x%" SDL_PRIu32 " @ %" SDL_PRIu32 "bpp) exceeds sandbox max_output_bytes (%" SDL_PRIu64 ")",
                            w, h, bpp, cfg->max_output_bytes);
    }
    return true;
}

/* Pre-validate WAV header channel & chunk bounds */
static bool Sandbox_PrevalidateWAVHeader(const Uint8 *data, size_t size, const SDL_SandboxDecodeConfig *cfg)
{
    if (size < 12u ||
        SDL_memcmp(data, "RIFF", 4) != 0 ||
        SDL_memcmp(data + 8, "WAVE", 4) != 0) {
        return SDL_SetError("Invalid or truncated WAV RIFF header");
    }

    /* Walk chunks to check fmt channel count before decoding */
    size_t pos = 12u;
    while (pos + 8u <= size) {
        Uint32 chunk_sz = Sandbox_ReadLE32(data + pos + 4u);
        if (SDL_memcmp(data + pos, "fmt ", 4) == 0 && pos + 12u <= size && chunk_sz >= 4u) {
            Uint32 channels = (Uint32)data[pos + 10u] | ((Uint32)data[pos + 11u] << 8);
            if (channels == 0 || channels > cfg->max_audio_channels) {
                return SDL_SetError("WAV channel count (%" SDL_PRIu32 ") exceeds sandbox limit (%" SDL_PRIu32 ")",
                                    channels, cfg->max_audio_channels);
            }
            break;
        }
        Uint64 step = 8ULL + (Uint64)chunk_sz + ((chunk_sz & 1u) ? 1ULL : 0ULL);
        if (step > (Uint64)(size - pos)) {
            break;
        }
        pos += (size_t)step;
    }
    return true;
}

static bool Sandbox_IsAllowedBMPWorkerFormat(SDL_PixelFormat fmt)
{
    if (fmt == SDL_PIXELFORMAT_UNKNOWN ||
        SDL_ISPIXELFORMAT_INDEXED(fmt) ||
        SDL_ISPIXELFORMAT_FOURCC(fmt) ||
        !(SDL_ISPIXELFORMAT_PACKED(fmt) || SDL_ISPIXELFORMAT_ARRAY(fmt))) {
        return false;
    }
    const int bpp = SDL_BYTESPERPIXEL(fmt);
    if (bpp < 1 || bpp > 4) {
        return false;
    }
    return (SDL_GetPixelFormatDetails(fmt) != NULL);
}

static bool Sandbox_IsAllowedWAVWorkerFormat(SDL_AudioFormat fmt)
{
    switch (fmt) {
    case SDL_AUDIO_U8:
    case SDL_AUDIO_S8:
    case SDL_AUDIO_S16LE:
    case SDL_AUDIO_S16BE:
    case SDL_AUDIO_S32LE:
    case SDL_AUDIO_S32BE:
    case SDL_AUDIO_F32LE:
    case SDL_AUDIO_F32BE:
        return true;
    default:
        return false;
    }
}

static bool Sandbox_WriteAllIO(
    SDL_IOStream *io,
    const Uint8 *data,
    size_t len,
    Uint64 deadline_ns,
    bool *out_timed_out)
{
    *out_timed_out = false;
    size_t sent = 0;
    while (sent < len) {
        if (SDL_GetTicksNS_Raw() >= deadline_ns) {
            *out_timed_out = true;
            return false;
        }
        size_t w = SDL_WriteIO(io, data + sent, len - sent);
        if (w == 0) {
            SDL_IOStatus st = SDL_GetIOStatus(io);
            if (st == SDL_IO_STATUS_NOT_READY) {
                if (SDL_GetTicksNS_Raw() >= deadline_ns) {
                    *out_timed_out = true;
                    return false;
                }
                SDL_Delay(1);
                continue;
            }
            return false;
        }
        sent += w;
    }
    return true;
}

static bool Sandbox_ReadExactWithTimeout(
    SDL_IOStream *io,
    Uint8 *dst,
    size_t len,
    Uint64 deadline_ns,
    bool *out_timed_out)
{
    *out_timed_out = false;
    size_t got = 0;
    while (got < len) {
        if (SDL_GetTicksNS_Raw() >= deadline_ns) {
            *out_timed_out = true;
            return false;
        }
        size_t r = SDL_ReadIO(io, dst + got, len - got);
        if (r > 0) {
            got += r;
            continue;
        }
        SDL_IOStatus st = SDL_GetIOStatus(io);
        if (st == SDL_IO_STATUS_NOT_READY) {
            if (SDL_GetTicksNS_Raw() >= deadline_ns) {
                *out_timed_out = true;
                return false;
            }
            SDL_Delay(1);
            continue;
        }
        return false; /* EOF or error */
    }
    return true;
}

static bool Sandbox_ExecuteSubprocessIPC(
    const SDL_SandboxDecodeConfig *cfg,
    Uint32 asset_kind,
    const Uint8 *input_data,
    size_t input_size,
    Uint32 *out_meta0,
    Uint32 *out_meta1,
    Uint32 *out_meta2,
    Uint32 *out_meta3,
    Uint8 **out_payload,
    size_t *out_payload_size)
{
    *out_payload = NULL;
    *out_payload_size = 0;

    char mem_arg[32];
    SDL_snprintf(mem_arg, sizeof(mem_arg), "%" SDL_PRIu64, cfg->max_worker_memory_bytes);
    const char *args[4] = { cfg->helper_path, SANDBOX_WORKER_FLAG, mem_arg, NULL };

    SDL_PropertiesID pprops = SDL_CreateProperties();
    if (!pprops) {
        return false;
    }
    SDL_SetPointerProperty(pprops, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(pprops, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(pprops, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(pprops, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);

    SDL_Process *proc = SDL_CreateProcessWithProperties(pprops);
    SDL_DestroyProperties(pprops);
    if (!proc) {
        return false;
    }

#if defined(SDL_PLATFORM_WINDOWS)
    HANDLE job = NULL;
    bool job_ok = true;
    {
        Sint64 pid = SDL_GetNumberProperty(SDL_GetProcessProperties(proc), SDL_PROP_PROCESS_PID_NUMBER, 0);
#if defined(SDL_PLATFORM_CYGWIN)
        // SDL's POSIX process backend reports a Cygwin PID. OpenProcess needs the native PID.
        const DWORD winpid = pid > 0 ? (DWORD)cygwin_internal(CW_CYGWIN_PID_TO_WINPID, (pid_t)pid) : 0;
        if (!winpid || winpid == (DWORD)-1 || cygwin_winpid_to_pid((int)winpid) != (pid_t)pid) {
            job_ok = false;
        }
        pid = job_ok ? winpid : 0;
#endif
        if (pid > 0) {
            job = CreateJobObjectW(NULL, NULL);
            if (!job) {
                job_ok = false;
            } else {
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
                SDL_zero(jeli);
                jeli.BasicLimitInformation.LimitFlags =
                    JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                    JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                    JOB_OBJECT_LIMIT_PROCESS_MEMORY;
                jeli.BasicLimitInformation.ActiveProcessLimit = 1;
                const Uint64 mem_limit = (cfg->max_worker_memory_bytes > (Uint64)SIZE_MAX)
                                             ? (Uint64)SIZE_MAX
                                             : cfg->max_worker_memory_bytes;
                jeli.ProcessMemoryLimit = (SIZE_T)mem_limit;
                if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli))) {
                    job_ok = false;
                }

                JOBOBJECT_BASIC_UI_RESTRICTIONS jui;
                SDL_zero(jui);
                jui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_ALL;
                if (job_ok && !SetInformationJobObject(job, JobObjectBasicUIRestrictions, &jui, sizeof(jui))) {
                    job_ok = false;
                }

                if (job_ok) {
                    HANDLE hProc = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, (DWORD)pid);
                    if (!hProc) {
                        job_ok = false;
                    } else {
                        if (!AssignProcessToJobObject(job, hProc)) {
                            job_ok = false;
                        }
                        CloseHandle(hProc);
                    }
                }
            }
        }
    }
#endif

    const Uint64 now_raw = SDL_GetTicksNS_Raw();
    const Uint64 timeout_ns = SDL_MS_TO_NS((Uint64)cfg->timeout_ms);
    const Uint64 deadline_ns = (timeout_ns > SDL_MAX_UINT64 - now_raw) ? SDL_MAX_UINT64 : (now_raw + timeout_ns);
    SDL_IOStream *proc_in = SDL_GetProcessInput(proc);
    SDL_IOStream *proc_out = SDL_GetProcessOutput(proc);
    bool ok = false;

#if defined(SDL_PLATFORM_WINDOWS)
    if (!job_ok) {
        if (proc_in) {
            SDL_CloseIO(proc_in);
        }
        SDL_KillProcess(proc, true);
        SDL_SetError("Failed to apply Windows Job Object sandbox limits to worker");
        goto cleanup;
    }
#endif

    if (!proc_in || !proc_out) {
        SDL_SetError("Failed to obtain sandboxed worker stdio pipes");
        goto cleanup;
    }

    /* Send binary IPC request frame */
    {
        Uint8 req_hdr[SANDBOX_REQ_HDR_SIZE];
        Sandbox_WriteLE32(req_hdr + 0, SANDBOX_REQ_MAGIC);
        Sandbox_WriteLE32(req_hdr + 4, SANDBOX_IPC_VERSION);
        Sandbox_WriteLE32(req_hdr + 8, asset_kind);
        Sandbox_WriteLE32(req_hdr + 12, (asset_kind == SANDBOX_KIND_BMP) ? cfg->max_width : cfg->max_audio_channels);
        Sandbox_WriteLE32(req_hdr + 16, (asset_kind == SANDBOX_KIND_BMP) ? cfg->max_height : 0u);
        Sandbox_WriteLE64(req_hdr + 20, cfg->max_output_bytes);
        Sandbox_WriteLE64(req_hdr + 28, (Uint64)input_size);

        bool write_timed_out = false;
        if (!Sandbox_WriteAllIO(proc_in, req_hdr, sizeof(req_hdr), deadline_ns, &write_timed_out) ||
            (input_size > 0 && !Sandbox_WriteAllIO(proc_in, input_data, input_size, deadline_ns, &write_timed_out))) {
            SDL_CloseIO(proc_in);
            if (write_timed_out) {
                SDL_KillProcess(proc, true);
                SDL_SetError("Sandboxed decoder worker timed out writing payload after %" SDL_PRIu32 " ms", cfg->timeout_ms);
            } else {
                SDL_SetError("Failed writing untrusted payload to sandbox worker");
            }
            goto cleanup;
        }
        SDL_CloseIO(proc_in); /* Signal EOF to worker */
    }

    /* Read binary IPC response header with strict wall-clock deadline */
    {
        Uint8 resp_hdr[SANDBOX_RESP_HDR_SIZE];
        bool timed_out = false;
        if (!Sandbox_ReadExactWithTimeout(proc_out, resp_hdr, sizeof(resp_hdr), deadline_ns, &timed_out)) {
            if (timed_out) {
                SDL_KillProcess(proc, true);
                SDL_SetError("Sandboxed decoder worker timed out after %" SDL_PRIu32 " ms", cfg->timeout_ms);
            } else {
                SDL_SetError("Sandboxed decoder worker exited or crashed without valid response");
            }
            goto cleanup;
        }

        Uint32 magic = Sandbox_ReadLE32(resp_hdr + 0);
        Uint32 status = Sandbox_ReadLE32(resp_hdr + 4);
        Uint32 meta0 = Sandbox_ReadLE32(resp_hdr + 8);
        Uint32 meta1 = Sandbox_ReadLE32(resp_hdr + 12);
        Uint32 meta2 = Sandbox_ReadLE32(resp_hdr + 16);
        Uint32 meta3 = Sandbox_ReadLE32(resp_hdr + 20);
        Uint64 payload_sz = Sandbox_ReadLE64(resp_hdr + 24);

        if (magic != SANDBOX_RESP_MAGIC) {
            SDL_KillProcess(proc, true);
            SDL_SetError("Sandboxed decoder worker returned invalid IPC magic");
            goto cleanup;
        }

        if (status != 0) {
            char errmsg[256];
            SDL_zeroa(errmsg);
            if (payload_sz > 0 && payload_sz < sizeof(errmsg)) {
                (void)Sandbox_ReadExactWithTimeout(proc_out, (Uint8 *)errmsg, (size_t)payload_sz, deadline_ns, &timed_out);
                errmsg[payload_sz] = '\0';
            }
            SDL_SetError("%s", errmsg[0] ? errmsg : "Sandboxed decoder worker rejected untrusted asset");
            goto cleanup;
        }

        if (payload_sz > cfg->max_output_bytes || payload_sz > (Uint64)SDL_SIZE_MAX) {
            SDL_KillProcess(proc, true);
            SDL_SetError("Sandboxed decoder output (%" SDL_PRIu64 ") exceeds max_output_bytes (%" SDL_PRIu64 ")",
                         payload_sz, cfg->max_output_bytes);
            goto cleanup;
        }

        Uint8 *payload = NULL;
        if (payload_sz > 0) {
            payload = (Uint8 *)SDL_malloc((size_t)payload_sz);
            if (!payload) {
                SDL_KillProcess(proc, true);
                goto cleanup;
            }
            if (!Sandbox_ReadExactWithTimeout(proc_out, payload, (size_t)payload_sz, deadline_ns, &timed_out)) {
                SDL_free(payload);
                SDL_KillProcess(proc, true);
                if (timed_out) {
                    SDL_SetError("Sandboxed decoder worker timed out reading decoded payload");
                } else {
                    SDL_SetError("Sandboxed decoder worker truncated decoded payload");
                }
                goto cleanup;
            }
        }

        *out_meta0 = meta0;
        *out_meta1 = meta1;
        *out_meta2 = meta2;
        *out_meta3 = meta3;
        *out_payload = payload;
        *out_payload_size = (size_t)payload_sz;
        ok = true;
    }

cleanup:
    {
        char saved_err[256];
        saved_err[0] = '\0';
        if (!ok) {
            SDL_strlcpy(saved_err, SDL_GetError(), sizeof(saved_err));
        }

        int exit_code = 0;
        if (!SDL_WaitProcess(proc, false, &exit_code)) {
            Uint64 wait_end = SDL_GetTicksNS_Raw() + SDL_MS_TO_NS(250);
            while (!SDL_WaitProcess(proc, false, &exit_code)) {
                if (SDL_GetTicksNS_Raw() >= wait_end) {
#if defined(SDL_PLATFORM_CYGWIN)
                    // Cygwin signals can stay pending while the worker blocks in a Win32 call.
                    if (job_ok && job) {
                        TerminateJobObject(job, 1);
                    }
#endif
                    SDL_KillProcess(proc, true);
                    (void)SDL_WaitProcess(proc, true, &exit_code);
                    break;
                }
                SDL_Delay(1);
            }
        }
        SDL_DestroyProcess(proc);
#if defined(SDL_PLATFORM_WINDOWS)
        if (job) {
            CloseHandle(job);
        }
#endif
        if (!ok && saved_err[0] != '\0') {
            SDL_SetError("%s", saved_err);
        }
    }
    return ok;
}

SDL_Surface *SDL_LoadBMPSandboxed_IO(
    SDL_IOStream *src,
    bool closeio,
    const SDL_SandboxDecodeConfig *config)
{
    SDL_Surface *result = NULL;
    CHECK_PARAM(src == NULL) {
        SDL_InvalidParamError("src");
        return NULL;
    }

    SDL_SandboxDecodeConfig cfg;
    Sandbox_ResolveConfig(config, &cfg);

    size_t input_size = 0;
    Uint8 *input_data = Sandbox_ReadBoundedInput(src, cfg.max_input_bytes, &input_size);
    if (closeio) {
        SDL_CloseIO(src);
    }
    if (!input_data) {
        return NULL;
    }

    if (!Sandbox_PrevalidateBMPHeader(input_data, input_size, &cfg)) {
        SDL_free(input_data);
        return NULL;
    }

    bool use_subprocess = ((cfg.flags & SDL_SANDBOX_DECODE_IN_PROCESS) == 0) &&
                          (cfg.helper_path != NULL && cfg.helper_path[0] != '\0');

    if ((cfg.flags & SDL_SANDBOX_DECODE_REQUIRE_SUBPROCESS) != 0 && !use_subprocess) {
        SDL_free(input_data);
        SDL_SetError("SDL_SANDBOX_DECODE_REQUIRE_SUBPROCESS set, but no helper_path or SDL_HINT_SZ_SANDBOX_HELPER_PATH configured");
        return NULL;
    }

    if (use_subprocess) {
        Uint32 w = 0, h = 0, fmt_u32 = 0, pitch = 0;
        Uint8 *pixels = NULL;
        size_t pixel_bytes = 0;
        bool ipc_ok = Sandbox_ExecuteSubprocessIPC(
            &cfg,
            SANDBOX_KIND_BMP,
            input_data,
            input_size,
            &w,
            &h,
            &fmt_u32,
            &pitch,
            &pixels,
            &pixel_bytes);
        SDL_free(input_data);
        if (!ipc_ok) {
            return NULL;
        }

        const SDL_PixelFormat fmt = (SDL_PixelFormat)fmt_u32;
        if (!Sandbox_IsAllowedBMPWorkerFormat(fmt)) {
            SDL_free(pixels);
            SDL_SetError("Sandboxed BMP worker returned disallowed pixel format (0x%08" SDL_PRIx32 ")", fmt_u32);
            return NULL;
        }
        if (w == 0 || h == 0 || w > cfg.max_width || h > cfg.max_height ||
            w > (Uint32)SDL_MAX_SINT32 || h > (Uint32)SDL_MAX_SINT32 || pitch == 0) {
            SDL_free(pixels);
            SDL_SetError("Sandboxed BMP worker returned out-of-policy dimensions");
            return NULL;
        }
        size_t surf_size = 0;
        size_t min_pitch = 0;
        if (!SDL_CalculateSurfaceSize(fmt, (int)w, (int)h, &surf_size, &min_pitch, false) ||
            (Uint64)surf_size > cfg.max_output_bytes || (size_t)pitch < min_pitch) {
            SDL_free(pixels);
            SDL_SetError("Sandboxed BMP worker surface size or pitch violates sandbox policy");
            return NULL;
        }
        if ((Uint64)pitch > SDL_MAX_UINT64 / (Uint64)h || (Uint64)pitch * (Uint64)h != (Uint64)pixel_bytes) {
            SDL_free(pixels);
            SDL_SetError("Sandboxed BMP worker returned mismatched pixel buffer size");
            return NULL;
        }

        SDL_Surface *surf = SDL_CreateSurface((int)w, (int)h, fmt);
        if (!surf) {
            SDL_free(pixels);
            return NULL;
        }

        if ((Uint32)surf->pitch < pitch) {
            SDL_DestroySurface(surf);
            SDL_free(pixels);
            SDL_SetError("Sandboxed BMP worker pitch exceeds destination surface pitch");
            return NULL;
        }
        for (Uint32 row = 0; row < h; ++row) {
            SDL_memcpy((Uint8 *)surf->pixels + ((size_t)row * (size_t)surf->pitch),
                       pixels + ((size_t)row * (size_t)pitch),
                       (size_t)pitch);
        }
        SDL_free(pixels);
        return surf;
    }

    /* In-process strict guarded decoding */
    SDL_IOStream *mem = SDL_IOFromConstMem(input_data, input_size);
    if (!mem) {
        SDL_free(input_data);
        return NULL;
    }

    result = SDL_LoadBMPInternal_IO(mem, true);
    SDL_free(input_data);
    if (!result) {
        return NULL;
    }

    if (result->w <= 0 || result->h <= 0 ||
        (Uint32)result->w > cfg.max_width || (Uint32)result->h > cfg.max_height ||
        (Uint64)result->h * (Uint64)result->pitch > cfg.max_output_bytes) {
        SDL_DestroySurface(result);
        SDL_SetError("Decoded BMP exceeds sandbox dimension or max_output_bytes policy");
        return NULL;
    }
    return result;
}

bool SDL_LoadWAVSandboxed_IO(
    SDL_IOStream *src,
    bool closeio,
    SDL_AudioSpec *spec,
    Uint8 **audio_buf,
    Uint32 *audio_len,
    const SDL_SandboxDecodeConfig *config)
{
    if (spec) {
        SDL_zerop(spec);
    }
    if (audio_buf) {
        *audio_buf = NULL;
    }
    if (audio_len) {
        *audio_len = 0;
    }

    CHECK_PARAM(src == NULL) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(spec == NULL) {
        if (closeio) {
            SDL_CloseIO(src);
        }
        return SDL_InvalidParamError("spec");
    }
    CHECK_PARAM(audio_buf == NULL) {
        if (closeio) {
            SDL_CloseIO(src);
        }
        return SDL_InvalidParamError("audio_buf");
    }
    CHECK_PARAM(audio_len == NULL) {
        if (closeio) {
            SDL_CloseIO(src);
        }
        return SDL_InvalidParamError("audio_len");
    }

    SDL_SandboxDecodeConfig cfg;
    Sandbox_ResolveConfig(config, &cfg);

    size_t input_size = 0;
    Uint8 *input_data = Sandbox_ReadBoundedInput(src, cfg.max_input_bytes, &input_size);
    if (closeio) {
        SDL_CloseIO(src);
    }
    if (!input_data) {
        return false;
    }

    if (!Sandbox_PrevalidateWAVHeader(input_data, input_size, &cfg)) {
        SDL_free(input_data);
        return false;
    }

    bool use_subprocess = ((cfg.flags & SDL_SANDBOX_DECODE_IN_PROCESS) == 0) &&
                          (cfg.helper_path != NULL && cfg.helper_path[0] != '\0');

    if ((cfg.flags & SDL_SANDBOX_DECODE_REQUIRE_SUBPROCESS) != 0 && !use_subprocess) {
        SDL_free(input_data);
        return SDL_SetError("SDL_SANDBOX_DECODE_REQUIRE_SUBPROCESS set, but no helper_path or SDL_HINT_SZ_SANDBOX_HELPER_PATH configured");
    }

    if (use_subprocess) {
        Uint32 fmt_u32 = 0, ch = 0, freq = 0, unused = 0;
        Uint8 *pcm = NULL;
        size_t pcm_len = 0;
        bool ipc_ok = Sandbox_ExecuteSubprocessIPC(
            &cfg,
            SANDBOX_KIND_WAV,
            input_data,
            input_size,
            &fmt_u32,
            &ch,
            &freq,
            &unused,
            &pcm,
            &pcm_len);
        SDL_free(input_data);
        if (!ipc_ok) {
            return false;
        }
        const SDL_AudioFormat wav_fmt = (SDL_AudioFormat)fmt_u32;
        if (!Sandbox_IsAllowedWAVWorkerFormat(wav_fmt) ||
            ch == 0 || ch > cfg.max_audio_channels || ch > (Uint32)SDL_MAX_SINT32 ||
            freq == 0 || freq > (Uint32)SDL_MAX_SINT32 ||
            pcm_len > (size_t)SDL_MAX_UINT32) {
            SDL_free(pcm);
            return SDL_SetError("Sandboxed WAV worker returned invalid audio spec or length");
        }
        const Uint64 frame_bytes = (Uint64)ch * (Uint64)SDL_AUDIO_BYTESIZE(wav_fmt);
        if (frame_bytes == 0 || ((Uint64)pcm_len % frame_bytes) != 0) {
            SDL_free(pcm);
            return SDL_SetError("Sandboxed WAV worker returned unaligned PCM payload");
        }
        if (!SDL_CheckSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_AUDIO, (Uint64)pcm_len)) {
            SDL_free(pcm);
            return false;
        }

        spec->format = wav_fmt;
        spec->channels = (int)ch;
        spec->freq = (int)freq;
        *audio_buf = pcm;
        *audio_len = (Uint32)pcm_len;
        return true;
    }

    /* In-process strict guarded decoding */
    SDL_IOStream *mem = SDL_IOFromConstMem(input_data, input_size);
    if (!mem) {
        SDL_free(input_data);
        return false;
    }

    bool ok = SDL_LoadWAVInternal_IO(mem, true, spec, audio_buf, audio_len);
    SDL_free(input_data);
    if (!ok) {
        return false;
    }

    if ((Uint32)spec->channels > cfg.max_audio_channels ||
        (Uint64)(*audio_len) > cfg.max_output_bytes ||
        !SDL_CheckSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_AUDIO, (Uint64)(*audio_len))) {
        SDL_free(*audio_buf);
        *audio_buf = NULL;
        *audio_len = 0;
        SDL_zerop(spec);
        return SDL_SetError("Decoded WAV exceeds sandbox channel, size, or audio memory budget");
    }

    return true;
}

/* ============================================================================
 * 3. Isolated Subprocess Worker Implementation
 * ============================================================================ */

static bool SandboxWorker_ReadExactStdin(Uint8 *dst, size_t len)
{
#if defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_CYGWIN)
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if (hIn == NULL || hIn == INVALID_HANDLE_VALUE) {
        return false;
    }
    size_t got = 0;
    while (got < len) {
        DWORD chunk = ((len - got) > 0x40000000u) ? 0x40000000u : (DWORD)(len - got);
        DWORD n = 0;
        if (!ReadFile(hIn, dst + got, chunk, &n, NULL) || n == 0) {
            return false;
        }
        got += (size_t)n;
    }
    return true;
#elif defined(SDL_SANDBOX_POSIX) || defined(SDL_PLATFORM_CYGWIN)
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(STDIN_FILENO, dst + got, len - got);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        got += (size_t)n;
    }
    return true;
#else
    (void)dst;
    (void)len;
    return false;
#endif
}

static bool SandboxWorker_WriteExactStdout(const Uint8 *src, size_t len)
{
#if defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_CYGWIN)
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut == NULL || hOut == INVALID_HANDLE_VALUE) {
        return false;
    }
    size_t sent = 0;
    while (sent < len) {
        DWORD chunk = ((len - sent) > 0x40000000u) ? 0x40000000u : (DWORD)(len - sent);
        DWORD n = 0;
        if (!WriteFile(hOut, src + sent, chunk, &n, NULL) || n == 0) {
            return false;
        }
        sent += (size_t)n;
    }
    return true;
#elif defined(SDL_SANDBOX_POSIX) || defined(SDL_PLATFORM_CYGWIN)
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(STDOUT_FILENO, src + sent, len - sent);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        sent += (size_t)n;
    }
    return true;
#else
    (void)src;
    (void)len;
    return false;
#endif
}

static void SandboxWorker_SendError(const char *msg)
{
    Uint8 hdr[SANDBOX_RESP_HDR_SIZE];
    SDL_zeroa(hdr);
    size_t msg_len = msg ? SDL_strlen(msg) : 0u;
    if (msg_len > 250u) {
        msg_len = 250u;
    }
    Sandbox_WriteLE32(hdr + 0, SANDBOX_RESP_MAGIC);
    Sandbox_WriteLE32(hdr + 4, 1u); /* status = ERROR */
    Sandbox_WriteLE64(hdr + 24, (Uint64)msg_len);
    (void)SandboxWorker_WriteExactStdout(hdr, sizeof(hdr));
    if (msg_len > 0) {
        (void)SandboxWorker_WriteExactStdout((const Uint8 *)msg, msg_len);
    }
}

static void SandboxWorker_ApplyOSHardening(Uint64 max_worker_mem)
{
#if defined(SDL_SANDBOX_POSIX)
    struct rlimit rl;
    /* Disallow core dumps and filesystem writes */
    rl.rlim_cur = 0;
    rl.rlim_max = 0;
    (void)setrlimit(RLIMIT_CORE, &rl);
    (void)setrlimit(RLIMIT_FSIZE, &rl);

    /* Cap CPU time to 10 seconds */
    rl.rlim_cur = 10;
    rl.rlim_max = 10;
    (void)setrlimit(RLIMIT_CPU, &rl);

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define SDL_SANDBOX_HAS_ASAN_OR_TSAN 1
#elif defined(__has_feature)
#define SDL_SANDBOX_HAS_ASAN_OR_TSAN (__has_feature(address_sanitizer) || __has_feature(thread_sanitizer))
#else
#define SDL_SANDBOX_HAS_ASAN_OR_TSAN 0
#endif

#if defined(RLIMIT_AS) && !defined(SDL_PLATFORM_APPLE) && !SDL_SANDBOX_HAS_ASAN_OR_TSAN
    if (max_worker_mem > 0) {
        rl.rlim_cur = (rlim_t)max_worker_mem;
        rl.rlim_max = (rlim_t)max_worker_mem;
        (void)setrlimit(RLIMIT_AS, &rl);
    }
#else
    (void)max_worker_mem;
#endif

#if defined(SDL_PLATFORM_LINUX) && defined(PR_SET_NO_NEW_PRIVS)
    (void)prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
#endif
#else
    (void)max_worker_mem;
#endif
}

bool SDL_RunSandboxDecoderWorker(int argc, char *const *argv, int *out_exit_code)
{
    int flag_idx = -1;
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && SDL_strcmp(argv[i], SANDBOX_WORKER_FLAG) == 0) {
            flag_idx = i;
            break;
        }
    }
    if (flag_idx < 0) {
        return false;
    }

    if (out_exit_code) {
        *out_exit_code = 1;
    }

    Uint64 mem_limit = SANDBOX_DEFAULT_MAX_WORKER_MEM;
    if (flag_idx + 1 < argc && argv[flag_idx + 1]) {
        Uint64 parsed = SDL_strtoull(argv[flag_idx + 1], NULL, 10);
        if (parsed >= 1024ULL * 1024ULL) {
            mem_limit = parsed;
        }
    }

    SandboxWorker_ApplyOSHardening(mem_limit);

    Uint8 req_hdr[SANDBOX_REQ_HDR_SIZE];
    if (!SandboxWorker_ReadExactStdin(req_hdr, sizeof(req_hdr))) {
        SandboxWorker_SendError("Worker failed to read IPC request header");
        return true;
    }

    Uint32 magic = Sandbox_ReadLE32(req_hdr + 0);
    Uint32 version = Sandbox_ReadLE32(req_hdr + 4);
    Uint32 kind = Sandbox_ReadLE32(req_hdr + 8);
    Uint32 lim0 = Sandbox_ReadLE32(req_hdr + 12);
    Uint32 lim1 = Sandbox_ReadLE32(req_hdr + 16);
    Uint64 max_out = Sandbox_ReadLE64(req_hdr + 20);
    Uint64 in_sz = Sandbox_ReadLE64(req_hdr + 28);

    if (magic != SANDBOX_REQ_MAGIC || version != SANDBOX_IPC_VERSION) {
        SandboxWorker_SendError("Worker received invalid IPC request magic/version");
        return true;
    }
    if (in_sz == 0 || in_sz > (256ULL * 1024ULL * 1024ULL) || in_sz > (Uint64)SDL_SIZE_MAX) {
        SandboxWorker_SendError("Worker input payload size out of bounds");
        return true;
    }

    /* Enforce hard internal subsystem budgets inside worker too */
    SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_SURFACE, max_out);
    SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_AUDIO, max_out);

    Uint8 *in_buf = (Uint8 *)SDL_malloc((size_t)in_sz);
    if (!in_buf) {
        SandboxWorker_SendError("Worker OOM allocating input buffer");
        return true;
    }
    if (!SandboxWorker_ReadExactStdin(in_buf, (size_t)in_sz)) {
        SDL_free(in_buf);
        SandboxWorker_SendError("Worker truncated IPC input payload");
        return true;
    }

    SDL_SandboxDecodeConfig policy;
    SDL_zero(policy);
    policy.max_input_bytes = in_sz;
    policy.max_output_bytes = max_out;
    policy.max_width = (kind == SANDBOX_KIND_BMP && lim0 > 0) ? lim0 : SANDBOX_DEFAULT_MAX_WIDTH;
    policy.max_height = (kind == SANDBOX_KIND_BMP && lim1 > 0) ? lim1 : SANDBOX_DEFAULT_MAX_HEIGHT;
    policy.max_audio_channels = (kind == SANDBOX_KIND_WAV && lim0 > 0) ? lim0 : SANDBOX_DEFAULT_MAX_CHANNELS;

    if (kind == SANDBOX_KIND_BMP) {
        if (!Sandbox_PrevalidateBMPHeader(in_buf, (size_t)in_sz, &policy)) {
            SDL_free(in_buf);
            SandboxWorker_SendError(SDL_GetError());
            return true;
        }
        SDL_IOStream *mem = SDL_IOFromConstMem(in_buf, (size_t)in_sz);
        SDL_Surface *surf = mem ? SDL_LoadBMPInternal_IO(mem, true) : NULL;
        SDL_free(in_buf);
        if (!surf) {
            SandboxWorker_SendError(SDL_GetError());
            return true;
        }

        /* Convert indexed/palettized formats to RGBA32 so parent receives self-contained pixels */
        if (SDL_ISPIXELFORMAT_INDEXED(surf->format)) {
            SDL_Surface *conv = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32);
            SDL_DestroySurface(surf);
            if (!conv) {
                SandboxWorker_SendError(SDL_GetError());
                return true;
            }
            surf = conv;
        }

        if (surf->w <= 0 || surf->h <= 0 ||
            (Uint32)surf->w > policy.max_width || (Uint32)surf->h > policy.max_height) {
            SDL_DestroySurface(surf);
            SandboxWorker_SendError("Decoded BMP exceeds worker dimension policy");
            return true;
        }

        Uint64 total_bytes = (Uint64)(Uint32)surf->h * (Uint64)(Uint32)surf->pitch;
        if (total_bytes > max_out) {
            SDL_DestroySurface(surf);
            SandboxWorker_SendError("Decoded BMP exceeds worker max_output_bytes policy");
            return true;
        }

        Uint8 resp_hdr[SANDBOX_RESP_HDR_SIZE];
        Sandbox_WriteLE32(resp_hdr + 0, SANDBOX_RESP_MAGIC);
        Sandbox_WriteLE32(resp_hdr + 4, 0u); /* status = OK */
        Sandbox_WriteLE32(resp_hdr + 8, (Uint32)surf->w);
        Sandbox_WriteLE32(resp_hdr + 12, (Uint32)surf->h);
        Sandbox_WriteLE32(resp_hdr + 16, (Uint32)surf->format);
        Sandbox_WriteLE32(resp_hdr + 20, (Uint32)surf->pitch);
        Sandbox_WriteLE64(resp_hdr + 24, total_bytes);

        bool sent_ok = SandboxWorker_WriteExactStdout(resp_hdr, sizeof(resp_hdr)) &&
                       (total_bytes == 0 || SandboxWorker_WriteExactStdout((const Uint8 *)surf->pixels, (size_t)total_bytes));
        SDL_DestroySurface(surf);
        if (out_exit_code) {
            *out_exit_code = sent_ok ? 0 : 1;
        }
        return true;
    }

    if (kind == SANDBOX_KIND_WAV) {
        if (!Sandbox_PrevalidateWAVHeader(in_buf, (size_t)in_sz, &policy)) {
            SDL_free(in_buf);
            SandboxWorker_SendError(SDL_GetError());
            return true;
        }
        SDL_IOStream *mem = SDL_IOFromConstMem(in_buf, (size_t)in_sz);
        SDL_AudioSpec spec;
        SDL_zero(spec);
        Uint8 *pcm = NULL;
        Uint32 pcm_len = 0;
        bool ok = mem ? SDL_LoadWAVInternal_IO(mem, true, &spec, &pcm, &pcm_len) : false;
        SDL_free(in_buf);
        if (!ok) {
            SandboxWorker_SendError(SDL_GetError());
            return true;
        }
        if ((Uint32)spec.channels > policy.max_audio_channels || (Uint64)pcm_len > max_out) {
            SDL_free(pcm);
            SandboxWorker_SendError("Decoded WAV exceeds worker channel or max_output_bytes policy");
            return true;
        }

        Uint8 resp_hdr[SANDBOX_RESP_HDR_SIZE];
        Sandbox_WriteLE32(resp_hdr + 0, SANDBOX_RESP_MAGIC);
        Sandbox_WriteLE32(resp_hdr + 4, 0u); /* status = OK */
        Sandbox_WriteLE32(resp_hdr + 8, (Uint32)spec.format);
        Sandbox_WriteLE32(resp_hdr + 12, (Uint32)spec.channels);
        Sandbox_WriteLE32(resp_hdr + 16, (Uint32)spec.freq);
        Sandbox_WriteLE32(resp_hdr + 20, 0u);
        Sandbox_WriteLE64(resp_hdr + 24, (Uint64)pcm_len);

        bool sent_ok = SandboxWorker_WriteExactStdout(resp_hdr, sizeof(resp_hdr)) &&
                       (pcm_len == 0 || SandboxWorker_WriteExactStdout(pcm, (size_t)pcm_len));
        SDL_free(pcm);
        if (out_exit_code) {
            *out_exit_code = sent_ok ? 0 : 1;
        }
        return true;
    }

    SDL_free(in_buf);
    SandboxWorker_SendError("Worker received unknown asset decode kind");
    return true;
}
