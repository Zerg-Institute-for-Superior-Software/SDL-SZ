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

/* ============================================================================
 * Constants & Safety Bounds
 * ============================================================================ */

#define GPUIO_DEFAULT_SLOT_COUNT         4u
#define GPUIO_MIN_SLOT_COUNT             1u
#define GPUIO_MAX_SLOT_COUNT             32u

#define GPUIO_DEFAULT_SLOT_SIZE          (4u * 1024u * 1024u)
#define GPUIO_MIN_SLOT_SIZE              (4u * 1024u)
#define GPUIO_MAX_SLOT_SIZE              (64u * 1024u * 1024u)

#define GPUIO_DEFAULT_MAX_INFLIGHT       256u
#define GPUIO_MIN_MAX_INFLIGHT           1u
#define GPUIO_MAX_MAX_INFLIGHT           4096u

#define GPUIO_MAX_SINGLE_ALLOC_BYTES     (256u * 1024u * 1024u)

#define GPUIO_GDEFLATE_ID                0x04u
#define GPUIO_GDEFLATE_MAGIC             0xFBu
#define GPUIO_GDEFLATE_TILE_SIZE         65536u
#define GPUIO_GDEFLATE_TILE_SIZE_IDX_64K 1u
#define GPUIO_GDEFLATE_FLAG_RFC1951      1u

#define GPUIO_LZ4_HASH_LOG               11u
#define GPUIO_LZ4_HASH_SIZE              (1u << GPUIO_LZ4_HASH_LOG)
#define GPUIO_LZ4_MIN_MATCH              4u
#define GPUIO_LZ4_MFLIMIT                12u
#define GPUIO_LZ4_LAST_LITERALS          5u

#define GPUIO_DEFLATE_HASH_LOG           11u
#define GPUIO_DEFLATE_HASH_SIZE          (1u << GPUIO_DEFLATE_HASH_LOG)
#define GPUIO_DEFLATE_MAX_DIST           32768u
#define GPUIO_DEFLATE_MIN_MATCH          3u
#define GPUIO_DEFLATE_MAX_MATCH          258u

static int g_gpuio_close_sentinel = 0;

/* ============================================================================
 * Little-Endian Helpers & Safe Match Copy
 * ============================================================================ */

static Uint16 GPUIO_ReadLE16(const Uint8 *p)
{
    return (Uint16)((Uint16)p[0] | ((Uint16)p[1] << 8));
}

static Uint32 GPUIO_ReadLE32(const Uint8 *p)
{
    return ((Uint32)p[0]) |
           ((Uint32)p[1] << 8) |
           ((Uint32)p[2] << 16) |
           ((Uint32)p[3] << 24);
}

static void GPUIO_WriteLE16(Uint8 *p, Uint16 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
}

static void GPUIO_WriteLE32(Uint8 *p, Uint32 v)
{
    p[0] = (Uint8)(v & 0xFFu);
    p[1] = (Uint8)((v >> 8) & 0xFFu);
    p[2] = (Uint8)((v >> 16) & 0xFFu);
    p[3] = (Uint8)((v >> 24) & 0xFFu);
}

static void GPUIO_CopyMatch(Uint8 *dst, size_t distance, size_t length)
{
    if (distance == 1) {
        SDL_memset(dst, dst[-1], length);
        return;
    }
    if (distance >= 16) {
        size_t copied = 0;
        while (copied < length) {
            size_t chunk = length - copied;
            if (chunk > distance) {
                chunk = distance;
            }
            SDL_memcpy(dst + copied, (dst + copied) - distance, chunk);
            copied += chunk;
        }
        return;
    }
    for (size_t i = 0; i < length; ++i) {
        dst[i] = (dst + i)[-((ptrdiff_t)distance)];
    }
}

/* ============================================================================
 * Built-in Codec 1: LZ4 Raw Block (Bounds-Checked Compressor & Decompressor)
 * ============================================================================ */

static bool GPUIO_LZ4WriteExtraLen(Uint8 **op_ptr, Uint8 *oend, size_t extra)
{
    Uint8 *op = *op_ptr;
    while (extra >= 255u) {
        if (op >= oend) {
            return false;
        }
        *op++ = 255u;
        extra -= 255u;
    }
    if (op >= oend) {
        return false;
    }
    *op++ = (Uint8)extra;
    *op_ptr = op;
    return true;
}

static bool GPUIO_CompressLZ4(
    const Uint8 *src,
    size_t src_size,
    Uint8 *dst,
    size_t dst_capacity,
    size_t *out_compressed_size)
{
    Uint8 *op = dst;
    Uint8 *const oend = dst + dst_capacity;

    if (src_size == 0) {
        *out_compressed_size = 0;
        return true;
    }

    if (src_size < GPUIO_LZ4_MFLIMIT) {
        size_t lit_len = src_size;
        if (op >= oend) {
            return SDL_SetError("Destination buffer too small for LZ4 compression");
        }
        if (lit_len >= 15u) {
            *op++ = 0xF0u;
            if (!GPUIO_LZ4WriteExtraLen(&op, oend, lit_len - 15u)) {
                return SDL_SetError("Destination buffer too small for LZ4 compression");
            }
        } else {
            *op++ = (Uint8)(lit_len << 4);
        }
        if ((size_t)(oend - op) < lit_len) {
            return SDL_SetError("Destination buffer too small for LZ4 compression");
        }
        SDL_memcpy(op, src, lit_len);
        op += lit_len;
        *out_compressed_size = (size_t)(op - dst);
        return true;
    }

    Uint32 hash_table[GPUIO_LZ4_HASH_SIZE];
    SDL_zeroa(hash_table);

    const Uint8 *const iend = src + src_size;
    const Uint8 *const mflimit = iend - GPUIO_LZ4_MFLIMIT;
    const Uint8 *const match_limit = iend - GPUIO_LZ4_LAST_LITERALS;
    const Uint8 *anchor = src;
    const Uint8 *ip = src + 1;

    /* Seed position 0 */
    {
        Uint32 v0 = GPUIO_ReadLE32(src);
        Uint32 h0 = (v0 * 2654435761u) >> (32u - GPUIO_LZ4_HASH_LOG);
        hash_table[h0] = 1u; /* offset + 1 */
    }

    while (ip < mflimit) {
        Uint32 seq = GPUIO_ReadLE32(ip);
        Uint32 h = (seq * 2654435761u) >> (32u - GPUIO_LZ4_HASH_LOG);
        Uint32 ref_plus1 = hash_table[h];
        size_t ip_off = (size_t)(ip - src);

        if (ip_off < (size_t)SDL_MAX_UINT32) {
            hash_table[h] = (Uint32)(ip_off + 1u);
        }

        if (ref_plus1 == 0) {
            ++ip;
            continue;
        }

        size_t ref_off = (size_t)(ref_plus1 - 1u);
        if (ref_off >= ip_off) {
            ++ip;
            continue;
        }
        size_t dist = ip_off - ref_off;
        if (dist > 65535u) {
            ++ip;
            continue;
        }

        const Uint8 *ref = src + ref_off;
        if (GPUIO_ReadLE32(ref) != seq) {
            ++ip;
            continue;
        }

        /* Extend match forward */
        const Uint8 *match_ip = ip + GPUIO_LZ4_MIN_MATCH;
        const Uint8 *match_ref = ref + GPUIO_LZ4_MIN_MATCH;
        while (match_ip < match_limit && *match_ip == *match_ref) {
            ++match_ip;
            ++match_ref;
        }

        size_t lit_len = (size_t)(ip - anchor);
        size_t match_len = (size_t)(match_ip - ip);
        size_t ml_code = match_len - GPUIO_LZ4_MIN_MATCH;

        if (op >= oend) {
            return SDL_SetError("Destination buffer too small for LZ4 compression");
        }
        Uint8 *token = op++;
        Uint8 lit_nib = (lit_len >= 15u) ? 15u : (Uint8)lit_len;
        Uint8 ml_nib = (ml_code >= 15u) ? 15u : (Uint8)ml_code;
        *token = (Uint8)((lit_nib << 4) | ml_nib);

        if (lit_len >= 15u) {
            if (!GPUIO_LZ4WriteExtraLen(&op, oend, lit_len - 15u)) {
                return SDL_SetError("Destination buffer too small for LZ4 compression");
            }
        }
        if ((size_t)(oend - op) < lit_len + 2u) {
            return SDL_SetError("Destination buffer too small for LZ4 compression");
        }
        if (lit_len > 0) {
            SDL_memcpy(op, anchor, lit_len);
            op += lit_len;
        }

        GPUIO_WriteLE16(op, (Uint16)dist);
        op += 2;

        if (ml_code >= 15u) {
            if (!GPUIO_LZ4WriteExtraLen(&op, oend, ml_code - 15u)) {
                return SDL_SetError("Destination buffer too small for LZ4 compression");
            }
        }

        ip = match_ip;
        anchor = ip;

        if (ip < mflimit) {
            size_t prev_off = (size_t)((ip - 2) - src);
            if (prev_off < (size_t)SDL_MAX_UINT32) {
                Uint32 prev_seq = GPUIO_ReadLE32(ip - 2);
                Uint32 prev_h = (prev_seq * 2654435761u) >> (32u - GPUIO_LZ4_HASH_LOG);
                hash_table[prev_h] = (Uint32)(prev_off + 1u);
            }
        }
    }

    /* Emit final literal sequence */
    {
        size_t last_lit = (size_t)(iend - anchor);
        if (op >= oend) {
            return SDL_SetError("Destination buffer too small for LZ4 compression");
        }
        if (last_lit >= 15u) {
            *op++ = 0xF0u;
            if (!GPUIO_LZ4WriteExtraLen(&op, oend, last_lit - 15u)) {
                return SDL_SetError("Destination buffer too small for LZ4 compression");
            }
        } else {
            *op++ = (Uint8)(last_lit << 4);
        }
        if ((size_t)(oend - op) < last_lit) {
            return SDL_SetError("Destination buffer too small for LZ4 compression");
        }
        if (last_lit > 0) {
            SDL_memcpy(op, anchor, last_lit);
            op += last_lit;
        }
    }

    *out_compressed_size = (size_t)(op - dst);
    return true;
}

static bool GPUIO_DecompressLZ4(
    const Uint8 *src,
    size_t src_size,
    Uint8 *dst,
    size_t dst_size)
{
    const Uint8 *ip = src;
    const Uint8 *const iend = src + src_size;
    Uint8 *op = dst;
    Uint8 *const oend = dst + dst_size;

    if (dst_size == 0) {
        if (src_size != 0) {
            return SDL_SetError("LZ4 stream has trailing bytes for empty output");
        }
        return true;
    }

    if (src_size == 0) {
        return SDL_SetError("Empty LZ4 input for non-empty output");
    }

    while (ip < iend) {
        Uint8 token = *ip++;
        size_t lit_len = (size_t)(token >> 4);

        if (lit_len == 15u) {
            Uint8 s;
            do {
                if (ip >= iend) {
                    return SDL_SetError("Truncated LZ4 literal length");
                }
                s = *ip++;
                if (lit_len > (size_t)(oend - op) || (size_t)s > (size_t)(oend - op) - lit_len) {
                    return SDL_SetError("LZ4 literal length exceeds destination bounds");
                }
                lit_len += (size_t)s;
            } while (s == 255u);
        }

        if (lit_len > (size_t)(iend - ip)) {
            return SDL_SetError("Truncated LZ4 literal payload");
        }
        if (lit_len > (size_t)(oend - op)) {
            return SDL_SetError("LZ4 literal payload overflows destination buffer");
        }

        if (lit_len > 0) {
            SDL_memcpy(op, ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }

        if (ip == iend) {
            break;
        }

        if ((size_t)(iend - ip) < 2u) {
            return SDL_SetError("Truncated LZ4 match offset");
        }
        size_t offset = (size_t)GPUIO_ReadLE16(ip);
        ip += 2;

        if (offset == 0 || offset > (size_t)(op - dst)) {
            return SDL_SetError("Invalid LZ4 match offset");
        }

        size_t match_len = (size_t)(token & 0x0Fu) + GPUIO_LZ4_MIN_MATCH;
        if ((token & 0x0Fu) == 15u) {
            Uint8 s;
            do {
                if (ip >= iend) {
                    return SDL_SetError("Truncated LZ4 match length");
                }
                s = *ip++;
                if (match_len > (size_t)(oend - op) || (size_t)s > (size_t)(oend - op) - match_len) {
                    return SDL_SetError("LZ4 match length exceeds destination bounds");
                }
                match_len += (size_t)s;
            } while (s == 255u);
        }

        if (match_len > (size_t)(oend - op)) {
            return SDL_SetError("LZ4 match copy overflows destination buffer");
        }

        GPUIO_CopyMatch(op, offset, match_len);
        op += match_len;
    }

    if (op != oend) {
        return SDL_SetError("LZ4 decoded size mismatch");
    }
    if (ip != iend) {
        return SDL_SetError("LZ4 stream contains trailing data");
    }

    return true;
}

/* ============================================================================
 * Built-in Codec 2: GDeflate v1 Tiled RFC 1951 Deflate
 * ============================================================================ */

static const Uint16 g_deflate_len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};

static const Uint8 g_deflate_len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};

static const Uint16 g_deflate_dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
    8193, 12289, 16385, 24577
};

static const Uint8 g_deflate_dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static const Uint8 g_deflate_cl_order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

typedef struct DeflateBitReader
{
    const Uint8 *src;
    size_t src_size;
    size_t byte_pos;
    Uint64 bit_buf;
    Uint32 bit_count;
} DeflateBitReader;

static void DeflateBR_Refill(DeflateBitReader *br)
{
    while (br->bit_count <= 56u && br->byte_pos < br->src_size) {
        br->bit_buf |= ((Uint64)br->src[br->byte_pos++]) << br->bit_count;
        br->bit_count += 8u;
    }
}

static bool DeflateBR_ReadBits(DeflateBitReader *br, Uint32 nbits, Uint32 *out_val)
{
    if (nbits == 0) {
        *out_val = 0;
        return true;
    }
    if (br->bit_count < nbits) {
        DeflateBR_Refill(br);
        if (br->bit_count < nbits) {
            return false;
        }
    }
    *out_val = (Uint32)(br->bit_buf & ((((Uint64)1) << nbits) - 1u));
    br->bit_buf >>= nbits;
    br->bit_count -= nbits;
    return true;
}

static void DeflateBR_AlignToByte(DeflateBitReader *br)
{
    Uint32 drop = br->bit_count & 7u;
    br->bit_buf >>= drop;
    br->bit_count -= drop;

    size_t unconsumed_bytes = (size_t)(br->bit_count >> 3);
    br->byte_pos -= unconsumed_bytes;
    br->bit_buf = 0;
    br->bit_count = 0;
}

typedef struct DeflateHuff
{
    Uint16 count[16];
    Uint16 first_code[16];
    Uint16 first_sym[16];
    Uint16 symbol[288];
    Uint32 max_bits;
} DeflateHuff;

