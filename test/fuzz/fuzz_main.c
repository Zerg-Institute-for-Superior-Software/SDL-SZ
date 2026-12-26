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

/* Standalone deterministic corpus + structure-aware mutation driver for
 * libFuzzer-compatible harnesses (LLVMFuzzerTestOneInput).
 *
 * Used when SDL_FUZZERS_LIBFUZZER=OFF (MSVC, GCC, AppleClang, and PR CI smoke).
 */

#include <SDL3/SDL.h>
#include <stdio.h>

extern int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size);

typedef struct FuzzSeed
{
    Uint8 *data;
    size_t size;
    char *path;
} FuzzSeed;

typedef struct FuzzCorpus
{
    FuzzSeed *seeds;
    size_t count;
    size_t capacity;
} FuzzCorpus;

static Uint64 fuzz_rng_next(Uint64 *state)
{
    Uint64 x = *state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *state = x;
    return x * SDL_UINT64_C(2685821657736338717);
}

static bool corpus_add_file(FuzzCorpus *corpus, const char *path)
{
    size_t size = 0;
    void *buf = SDL_LoadFile(path, &size);
    if (!buf) {
        fprintf(stderr, "fuzz_main: failed to load seed '%s': %s\n", path, SDL_GetError());
        return false;
    }

    if (corpus->count == corpus->capacity) {
        const size_t new_cap = corpus->capacity ? corpus->capacity * 2 : 16;
        FuzzSeed *grown = (FuzzSeed *)SDL_realloc(corpus->seeds, new_cap * sizeof(FuzzSeed));
        if (!grown) {
            SDL_free(buf);
            return false;
        }
        corpus->seeds = grown;
        corpus->capacity = new_cap;
    }

    corpus->seeds[corpus->count].data = (Uint8 *)buf;
    corpus->seeds[corpus->count].size = size;
    corpus->seeds[corpus->count].path = SDL_strdup(path);
    corpus->count++;
    return true;
}

static SDL_EnumerationResult SDLCALL corpus_enum_cb(void *userdata, const char *dirname, const char *fname)
{
    FuzzCorpus *corpus = (FuzzCorpus *)userdata;
    char fullpath[1024];
    SDL_PathInfo info;

    if (!fname || fname[0] == '.') {
        return SDL_ENUM_CONTINUE;
    }

    SDL_snprintf(fullpath, sizeof(fullpath), "%s/%s", dirname, fname);
    if (SDL_GetPathInfo(fullpath, &info) && info.type == SDL_PATHTYPE_FILE) {
        corpus_add_file(corpus, fullpath);
    }
    return SDL_ENUM_CONTINUE;
}

static int SDLCALL compare_seeds(const void *a, const void *b)
{
    const FuzzSeed *sa = (const FuzzSeed *)a;
    const FuzzSeed *sb = (const FuzzSeed *)b;
    const char *pa = sa->path ? sa->path : "";
    const char *pb = sb->path ? sb->path : "";
    return SDL_strcmp(pa, pb);
}

