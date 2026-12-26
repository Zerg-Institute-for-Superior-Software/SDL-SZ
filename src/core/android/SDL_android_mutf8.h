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
     be misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#ifndef SDL_android_mutf8_h_
#define SDL_android_mutf8_h_

#include "SDL_internal.h"

/*
 * JNI GetStringUTFChars() and NewStringUTF() operate on Modified UTF-8
 * (CESU-8 with U+0000 encoded as 0xC0 0x80 and supplementary code points
 * U+10000..U+10FFFF encoded as 6-byte UTF-16 surrogate pairs), rather than
 * standard RFC 3629 UTF-8.
 *
 * Passing raw 4-byte UTF-8 sequences or invalid UTF-8 to NewStringUTF()
 * aborts under Android ART CheckJNI, and consuming GetStringUTFChars()
 * directly corrupts astral characters and embedded NULs.
 */

/* Decode Modified UTF-8 into standard UTF-8 inside a caller-supplied buffer.
 * Decoded standard UTF-8 is always <= src_len bytes; dst must hold at least
 * src_len + 1 bytes and is always NUL-terminated. Returns decoded byte length. */
static size_t SDL_Android_MUTF8ToUTF8_Into(const char *src, size_t src_len, char *dst)
{
    size_t i = 0;
    size_t out = 0;

    while (i < src_len) {
        const Uint8 b0 = (Uint8)src[i];

        if (b0 == 0xC0u && (i + 1) < src_len && (Uint8)src[i + 1] == 0x80u) {
            dst[out++] = '\0';
            i += 2;
            continue;
        }

        if (b0 == 0xEDu && (i + 5) < src_len) {
            const Uint8 b1 = (Uint8)src[i + 1];
            const Uint8 b2 = (Uint8)src[i + 2];
            const Uint8 b3 = (Uint8)src[i + 3];
            const Uint8 b4 = (Uint8)src[i + 4];
            const Uint8 b5 = (Uint8)src[i + 5];

            if ((b1 >= 0xA0u && b1 <= 0xAFu) &&
                ((b2 & 0xC0u) == 0x80u) &&
                (b3 == 0xEDu) &&
                (b4 >= 0xB0u && b4 <= 0xBFu) &&
                ((b5 & 0xC0u) == 0x80u)) {
                const Uint32 high = 0xD800u + (((Uint32)(b1 & 0x0Fu) << 6) | (Uint32)(b2 & 0x3Fu));
                const Uint32 low = 0xDC00u + (((Uint32)(b4 & 0x0Fu) << 6) | (Uint32)(b5 & 0x3Fu));
                const Uint32 cp = 0x10000u + (((high - 0xD800u) << 10) | (low - 0xDC00u));

                dst[out++] = (char)(0xF0u | (cp >> 18));
                dst[out++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
                dst[out++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                dst[out++] = (char)(0x80u | (cp & 0x3Fu));
                i += 6;
                continue;
            }
        }

        dst[out++] = (char)b0;
        i += 1;
    }

    dst[out] = '\0';
    return out;
}

/* Allocate (via SDL_malloc) and decode a Modified UTF-8 buffer to standard UTF-8. */
static SDL_INLINE char *SDL_Android_MUTF8ToUTF8(const char *mutf8, size_t mutf8_len, size_t *out_len)
{
    size_t alloc_size;
    char *dst;
    size_t decoded_len;

    if (!mutf8) {
        if (out_len) {
            *out_len = 0;
        }
        return NULL;
    }

    if (!SDL_size_add_check_overflow(mutf8_len, 1, &alloc_size)) {
        SDL_OutOfMemory();
        if (out_len) {
            *out_len = 0;
        }
        return NULL;
    }

    dst = (char *)SDL_malloc(alloc_size);
    if (!dst) {
        if (out_len) {
            *out_len = 0;
        }
        return NULL;
    }

    decoded_len = SDL_Android_MUTF8ToUTF8_Into(mutf8, mutf8_len, dst);
    if (out_len) {
        *out_len = decoded_len;
    }
    return dst;
}

/* Return true if utf8[0..len) is already strictly valid Modified UTF-8 suitable
 * for passing directly to JNI NewStringUTF() without allocation or transcoding. */
static SDL_INLINE bool SDL_Android_IsValidMUTF8(const char *utf8, size_t len)
{
    size_t i = 0;

    while (i < len) {
        const Uint8 b0 = (Uint8)utf8[i];

        if (b0 >= 0x01u && b0 <= 0x7Fu) {
            i += 1;
        } else if (b0 >= 0xC2u && b0 <= 0xDFu) {
            if ((i + 1) >= len || (((Uint8)utf8[i + 1] & 0xC0u) != 0x80u)) {
                return false;
            }
            i += 2;
        } else if (b0 == 0xE0u) {
            if ((i + 2) >= len ||
                (Uint8)utf8[i + 1] < 0xA0u || (Uint8)utf8[i + 1] > 0xBFu ||
                (((Uint8)utf8[i + 2] & 0xC0u) != 0x80u)) {
                return false;
            }
            i += 3;
        } else if ((b0 >= 0xE1u && b0 <= 0xECu) || (b0 >= 0xEEu && b0 <= 0xEFu)) {
            if ((i + 2) >= len ||
                (((Uint8)utf8[i + 1] & 0xC0u) != 0x80u) ||
                (((Uint8)utf8[i + 2] & 0xC0u) != 0x80u)) {
                return false;
            }
            i += 3;
        } else if (b0 == 0xEDu) {
            if ((i + 2) >= len ||
                (Uint8)utf8[i + 1] < 0x80u || (Uint8)utf8[i + 1] > 0x9Fu ||
                (((Uint8)utf8[i + 2] & 0xC0u) != 0x80u)) {
                return false;
            }
            i += 3;
        } else {
            /* 0x00, 0xC0 0x80, 4-byte UTF-8 (>= 0xF0), lone surrogates, or invalid bytes */
            return false;
        }
    }

    return true;
}

/* Decode one standard UTF-8 scalar or invalid byte at utf8[i..len), returning the
 * number of bytes consumed and the number of Modified UTF-8 bytes emitted.
 * If dst is non-NULL, writes the Modified UTF-8 bytes into dst. */
static SDL_INLINE size_t SDL_Android_UTF8StepToMUTF8(const char *utf8, size_t len, size_t *pos, char *dst)
{
    const size_t i = *pos;
    const Uint8 b0 = (Uint8)utf8[i];

    if (b0 == 0x00u) {
        if (dst) {
            dst[0] = (char)0xC0u;
            dst[1] = (char)0x80u;
        }
        *pos = i + 1;
        return 2;
    }

    if (b0 <= 0x7Fu) {
        if (dst) {
            dst[0] = (char)b0;
        }
        *pos = i + 1;
        return 1;
    }

    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if ((i + 1) < len && (((Uint8)utf8[i + 1] & 0xC0u) == 0x80u)) {
            if (dst) {
                dst[0] = (char)b0;
                dst[1] = utf8[i + 1];
            }
            *pos = i + 2;
            return 2;
        }
    } else if (b0 == 0xE0u) {
        if ((i + 2) < len &&
            (Uint8)utf8[i + 1] >= 0xA0u && (Uint8)utf8[i + 1] <= 0xBFu &&
            (((Uint8)utf8[i + 2] & 0xC0u) == 0x80u)) {
            if (dst) {
                dst[0] = (char)b0;
                dst[1] = utf8[i + 1];
                dst[2] = utf8[i + 2];
            }
            *pos = i + 3;
            return 3;
        }
    } else if ((b0 >= 0xE1u && b0 <= 0xECu) || (b0 >= 0xEEu && b0 <= 0xEFu)) {
        if ((i + 2) < len &&
            (((Uint8)utf8[i + 1] & 0xC0u) == 0x80u) &&
            (((Uint8)utf8[i + 2] & 0xC0u) == 0x80u)) {
            if (dst) {
                dst[0] = (char)b0;
                dst[1] = utf8[i + 1];
                dst[2] = utf8[i + 2];
            }
            *pos = i + 3;
            return 3;
        }
    } else if (b0 == 0xEDu) {
        if ((i + 2) < len &&
            (Uint8)utf8[i + 1] >= 0x80u && (Uint8)utf8[i + 1] <= 0x9Fu &&
            (((Uint8)utf8[i + 2] & 0xC0u) == 0x80u)) {
            if (dst) {
                dst[0] = (char)b0;
                dst[1] = utf8[i + 1];
                dst[2] = utf8[i + 2];
            }
            *pos = i + 3;
            return 3;
        }
    } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if ((i + 3) < len) {
            const Uint8 b1 = (Uint8)utf8[i + 1];
            const Uint8 b2 = (Uint8)utf8[i + 2];
            const Uint8 b3 = (Uint8)utf8[i + 3];
            const bool valid_b1 = (b0 == 0xF0u) ? (b1 >= 0x90u && b1 <= 0xBFu)
                                : (b0 == 0xF4u) ? (b1 >= 0x80u && b1 <= 0x8Fu)
                                                : ((b1 & 0xC0u) == 0x80u);
            if (valid_b1 && ((b2 & 0xC0u) == 0x80u) && ((b3 & 0xC0u) == 0x80u)) {
                if (dst) {
                    const Uint32 cp = (((Uint32)(b0 & 0x07u)) << 18) |
                                      (((Uint32)(b1 & 0x3Fu)) << 12) |
                                      (((Uint32)(b2 & 0x3Fu)) << 6) |
                                      ((Uint32)(b3 & 0x3Fu));
                    const Uint32 adj = cp - 0x10000u;
                    const Uint32 high = 0xD800u + (adj >> 10);
                    const Uint32 low = 0xDC00u + (adj & 0x3FFu);

                    dst[0] = (char)0xEDu;
                    dst[1] = (char)(0xA0u | ((high >> 6) & 0x0Fu));
                    dst[2] = (char)(0x80u | (high & 0x3Fu));
                    dst[3] = (char)0xEDu;
                    dst[4] = (char)(0xB0u | ((low >> 6) & 0x0Fu));
                    dst[5] = (char)(0x80u | (low & 0x3Fu));
                }
                *pos = i + 4;
                return 6;
            }
        }
    }

    /* Replace malformed/overlong/lone-surrogate bytes with U+FFFD so ART CheckJNI never aborts. */
    if (dst) {
        dst[0] = (char)0xEFu;
        dst[1] = (char)0xBFu;
        dst[2] = (char)0xBDu;
    }
    *pos = i + 1;
    return 3;
}