static bool DeflateHuff_Build(
    DeflateHuff *h,
    const Uint8 *lengths,
    Uint32 num_syms,
    bool allow_single_or_empty)
{
    Uint16 offsets[16];
    Uint32 total_used = 0;

    SDL_zerop(h);

    for (Uint32 i = 0; i < num_syms; ++i) {
        Uint8 len = lengths[i];
        if (len > 15u) {
            return false;
        }
        if (len > 0) {
            h->count[len]++;
            total_used++;
            if (len > h->max_bits) {
                h->max_bits = len;
            }
        }
    }

    if (total_used == 0) {
        return allow_single_or_empty;
    }

    Uint32 left = 1u;
    Uint32 code = 0u;
    Uint32 sym_idx = 0u;
    for (Uint32 len = 1u; len <= 15u; ++len) {
        left <<= 1;
        if (left < h->count[len]) {
            return false; /* Over-subscribed Huffman tree */
        }
        left -= h->count[len];

        h->first_code[len] = (Uint16)code;
        h->first_sym[len] = (Uint16)sym_idx;
        offsets[len] = (Uint16)sym_idx;

        code = (code + h->count[len]) << 1;
        sym_idx += h->count[len];
    }

    if (left != 0) {
        if (!(allow_single_or_empty && total_used == 1u && h->count[1] == 1u)) {
            return false; /* Incomplete Huffman tree */
        }
    }

    for (Uint32 i = 0; i < num_syms; ++i) {
        Uint8 len = lengths[i];
        if (len > 0) {
            h->symbol[offsets[len]++] = (Uint16)i;
        }
    }

    return true;
}

static bool DeflateHuff_Decode(DeflateBitReader *br, const DeflateHuff *h, Uint32 *out_sym)
{
    Uint32 code = 0;
    for (Uint32 len = 1u; len <= h->max_bits; ++len) {
        Uint32 bit = 0;
        if (!DeflateBR_ReadBits(br, 1u, &bit)) {
            return false;
        }
        code = (code << 1) | bit;
        Uint32 first = h->first_code[len];
        Uint32 cnt = h->count[len];
        if (cnt > 0 && code >= first && (code - first) < cnt) {
            *out_sym = h->symbol[h->first_sym[len] + (code - first)];
            return true;
        }
    }
    return false;
}

static void DeflateHuff_BuildFixed(DeflateHuff *litlen, DeflateHuff *dist)
{
    Uint8 ll_lens[288];
    Uint8 d_lens[32];

    for (Uint32 i = 0; i <= 143u; ++i) {
        ll_lens[i] = 8u;
    }
    for (Uint32 i = 144u; i <= 255u; ++i) {
        ll_lens[i] = 9u;
    }
    for (Uint32 i = 256u; i <= 279u; ++i) {
        ll_lens[i] = 7u;
    }
    for (Uint32 i = 280u; i <= 287u; ++i) {
        ll_lens[i] = 8u;
    }
    for (Uint32 i = 0; i < 32u; ++i) {
        d_lens[i] = 5u;
    }

    (void)DeflateHuff_Build(litlen, ll_lens, 288u, false);
    (void)DeflateHuff_Build(dist, d_lens, 32u, false);
}

static bool GPUIO_InflateRFC1951(
    const Uint8 *src,
    size_t src_size,
    Uint8 *dst,
    size_t dst_size)
{
    DeflateBitReader br;
    SDL_zero(br);
    br.src = src;
    br.src_size = src_size;

    size_t out_pos = 0;
    Uint32 bfinal = 0;

    do {
        Uint32 btype = 0;
        if (!DeflateBR_ReadBits(&br, 1u, &bfinal) || !DeflateBR_ReadBits(&br, 2u, &btype)) {
            return SDL_SetError("Truncated deflate block header");
        }

        if (btype == 0u) {
            DeflateBR_AlignToByte(&br);
            if (br.src_size - br.byte_pos < 4u) {
                return SDL_SetError("Truncated deflate stored block header");
            }
            Uint16 len = GPUIO_ReadLE16(br.src + br.byte_pos);
            Uint16 nlen = GPUIO_ReadLE16(br.src + br.byte_pos + 2);
            br.byte_pos += 4u;

            if ((Uint16)(len ^ 0xFFFFu) != nlen) {
                return SDL_SetError("Corrupt deflate stored block length checksum");
            }
            if ((size_t)len > br.src_size - br.byte_pos) {
                return SDL_SetError("Truncated deflate stored block payload");
            }
            if ((size_t)len > dst_size - out_pos) {
                return SDL_SetError("Deflate stored block overflows destination buffer");
            }
            if (len > 0) {
                SDL_memcpy(dst + out_pos, br.src + br.byte_pos, (size_t)len);
                br.byte_pos += (size_t)len;
                out_pos += (size_t)len;
            }
        } else if (btype == 1u || btype == 2u) {
            DeflateHuff litlen_huff;
            DeflateHuff dist_huff;

            if (btype == 1u) {
                DeflateHuff_BuildFixed(&litlen_huff, &dist_huff);
            } else {
                Uint32 hlit = 0, hdist = 0, hclen = 0;
                if (!DeflateBR_ReadBits(&br, 5u, &hlit) ||
                    !DeflateBR_ReadBits(&br, 5u, &hdist) ||
                    !DeflateBR_ReadBits(&br, 4u, &hclen)) {
                    return SDL_SetError("Truncated dynamic deflate header");
                }
                hlit += 257u;
                hdist += 1u;
                hclen += 4u;
                if (hlit > 286u || hdist > 30u || hclen > 19u) {
                    return SDL_SetError("Invalid dynamic deflate alphabet counts");
                }

                Uint8 cl_lens[19];
                SDL_zeroa(cl_lens);
                for (Uint32 i = 0; i < hclen; ++i) {
                    Uint32 v = 0;
                    if (!DeflateBR_ReadBits(&br, 3u, &v)) {
                        return SDL_SetError("Truncated dynamic deflate code-length table");
                    }
                    cl_lens[g_deflate_cl_order[i]] = (Uint8)v;
                }

                DeflateHuff cl_huff;
                if (!DeflateHuff_Build(&cl_huff, cl_lens, 19u, false)) {
                    return SDL_SetError("Invalid dynamic deflate code-length Huffman tree");
                }

                Uint8 lengths[286u + 30u];
                Uint32 total_codes = hlit + hdist;
                Uint32 idx = 0;
                while (idx < total_codes) {
                    Uint32 sym = 0;
                    if (!DeflateHuff_Decode(&br, &cl_huff, &sym)) {
                        return SDL_SetError("Invalid symbol in dynamic deflate code lengths");
                    }
                    if (sym < 16u) {
                        lengths[idx++] = (Uint8)sym;
                    } else if (sym == 16u) {
                        Uint32 extra = 0;
                        if (idx == 0 || !DeflateBR_ReadBits(&br, 2u, &extra)) {
                            return SDL_SetError("Invalid repeat-previous code in deflate header");
                        }
                        Uint32 rep = 3u + extra;
                        if (idx + rep > total_codes) {
                            return SDL_SetError("Dynamic deflate code-length repeat overflow");
                        }
                        Uint8 prev = lengths[idx - 1u];
                        for (Uint32 r = 0; r < rep; ++r) {
                            lengths[idx++] = prev;
                        }
                    } else if (sym == 17u) {
                        Uint32 extra = 0;
                        if (!DeflateBR_ReadBits(&br, 3u, &extra)) {
                            return SDL_SetError("Truncated zero-repeat code in deflate header");
                        }
                        Uint32 rep = 3u + extra;
                        if (idx + rep > total_codes) {
                            return SDL_SetError("Dynamic deflate zero-repeat overflow");
                        }
                        SDL_memset(lengths + idx, 0, rep);
                        idx += rep;
                    } else if (sym == 18u) {
                        Uint32 extra = 0;
                        if (!DeflateBR_ReadBits(&br, 7u, &extra)) {
                            return SDL_SetError("Truncated long-zero-repeat code in deflate header");
                        }
                        Uint32 rep = 11u + extra;
                        if (idx + rep > total_codes) {
                            return SDL_SetError("Dynamic deflate long-zero-repeat overflow");
                        }
                        SDL_memset(lengths + idx, 0, rep);
                        idx += rep;
                    } else {
                        return SDL_SetError("Unknown symbol in deflate code-length stream");
                    }
                }

                if (lengths[256] == 0) {
                    return SDL_SetError("Dynamic deflate tree missing end-of-block symbol");
                }
                if (!DeflateHuff_Build(&litlen_huff, lengths, hlit, false)) {
                    return SDL_SetError("Invalid dynamic deflate literal/length Huffman tree");
                }
                if (!DeflateHuff_Build(&dist_huff, lengths + hlit, hdist, true)) {
                    return SDL_SetError("Invalid dynamic deflate distance Huffman tree");
                }
            }

            for (;;) {
                Uint32 sym = 0;
                if (!DeflateHuff_Decode(&br, &litlen_huff, &sym)) {
                    return SDL_SetError("Corrupt deflate Huffman symbol");
                }
                if (sym < 256u) {
                    if (out_pos >= dst_size) {
                        return SDL_SetError("Deflate literal overflows destination buffer");
                    }
                    dst[out_pos++] = (Uint8)sym;
                } else if (sym == 256u) {
                    break;
                } else if (sym <= 285u) {
                    Uint32 len_idx = sym - 257u;
                    Uint32 extra = 0;
                    if (!DeflateBR_ReadBits(&br, g_deflate_len_extra[len_idx], &extra)) {
                        return SDL_SetError("Truncated deflate match length extra bits");
                    }
                    size_t match_len = (size_t)g_deflate_len_base[len_idx] + (size_t)extra;

                    if (dist_huff.max_bits == 0) {
                        return SDL_SetError("Deflate match encountered with empty distance tree");
                    }
                    Uint32 dsym = 0;
                    if (!DeflateHuff_Decode(&br, &dist_huff, &dsym) || dsym >= 30u) {
                        return SDL_SetError("Invalid deflate distance symbol");
                    }
                    Uint32 dextra = 0;
                    if (!DeflateBR_ReadBits(&br, g_deflate_dist_extra[dsym], &dextra)) {
                        return SDL_SetError("Truncated deflate distance extra bits");
                    }
                    size_t dist = (size_t)g_deflate_dist_base[dsym] + (size_t)dextra;

                    if (dist == 0 || dist > out_pos) {
                        return SDL_SetError("Deflate match distance out of bounds");
                    }
                    if (match_len > dst_size - out_pos) {
                        return SDL_SetError("Deflate match copy overflows destination buffer");
                    }

                    GPUIO_CopyMatch(dst + out_pos, dist, match_len);
                    out_pos += match_len;
                } else {
                    return SDL_SetError("Invalid deflate symbol (> 285)");
                }
            }
        } else {
            return SDL_SetError("Invalid deflate block type 3");
        }
    } while (!bfinal);

    DeflateBR_AlignToByte(&br);
    if (out_pos != dst_size) {
        return SDL_SetError("Deflate decoded tile size mismatch");
    }
    if (br.byte_pos != br.src_size) {
        return SDL_SetError("Deflate tile contains unexpected trailing bytes");
    }
    return true;
}

typedef struct DeflateBitWriter
{
    Uint8 *dst;
    size_t dst_cap;
    size_t byte_pos;
    Uint64 bit_buf;
    Uint32 bit_count;
    bool overflow;
} DeflateBitWriter;

static void DeflateBW_FlushBytes(DeflateBitWriter *bw)
{
    while (bw->bit_count >= 8u) {
        if (bw->byte_pos >= bw->dst_cap) {
            bw->overflow = true;
            return;
        }
        bw->dst[bw->byte_pos++] = (Uint8)(bw->bit_buf & 0xFFu);
        bw->bit_buf >>= 8;
        bw->bit_count -= 8u;
    }
}

static void DeflateBW_WriteBits(DeflateBitWriter *bw, Uint32 val, Uint32 nbits)
{
    if (bw->overflow || nbits == 0) {
        return;
    }
    bw->bit_buf |= ((Uint64)val) << bw->bit_count;
    bw->bit_count += nbits;
    if (bw->bit_count >= 32u) {
        DeflateBW_FlushBytes(bw);
    }
}

static Uint32 Deflate_ReverseBits(Uint32 code, Uint32 nbits)
{
    Uint32 rev = 0;
    for (Uint32 i = 0; i < nbits; ++i) {
        rev = (rev << 1) | ((code >> i) & 1u);
    }
    return rev;
}

static void DeflateBW_WriteFixedLitLen(DeflateBitWriter *bw, Uint32 sym)
{
    if (sym <= 143u) {
        DeflateBW_WriteBits(bw, Deflate_ReverseBits(0x30u + sym, 8u), 8u);
    } else if (sym <= 255u) {
        DeflateBW_WriteBits(bw, Deflate_ReverseBits(0x190u + (sym - 144u), 9u), 9u);
    } else if (sym <= 279u) {
        DeflateBW_WriteBits(bw, Deflate_ReverseBits(sym - 256u, 7u), 7u);
    } else {
        DeflateBW_WriteBits(bw, Deflate_ReverseBits(0xC0u + (sym - 280u), 8u), 8u);
    }
}

static void DeflateBW_WriteFixedMatch(DeflateBitWriter *bw, Uint32 match_len, Uint32 dist)
{
    Uint32 len_idx = 28u;
    if (match_len < 258u) {
        for (Uint32 i = 0; i < 28u; ++i) {
            Uint32 base = g_deflate_len_base[i];
            Uint32 span = 1u << g_deflate_len_extra[i];
            if (match_len >= base && match_len < base + span) {
                len_idx = i;
                break;
            }
        }
    }
    DeflateBW_WriteFixedLitLen(bw, 257u + len_idx);
    if (g_deflate_len_extra[len_idx] > 0) {
        DeflateBW_WriteBits(bw, match_len - g_deflate_len_base[len_idx], g_deflate_len_extra[len_idx]);
    }

    Uint32 dist_idx = 0u;
    for (Uint32 i = 0; i < 30u; ++i) {
        Uint32 base = g_deflate_dist_base[i];
        Uint32 span = 1u << g_deflate_dist_extra[i];
        if (dist >= base && dist < base + span) {
            dist_idx = i;
            break;
        }
    }
    DeflateBW_WriteBits(bw, Deflate_ReverseBits(dist_idx, 5u), 5u);
    if (g_deflate_dist_extra[dist_idx] > 0) {
        DeflateBW_WriteBits(bw, dist - g_deflate_dist_base[dist_idx], g_deflate_dist_extra[dist_idx]);
    }
}

static bool DeflateBW_Finish(DeflateBitWriter *bw, size_t *out_size)
{
    DeflateBW_FlushBytes(bw);
    if (bw->overflow) {
        return false;
    }
    if (bw->bit_count > 0) {
        if (bw->byte_pos >= bw->dst_cap) {
            return false;
        }
        bw->dst[bw->byte_pos++] = (Uint8)(bw->bit_buf & 0xFFu);
        bw->bit_buf = 0;
        bw->bit_count = 0;
    }
    *out_size = bw->byte_pos;
    return true;
}