static size_t mutate_buffer(Uint8 *buf, size_t len, size_t max_len, const FuzzCorpus *corpus, Uint64 *rng)
{
    static const Uint32 interesting_u32[] = {
        0u, 1u, 2u, 4u, 8u, 15u, 16u, 31u, 32u, 64u, 127u, 128u, 255u, 256u,
        0x7FFFu, 0x8000u, 0xFFFFu, 0x10000u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu
    };

    const Uint64 op = fuzz_rng_next(rng) % 9;
    if (len == 0) {
        const size_t n = (size_t)(fuzz_rng_next(rng) % SDL_min(max_len, (size_t)32)) + 1;
        for (size_t i = 0; i < n; ++i) {
            buf[i] = (Uint8)(fuzz_rng_next(rng) & 0xFFu);
        }
        return n;
    }

    switch (op) {
    case 0: { /* Single bit flip */
        const size_t pos = (size_t)(fuzz_rng_next(rng) % len);
        buf[pos] ^= (Uint8)(1u << (fuzz_rng_next(rng) & 7u));
        return len;
    }
    case 1: { /* Single byte replace */
        const size_t pos = (size_t)(fuzz_rng_next(rng) % len);
        buf[pos] = (Uint8)(fuzz_rng_next(rng) & 0xFFu);
        return len;
    }
    case 2: { /* Arithmetic delta on 1 or 2 bytes */
        const size_t pos = (size_t)(fuzz_rng_next(rng) % len);
        const int delta = (int)(fuzz_rng_next(rng) % 33) - 16;
        buf[pos] = (Uint8)((int)buf[pos] + delta);
        return len;
    }
    case 3: { /* Interesting 16/32-bit integer overwrite */
        const Uint32 val = interesting_u32[fuzz_rng_next(rng) % SDL_arraysize(interesting_u32)];
        if (len >= 4) {
            const size_t pos = (size_t)(fuzz_rng_next(rng) % (len - 3));
            buf[pos + 0] = (Uint8)(val & 0xFFu);
            buf[pos + 1] = (Uint8)((val >> 8) & 0xFFu);
            buf[pos + 2] = (Uint8)((val >> 16) & 0xFFu);
            buf[pos + 3] = (Uint8)((val >> 24) & 0xFFu);
        } else {
            buf[0] = (Uint8)(val & 0xFFu);
        }
        return len;
    }
    case 4: { /* Truncate tail */
        return (size_t)(fuzz_rng_next(rng) % len);
    }
    case 5: { /* Delete slice */
        const size_t pos = (size_t)(fuzz_rng_next(rng) % len);
        const size_t del = (size_t)(fuzz_rng_next(rng) % (len - pos)) + 1;
        SDL_memmove(buf + pos, buf + pos + del, len - (pos + del));
        return len - del;
    }
    case 6: { /* Duplicate / insert slice */
        if (len < max_len) {
            const size_t src_pos = (size_t)(fuzz_rng_next(rng) % len);
            const size_t max_add = SDL_min(max_len - len, (size_t)64);
            const size_t add = (size_t)(fuzz_rng_next(rng) % max_add) + 1;
            const size_t copy_len = SDL_min(add, len - src_pos);
            const size_t dst_pos = (size_t)(fuzz_rng_next(rng) % (len + 1));
            Uint8 tmp[64];
            SDL_memcpy(tmp, buf + src_pos, copy_len);
            SDL_memmove(buf + dst_pos + copy_len, buf + dst_pos, len - dst_pos);
            SDL_memcpy(buf + dst_pos, tmp, copy_len);
            return len + copy_len;
        }
        return len;
    }
    case 7: { /* Cross-seed splice */
        if (corpus->count > 1) {
            const FuzzSeed *other = &corpus->seeds[fuzz_rng_next(rng) % corpus->count];
            if (other->size > 0) {
                const size_t cut_a = (size_t)(fuzz_rng_next(rng) % len);
                const size_t cut_b = (size_t)(fuzz_rng_next(rng) % other->size);
                const size_t tail = SDL_min(other->size - cut_b, max_len - cut_a);
                SDL_memcpy(buf + cut_a, other->data + cut_b, tail);
                return cut_a + tail;
            }
        }
        return len;
    }
    default: { /* Fill short run with repeated byte */
        const size_t pos = (size_t)(fuzz_rng_next(rng) % len);
        const size_t run = SDL_min(len - pos, (size_t)(fuzz_rng_next(rng) % 16) + 1);
        SDL_memset(buf + pos, (int)(fuzz_rng_next(rng) & 0xFFu), run);
        return len;
    }
    }
}