/* Allocate (via SDL_malloc) and encode standard UTF-8 to valid Modified UTF-8. */
static SDL_INLINE char *SDL_Android_UTF8ToMUTF8(const char *utf8, size_t utf8_len, size_t *out_len)
{
    size_t pos = 0;
    size_t total = 0;
    size_t alloc_size;
    char *dst;
    size_t written = 0;

    if (!utf8) {
        if (out_len) {
            *out_len = 0;
        }
        return NULL;
    }

    while (pos < utf8_len) {
        const size_t step = SDL_Android_UTF8StepToMUTF8(utf8, utf8_len, &pos, NULL);
        if (!SDL_size_add_check_overflow(total, step, &total)) {
            SDL_OutOfMemory();
            if (out_len) {
                *out_len = 0;
            }
            return NULL;
        }
    }

    if (!SDL_size_add_check_overflow(total, 1, &alloc_size)) {
        SDL_OutOfMemory();
        if (out_len) {
            *out_len = 0;
        }
        return NULL;
    }

    dst = (char *)SDL_malloc(alloc_size);
    if (!dst) {
        if (out_len) {
            *out_len = 0;
        }
        return NULL;
    }

    pos = 0;
    while (pos < utf8_len) {
        written += SDL_Android_UTF8StepToMUTF8(utf8, utf8_len, &pos, dst + written);
    }
    dst[written] = '\0';

    if (out_len) {
        *out_len = written;
    }
    return dst;
}

#endif /* SDL_android_mutf8_h_ */