static bool GPUIO_DeflateStoredTile(
    const Uint8 *src,
    size_t src_size,
    Uint8 *dst,
    size_t dst_cap,
    size_t *out_size)
{
    /* RFC 1951 stored block max payload is 65535 bytes; a 65536-byte tile uses two stored blocks. */
    size_t pos = 0;
    size_t out_pos = 0;
    do {
        size_t chunk = src_size - pos;
        if (chunk > 65535u) {
            chunk = 65535u;
        }
        bool is_final = (pos + chunk == src_size);
        if (dst_cap - out_pos < 5u + chunk) {
            return false;
        }
        dst[out_pos++] = is_final ? 0x01u : 0x00u;
        GPUIO_WriteLE16(dst + out_pos, (Uint16)chunk);
        out_pos += 2u;
        GPUIO_WriteLE16(dst + out_pos, (Uint16)(chunk ^ 0xFFFFu));
        out_pos += 2u;
        if (chunk > 0) {
            SDL_memcpy(dst + out_pos, src + pos, chunk);
            out_pos += chunk;
            pos += chunk;
        }
    } while (pos < src_size);

    *out_size = out_pos;
    return true;
}

static bool GPUIO_DeflateRFC1951Tile(
    const Uint8 *src,
    size_t src_size,
    Uint8 *dst,
    size_t dst_cap,
    size_t *out_size)
{
    /* Try fixed-Huffman LZ77 first; fall back to stored blocks if incompressible or tighter. */
    DeflateBitWriter bw;
    SDL_zero(bw);
    bw.dst = dst;
    bw.dst_cap = dst_cap;

    /* bfinal = 1, btype = 01 (fixed Huffman) */
    DeflateBW_WriteBits(&bw, 1u, 1u);
    DeflateBW_WriteBits(&bw, 1u, 2u);

    Uint32 hash_table[GPUIO_DEFLATE_HASH_SIZE];
    SDL_zeroa(hash_table);

    size_t ip = 0;
    while (ip < src_size && !bw.overflow) {
        Uint32 best_len = 0;
        Uint32 best_dist = 0;

        if (ip + GPUIO_DEFLATE_MIN_MATCH <= src_size) {
            Uint32 v3 = ((Uint32)src[ip]) | ((Uint32)src[ip + 1] << 8) | ((Uint32)src[ip + 2] << 16);
            Uint32 h = (v3 * 2654435761u) >> (32u - GPUIO_DEFLATE_HASH_LOG);
            Uint32 ref_plus1 = hash_table[h];
            hash_table[h] = (Uint32)(ip + 1u);

            if (ref_plus1 > 0) {
                size_t ref = (size_t)(ref_plus1 - 1u);
                size_t dist = ip - ref;
                if (dist >= 1u && dist <= GPUIO_DEFLATE_MAX_DIST &&
                    src[ref] == src[ip] &&
                    src[ref + 1] == src[ip + 1] &&
                    src[ref + 2] == src[ip + 2]) {
                    size_t max_len = src_size - ip;
                    if (max_len > GPUIO_DEFLATE_MAX_MATCH) {
                        max_len = GPUIO_DEFLATE_MAX_MATCH;
                    }
                    size_t len = 3u;
                    while (len < max_len && src[ref + len] == src[ip + len]) {
                        ++len;
                    }
                    best_len = (Uint32)len;
                    best_dist = (Uint32)dist;
                }
            }
        }

        if (best_len >= GPUIO_DEFLATE_MIN_MATCH) {
            DeflateBW_WriteFixedMatch(&bw, best_len, best_dist);
            size_t end_match = ip + best_len;
            for (size_t k = ip + 1u; k < end_match && k + 3u <= src_size; ++k) {
                Uint32 vk = ((Uint32)src[k]) | ((Uint32)src[k + 1] << 8) | ((Uint32)src[k + 2] << 16);
                Uint32 hk = (vk * 2654435761u) >> (32u - GPUIO_DEFLATE_HASH_LOG);
                hash_table[hk] = (Uint32)(k + 1u);
            }
            ip = end_match;
        } else {
            DeflateBW_WriteFixedLitLen(&bw, (Uint32)src[ip]);
            ++ip;
        }
    }

    DeflateBW_WriteFixedLitLen(&bw, 256u); /* EOB */

    size_t huff_size = 0;
    size_t stored_needed = src_size + ((src_size > 65535u) ? 10u : 5u);
    if (DeflateBW_Finish(&bw, &huff_size) && huff_size <= stored_needed) {
        *out_size = huff_size;
        return true;
    }

    return GPUIO_DeflateStoredTile(src, src_size, dst, dst_cap, out_size);
}

static bool GPUIO_CompressGDeflate(
    const Uint8 *src,
    size_t src_size,
    Uint8 *dst,
    size_t dst_capacity,
    size_t *out_compressed_size)
{
    if (src_size == 0) {
        if (dst_capacity < 8u) {
            return SDL_SetError("Destination buffer too small for GDeflate header");
        }
        dst[0] = GPUIO_GDEFLATE_ID;
        dst[1] = GPUIO_GDEFLATE_MAGIC;
        GPUIO_WriteLE16(dst + 2, 0u);
        Uint32 tile_info = GPUIO_GDEFLATE_TILE_SIZE_IDX_64K |
                           (GPUIO_GDEFLATE_FLAG_RFC1951 << 20);
        GPUIO_WriteLE32(dst + 4, tile_info);
        *out_compressed_size = 8u;
        return true;
    }

    Uint64 num_tiles_64 = ((Uint64)src_size + (Uint64)(GPUIO_GDEFLATE_TILE_SIZE - 1u)) / (Uint64)GPUIO_GDEFLATE_TILE_SIZE;
    if (num_tiles_64 == 0 || num_tiles_64 > 65535u) {
        return SDL_SetError("Input size exceeds GDeflate v1 maximum tile count");
    }
    Uint32 num_tiles = (Uint32)num_tiles_64;
    size_t header_size = 8u + ((size_t)num_tiles * 4u);
    if (dst_capacity < header_size) {
        return SDL_SetError("Destination buffer too small for GDeflate tile table");
    }

    Uint32 last_tile_size = (Uint32)(src_size % GPUIO_GDEFLATE_TILE_SIZE);
    dst[0] = GPUIO_GDEFLATE_ID;
    dst[1] = GPUIO_GDEFLATE_MAGIC;
    GPUIO_WriteLE16(dst + 2, (Uint16)num_tiles);
    Uint32 tile_info = GPUIO_GDEFLATE_TILE_SIZE_IDX_64K |
                       ((last_tile_size & 0x3FFFFu) << 2) |
                       (GPUIO_GDEFLATE_FLAG_RFC1951 << 20);
    GPUIO_WriteLE32(dst + 4, tile_info);

    Uint8 *payload_base = dst + header_size;
    size_t payload_cap = dst_capacity - header_size;
    size_t payload_pos = 0;

    for (Uint32 t = 0; t < num_tiles; ++t) {
        size_t tile_off = (size_t)t * GPUIO_GDEFLATE_TILE_SIZE;
        size_t tile_len = src_size - tile_off;
        if (tile_len > GPUIO_GDEFLATE_TILE_SIZE) {
            tile_len = GPUIO_GDEFLATE_TILE_SIZE;
        }

        size_t comp_tile_len = 0;
        if (!GPUIO_DeflateRFC1951Tile(
                src + tile_off,
                tile_len,
                payload_base + payload_pos,
                payload_cap - payload_pos,
                &comp_tile_len)) {
            return SDL_SetError("Destination buffer too small for GDeflate compression");
        }

        payload_pos += comp_tile_len;
        if (payload_pos > (size_t)SDL_MAX_UINT32) {
            return SDL_SetError("GDeflate compressed payload exceeds 32-bit offset table");
        }
        GPUIO_WriteLE32(dst + 8u + ((size_t)t * 4u), (Uint32)payload_pos);
    }

    *out_compressed_size = header_size + payload_pos;
    return true;
}

static bool GPUIO_DecompressGDeflate(
    const Uint8 *src,
    size_t src_size,
    Uint8 *dst,
    size_t dst_size)
{
    if (src_size < 8u) {
        return SDL_SetError("GDeflate stream truncated before header");
    }
    if (src[0] != GPUIO_GDEFLATE_ID || src[1] != GPUIO_GDEFLATE_MAGIC) {
        return SDL_SetError("Invalid GDeflate magic bytes");
    }

    Uint32 num_tiles = (Uint32)GPUIO_ReadLE16(src + 2);
    Uint32 tile_info = GPUIO_ReadLE32(src + 4);
    Uint32 tile_size_idx = tile_info & 0x3u;
    Uint32 last_tile_size = (tile_info >> 2) & 0x3FFFFu;
    Uint32 flags = (tile_info >> 20) & 0xFFFu;

    if (tile_size_idx != GPUIO_GDEFLATE_TILE_SIZE_IDX_64K) {
        return SDL_SetError("Unsupported GDeflate tile size index");
    }
    if (flags != GPUIO_GDEFLATE_FLAG_RFC1951) {
        return SDL_SetError("Unsupported GDeflate stream flags");
    }

    if (num_tiles == 0) {
        if (dst_size != 0 || last_tile_size != 0 || src_size != 8u) {
            return SDL_SetError("Invalid empty GDeflate stream");
        }
        return true;
    }

    if (last_tile_size >= GPUIO_GDEFLATE_TILE_SIZE) {
        return SDL_SetError("Invalid GDeflate last tile size");
    }

    Uint64 expected_uncomp = ((Uint64)(num_tiles - 1u) * (Uint64)GPUIO_GDEFLATE_TILE_SIZE) +
                             (Uint64)(last_tile_size ? last_tile_size : GPUIO_GDEFLATE_TILE_SIZE);
    if (expected_uncomp != (Uint64)dst_size) {
        return SDL_SetError("GDeflate header uncompressed size mismatch");
    }

    size_t table_bytes = (size_t)num_tiles * 4u;
    if (src_size - 8u < table_bytes) {
        return SDL_SetError("Truncated GDeflate tile offset table");
    }

    const Uint8 *payload_base = src + 8u + table_bytes;
    size_t payload_size = src_size - (8u + table_bytes);
    size_t prev_end = 0;

    for (Uint32 t = 0; t < num_tiles; ++t) {
        size_t tile_end = (size_t)GPUIO_ReadLE32(src + 8u + ((size_t)t * 4u));
        if (tile_end < prev_end || tile_end > payload_size) {
            return SDL_SetError("Invalid or non-monotonic GDeflate tile offset");
        }

        size_t tile_comp_len = tile_end - prev_end;
        size_t tile_out_off = (size_t)t * GPUIO_GDEFLATE_TILE_SIZE;
        size_t tile_out_len = (t + 1u == num_tiles && last_tile_size != 0)
                                  ? (size_t)last_tile_size
                                  : (size_t)GPUIO_GDEFLATE_TILE_SIZE;

        if (!GPUIO_InflateRFC1951(
                payload_base + prev_end,
                tile_comp_len,
                dst + tile_out_off,
                tile_out_len)) {
            return false;
        }
        prev_end = tile_end;
    }

    if (prev_end != payload_size) {
        return SDL_SetError("GDeflate stream has unconsumed trailing bytes");
    }

    return true;
}

bool SDL_CompressGPUIOData(
    SDL_GPUCompressionCodec codec,
    const void *src,
    size_t src_size,
    void *dst,
    size_t dst_capacity,
    size_t *out_compressed_size)
{
    CHECK_PARAM(out_compressed_size == NULL) {
        return SDL_InvalidParamError("out_compressed_size");
    }
    *out_compressed_size = 0;

    CHECK_PARAM(src == NULL && src_size > 0) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(dst == NULL && dst_capacity > 0) {
        return SDL_InvalidParamError("dst");
    }

    switch (codec) {
    case SDL_GPU_COMPRESSION_NONE:
        if (dst_capacity < src_size) {
            return SDL_SetError("Destination buffer too small");
        }
        if (src_size > 0) {
            SDL_memcpy(dst, src, src_size);
        }
        *out_compressed_size = src_size;
        return true;

    case SDL_GPU_COMPRESSION_LZ4:
        return GPUIO_CompressLZ4((const Uint8 *)src, src_size, (Uint8 *)dst, dst_capacity, out_compressed_size);

    case SDL_GPU_COMPRESSION_GDEFLATE:
        return GPUIO_CompressGDeflate((const Uint8 *)src, src_size, (Uint8 *)dst, dst_capacity, out_compressed_size);

    case SDL_GPU_COMPRESSION_ZSTD:
    case SDL_GPU_COMPRESSION_CUSTOM:
        return SDL_SetError("Codec %d requires application-supplied compression/decompression", (int)codec);

    default:
        return SDL_InvalidParamError("codec");
    }
}

bool SDL_DecompressGPUIOData(
    SDL_GPUCompressionCodec codec,
    const void *src,
    size_t src_size,
    void *dst,
    size_t dst_size,
    size_t *out_decompressed_size)
{
    if (out_decompressed_size) {
        *out_decompressed_size = 0;
    }

    CHECK_PARAM(src == NULL && src_size > 0) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(dst == NULL && dst_size > 0) {
        return SDL_InvalidParamError("dst");
    }

    bool ok = false;
    switch (codec) {
    case SDL_GPU_COMPRESSION_NONE:
        if (src_size != dst_size) {
            return SDL_SetError("Uncompressed payload size mismatch");
        }
        if (dst_size > 0) {
            SDL_memcpy(dst, src, dst_size);
        }
        ok = true;
        break;

    case SDL_GPU_COMPRESSION_LZ4:
        ok = GPUIO_DecompressLZ4((const Uint8 *)src, src_size, (Uint8 *)dst, dst_size);
        break;

    case SDL_GPU_COMPRESSION_GDEFLATE:
        ok = GPUIO_DecompressGDeflate((const Uint8 *)src, src_size, (Uint8 *)dst, dst_size);
        break;

    case SDL_GPU_COMPRESSION_ZSTD:
    case SDL_GPU_COMPRESSION_CUSTOM:
        return SDL_SetError("Codec %d requires a queue decompress_callback", (int)codec);

    default:
        return SDL_InvalidParamError("codec");
    }

    if (ok && out_decompressed_size) {
        *out_decompressed_size = dst_size;
    }
    return ok;
}

/* ============================================================================
 * GPU I/O Streaming Queue Data Structures
 * ============================================================================ */

typedef enum GPUIO_ReqState
{
    GPUIO_REQ_QUEUED = 0,
    GPUIO_REQ_READING_DIRECT,
    GPUIO_REQ_READING_COMPRESSED,
    GPUIO_REQ_READY_TO_UPLOAD,
    GPUIO_REQ_GPU_SUBMITTED
} GPUIO_ReqState;

typedef struct GPUIO_GpuBatch
{
    SDL_GPUFence *fence;
    Uint32 pending_reqs;
} GPUIO_GpuBatch;

