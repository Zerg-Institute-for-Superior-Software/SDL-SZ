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

#include <SDL3/SDL.h>

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size);

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size)
{
    if (!data || size == 0 || size > 16384u) {
        return 0;
    }

    char *str = (char *)SDL_malloc(size + 1u);
    if (!str) {
        return 0;
    }
    SDL_memcpy(str, data, size);
    str[size] = '\0';

    /* UTF-8 forward & backward stepping + length/copy */
    (void)SDL_utf8strlen(str);
    (void)SDL_utf8strnlen(str, size);
    {
        const char *p = str;
        size_t remain = size;
        while (remain > 0 && SDL_StepUTF8(&p, &remain) != 0) {
        }
        const char *end = str + size;
        while (end > str) {
            (void)SDL_StepBackUTF8(str, &end);
        }
        (void)SDL_strcasecmp(str, "SDL-SZ");
        (void)SDL_strcasestr(str, "sdl");
    }
    {
        char dst[64];
        (void)SDL_utf8strlcpy(dst, str, sizeof(dst));
    }

    /* Numeric parsers and safe bounded sscanf/snprintf */
    {
        char *endp = NULL;
        (void)SDL_strtoll(str, &endp, 0);
        (void)SDL_strtoull(str, &endp, 16);
        (void)SDL_strtod(str, &endp);

        int iv = 0;
        unsigned int uv = 0;
        double dv = 0.0;
        char word[32];
        SDL_zeroa(word);
        (void)SDL_sscanf(str, "%d %u %lf %31s", &iv, &uv, &dv, word);

        char out[128];
        (void)SDL_snprintf(out, sizeof(out), "%.32s:%d:%u:%.3f", str, iv, uv, dv);
    }

    /* Character encoding conversions (iconv) */
    if (size <= 2048u) {
        char *u16 = SDL_iconv_string("UTF-16LE", "UTF-8", str, size + 1u);
        if (u16) {
            SDL_free(u16);
        }
        char *u32 = SDL_iconv_string("UTF-32LE", "UTF-8", str, size + 1u);
        if (u32) {
            SDL_free(u32);
        }
        char *lat = SDL_iconv_string("ISO-8859-1", "UTF-8", str, size + 1u);
        if (lat) {
            SDL_free(lat);
        }
    }

    /* Checksums & hashes */
    (void)SDL_crc16(0, data, size);
    (void)SDL_crc32(0, data, size);
    (void)SDL_murmur3_32(data, size, 0x12345678u);

    SDL_free(str);
    return 0;
}