int main(int argc, char **argv)
{
    FuzzCorpus corpus;
    size_t mutations_per_seed = 256;
    Uint64 rng = SDL_UINT64_C(0x5A3F91C4D72E8B61);
    size_t total_execs = 0;
    const size_t max_mut_size = 65536;
    Uint8 *mut_buf = NULL;

    SDL_zero(corpus);

    for (int i = 1; i < argc; ++i) {
        if (SDL_strcmp(argv[i], "--mutations") == 0 && i + 1 < argc) {
            mutations_per_seed = (size_t)SDL_strtoull(argv[++i], NULL, 10);
            continue;
        }
        if (SDL_strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            rng = SDL_strtoull(argv[++i], NULL, 10);
            if (rng == 0) {
                rng = 1;
            }
            continue;
        }

        SDL_PathInfo info;
        if (!SDL_GetPathInfo(argv[i], &info)) {
            fprintf(stderr, "fuzz_main: path not found '%s': %s\n", argv[i], SDL_GetError());
            return 1;
        }
        if (info.type == SDL_PATHTYPE_DIRECTORY) {
            SDL_EnumerateDirectory(argv[i], corpus_enum_cb, &corpus);
        } else if (info.type == SDL_PATHTYPE_FILE) {
            if (!corpus_add_file(&corpus, argv[i])) {
                return 1;
            }
        }
    }

    if (corpus.count > 1) {
        SDL_qsort(corpus.seeds, corpus.count, sizeof(FuzzSeed), compare_seeds);
    }

    /* Always exercise edge inputs: empty, 1-byte NUL, 1-byte 0xFF, 4-byte 0xFF */
    {
        static const Uint8 edge0[1] = { 0 };
        static const Uint8 edge1[1] = { 0xFF };
        static const Uint8 edge4[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
        LLVMFuzzerTestOneInput(edge0, 0);
        LLVMFuzzerTestOneInput(edge0, 1);
        LLVMFuzzerTestOneInput(edge1, 1);
        LLVMFuzzerTestOneInput(edge4, 4);
        total_execs += 4;
    }

    mut_buf = (Uint8 *)SDL_malloc(max_mut_size);
    if (!mut_buf) {
        fprintf(stderr, "fuzz_main: OOM allocating mutation buffer\n");
        return 1;
    }

    /* 1. Run every seed verbatim */
    for (size_t i = 0; i < corpus.count; ++i) {
        LLVMFuzzerTestOneInput(corpus.seeds[i].data, corpus.seeds[i].size);
        total_execs++;
    }

    /* 2. Run deterministic stacked mutations derived from the corpus */
    if (corpus.count > 0 && mutations_per_seed > 0) {
        for (size_t i = 0; i < corpus.count; ++i) {
            const FuzzSeed *seed = &corpus.seeds[i];
            for (size_t m = 0; m < mutations_per_seed; ++m) {
                size_t len = SDL_min(seed->size, max_mut_size);
                if (len > 0) {
                    SDL_memcpy(mut_buf, seed->data, len);
                }
                const size_t rounds = (size_t)(fuzz_rng_next(&rng) % 4) + 1;
                for (size_t r = 0; r < rounds; ++r) {
                    len = mutate_buffer(mut_buf, len, max_mut_size, &corpus, &rng);
                }
                LLVMFuzzerTestOneInput(mut_buf, len);
                total_execs++;
            }
        }
    } else if (mutations_per_seed > 0) {
        /* Fallback random smoke if invoked with no corpus directory */
        for (size_t m = 0; m < mutations_per_seed; ++m) {
            const size_t len = (size_t)(fuzz_rng_next(&rng) % 256);
            for (size_t j = 0; j < len; ++j) {
                mut_buf[j] = (Uint8)(fuzz_rng_next(&rng) & 0xFFu);
            }
            LLVMFuzzerTestOneInput(mut_buf, len);
            total_execs++;
        }
    }

    fprintf(stdout, "fuzz_main: OK (%llu seeds, %llu total executions)\n", (unsigned long long)corpus.count, (unsigned long long)total_execs);

    SDL_free(mut_buf);
    for (size_t i = 0; i < corpus.count; ++i) {
        SDL_free(corpus.seeds[i].data);
        SDL_free(corpus.seeds[i].path);
    }
    SDL_free(corpus.seeds);
    SDL_Quit();
    return 0;
}