typedef struct GPUIO_Request
{
    struct GPUIO_Request *next;

    /* Immutable request parameters */
    bool is_texture;
    char *file_path;
    SDL_Storage *storage;
    const Uint8 *memory_src;
    Uint64 src_offset;
    Uint64 src_size;
    SDL_GPUCompressionCodec codec;

    SDL_GPUBuffer *dst_buffer;
    Uint32 dst_offset;

    SDL_GPUTextureRegion dst_region;
    Uint32 pixels_per_row;
    Uint32 rows_per_layer;

    Uint32 uncompressed_size;
    bool cycle;
    void *userdata;

    /* Cancellation snapshot when submitted */
    Uint64 cancel_gen;

    /* Mutable execution state (owned exclusively by pump/worker thread) */
    GPUIO_ReqState state;
    SDL_AsyncIO *asyncio;
    Uint32 chunk_done;
    Uint32 chunk_len;
    Uint64 read_progress;
    Uint64 read_target;

    int slot_index;
    SDL_GPUTransferBuffer *temp_tb;
    void *mapped_ptr;

    Uint8 *comp_buf;
    size_t comp_buf_size;
    size_t storage_slice_offset;

    GPUIO_GpuBatch *batch;
    Uint64 bytes_read_total;
    Uint64 bytes_uploaded_total;
    bool used_zero_copy;
    SDL_GPUIOBackendType backend_used;
} GPUIO_Request;

typedef struct GPUIO_OutcomeNode
{
    struct GPUIO_OutcomeNode *next;
    SDL_GPUIOOutcome outcome;
} GPUIO_OutcomeNode;

typedef struct GPUIO_StagingSlot
{
    SDL_GPUTransferBuffer *transfer_buffer;
    bool in_use;
} GPUIO_StagingSlot;

struct SDL_GPUIOQueue
{
    SDL_GPUDevice *device;
    SDL_GPUIOBackendType active_backend;
    void *native_io;

    SDL_AsyncIOQueue *asyncio_queue;
    bool owns_asyncio_queue;

    Uint32 staging_slot_count;
    Uint32 staging_slot_size;
    Uint32 max_inflight_requests;
    GPUIO_StagingSlot *slots;

    SDL_GPUIODecompressCallback decompress_callback;
    void *decompress_userdata;

    bool manual_pump;
    bool shutting_down;
    Uint64 cancel_generation;

    SDL_Mutex *lock;
    SDL_Mutex *pump_lock;
    SDL_Condition *work_cond;
    SDL_Condition *done_cond;
#ifndef SDL_THREADS_DISABLED
    SDL_Thread *worker_thread;
#endif

    /* Protected by queue->lock */
    GPUIO_Request *pending_head;
    GPUIO_Request *pending_tail;
    Uint32 pending_count;

    GPUIO_Request *submitted_head;
    GPUIO_Request *submitted_tail;
    Uint32 inflight_count;

    GPUIO_OutcomeNode *completed_head;
    GPUIO_OutcomeNode *completed_tail;
    Uint32 completed_count;

    /* Pump-thread-owned active list & close tracking */
    GPUIO_Request *active_head;
    Uint32 active_asyncio_reads;
    Uint32 pending_asyncio_closes;

    /* Telemetry protected by queue->lock */
    SDL_GPUIOQueueStats stats;
};

/* ============================================================================
 * Validation Helpers
 * ============================================================================ */

static bool GPUIO_ValidateCommonSource(
    SDL_GPUIOQueue *queue,
    const char *file_path,
    SDL_Storage *storage,
    const void *memory_src,
    SDL_GPUCompressionCodec codec)
{
    if (!SDL_GPUIOQueueSupportsCodec(queue, codec)) {
        return SDL_SetError("Compression codec %d is not supported by this GPU I/O queue", (int)codec);
    }

    if ((file_path != NULL && memory_src != NULL) ||
        (file_path == NULL && memory_src == NULL)) {
        return SDL_SetError("Exactly one of file_path or memory_src must be non-NULL");
    }

    if (storage != NULL && file_path == NULL) {
        return SDL_SetError("storage requires a non-NULL file_path");
    }

    if (file_path != NULL && file_path[0] == '\0') {
        return SDL_SetError("file_path cannot be empty");
    }

    return true;
}

static bool GPUIO_ValidateSrcRange(
    SDL_GPUCompressionCodec codec,
    Uint64 src_offset,
    Uint64 requested_src_size,
    Uint32 uncompressed_size,
    Uint64 *out_effective_src_size)
{
    Uint64 eff_size = requested_src_size;
    if (codec == SDL_GPU_COMPRESSION_NONE) {
        if (eff_size == 0) {
            eff_size = (Uint64)uncompressed_size;
        } else if (eff_size != (Uint64)uncompressed_size) {
            return SDL_SetError("Uncompressed src_size must match uncompressed_size (or be 0)");
        }
    } else {
        if (eff_size == 0) {
            return SDL_SetError("Compressed GPU I/O requests must specify a non-zero src_size");
        }
        if (eff_size > (Uint64)GPUIO_MAX_SINGLE_ALLOC_BYTES) {
            return SDL_SetError("Compressed src_size exceeds maximum supported single payload limit");
        }
    }

    if (src_offset > SDL_MAX_UINT64 - eff_size) {
        return SDL_SetError("Source offset + size integer overflow");
    }

    *out_effective_src_size = eff_size;
    return true;
}

static bool GPUIO_ValidateTextureRegionAndSize(
    const SDL_GPUTextureLoadInfo *info,
    Uint32 *out_uncompressed_size)
{
    const SDL_GPUTextureRegion *r = &info->dst_region;
    if (r->texture == NULL) {
        return SDL_InvalidParamError("dst_region.texture");
    }
    if (r->w == 0 || r->h == 0 || r->d == 0) {
        return SDL_SetError("Texture region dimensions (w, h, d) must be greater than 0");
    }

    const SDL_GPUTextureCreateInfo *ti = &((const TextureCommonHeader *)r->texture)->info;
    if (ti->sample_count != SDL_GPU_SAMPLECOUNT_1) {
        return SDL_SetError("GPU I/O texture uploads do not support multisample textures");
    }
    if (r->mip_level >= ti->num_levels || r->mip_level >= 32u) {
        return SDL_SetError("Texture mip_level (%" SDL_PRIu32 ") out of bounds (num_levels=%" SDL_PRIu32 ")",
                            r->mip_level, ti->num_levels);
    }

    Uint32 mip_w = SDL_max(1u, ti->width >> r->mip_level);
    Uint32 mip_h = SDL_max(1u, ti->height >> r->mip_level);

    if (r->x >= mip_w || r->w > mip_w - r->x) {
        return SDL_SetError("Texture region X/W exceeds mip width");
    }
    if (r->y >= mip_h || r->h > mip_h - r->y) {
        return SDL_SetError("Texture region Y/H exceeds mip height");
    }

    if (ti->type == SDL_GPU_TEXTURETYPE_3D) {
        Uint32 mip_d = SDL_max(1u, ti->layer_count_or_depth >> r->mip_level);
        if (r->layer != 0 || r->z >= mip_d || r->d > mip_d - r->z) {
            return SDL_SetError("Texture region Z/D exceeds 3D mip depth");
        }
    } else {
        if (r->z != 0) {
            return SDL_SetError("Texture region Z must be 0 for non-3D textures");
        }
        if (r->layer >= ti->layer_count_or_depth || r->d > ti->layer_count_or_depth - r->layer) {
            return SDL_SetError("Texture region layer/D exceeds texture layer count");
        }
    }

    Sint32 bw_s = Texture_GetBlockWidth(ti->format);
    Sint32 bh_s = Texture_GetBlockHeight(ti->format);
    Uint32 bs = SDL_GPUTextureFormatTexelBlockSize(ti->format);
    if (bw_s <= 0 || bh_s <= 0 || bs == 0) {
        return SDL_SetError("Unsupported texture format for GPU I/O");
    }
    Uint32 bw = (Uint32)bw_s;
    Uint32 bh = (Uint32)bh_s;

    if ((bw > 1u && (r->x % bw) != 0) || (bh > 1u && (r->y % bh) != 0)) {
        return SDL_SetError("Block-compressed texture region X/Y must be block-aligned");
    }

    Uint32 eff_ppr = (info->pixels_per_row != 0) ? info->pixels_per_row : r->w;
    Uint32 eff_rpl = (info->rows_per_layer != 0) ? info->rows_per_layer : r->h;
    if (eff_ppr < r->w || eff_rpl < r->h) {
        return SDL_SetError("Texture pixels_per_row/rows_per_layer smaller than region extents");
    }

    Uint64 blocks_x = ((Uint64)eff_ppr + (Uint64)(bw - 1u)) / (Uint64)bw;
    Uint64 blocks_y = ((Uint64)eff_rpl + (Uint64)(bh - 1u)) / (Uint64)bh;

    if (blocks_x > SDL_MAX_UINT64 / (Uint64)bs) {
        return SDL_SetError("Texture row stride integer overflow");
    }
    Uint64 bytes_per_row = blocks_x * (Uint64)bs;

    if (blocks_y > 0 && bytes_per_row > SDL_MAX_UINT64 / blocks_y) {
        return SDL_SetError("Texture slice byte size integer overflow");
    }
    Uint64 bytes_per_slice = bytes_per_row * blocks_y;

    if (r->d > 0 && bytes_per_slice > SDL_MAX_UINT64 / (Uint64)r->d) {
        return SDL_SetError("Texture total byte size integer overflow");
    }
    Uint64 total_bytes = bytes_per_slice * (Uint64)r->d;

    if (total_bytes == 0 || total_bytes > (Uint64)GPUIO_MAX_SINGLE_ALLOC_BYTES) {
        return SDL_SetError("Texture upload byte size exceeds maximum supported single upload limit");
    }

    if (info->uncompressed_size != 0 && (Uint64)info->uncompressed_size != total_bytes) {
        return SDL_SetError("Texture uncompressed_size (%" SDL_PRIu32 ") does not match region byte size (%" SDL_PRIu64 ")",
                            info->uncompressed_size, total_bytes);
    }

    *out_uncompressed_size = (Uint32)total_bytes;
    return true;
}

/* ============================================================================
 * Internal Request Lifecycle & Outcome Queue Helpers
 * ============================================================================ */

static void GPUIO_CloseReqAsyncIO(SDL_GPUIOQueue *queue, GPUIO_Request *req)
{
    if (req->asyncio) {
        if (SDL_CloseAsyncIO(req->asyncio, false, queue->asyncio_queue, &g_gpuio_close_sentinel)) {
            queue->pending_asyncio_closes++;
        }
        req->asyncio = NULL;
    }
}

static void GPUIO_ReleaseReqStaging(SDL_GPUIOQueue *queue, GPUIO_Request *req)
{
    if (req->mapped_ptr) {
        SDL_GPUTransferBuffer *tb = req->temp_tb
                                        ? req->temp_tb
                                        : ((req->slot_index >= 0) ? queue->slots[req->slot_index].transfer_buffer : NULL);
        if (tb) {
            SDL_UnmapGPUTransferBuffer(queue->device, tb);
        }
        req->mapped_ptr = NULL;
    }
    if (req->temp_tb) {
        SDL_ReleaseGPUTransferBuffer(queue->device, req->temp_tb);
        req->temp_tb = NULL;
    }
    if (req->slot_index >= 0) {
        queue->slots[req->slot_index].in_use = false;
        req->slot_index = -1;
    }
}

static void GPUIO_FreeCompBuf(GPUIO_Request *req)
{
    if (req->comp_buf) {
        SDL_free(req->comp_buf);
        req->comp_buf = NULL;
    }
    if (req->comp_buf_size > 0) {
        SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, (Uint64)req->comp_buf_size);
        req->comp_buf_size = 0;
    }
}

static void GPUIO_FreeRequest(SDL_GPUIOQueue *queue, GPUIO_Request *req)
{
    if (!req) {
        return;
    }
    GPUIO_ReleaseReqStaging(queue, req);
    GPUIO_CloseReqAsyncIO(queue, req);
    GPUIO_FreeCompBuf(req);
    SDL_free(req->file_path);
    SDL_free(req);
}

static void GPUIO_PushOutcomeLocked(
    SDL_GPUIOQueue *queue,
    const GPUIO_Request *req,
    SDL_GPUIOResult result,
    const char *err_msg,
    bool dec_inflight)
{
    GPUIO_OutcomeNode *node = (GPUIO_OutcomeNode *)SDL_calloc(1, sizeof(GPUIO_OutcomeNode));
    if (node) {
        node->outcome.result = result;
        node->outcome.backend_used = req->backend_used;
        node->outcome.codec = req->codec;
        node->outcome.buffer = req->is_texture ? NULL : req->dst_buffer;
        node->outcome.texture = req->is_texture ? req->dst_region.texture : NULL;
        node->outcome.bytes_read = req->bytes_read_total;
        node->outcome.bytes_uploaded = req->bytes_uploaded_total;
        node->outcome.userdata = req->userdata;
        if (err_msg && err_msg[0] != '\0') {
            SDL_strlcpy(node->outcome.error, err_msg, sizeof(node->outcome.error));
        }

        if (queue->completed_tail) {
            queue->completed_tail->next = node;
        } else {
            queue->completed_head = node;
        }
        queue->completed_tail = node;
        queue->completed_count++;
    }

    if (dec_inflight && queue->inflight_count > 0) {
        queue->inflight_count--;
    }

    if (result == SDL_GPU_IO_COMPLETE) {
        queue->stats.total_requests_completed++;
        queue->stats.total_bytes_read += req->bytes_read_total;
        queue->stats.total_bytes_uploaded += req->bytes_uploaded_total;
        if (req->used_zero_copy) {
            queue->stats.zero_copy_direct_reads++;
        }
    } else if (result == SDL_GPU_IO_FAILURE) {
        queue->stats.total_requests_failed++;
    } else if (result == SDL_GPU_IO_CANCELED) {
        queue->stats.total_requests_canceled++;
    }

    SDL_BroadcastCondition(queue->done_cond);
}

static void GPUIO_FinishActiveRequest(
    SDL_GPUIOQueue *queue,
    GPUIO_Request *req,
    SDL_GPUIOResult result,
    const char *err_msg)
{
    GPUIO_ReleaseReqStaging(queue, req);
    GPUIO_CloseReqAsyncIO(queue, req);
    GPUIO_FreeCompBuf(req);

    SDL_LockMutex(queue->lock);
    GPUIO_PushOutcomeLocked(queue, req, result, err_msg, true);
    SDL_UnlockMutex(queue->lock);

    SDL_free(req->file_path);
    SDL_free(req);
}

static int GPUIO_AcquireStagingSlot(SDL_GPUIOQueue *queue)
{
    for (Uint32 i = 0; i < queue->staging_slot_count; ++i) {
        if (!queue->slots[i].in_use) {
            queue->slots[i].in_use = true;
            return (int)i;
        }
    }
    return -1;
}

static SDL_GPUTransferBuffer *GPUIO_AcquireReqTransferBuffer(
    SDL_GPUIOQueue *queue,
    GPUIO_Request *req,
    Uint32 required_bytes,
    bool *out_busy)
{
    *out_busy = false;
    if (required_bytes <= queue->staging_slot_size) {
        int slot_idx = GPUIO_AcquireStagingSlot(queue);
        if (slot_idx < 0) {
            *out_busy = true;
            return NULL;
        }
        req->slot_index = slot_idx;
        return queue->slots[slot_idx].transfer_buffer;
    }

    SDL_GPUTransferBufferCreateInfo tb_info;
    SDL_zero(tb_info);
    tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tb_info.size = required_bytes;
    req->temp_tb = SDL_CreateGPUTransferBuffer(queue->device, &tb_info);
    return req->temp_tb;
}

static bool GPUIO_DecompressIntoStaging(
    SDL_GPUIOQueue *queue,
    const GPUIO_Request *req,
    const void *comp_data,
    size_t comp_size,
    void *staging_dst,
    size_t expected_uncomp,
    char *errbuf,
    size_t errbuf_size)
{
    if (req->codec == SDL_GPU_COMPRESSION_ZSTD || req->codec == SDL_GPU_COMPRESSION_CUSTOM) {
        if (!queue->decompress_callback) {
            SDL_strlcpy(errbuf, "No decompress_callback configured for custom/ZSTD codec", errbuf_size);
            return false;
        }
        size_t actual_size = 0;
        if (!queue->decompress_callback(
                queue->decompress_userdata,
                req->codec,
                comp_data,
                comp_size,
                staging_dst,
                expected_uncomp,
                &actual_size)) {
            const char *sdl_err = SDL_GetError();
            SDL_strlcpy(errbuf, (sdl_err && sdl_err[0]) ? sdl_err : "Custom decompression callback failed", errbuf_size);
            return false;
        }
        if (actual_size != expected_uncomp) {
            SDL_snprintf(errbuf, errbuf_size, "Custom decompressor produced %" SDL_PRIu64 " bytes, expected %" SDL_PRIu64,
                         (Uint64)actual_size, (Uint64)expected_uncomp);
            return false;
        }
        return true;
    }

    if (!SDL_DecompressGPUIOData(req->codec, comp_data, comp_size, staging_dst, expected_uncomp, NULL)) {
        const char *sdl_err = SDL_GetError();
        SDL_strlcpy(errbuf, (sdl_err && sdl_err[0]) ? sdl_err : "Decompression failed", errbuf_size);
        return false;
    }
    return true;
}

/* ============================================================================
 * Core Streaming Pump (Zero-Copy AsyncIO + Native Fast Path + Batched CopyPass)
 * ============================================================================ */

static void GPUIO_IngestSubmittedLocked(SDL_GPUIOQueue *queue)
{
    if (!queue->submitted_head) {
        return;
    }

    /* Append submitted list onto the tail of pump-owned active_head */
    GPUIO_Request *batch = queue->submitted_head;
    queue->submitted_head = NULL;
    queue->submitted_tail = NULL;

    if (!queue->active_head) {
        queue->active_head = batch;
    } else {
        GPUIO_Request *tail = queue->active_head;
        while (tail->next) {
            tail = tail->next;
        }
        tail->next = batch;
    }
}

static bool GPUIO_TryNativeFastPath(
    SDL_GPUIOQueue *queue,
    GPUIO_Request *req,
    char *errbuf,
    size_t errbuf_size,
    SDL_GPUNativeIOResult *out_res)
{
    *out_res = SDL_GPU_NATIVE_IO_FALLBACK;
    if (!queue->native_io || !req->file_path || req->storage != NULL) {
        return false;
    }

    SDL_GPUDevice *dev = queue->device;
    if (!dev->NativeGPUIOSupportsCodec ||
        !dev->NativeGPUIOSupportsCodec(dev->driverData, queue->native_io, req->codec)) {
        return false;
    }

    if (!req->is_texture) {
        if (!dev->NativeGPUIOLoadBuffer) {
            return false;
        }
        SDL_GPUBufferLoadInfo info;
        SDL_zero(info);
        info.file_path = req->file_path;
        info.src_offset = req->src_offset;
        info.src_size = req->src_size;
        info.codec = req->codec;
        info.dst_buffer = req->dst_buffer;
        info.dst_offset = req->dst_offset;
        info.uncompressed_size = req->uncompressed_size;
        info.cycle = req->cycle;
        info.userdata = req->userdata;

        *out_res = dev->NativeGPUIOLoadBuffer(
            dev->driverData,
            queue->native_io,
            &info,
            req->src_size,
            errbuf,
            errbuf_size);
        return (*out_res != SDL_GPU_NATIVE_IO_FALLBACK);
    }

    if (!dev->NativeGPUIOLoadTexture) {
        return false;
    }

    SDL_GPUTextureLoadInfo tinfo;
    SDL_zero(tinfo);
    tinfo.file_path = req->file_path;
    tinfo.src_offset = req->src_offset;
    tinfo.src_size = req->src_size;
    tinfo.codec = req->codec;
    tinfo.dst_region = req->dst_region;
    tinfo.pixels_per_row = req->pixels_per_row;
    tinfo.rows_per_layer = req->rows_per_layer;
    tinfo.uncompressed_size = req->uncompressed_size;
    tinfo.cycle = req->cycle;
    tinfo.userdata = req->userdata;

    *out_res = dev->NativeGPUIOLoadTexture(
        dev->driverData,
        queue->native_io,
        &tinfo,
        req->src_size,
        req->uncompressed_size,
        errbuf,
        errbuf_size);
    return (*out_res != SDL_GPU_NATIVE_IO_FALLBACK);
}

static bool GPUIO_ProcessAsyncIOCompletions(SDL_GPUIOQueue *queue, Uint64 cur_cancel_gen)
{
    bool made_progress = false;
    SDL_AsyncIOOutcome aio;

    while (SDL_GetAsyncIOResult(queue->asyncio_queue, &aio)) {
        made_progress = true;

        if (aio.type == SDL_ASYNCIO_TASK_CLOSE && aio.userdata == &g_gpuio_close_sentinel) {
            if (queue->pending_asyncio_closes > 0) {
                queue->pending_asyncio_closes--;
            }
            continue;
        }

        if (aio.type != SDL_ASYNCIO_TASK_READ || aio.userdata == NULL) {
            continue;
        }

        /* Verify request is in our active list */
        GPUIO_Request **pp = &queue->active_head;
        GPUIO_Request *req = NULL;
        while (*pp) {
            if (*pp == (GPUIO_Request *)aio.userdata) {
                req = *pp;
                break;
            }
            pp = &(*pp)->next;
        }
        if (!req) {
            continue;
        }

        if (queue->active_asyncio_reads > 0) {
            queue->active_asyncio_reads--;
        }

        if (req->cancel_gen != cur_cancel_gen) {
            *pp = req->next;
            GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_CANCELED, NULL);
            continue;
        }

        if (aio.result != SDL_ASYNCIO_COMPLETE) {
            *pp = req->next;
            GPUIO_FinishActiveRequest(
                queue,
                req,
                (aio.result == SDL_ASYNCIO_CANCELED) ? SDL_GPU_IO_CANCELED : SDL_GPU_IO_FAILURE,
                (aio.result == SDL_ASYNCIO_CANCELED) ? NULL : "Asynchronous file read failed");
            continue;
        }

        if (aio.bytes_transferred == 0) {
            *pp = req->next;
            GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE, "Unexpected EOF while reading file");
            continue;
        }

        req->read_progress += aio.bytes_transferred;
        req->bytes_read_total += aio.bytes_transferred;

        if (req->read_progress < req->read_target) {
            /* Short read before EOF: issue continuation for remaining bytes */
            Uint64 rem = req->read_target - req->read_progress;
            Uint64 next_off = req->src_offset + ((req->state == GPUIO_REQ_READING_DIRECT) ? (Uint64)req->chunk_done : 0u) + req->read_progress;
            Uint8 *dst_ptr = (req->state == GPUIO_REQ_READING_DIRECT)
                                 ? ((Uint8 *)req->mapped_ptr + req->read_progress)
                                 : (req->comp_buf + req->read_progress);
            if (!SDL_ReadAsyncIO(req->asyncio, dst_ptr, next_off, rem, queue->asyncio_queue, req)) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to continue async file read");
                continue;
            }
            queue->active_asyncio_reads++;
            continue;
        }

        if (req->state == GPUIO_REQ_READING_DIRECT) {
            /* Zero-copy read directly into mapped transfer buffer completed! Unmap before CopyPass. */
            SDL_GPUTransferBuffer *tb = req->temp_tb
                                            ? req->temp_tb
                                            : queue->slots[req->slot_index].transfer_buffer;
            SDL_UnmapGPUTransferBuffer(queue->device, tb);
            req->mapped_ptr = NULL;
            req->state = GPUIO_REQ_READY_TO_UPLOAD;
        } else if (req->state == GPUIO_REQ_READING_COMPRESSED) {
            /* Compressed read finished; now acquire staging, decompress directly into mapped VRAM staging, unmap */
            GPUIO_CloseReqAsyncIO(queue, req);
            bool busy = false;
            SDL_GPUTransferBuffer *tb = GPUIO_AcquireReqTransferBuffer(queue, req, req->uncompressed_size, &busy);
            if (busy) {
                /* Wait until a staging slot frees up; stay in a holding sub-state by checking comp_buf */
                req->state = GPUIO_REQ_QUEUED;
                continue;
            }
            if (!tb) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to allocate transfer buffer");
                continue;
            }
            void *mapped = SDL_MapGPUTransferBuffer(queue->device, tb, false);
            if (!mapped) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to map GPU transfer buffer");
                continue;
            }
            req->mapped_ptr = mapped;

            char errbuf[128];
            errbuf[0] = '\0';
            bool ok = GPUIO_DecompressIntoStaging(
                queue,
                req,
                req->comp_buf,
                req->comp_buf_size,
                mapped,
                req->uncompressed_size,
                errbuf,
                sizeof(errbuf));

            SDL_UnmapGPUTransferBuffer(queue->device, tb);
            req->mapped_ptr = NULL;
            GPUIO_FreeCompBuf(req);

            if (!ok) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE, errbuf);
                continue;
            }
            req->chunk_len = req->uncompressed_size;
            req->state = GPUIO_REQ_READY_TO_UPLOAD;
        }
    }

    return made_progress;
}

static bool GPUIO_PollSubmittedGPUBatches(SDL_GPUIOQueue *queue, Uint64 cur_cancel_gen)
{
    bool made_progress = false;
    GPUIO_Request **pp = &queue->active_head;

    while (*pp) {
        GPUIO_Request *req = *pp;
        if (req->state != GPUIO_REQ_GPU_SUBMITTED || !req->batch) {
            pp = &req->next;
            continue;
        }

        GPUIO_GpuBatch *batch = req->batch;
        if (!SDL_QueryGPUFence(queue->device, batch->fence)) {
            pp = &req->next;
            continue;
        }

        /* Batch fence is signaled! Retire all requests belonging to this batch in one sweep. */
        made_progress = true;
        GPUIO_Request **scan = &queue->active_head;
        while (*scan) {
            GPUIO_Request *cur = *scan;
            if (cur->state == GPUIO_REQ_GPU_SUBMITTED && cur->batch == batch) {
                cur->batch = NULL;
                if (batch->pending_reqs > 0) {
                    batch->pending_reqs--;
                }

                GPUIO_ReleaseReqStaging(queue, cur);
                cur->chunk_done += cur->chunk_len;
                cur->bytes_uploaded_total += (Uint64)cur->chunk_len;
                cur->chunk_len = 0;

                if (cur->cancel_gen != cur_cancel_gen) {
                    *scan = cur->next;
                    GPUIO_FinishActiveRequest(queue, cur, SDL_GPU_IO_CANCELED, NULL);
                    continue;
                }

                if (!cur->is_texture &&
                    cur->codec == SDL_GPU_COMPRESSION_NONE &&
                    cur->chunk_done < cur->uncompressed_size) {
                    /* Stream next chunk across staging ring */
                    cur->state = GPUIO_REQ_QUEUED;
                    scan = &cur->next;
                    continue;
                }

                *scan = cur->next;
                GPUIO_FinishActiveRequest(queue, cur, SDL_GPU_IO_COMPLETE, NULL);
                continue;
            }
            scan = &cur->next;
        }

        SDL_ReleaseGPUFence(queue->device, batch->fence);
        SDL_free(batch);

        /* Restart scan since list pointers mutated */
        pp = &queue->active_head;
    }

    return made_progress;
}

static bool GPUIO_DispatchQueuedRequests(SDL_GPUIOQueue *queue, Uint64 cur_cancel_gen)
{
    bool made_progress = false;
    GPUIO_Request **pp = &queue->active_head;

    while (*pp) {
        GPUIO_Request *req = *pp;
        if (req->state != GPUIO_REQ_QUEUED) {
            pp = &req->next;
            continue;
        }

        if (req->cancel_gen != cur_cancel_gen) {
            *pp = req->next;
            GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_CANCELED, NULL);
            made_progress = true;
            continue;
        }

        /* Case A: Already read compressed bytes into comp_buf, waiting only for a free staging slot */
        if (req->comp_buf != NULL && req->codec != SDL_GPU_COMPRESSION_NONE) {
            bool busy = false;
            SDL_GPUTransferBuffer *tb = GPUIO_AcquireReqTransferBuffer(queue, req, req->uncompressed_size, &busy);
            if (busy) {
                pp = &req->next;
                continue;
            }
            if (!tb) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to allocate transfer buffer");
                made_progress = true;
                continue;
            }
            void *mapped = SDL_MapGPUTransferBuffer(queue->device, tb, false);
            if (!mapped) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to map GPU transfer buffer");
                made_progress = true;
                continue;
            }
            req->mapped_ptr = mapped;

            char errbuf[128];
            errbuf[0] = '\0';
            bool ok = GPUIO_DecompressIntoStaging(
                queue,
                req,
                req->comp_buf + req->storage_slice_offset,
                (size_t)req->src_size,
                mapped,
                req->uncompressed_size,
                errbuf,
                sizeof(errbuf));

            SDL_UnmapGPUTransferBuffer(queue->device, tb);
            req->mapped_ptr = NULL;
            GPUIO_FreeCompBuf(req);

            if (!ok) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE, errbuf);
                made_progress = true;
                continue;
            }
            req->chunk_len = req->uncompressed_size;
            req->state = GPUIO_REQ_READY_TO_UPLOAD;
            made_progress = true;
            pp = &req->next;
            continue;
        }

        /* Case B: Native DirectStorage / Metal IO fast path for OS files */
        if (req->chunk_done == 0 && req->file_path != NULL && req->storage == NULL) {
            char errbuf[128];
            errbuf[0] = '\0';
            SDL_GPUNativeIOResult native_res = SDL_GPU_NATIVE_IO_FALLBACK;
            if (GPUIO_TryNativeFastPath(queue, req, errbuf, sizeof(errbuf), &native_res)) {
                made_progress = true;
                *pp = req->next;
                if (native_res == SDL_GPU_NATIVE_IO_OK) {
                    req->backend_used = queue->active_backend;
                    req->used_zero_copy = true;
                    req->bytes_read_total = req->src_size;
                    req->bytes_uploaded_total = req->uncompressed_size;
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_COMPLETE, NULL);
                } else {
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                              errbuf[0] ? errbuf : "Native GPU I/O transfer failed");
                }
                continue;
            }
        }

        /* Case C: In-memory source (compressed or uncompressed, supports chunked uncompressed buffers) */
        if (req->memory_src != NULL) {
            Uint32 chunk_bytes = req->uncompressed_size - req->chunk_done;
            if (!req->is_texture && req->codec == SDL_GPU_COMPRESSION_NONE && chunk_bytes > queue->staging_slot_size) {
                chunk_bytes = queue->staging_slot_size;
            }

            bool busy = false;
            SDL_GPUTransferBuffer *tb = GPUIO_AcquireReqTransferBuffer(queue, req, chunk_bytes, &busy);
            if (busy) {
                pp = &req->next;
                continue;
            }
            if (!tb) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to allocate transfer buffer");
                made_progress = true;
                continue;
            }

            void *mapped = SDL_MapGPUTransferBuffer(queue->device, tb, false);
            if (!mapped) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to map GPU transfer buffer");
                made_progress = true;
                continue;
            }
            req->mapped_ptr = mapped;

            bool ok = true;
            char errbuf[128];
            errbuf[0] = '\0';

            if (req->codec == SDL_GPU_COMPRESSION_NONE) {
                SDL_memcpy(mapped, req->memory_src + req->src_offset + req->chunk_done, chunk_bytes);
                req->bytes_read_total += chunk_bytes;
            } else {
                ok = GPUIO_DecompressIntoStaging(
                    queue,
                    req,
                    req->memory_src + req->src_offset,
                    (size_t)req->src_size,
                    mapped,
                    req->uncompressed_size,
                    errbuf,
                    sizeof(errbuf));
                req->bytes_read_total = req->src_size;
            }

            SDL_UnmapGPUTransferBuffer(queue->device, tb);
            req->mapped_ptr = NULL;

            if (!ok) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE, errbuf);
                made_progress = true;
                continue;
            }

            req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;
            req->chunk_len = chunk_bytes;
            req->state = GPUIO_REQ_READY_TO_UPLOAD;
            made_progress = true;
            pp = &req->next;
            continue;
        }

        /* Case D: SDL_Storage container source */
        if (req->storage != NULL) {
            /* If we already read a multi-chunk uncompressed storage file into comp_buf, stream next chunk */
            if (req->comp_buf != NULL && req->codec == SDL_GPU_COMPRESSION_NONE) {
                Uint32 chunk_bytes = req->uncompressed_size - req->chunk_done;
                if (!req->is_texture && chunk_bytes > queue->staging_slot_size) {
                    chunk_bytes = queue->staging_slot_size;
                }
                bool busy = false;
                SDL_GPUTransferBuffer *tb = GPUIO_AcquireReqTransferBuffer(queue, req, chunk_bytes, &busy);
                if (busy) {
                    pp = &req->next;
                    continue;
                }
                if (!tb) {
                    const char *err = SDL_GetError();
                    *pp = req->next;
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                              (err && err[0]) ? err : "Failed to allocate transfer buffer");
                    made_progress = true;
                    continue;
                }
                void *mapped = SDL_MapGPUTransferBuffer(queue->device, tb, false);
                if (!mapped) {
                    const char *err = SDL_GetError();
                    *pp = req->next;
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                              (err && err[0]) ? err : "Failed to map transfer buffer");
                    made_progress = true;
                    continue;
                }
                SDL_memcpy(mapped, req->comp_buf + req->storage_slice_offset + req->chunk_done, chunk_bytes);
                SDL_UnmapGPUTransferBuffer(queue->device, tb);

                req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;
                req->chunk_len = chunk_bytes;
                req->state = GPUIO_REQ_READY_TO_UPLOAD;
                made_progress = true;
                pp = &req->next;
                continue;
            }

            Uint64 file_size = 0;
            if (!SDL_GetStorageFileSize(req->storage, req->file_path, &file_size)) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to query SDL_Storage file size");
                made_progress = true;
                continue;
            }
            if (req->src_offset > file_size || req->src_size > file_size - req->src_offset) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          "Requested read range exceeds SDL_Storage file size");
                made_progress = true;
                continue;
            }

            /* Direct zero-copy storage read straight into mapped staging buffer when whole file matches! */
            if (req->codec == SDL_GPU_COMPRESSION_NONE &&
                req->src_offset == 0 &&
                req->src_size == file_size &&
                req->uncompressed_size <= queue->staging_slot_size) {
                bool busy = false;
                SDL_GPUTransferBuffer *tb = GPUIO_AcquireReqTransferBuffer(queue, req, req->uncompressed_size, &busy);
                if (busy) {
                    pp = &req->next;
                    continue;
                }
                if (!tb) {
                    const char *err = SDL_GetError();
                    *pp = req->next;
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                              (err && err[0]) ? err : "Failed to allocate transfer buffer");
                    made_progress = true;
                    continue;
                }
                void *mapped = SDL_MapGPUTransferBuffer(queue->device, tb, false);
                if (!mapped) {
                    const char *err = SDL_GetError();
                    *pp = req->next;
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                              (err && err[0]) ? err : "Failed to map transfer buffer");
                    made_progress = true;
                    continue;
                }
                req->mapped_ptr = mapped;
                bool read_ok = SDL_ReadStorageFile(req->storage, req->file_path, mapped, file_size);
                SDL_UnmapGPUTransferBuffer(queue->device, tb);
                req->mapped_ptr = NULL;

                if (!read_ok) {
                    const char *err = SDL_GetError();
                    *pp = req->next;
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                              (err && err[0]) ? err : "SDL_ReadStorageFile failed");
                    made_progress = true;
                    continue;
                }

                req->bytes_read_total = file_size;
                req->used_zero_copy = true;
                req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;
                req->chunk_len = req->uncompressed_size;
                req->state = GPUIO_REQ_READY_TO_UPLOAD;
                made_progress = true;
                pp = &req->next;
                continue;
            }

            if (file_size > (Uint64)GPUIO_MAX_SINGLE_ALLOC_BYTES) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          "SDL_Storage file size exceeds maximum single read limit");
                made_progress = true;
                continue;
            }

            if (!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, file_size)) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE, "SDL_MEM_SUBSYSTEM_GPU_IO memory budget exceeded");
                made_progress = true;
                continue;
            }
            Uint8 *buf = (Uint8 *)SDL_malloc((size_t)file_size);
            if (!buf) {
                SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, file_size);
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE, "Out of memory reading SDL_Storage file");
                made_progress = true;
                continue;
            }
            if (!SDL_ReadStorageFile(req->storage, req->file_path, buf, file_size)) {
                const char *err = SDL_GetError();
                SDL_free(buf);
                SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, file_size);
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "SDL_ReadStorageFile failed");
                made_progress = true;
                continue;
            }

            req->comp_buf = buf;
            req->comp_buf_size = (size_t)file_size;
            req->storage_slice_offset = (size_t)req->src_offset;
            req->bytes_read_total = req->src_size;
            req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;
            made_progress = true;
            /* Loop immediately on same node so Case A or chunked storage upload proceeds */
            continue;
        }

        /* Case E: Direct OS filesystem file via SDL_AsyncIO (io_uring / Windows IORing / worker pool) */
        if (req->asyncio == NULL) {
            req->asyncio = SDL_AsyncIOFromFile(req->file_path, "r");
            if (!req->asyncio) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to open file for async GPU I/O");
                made_progress = true;
                continue;
            }

            Sint64 file_size = SDL_GetAsyncIOSize(req->asyncio);
            if (file_size >= 0) {
                Uint64 ufs = (Uint64)file_size;
                if (req->src_offset > ufs || req->src_size > ufs - req->src_offset) {
                    *pp = req->next;
                    GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                              "Requested read range exceeds file size");
                    made_progress = true;
                    continue;
                }
            }
        }

        if (req->codec == SDL_GPU_COMPRESSION_NONE) {
            /* Zero-copy direct read into mapped GPUTransferBuffer staging slot! */
            Uint32 chunk_bytes = req->uncompressed_size - req->chunk_done;
            if (!req->is_texture && chunk_bytes > queue->staging_slot_size) {
                chunk_bytes = queue->staging_slot_size;
            }

            bool busy = false;
            SDL_GPUTransferBuffer *tb = GPUIO_AcquireReqTransferBuffer(queue, req, chunk_bytes, &busy);
            if (busy) {
                pp = &req->next;
                continue;
            }
            if (!tb) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to allocate transfer buffer");
                made_progress = true;
                continue;
            }

            void *mapped = SDL_MapGPUTransferBuffer(queue->device, tb, false);
            if (!mapped) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to map GPU transfer buffer");
                made_progress = true;
                continue;
            }

            req->mapped_ptr = mapped;
            req->chunk_len = chunk_bytes;
            req->read_progress = 0;
            req->read_target = (Uint64)chunk_bytes;
            req->used_zero_copy = true;
            req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;

            if (!SDL_ReadAsyncIO(
                    req->asyncio,
                    mapped,
                    req->src_offset + (Uint64)req->chunk_done,
                    (Uint64)chunk_bytes,
                    queue->asyncio_queue,
                    req)) {
                const char *err = SDL_GetError();
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "SDL_ReadAsyncIO failed");
                made_progress = true;
                continue;
            }

            req->state = GPUIO_REQ_READING_DIRECT;
            queue->active_asyncio_reads++;
            made_progress = true;
            pp = &req->next;
            continue;
        }

        /* Compressed OS file: issue async read into compact compressed buffer */
        if (!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, req->src_size)) {
            *pp = req->next;
            GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                      "SDL_MEM_SUBSYSTEM_GPU_IO memory budget exceeded");
            made_progress = true;
            continue;
        }
        req->comp_buf = (Uint8 *)SDL_malloc((size_t)req->src_size);
        if (!req->comp_buf) {
            SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_GPU_IO, req->src_size);
            *pp = req->next;
            GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                      "Out of memory allocating compressed read buffer");
            made_progress = true;
            continue;
        }
        req->comp_buf_size = (size_t)req->src_size;
        req->read_progress = 0;
        req->read_target = req->src_size;
        req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;

        if (!SDL_ReadAsyncIO(
                req->asyncio,
                req->comp_buf,
                req->src_offset,
                req->src_size,
                queue->asyncio_queue,
                req)) {
            const char *err = SDL_GetError();
            *pp = req->next;
            GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                      (err && err[0]) ? err : "SDL_ReadAsyncIO failed for compressed payload");
            made_progress = true;
            continue;
        }

        req->state = GPUIO_REQ_READING_COMPRESSED;
        queue->active_asyncio_reads++;
        made_progress = true;
        pp = &req->next;
    }

    return made_progress;
}

static bool GPUIO_SubmitReadyCopyBatch(SDL_GPUIOQueue *queue, Uint64 cur_cancel_gen)
{
    Uint32 ready_count = 0;
    for (GPUIO_Request *r = queue->active_head; r; r = r->next) {
        if (r->state == GPUIO_REQ_READY_TO_UPLOAD) {
            ready_count++;
        }
    }
    if (ready_count == 0) {
        return false;
    }

    /* Fail any canceled ready requests before acquiring command buffer */
    GPUIO_Request **pp = &queue->active_head;
    ready_count = 0;
    while (*pp) {
        GPUIO_Request *req = *pp;
        if (req->state == GPUIO_REQ_READY_TO_UPLOAD) {
            if (req->cancel_gen != cur_cancel_gen) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_CANCELED, NULL);
                continue;
            }
            ready_count++;
        }
        pp = &req->next;
    }
    if (ready_count == 0) {
        return true;
    }

    GPUIO_GpuBatch *batch = (GPUIO_GpuBatch *)SDL_calloc(1, sizeof(GPUIO_GpuBatch));
    if (!batch) {
        pp = &queue->active_head;
        while (*pp) {
            GPUIO_Request *req = *pp;
            if (req->state == GPUIO_REQ_READY_TO_UPLOAD) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          "Out of memory allocating GPU I/O batch");
                continue;
            }
            pp = &req->next;
        }
        return false;
    }

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(queue->device);
    if (!cmd) {
        const char *err = SDL_GetError();
        SDL_free(batch);
        pp = &queue->active_head;
        while (*pp) {
            GPUIO_Request *req = *pp;
            if (req->state == GPUIO_REQ_READY_TO_UPLOAD) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to acquire GPU command buffer");
                continue;
            }
            pp = &req->next;
        }
        return true;
    }

    SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (!copy_pass) {
        const char *err = SDL_GetError();
        SDL_CancelGPUCommandBuffer(cmd);
        SDL_free(batch);
        pp = &queue->active_head;
        while (*pp) {
            GPUIO_Request *req = *pp;
            if (req->state == GPUIO_REQ_READY_TO_UPLOAD) {
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to begin GPU copy pass");
                continue;
            }
            pp = &req->next;
        }
        return true;
    }

    for (GPUIO_Request *req = queue->active_head; req; req = req->next) {
        if (req->state != GPUIO_REQ_READY_TO_UPLOAD) {
            continue;
        }
        SDL_GPUTransferBuffer *tb = req->temp_tb
                                        ? req->temp_tb
                                        : queue->slots[req->slot_index].transfer_buffer;

        if (!req->is_texture) {
            SDL_GPUTransferBufferLocation src_loc;
            SDL_GPUBufferRegion dst_reg;
            SDL_zero(src_loc);
            SDL_zero(dst_reg);

            src_loc.transfer_buffer = tb;
            src_loc.offset = 0;

            dst_reg.buffer = req->dst_buffer;
            dst_reg.offset = req->dst_offset + req->chunk_done;
            dst_reg.size = req->chunk_len;

            SDL_UploadToGPUBuffer(copy_pass, &src_loc, &dst_reg, req->cycle && req->chunk_done == 0);
        } else {
            SDL_GPUTextureTransferInfo src_info;
            SDL_zero(src_info);
            src_info.transfer_buffer = tb;
            src_info.offset = 0;
            src_info.pixels_per_row = req->pixels_per_row;
            src_info.rows_per_layer = req->rows_per_layer;

            SDL_UploadToGPUTexture(copy_pass, &src_info, &req->dst_region, req->cycle);
        }

        req->batch = batch;
        batch->pending_reqs++;
        req->state = GPUIO_REQ_GPU_SUBMITTED;
    }

    SDL_EndGPUCopyPass(copy_pass);
    batch->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);

    if (!batch->fence) {
        const char *err = SDL_GetError();
        pp = &queue->active_head;
        while (*pp) {
            GPUIO_Request *req = *pp;
            if (req->state == GPUIO_REQ_GPU_SUBMITTED && req->batch == batch) {
                req->batch = NULL;
                *pp = req->next;
                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                          (err && err[0]) ? err : "Failed to submit GPU copy command buffer");
                continue;
            }
            pp = &req->next;
        }
        SDL_free(batch);
        return true;
    }

    SDL_LockMutex(queue->lock);
    queue->stats.total_gpu_submits++;
    SDL_UnlockMutex(queue->lock);

    return true;
}

static bool GPUIO_PumpOnce(SDL_GPUIOQueue *queue)
{
    bool progress = false;
    Uint64 cur_cancel_gen;

    SDL_LockMutex(queue->pump_lock);

    SDL_LockMutex(queue->lock);
    GPUIO_IngestSubmittedLocked(queue);
    cur_cancel_gen = queue->cancel_generation;
    SDL_UnlockMutex(queue->lock);

    if (GPUIO_ProcessAsyncIOCompletions(queue, cur_cancel_gen)) {
        progress = true;
    }
    if (GPUIO_PollSubmittedGPUBatches(queue, cur_cancel_gen)) {
        progress = true;
    }
    if (GPUIO_DispatchQueuedRequests(queue, cur_cancel_gen)) {
        progress = true;
    }
    if (GPUIO_SubmitReadyCopyBatch(queue, cur_cancel_gen)) {
        progress = true;
    }
    /* One extra fence poll catches synchronous/instant GPU backends immediately */
    if (GPUIO_PollSubmittedGPUBatches(queue, cur_cancel_gen)) {
        progress = true;
    }

    SDL_UnlockMutex(queue->pump_lock);
    return progress;
}

#ifndef SDL_THREADS_DISABLED
static int SDLCALL GPUIO_WorkerThreadMain(void *userdata)
{
    SDL_GPUIOQueue *queue = (SDL_GPUIOQueue *)userdata;

    for (;;) {
        bool progress = GPUIO_PumpOnce(queue);

        SDL_LockMutex(queue->lock);
        bool shutting_down = queue->shutting_down;
        bool has_submitted = (queue->submitted_head != NULL);
        SDL_UnlockMutex(queue->lock);

        if (shutting_down) {
            break;
        }
        if (progress || has_submitted) {
            continue;
        }

        if (queue->active_head == NULL) {
            SDL_LockMutex(queue->lock);
            while (!queue->shutting_down && queue->submitted_head == NULL) {
                SDL_WaitCondition(queue->work_cond, queue->lock);
            }
            bool exit_now = queue->shutting_down;
            SDL_UnlockMutex(queue->lock);
            if (exit_now) {
                break;
            }
        } else if (queue->active_asyncio_reads > 0) {
            /* Sleep efficiently until an async I/O read finishes or queue is signaled */
            SDL_AsyncIOOutcome peek_dummy;
            /* Check briefly for GPU fences as well by using a short timeout when fences are also active */
            bool has_gpu_wait = false;
            for (GPUIO_Request *r = queue->active_head; r; r = r->next) {
                if (r->state == GPUIO_REQ_GPU_SUBMITTED) {
                    has_gpu_wait = true;
                    break;
                }
            }
            if (has_gpu_wait) {
                SDL_Delay(1);
            } else {
                SDL_LockMutex(queue->pump_lock);
                if (SDL_WaitAsyncIOResult(queue->asyncio_queue, &peek_dummy, 5)) {
                    /* Handle the popped outcome right away without dropping it! */
                    SDL_LockMutex(queue->lock);
                    Uint64 cur_gen = queue->cancel_generation;
                    SDL_UnlockMutex(queue->lock);

                    if (peek_dummy.type == SDL_ASYNCIO_TASK_CLOSE &&
                        peek_dummy.userdata == &g_gpuio_close_sentinel) {
                        if (queue->pending_asyncio_closes > 0) {
                            queue->pending_asyncio_closes--;
                        }
                    } else if (peek_dummy.type == SDL_ASYNCIO_TASK_READ && peek_dummy.userdata != NULL) {
                        GPUIO_Request **pp = &queue->active_head;
                        GPUIO_Request *req = NULL;
                        while (*pp) {
                            if (*pp == (GPUIO_Request *)peek_dummy.userdata) {
                                req = *pp;
                                break;
                            }
                            pp = &(*pp)->next;
                        }
                        if (req) {
                            if (queue->active_asyncio_reads > 0) {
                                queue->active_asyncio_reads--;
                            }
                            if (req->cancel_gen != cur_gen) {
                                *pp = req->next;
                                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_CANCELED, NULL);
                            } else if (peek_dummy.result != SDL_ASYNCIO_COMPLETE) {
                                *pp = req->next;
                                GPUIO_FinishActiveRequest(
                                    queue,
                                    req,
                                    (peek_dummy.result == SDL_ASYNCIO_CANCELED) ? SDL_GPU_IO_CANCELED : SDL_GPU_IO_FAILURE,
                                    (peek_dummy.result == SDL_ASYNCIO_CANCELED) ? NULL : "Asynchronous file read failed");
                            } else if (peek_dummy.bytes_transferred == 0) {
                                *pp = req->next;
                                GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE, "Unexpected EOF while reading file");
                            } else {
                                req->read_progress += peek_dummy.bytes_transferred;
                                req->bytes_read_total += peek_dummy.bytes_transferred;
                                if (req->read_progress < req->read_target) {
                                    Uint64 rem = req->read_target - req->read_progress;
                                    Uint64 next_off = req->src_offset +
                                                      ((req->state == GPUIO_REQ_READING_DIRECT) ? (Uint64)req->chunk_done : 0u) +
                                                      req->read_progress;
                                    Uint8 *dst_ptr = (req->state == GPUIO_REQ_READING_DIRECT)
                                                         ? ((Uint8 *)req->mapped_ptr + req->read_progress)
                                                         : (req->comp_buf + req->read_progress);
                                    if (!SDL_ReadAsyncIO(req->asyncio, dst_ptr, next_off, rem, queue->asyncio_queue, req)) {
                                        const char *err = SDL_GetError();
                                        *pp = req->next;
                                        GPUIO_FinishActiveRequest(queue, req, SDL_GPU_IO_FAILURE,
                                                                  (err && err[0]) ? err : "Failed to continue async file read");
                                    } else {
                                        queue->active_asyncio_reads++;
                                    }
                                } else if (req->state == GPUIO_REQ_READING_DIRECT) {
                                    SDL_GPUTransferBuffer *tb = req->temp_tb
                                                                    ? req->temp_tb
                                                                    : queue->slots[req->slot_index].transfer_buffer;
                                    SDL_UnmapGPUTransferBuffer(queue->device, tb);
                                    req->mapped_ptr = NULL;
                                    req->state = GPUIO_REQ_READY_TO_UPLOAD;
                                } else if (req->state == GPUIO_REQ_READING_COMPRESSED) {
                                    GPUIO_CloseReqAsyncIO(queue, req);
                                    req->state = GPUIO_REQ_QUEUED;
                                }
                            }
                        }
                    }
                }
                SDL_UnlockMutex(queue->pump_lock);
            }
        } else {
            /* Waiting on GPU fences only */
            SDL_Delay(1);
        }
    }

    return 0;
}
#endif

/* ============================================================================
 * Public API Implementation
 * ============================================================================ */

SDL_GPUIOQueue *SDL_CreateGPUIOQueue(
    SDL_GPUDevice *device,
    const SDL_GPUIOQueueCreateInfo *createinfo)
{
    CHECK_PARAM(device == NULL) {
        SDL_InvalidParamError("device");
        return NULL;
    }

    SDL_GPUIOQueueCreateInfo cfg;
    if (createinfo) {
        cfg = *createinfo;
    } else {
        SDL_zero(cfg);
    }

    if (cfg.flags == 0) {
        cfg.flags = SDL_GPU_IO_QUEUE_FLAG_PREFER_NATIVE;
    }

    Uint32 slot_count = (cfg.staging_slot_count == 0)
                            ? GPUIO_DEFAULT_SLOT_COUNT
                            : SDL_clamp(cfg.staging_slot_count, GPUIO_MIN_SLOT_COUNT, GPUIO_MAX_SLOT_COUNT);
    Uint32 slot_size = (cfg.staging_slot_size == 0)
                           ? GPUIO_DEFAULT_SLOT_SIZE
                           : SDL_clamp(cfg.staging_slot_size, GPUIO_MIN_SLOT_SIZE, GPUIO_MAX_SLOT_SIZE);
    Uint32 max_inflight = (cfg.max_inflight_requests == 0)
                              ? GPUIO_DEFAULT_MAX_INFLIGHT
                              : SDL_clamp(cfg.max_inflight_requests, GPUIO_MIN_MAX_INFLIGHT, GPUIO_MAX_MAX_INFLIGHT);

    SDL_GPUIOQueue *queue = (SDL_GPUIOQueue *)SDL_calloc(1, sizeof(SDL_GPUIOQueue));
    if (!queue) {
        return NULL;
    }

    queue->device = device;
    queue->active_backend = SDL_GPU_IO_BACKEND_STAGING_RING;
    queue->staging_slot_count = slot_count;
    queue->staging_slot_size = slot_size;
    queue->max_inflight_requests = max_inflight;
    queue->decompress_callback = cfg.decompress_callback;
    queue->decompress_userdata = cfg.decompress_userdata;

    queue->manual_pump = ((cfg.flags & SDL_GPU_IO_QUEUE_FLAG_MANUAL_PUMP) != 0);
#ifdef SDL_THREADS_DISABLED
    queue->manual_pump = true;
#else
    if (device->backend && SDL_strcmp(device->backend, "webgpu") == 0) {
        /* WebGPU command submission must run on the pumping/main thread */
        queue->manual_pump = true;
    }
#endif

    queue->lock = SDL_CreateMutex();
    queue->pump_lock = SDL_CreateMutex();
    queue->work_cond = SDL_CreateCondition();
    queue->done_cond = SDL_CreateCondition();
    if (!queue->lock || !queue->pump_lock || !queue->work_cond || !queue->done_cond) {
        SDL_DestroyGPUIOQueue(queue);
        return NULL;
    }

    if (cfg.asyncio_queue) {
        queue->asyncio_queue = cfg.asyncio_queue;
        queue->owns_asyncio_queue = false;
    } else {
        queue->asyncio_queue = SDL_CreateAsyncIOQueue();
        if (!queue->asyncio_queue) {
            SDL_DestroyGPUIOQueue(queue);
            return NULL;
        }
        queue->owns_asyncio_queue = true;
    }

    /* Preallocate bounded upload staging ring */
    queue->slots = (GPUIO_StagingSlot *)SDL_calloc(slot_count, sizeof(GPUIO_StagingSlot));
    if (!queue->slots) {
        SDL_DestroyGPUIOQueue(queue);
        return NULL;
    }

    for (Uint32 i = 0; i < slot_count; ++i) {
        SDL_GPUTransferBufferCreateInfo tb_info;
        SDL_zero(tb_info);
        tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tb_info.size = slot_size;
        queue->slots[i].transfer_buffer = SDL_CreateGPUTransferBuffer(device, &tb_info);
        if (!queue->slots[i].transfer_buffer) {
            SDL_DestroyGPUIOQueue(queue);
            return NULL;
        }
    }

    /* Probe optional native OS GPU I/O fast path (DirectStorage / Metal IO) */
    if ((cfg.flags & SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING) == 0 &&
        device->CreateNativeGPUIOQueue != NULL) {
        SDL_GPUIOBackendType native_backend = SDL_GPU_IO_BACKEND_STAGING_RING;
        void *native_handle = device->CreateNativeGPUIOQueue(device->driverData, &cfg, &native_backend);
        if (native_handle) {
            queue->native_io = native_handle;
            queue->active_backend = native_backend;
        }
    }

    queue->stats.active_backend = queue->active_backend;
    queue->stats.staging_slot_count = slot_count;
    queue->stats.staging_slot_size = slot_size;

#ifndef SDL_THREADS_DISABLED
    if (!queue->manual_pump) {
        queue->worker_thread = SDL_CreateThread(GPUIO_WorkerThreadMain, "SDL_GPUIO", queue);
        if (!queue->worker_thread) {
            /* Graceful fallback to manual-pump mode if thread creation fails */
            queue->manual_pump = true;
        }
    }
#endif

    return queue;
}

void SDL_DestroyGPUIOQueue(SDL_GPUIOQueue *queue)
{
    if (!queue) {
        return;
    }

#ifndef SDL_THREADS_DISABLED
    if (queue->worker_thread) {
        SDL_LockMutex(queue->lock);
        queue->shutting_down = true;
        queue->cancel_generation++;
        SDL_BroadcastCondition(queue->work_cond);
        SDL_BroadcastCondition(queue->done_cond);
        SDL_UnlockMutex(queue->lock);

        if (queue->asyncio_queue) {
            SDL_SignalAsyncIOQueue(queue->asyncio_queue);
        }

        SDL_WaitThread(queue->worker_thread, NULL);
        queue->worker_thread = NULL;
    }
#endif

    /* Drain any in-flight AsyncIO reads belonging to this queue so OS/worker threads
     * never write to freed/unmapped memory (safe even when asyncio_queue is shared). */
    while (queue->active_asyncio_reads > 0 && queue->asyncio_queue) {
        SDL_AsyncIOOutcome aio;
        if (SDL_WaitAsyncIOResult(queue->asyncio_queue, &aio, 50)) {
            if (aio.type == SDL_ASYNCIO_TASK_CLOSE && aio.userdata == &g_gpuio_close_sentinel) {
                if (queue->pending_asyncio_closes > 0) {
                    queue->pending_asyncio_closes--;
                }
            } else if (aio.type == SDL_ASYNCIO_TASK_READ && aio.userdata != NULL) {
                bool belongs_to_queue = false;
                for (GPUIO_Request *scan = queue->active_head; scan; scan = scan->next) {
                    if (scan == (GPUIO_Request *)aio.userdata) {
                        belongs_to_queue = true;
                        break;
                    }
                }
                if (belongs_to_queue && queue->active_asyncio_reads > 0) {
                    queue->active_asyncio_reads--;
                }
            }
        }
    }

    /* Wait on any in-flight GPU fences before releasing transfer buffers */
    while (queue->active_head) {
        GPUIO_Request *req = queue->active_head;
        if (req->batch) {
            GPUIO_GpuBatch *batch = req->batch;
            if (batch->fence) {
                SDL_WaitForGPUFences(queue->device, true, &batch->fence, 1);
                SDL_ReleaseGPUFence(queue->device, batch->fence);
            }
            for (GPUIO_Request *scan = queue->active_head; scan; scan = scan->next) {
                if (scan->batch == batch) {
                    scan->batch = NULL;
                }
            }
            SDL_free(batch);
        }
        queue->active_head = req->next;
        GPUIO_FreeRequest(queue, req);
    }

    while (queue->submitted_head) {
        GPUIO_Request *req = queue->submitted_head;
        queue->submitted_head = req->next;
        GPUIO_FreeRequest(queue, req);
    }

    while (queue->pending_head) {
        GPUIO_Request *req = queue->pending_head;
        queue->pending_head = req->next;
        GPUIO_FreeRequest(queue, req);
    }

    while (queue->completed_head) {
        GPUIO_OutcomeNode *node = queue->completed_head;
        queue->completed_head = node->next;
        SDL_free(node);
    }

    /* Drain pending async closes if using a shared external queue */
    if (!queue->owns_asyncio_queue && queue->asyncio_queue) {
        Uint64 deadline = SDL_GetTicksNS() + SDL_MS_TO_NS(500);
        while (queue->pending_asyncio_closes > 0 && SDL_GetTicksNS() < deadline) {
            SDL_AsyncIOOutcome aio;
            if (SDL_WaitAsyncIOResult(queue->asyncio_queue, &aio, 10)) {
                if (aio.type == SDL_ASYNCIO_TASK_CLOSE && aio.userdata == &g_gpuio_close_sentinel) {
                    queue->pending_asyncio_closes--;
                }
            }
        }
    }

    if (queue->owns_asyncio_queue && queue->asyncio_queue) {
        SDL_DestroyAsyncIOQueue(queue->asyncio_queue);
        queue->asyncio_queue = NULL;
    }

    if (queue->native_io && queue->device && queue->device->DestroyNativeGPUIOQueue) {
        queue->device->DestroyNativeGPUIOQueue(queue->device->driverData, queue->native_io);
        queue->native_io = NULL;
    }

    if (queue->slots) {
        for (Uint32 i = 0; i < queue->staging_slot_count; ++i) {
            if (queue->slots[i].transfer_buffer) {
                SDL_ReleaseGPUTransferBuffer(queue->device, queue->slots[i].transfer_buffer);
            }
        }
        SDL_free(queue->slots);
        queue->slots = NULL;
    }

    if (queue->done_cond) {
        SDL_DestroyCondition(queue->done_cond);
    }
    if (queue->work_cond) {
        SDL_DestroyCondition(queue->work_cond);
    }
    if (queue->pump_lock) {
        SDL_DestroyMutex(queue->pump_lock);
    }
    if (queue->lock) {
        SDL_DestroyMutex(queue->lock);
    }

    SDL_free(queue);
}

bool SDL_LoadFileToGPUBufferAsync(
    SDL_GPUIOQueue *queue,
    const SDL_GPUBufferLoadInfo *info)
{
    CHECK_PARAM(queue == NULL) {
        return SDL_InvalidParamError("queue");
    }
    CHECK_PARAM(info == NULL) {
        return SDL_InvalidParamError("info");
    }
    CHECK_PARAM(info->dst_buffer == NULL) {
        return SDL_InvalidParamError("info->dst_buffer");
    }

    if (!GPUIO_ValidateCommonSource(queue, info->file_path, info->storage, info->memory_src, info->codec)) {
        return false;
    }

    if (info->uncompressed_size == 0) {
        return SDL_SetError("uncompressed_size must be greater than 0");
    }

    const BufferCommonHeader *buf_hdr = (const BufferCommonHeader *)info->dst_buffer;
    if ((Uint64)info->dst_offset + (Uint64)info->uncompressed_size > (Uint64)buf_hdr->size) {
        return SDL_SetError("Buffer upload range (offset=%" SDL_PRIu32 ", size=%" SDL_PRIu32 ") exceeds destination buffer size (%" SDL_PRIu32 ")",
                            info->dst_offset, info->uncompressed_size, buf_hdr->size);
    }

    if (info->codec != SDL_GPU_COMPRESSION_NONE && info->uncompressed_size > GPUIO_MAX_SINGLE_ALLOC_BYTES) {
        return SDL_SetError("Compressed buffer uncompressed_size exceeds maximum single upload limit");
    }

    Uint64 eff_src_size = 0;
    if (!GPUIO_ValidateSrcRange(info->codec, info->src_offset, info->src_size, info->uncompressed_size, &eff_src_size)) {
        return false;
    }

    GPUIO_Request *req = (GPUIO_Request *)SDL_calloc(1, sizeof(GPUIO_Request));
    if (!req) {
        return false;
    }

    if (info->file_path) {
        req->file_path = SDL_strdup(info->file_path);
        if (!req->file_path) {
            SDL_free(req);
            return false;
        }
    }

    req->is_texture = false;
    req->storage = info->storage;
    req->memory_src = (const Uint8 *)info->memory_src;
    req->src_offset = info->src_offset;
    req->src_size = eff_src_size;
    req->codec = info->codec;
    req->dst_buffer = info->dst_buffer;
    req->dst_offset = info->dst_offset;
    req->uncompressed_size = info->uncompressed_size;
    req->cycle = info->cycle;
    req->userdata = info->userdata;
    req->slot_index = -1;
    req->state = GPUIO_REQ_QUEUED;
    req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;

    SDL_LockMutex(queue->lock);
    if (queue->pending_count + queue->inflight_count >= queue->max_inflight_requests) {
        SDL_UnlockMutex(queue->lock);
        SDL_free(req->file_path);
        SDL_free(req);
        return SDL_SetError("GPU I/O queue max_inflight_requests capacity (%" SDL_PRIu32 ") exceeded",
                            queue->max_inflight_requests);
    }

    req->cancel_gen = queue->cancel_generation;
    if (queue->pending_tail) {
        queue->pending_tail->next = req;
    } else {
        queue->pending_head = req;
    }
    queue->pending_tail = req;
    queue->pending_count++;
    SDL_UnlockMutex(queue->lock);

    return true;
}

bool SDL_LoadFileToGPUTextureAsync(
    SDL_GPUIOQueue *queue,
    const SDL_GPUTextureLoadInfo *info)
{
    CHECK_PARAM(queue == NULL) {
        return SDL_InvalidParamError("queue");
    }
    CHECK_PARAM(info == NULL) {
        return SDL_InvalidParamError("info");
    }

    if (!GPUIO_ValidateCommonSource(queue, info->file_path, info->storage, info->memory_src, info->codec)) {
        return false;
    }

    Uint32 expected_bytes = 0;
    if (!GPUIO_ValidateTextureRegionAndSize(info, &expected_bytes)) {
        return false;
    }

    Uint64 eff_src_size = 0;
    if (!GPUIO_ValidateSrcRange(info->codec, info->src_offset, info->src_size, expected_bytes, &eff_src_size)) {
        return false;
    }

    GPUIO_Request *req = (GPUIO_Request *)SDL_calloc(1, sizeof(GPUIO_Request));
    if (!req) {
        return false;
    }

    if (info->file_path) {
        req->file_path = SDL_strdup(info->file_path);
        if (!req->file_path) {
            SDL_free(req);
            return false;
        }
    }

    req->is_texture = true;
    req->storage = info->storage;
    req->memory_src = (const Uint8 *)info->memory_src;
    req->src_offset = info->src_offset;
    req->src_size = eff_src_size;
    req->codec = info->codec;
    req->dst_region = info->dst_region;
    req->pixels_per_row = info->pixels_per_row;
    req->rows_per_layer = info->rows_per_layer;
    req->uncompressed_size = expected_bytes;
    req->cycle = info->cycle;
    req->userdata = info->userdata;
    req->slot_index = -1;
    req->state = GPUIO_REQ_QUEUED;
    req->backend_used = SDL_GPU_IO_BACKEND_STAGING_RING;

    SDL_LockMutex(queue->lock);
    if (queue->pending_count + queue->inflight_count >= queue->max_inflight_requests) {
        SDL_UnlockMutex(queue->lock);
        SDL_free(req->file_path);
        SDL_free(req);
        return SDL_SetError("GPU I/O queue max_inflight_requests capacity (%" SDL_PRIu32 ") exceeded",
                            queue->max_inflight_requests);
    }

    req->cancel_gen = queue->cancel_generation;
    if (queue->pending_tail) {
        queue->pending_tail->next = req;
    } else {
        queue->pending_head = req;
    }
    queue->pending_tail = req;
    queue->pending_count++;
    SDL_UnlockMutex(queue->lock);

    return true;
}

bool SDL_SubmitGPUIOQueue(SDL_GPUIOQueue *queue)
{
    CHECK_PARAM(queue == NULL) {
        return SDL_InvalidParamError("queue");
    }

    SDL_LockMutex(queue->lock);
    if (queue->pending_head) {
        if (queue->submitted_tail) {
            queue->submitted_tail->next = queue->pending_head;
        } else {
            queue->submitted_head = queue->pending_head;
        }
        queue->submitted_tail = queue->pending_tail;
        queue->inflight_count += queue->pending_count;
        queue->pending_head = NULL;
        queue->pending_tail = NULL;
        queue->pending_count = 0;

        SDL_BroadcastCondition(queue->work_cond);
    }
    SDL_UnlockMutex(queue->lock);

    if (queue->manual_pump) {
        (void)GPUIO_PumpOnce(queue);
    } else if (queue->asyncio_queue) {
        SDL_SignalAsyncIOQueue(queue->asyncio_queue);
    }

    return true;
}

static bool GPUIO_PopOutcomeLocked(SDL_GPUIOQueue *queue, SDL_GPUIOOutcome *outcome)
{
    if (!queue->completed_head) {
        return false;
    }
    GPUIO_OutcomeNode *node = queue->completed_head;
    queue->completed_head = node->next;
    if (!queue->completed_head) {
        queue->completed_tail = NULL;
    }
    if (queue->completed_count > 0) {
        queue->completed_count--;
    }
    *outcome = node->outcome;
    SDL_free(node);
    return true;
}

bool SDL_GetGPUIOOutcome(SDL_GPUIOQueue *queue, SDL_GPUIOOutcome *outcome)
{
    CHECK_PARAM(queue == NULL) {
        SDL_InvalidParamError("queue");
        return false;
    }
    CHECK_PARAM(outcome == NULL) {
        SDL_InvalidParamError("outcome");
        return false;
    }

    if (queue->manual_pump) {
        (void)GPUIO_PumpOnce(queue);
    }

    SDL_LockMutex(queue->lock);
    bool got = GPUIO_PopOutcomeLocked(queue, outcome);
    SDL_UnlockMutex(queue->lock);
    return got;
}

bool SDL_WaitGPUIOOutcome(SDL_GPUIOQueue *queue, SDL_GPUIOOutcome *outcome, Sint32 timeout_ms)
{
    CHECK_PARAM(queue == NULL) {
        SDL_InvalidParamError("queue");
        return false;
    }
    CHECK_PARAM(outcome == NULL) {
        SDL_InvalidParamError("outcome");
        return false;
    }

    if (timeout_ms == 0) {
        return SDL_GetGPUIOOutcome(queue, outcome);
    }

    Uint64 deadline_ns = (timeout_ms > 0) ? (SDL_GetTicksNS() + SDL_MS_TO_NS((Uint64)timeout_ms)) : 0u;

    if (queue->manual_pump) {
        for (;;) {
            bool progressed = GPUIO_PumpOnce(queue);

            SDL_LockMutex(queue->lock);
            if (GPUIO_PopOutcomeLocked(queue, outcome)) {
                SDL_UnlockMutex(queue->lock);
                return true;
            }
            bool idle = (queue->inflight_count == 0);
            bool shutting_down = queue->shutting_down;
            SDL_UnlockMutex(queue->lock);

            if (shutting_down) {
                return false;
            }
            if (timeout_ms < 0 && idle) {
                return false;
            }
            if (timeout_ms > 0 && SDL_GetTicksNS() >= deadline_ns) {
                return false;
            }
            if (!progressed) {
                SDL_Delay(1);
            }
        }
    }

    SDL_LockMutex(queue->lock);
    for (;;) {
        if (GPUIO_PopOutcomeLocked(queue, outcome)) {
            SDL_UnlockMutex(queue->lock);
            return true;
        }
        if (queue->shutting_down) {
            SDL_UnlockMutex(queue->lock);
            return false;
        }
        if (timeout_ms < 0) {
            if (queue->inflight_count == 0) {
                SDL_UnlockMutex(queue->lock);
                return false;
            }
            SDL_WaitCondition(queue->done_cond, queue->lock);
        } else {
            Uint64 now = SDL_GetTicksNS();
            if (now >= deadline_ns) {
                SDL_UnlockMutex(queue->lock);
                return false;
            }
            Uint64 rem_ns = deadline_ns - now;
            Sint32 rem_ms = (Sint32)SDL_min((Uint64)SDL_MAX_SINT32, (rem_ns + 999999ULL) / 1000000ULL);
            if (rem_ms <= 0) {
                rem_ms = 1;
            }
            (void)SDL_WaitConditionTimeout(queue->done_cond, queue->lock, rem_ms);
        }
    }
}

void SDL_CancelGPUIOQueue(SDL_GPUIOQueue *queue)
{
    if (!queue) {
        return;
    }

    GPUIO_Request *to_free_pending = NULL;
    GPUIO_Request *to_free_submitted = NULL;

    SDL_LockMutex(queue->lock);
    queue->cancel_generation++;

    /* Cancel all unsubmitted pending requests immediately */
    to_free_pending = queue->pending_head;
    queue->pending_head = NULL;
    queue->pending_tail = NULL;
    queue->pending_count = 0;

    for (GPUIO_Request *r = to_free_pending; r; r = r->next) {
        GPUIO_PushOutcomeLocked(queue, r, SDL_GPU_IO_CANCELED, NULL, false);
    }

    /* Cancel all submitted requests not yet ingested by pump */
    to_free_submitted = queue->submitted_head;
    queue->submitted_head = NULL;
    queue->submitted_tail = NULL;

    for (GPUIO_Request *r = to_free_submitted; r; r = r->next) {
        GPUIO_PushOutcomeLocked(queue, r, SDL_GPU_IO_CANCELED, NULL, true);
    }

    SDL_BroadcastCondition(queue->work_cond);
    SDL_BroadcastCondition(queue->done_cond);
    SDL_UnlockMutex(queue->lock);

    while (to_free_pending) {
        GPUIO_Request *next = to_free_pending->next;
        SDL_free(to_free_pending->file_path);
        SDL_free(to_free_pending);
        to_free_pending = next;
    }
    while (to_free_submitted) {
        GPUIO_Request *next = to_free_submitted->next;
        SDL_free(to_free_submitted->file_path);
        SDL_free(to_free_submitted);
        to_free_submitted = next;
    }

    if (queue->manual_pump) {
        (void)GPUIO_PumpOnce(queue);
    } else if (queue->asyncio_queue) {
        SDL_SignalAsyncIOQueue(queue->asyncio_queue);
    }
}

bool SDL_GetGPUIOQueueStats(SDL_GPUIOQueue *queue, SDL_GPUIOQueueStats *stats)
{
    CHECK_PARAM(queue == NULL) {
        return SDL_InvalidParamError("queue");
    }
    CHECK_PARAM(stats == NULL) {
        return SDL_InvalidParamError("stats");
    }

    SDL_LockMutex(queue->lock);
    *stats = queue->stats;
    stats->pending_requests = queue->pending_count;
    stats->inflight_requests = queue->inflight_count;
    stats->completed_queued = queue->completed_count;
    SDL_UnlockMutex(queue->lock);

    return true;
}

SDL_GPUIOBackendType SDL_GetGPUIOQueueBackend(SDL_GPUIOQueue *queue)
{
    if (!queue) {
        return SDL_GPU_IO_BACKEND_STAGING_RING;
    }
    return queue->active_backend;
}

bool SDL_GPUIOQueueSupportsCodec(SDL_GPUIOQueue *queue, SDL_GPUCompressionCodec codec)
{
    if (!queue) {
        return false;
    }

    switch (codec) {
    case SDL_GPU_COMPRESSION_NONE:
    case SDL_GPU_COMPRESSION_LZ4:
    case SDL_GPU_COMPRESSION_GDEFLATE:
        return true;

    case SDL_GPU_COMPRESSION_ZSTD:
    case SDL_GPU_COMPRESSION_CUSTOM:
        return (queue->decompress_callback != NULL);

    default:
        return false;
    }
}
