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
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#if defined(SDL_VIDEO_DRIVER_WINDOWS) && !defined(SDL_PLATFORM_XBOXONE) && !defined(SDL_PLATFORM_XBOXSERIES)

#include "SDL_windowsvideo.h"
#include "SDL_windowswindow.h"
#include "../SDL_clipboard_c.h"
#include "../../events/SDL_events_c.h"
#include "../../events/SDL_clipboardevents_c.h"

#include <shlobj.h>

#ifndef INTERNET_MAX_URL_LENGTH
#define INTERNET_MAX_URL_LENGTH 2084
#endif

#define BFT_BITMAP 0x4d42 // 'BM'

#ifndef BI_ALPHABITFIELDS
#define BI_ALPHABITFIELDS 6
#endif

// Assume we can directly read and write BMP fields without byte swapping
SDL_COMPILE_TIME_ASSERT(verify_byte_order, SDL_BYTEORDER == SDL_LIL_ENDIAN);

static UINT GetClipboardFormatPNG(void)
{
    static UINT format;

    if (!format) {
        format = RegisterClipboardFormat(TEXT("PNG"));
    }
    return format;
}

static UINT GetClipboardFormatHTML(void)
{
    static UINT format;

    if (!format) {
        format = RegisterClipboardFormat(TEXT("HTML Format"));
    }
    return format;
}

static BOOL WIN_OpenClipboard(SDL_VideoDevice *_this)
{
    // Retry to open the clipboard in case another application has it open
    const int MAX_ATTEMPTS = 3;
    int attempt;
    HWND hwnd = NULL;

    for (SDL_Window *window = _this->windows; window; window = window->next) {
        if (window->internal) {
            hwnd = window->internal->hwnd;
            break;
        }
    }

    for (attempt = 0; attempt < MAX_ATTEMPTS; ++attempt) {
        if (OpenClipboard(hwnd)) {
            return TRUE;
        }
        SDL_Delay(10);
    }
    return FALSE;
}

static void WIN_CloseClipboard(void)
{
    CloseClipboard();
}

// Returns the size of the palette or color masks after the header
// https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapinfoheader#color-tables
static Uint64 GetColorTableSize(const BITMAPINFOHEADER *pbih)
{
    Uint64 masks_size;

    switch (pbih->biCompression) {
    case BI_RGB:
    case BI_RLE8:
    case BI_RLE4:
        if (pbih->biBitCount > 8) {
            return 0;
        }
        return sizeof(RGBQUAD) * (pbih->biClrUsed == 0 ? (Uint64)1 << pbih->biBitCount : pbih->biClrUsed);
    case BI_BITFIELDS:
        masks_size = 3 * sizeof(DWORD);
        break;
    case BI_ALPHABITFIELDS:
        // https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa452885(v=msdn.10)
        masks_size = 4 * sizeof(DWORD);
        break;
    default: // FOURCC
        return sizeof(RGBQUAD) * (Uint64)pbih->biClrUsed;
    }

    // The later versions of the header contain the masks
    return (pbih->biSize >= sizeof(*pbih) + masks_size) ? 0 : masks_size;
}

static bool IsUncompressed(const BITMAPINFOHEADER *pbih)
{
    return (pbih->biCompression == BI_RGB || pbih->biCompression == BI_BITFIELDS || pbih->biCompression == BI_ALPHABITFIELDS);
}

// Returns the size of the pixels, or 0 if the header is invalid
static Uint64 GetPixelsSize(const BITMAPINFOHEADER *pbih)
{
    if (pbih->biSizeImage == 0 && IsUncompressed(pbih) && pbih->biWidth > 0 && pbih->biBitCount <= 32) {
        // The size is optional for uncompressed images. Each row is padded to 32 bits, and the height is negative for top-down images.
        const Uint64 pitch = ((Uint64)pbih->biWidth * pbih->biBitCount + 31) / 32 * 4;
        const Sint64 height = pbih->biHeight;

        return pitch * (height < 0 ? -height : height);
    }
    return pbih->biSizeImage;
}

static HANDLE WIN_ConvertBMPtoDIB(const void *bmp, size_t bmp_size, UINT *format)
{
    HANDLE hMem = NULL;

    if (bmp && bmp_size >= sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) && ((BITMAPFILEHEADER *)bmp)->bfType == BFT_BITMAP) {
        BITMAPFILEHEADER *pbfh = (BITMAPFILEHEADER *)bmp;
        BITMAPINFOHEADER *pbih = (BITMAPINFOHEADER *)((Uint8 *)bmp + sizeof(BITMAPFILEHEADER));
        Uint64 bih_size = pbih->biSize + GetColorTableSize(pbih);
        Uint64 pixels_size = GetPixelsSize(pbih);

        if (pbih->biSize >= sizeof(BITMAPV5HEADER)) {
            *format = CF_DIBV5;
        } else {
            *format = CF_DIB;
        }

        if (pbih->biSize >= sizeof(BITMAPINFOHEADER) &&
            pbfh->bfOffBits >= (sizeof(BITMAPFILEHEADER) + bih_size) &&
            pixels_size > 0 && pixels_size <= SDL_MAX_UINT32 &&
            (pbfh->bfOffBits + pixels_size) <= bmp_size) {
            const Uint8 *pixels = (const Uint8 *)bmp + pbfh->bfOffBits;
            size_t dib_size = (size_t)(bih_size + pixels_size);
            hMem = GlobalAlloc(GMEM_MOVEABLE, dib_size);
            if (hMem) {
                LPVOID dst = GlobalLock(hMem);
                if (dst) {
                    SDL_memcpy(dst, pbih, (size_t)bih_size);
                    SDL_memcpy((Uint8 *)dst + (size_t)bih_size, pixels, (size_t)pixels_size);
                    ((BITMAPINFOHEADER *)dst)->biSizeImage = (DWORD)pixels_size;
                    if (IsUncompressed(pbih) && pbih->biBitCount > 8) {
                        // A file can have an optional color table for these, but it isn't expected on the clipboard
                        ((BITMAPINFOHEADER *)dst)->biClrUsed = 0;
                    }
                    GlobalUnlock(hMem);
                } else {
                    WIN_SetError("GlobalLock()");
                    GlobalFree(hMem);
                    hMem = NULL;
                }
            } else {
                SDL_OutOfMemory();
            }
        } else {
            SDL_SetError("Invalid BMP data");
        }
    } else {
        SDL_SetError("Invalid BMP data");
    }
    return hMem;
}

// Windows repeats the color masks after the header if it converts another format to CF_DIBV5
static bool HasRepeatedColorMasks(const BITMAPINFOHEADER *pbih, size_t mem_size)
{
    const size_t masks_size = 3 * sizeof(DWORD);
    const Uint8 *header_masks = (const Uint8 *)pbih + sizeof(*pbih);
    const Uint8 *repeated_masks = (const Uint8 *)pbih + pbih->biSize;

    return (pbih->biCompression == BI_BITFIELDS &&
            pbih->biSize >= sizeof(*pbih) + masks_size &&
            (Uint64)pbih->biSize + masks_size + pbih->biSizeImage <= mem_size &&
            SDL_memcmp(header_masks, repeated_masks, masks_size) == 0);
}

static void *WIN_ConvertDIBtoBMP(HANDLE hMem, size_t *size)
{
    void *bmp = NULL;
    size_t mem_size = GlobalSize(hMem);

    if (mem_size > sizeof(BITMAPINFOHEADER)) {
        LPVOID dib = GlobalLock(hMem);
        if (dib) {
            BITMAPINFOHEADER *pbih = (BITMAPINFOHEADER *)dib;

            if (pbih->biSize >= sizeof(BITMAPINFOHEADER) && pbih->biSize <= mem_size) {
                Uint64 bih_size = (Uint64)pbih->biSize + GetColorTableSize(pbih);
                if (HasRepeatedColorMasks(pbih, mem_size)) {
                    bih_size += 3 * sizeof(DWORD);
                }

                Uint64 dib_size = bih_size + pbih->biSizeImage;
                size_t bmp_size = 0;
                if (dib_size <= mem_size &&
                    SDL_size_add_check_overflow(sizeof(BITMAPFILEHEADER), mem_size, &bmp_size) &&
                    bmp_size <= SDL_MAX_UINT32 &&
                    (Uint64)sizeof(BITMAPFILEHEADER) + bih_size <= SDL_MAX_UINT32) {
                    bmp = SDL_malloc(bmp_size);
                    if (bmp) {
                        BITMAPFILEHEADER *pbfh = (BITMAPFILEHEADER *)bmp;
                        pbfh->bfType = BFT_BITMAP;
                        pbfh->bfSize = (DWORD)bmp_size;
                        pbfh->bfReserved1 = 0;
                        pbfh->bfReserved2 = 0;
                        pbfh->bfOffBits = (DWORD)(sizeof(BITMAPFILEHEADER) + bih_size);
                        SDL_memcpy((Uint8 *)bmp + sizeof(BITMAPFILEHEADER), dib, mem_size);
                        *size = bmp_size;
                    }
                } else {
                    SDL_SetError("Invalid BMP data");
                }
            } else {
                SDL_SetError("Invalid BMP data");
            }
            GlobalUnlock(hMem);
        } else {
            WIN_SetError("GlobalLock()");
        }
    } else {
        SDL_SetError("Invalid BMP data");
    }
    return bmp;
}

// CF_HTML offsets are byte indices in the entire memory block, including the header.
// https://learn.microsoft.com/en-us/windows/win32/dataxchg/html-clipboard-format
static bool WIN_GetHTMLRange(const char *data, size_t size, size_t *start, size_t *end)
{
    static const char *const keys[] = { "StartHTML:", "EndHTML:", "StartFragment:", "EndFragment:" };
    enum { START_HTML, END_HTML, START_FRAGMENT, END_FRAGMENT };
    const unsigned int context = (1u << START_HTML) | (1u << END_HTML);
    const unsigned int fragment = (1u << START_FRAGMENT) | (1u << END_FRAGMENT);
    size_t offsets[SDL_arraysize(keys)] = { 0 };
    unsigned int seen = 0, absent = 0;
    size_t pos = 0, limit = size;

    while (pos < limit && data[pos] != '<') {
        const size_t line = pos;
        while (pos < limit && data[pos] != '\r' && data[pos] != '\n') {
            ++pos;
        }
        if (pos == limit) {
            return false;
        }
        const size_t eol = pos++;
        if (data[eol] == '\r' && pos < limit && data[pos] == '\n') {
            ++pos;
        }
        for (unsigned int i = 0; i < SDL_arraysize(keys); ++i) {
            const size_t len = SDL_strlen(keys[i]);
            if (eol - line < len || SDL_memcmp(data + line, keys[i], len) != 0) {
                continue;
            }
            if (seen & (1u << i)) {
                return false;
            }
            seen |= 1u << i;
            size_t p = line + len;
            while (p < eol && (data[p] == ' ' || data[p] == '\t')) {
                ++p;
            }
            if (i <= END_HTML && eol - p == 2 && data[p] == '-' && data[p + 1] == '1') {
                absent |= 1u << i;
                break;
            }
            if (p == eol) {
                return false;
            }
            for (; p < eol; ++p) {
                const unsigned int digit = (unsigned int)(data[p] - '0');
                if (digit > 9 || offsets[i] > size / 10 || (offsets[i] == size / 10 && digit > size % 10)) {
                    return false;
                }
                offsets[i] = offsets[i] * 10 + digit;
            }
            limit = SDL_min(limit, offsets[i]);
            break;
        }
    }

    // Both context offsets can be absent or explicitly marked -1.
    if ((seen & context) == 0 || absent == context) {
        if ((seen & fragment) != fragment) {
            return false;
        }
        *start = offsets[START_FRAGMENT];
        *end = offsets[END_FRAGMENT];
    } else {
        if ((seen & context) != context || absent) {
            return false;
        }
        *start = offsets[START_HTML];
        *end = offsets[END_HTML];
        if ((seen & fragment) && ((seen & fragment) != fragment || offsets[START_FRAGMENT] < *start ||
                                  offsets[END_FRAGMENT] < offsets[START_FRAGMENT] || offsets[END_FRAGMENT] > *end)) {
            return false;
        }
    }
    return pos <= *start && *start <= *end;
}

static void *WIN_ConvertCFHTMLToHTML(HANDLE hMem, size_t *size)
{
    const size_t len = GlobalSize(hMem);
    const char *mem = (const char *)GlobalLock(hMem);
    size_t start, end;
    char *html = NULL;
    *size = 0;
    if (!mem) {
        WIN_SetError("GlobalLock()");
        return NULL;
    }

    if (!WIN_GetHTMLRange(mem, SDL_strnlen(mem, len), &start, &end)) {
        SDL_SetError("Invalid HTML clipboard data");
    } else {
        html = (char *)SDL_malloc(end - start + 1);
        if (html) {
            SDL_memcpy(html, mem + start, end - start);
            *size = end - start;
            html[*size] = '\0';
        }
    }
    GlobalUnlock(hMem);
    return html;
}

static HANDLE WIN_ConvertHTMLToCFHTML(const char *clipboard_data, size_t clipboard_data_size)
{
    static const char header_format[] =
        "Version:0.9\r\n"
        "StartHTML:%010d\r\n"
        "EndHTML:%010d\r\n"
        "StartFragment:%010d\r\n"
        "EndFragment:%010d\r\n";
    static const char start_marker[] = "<!--StartFragment-->";
    static const char end_marker[] = "<!--EndFragment-->";
    const char *prefix = "";
    const char *suffix = "";
    if (clipboard_data_size > SDL_MAX_SINT32) {
        SDL_SetError("HTML clipboard data too large");
        return NULL;
    }

    // Make a null terminated copy so we can search it
    char *html = (char *)SDL_malloc(clipboard_data_size + 1);
    if (!html) {
        return NULL;
    }
    SDL_memcpy(html, clipboard_data, clipboard_data_size);
    html[clipboard_data_size] = '\0';
    size_t html_len = SDL_strlen(html);

    // Figure out where the fragment is, wrapping it in a document if needed
    size_t fragment_start, fragment_end;
    const char *marker = SDL_strstr(html, start_marker);
    const char *marker_end = marker ? SDL_strstr(marker, end_marker) : NULL;
    const char *body = SDL_strcasestr(html, "<body");
    const char *body_start = body ? SDL_strchr(body, '>') : NULL;
    const char *body_end = body_start ? SDL_strcasestr(body_start, "</body") : NULL;
    if (marker && marker_end) {
        fragment_start = (marker + SDL_strlen(start_marker) - html);
        fragment_end = (marker_end - html);
    } else if (body_start && body_end) {
        fragment_start = (body_start + 1 - html);
        fragment_end = (body_end - html);
    } else {
        prefix = "<html><body><!--StartFragment-->";
        suffix = "<!--EndFragment--></body></html>";
        fragment_start = SDL_strlen(prefix);
        fragment_end = fragment_start + html_len;
    }

    int header_len = SDL_snprintf(NULL, 0, header_format, 0, 0, 0, 0);
    size_t prefix_len = SDL_strlen(prefix);
    size_t suffix_len = SDL_strlen(suffix);
    size_t total_len = header_len + prefix_len + html_len + suffix_len;
    if (header_len <= 0 || total_len > SDL_MAX_SINT32) {
        SDL_free(html);
        SDL_SetError("HTML clipboard data too large");
        return NULL;
    }

    HANDLE hMem = GlobalAlloc(GMEM_MOVEABLE, total_len + 1);
    if (hMem) {
        char *dst = (char *)GlobalLock(hMem);
        if (dst) {
            SDL_snprintf(dst, header_len + 1, header_format,
                         header_len, (int)total_len,
                         (int)(header_len + fragment_start), (int)(header_len + fragment_end));
            dst += header_len;
            SDL_memcpy(dst, prefix, prefix_len);
            dst += prefix_len;
            SDL_memcpy(dst, html, html_len);
            dst += html_len;
            SDL_memcpy(dst, suffix, suffix_len);
            dst += suffix_len;
            *dst = '\0';
            GlobalUnlock(hMem);
        } else {
            WIN_SetError("GlobalLock()");
            GlobalFree(hMem);
            hMem = NULL;
        }
    } else {
        SDL_OutOfMemory();
    }
    SDL_free(html);
    return hMem;
}

static bool WIN_SetClipboardHTML(SDL_VideoDevice *_this)
{
    size_t size = 0;
    const char *html = (const char *)_this->clipboard_callback(_this->clipboard_userdata, "text/html", &size);
    if (!html || !size) {
        return true;
    }
    HANDLE hMem = WIN_ConvertHTMLToCFHTML(html, size);
    if (!hMem) {
        return false;
    }
    if (!SetClipboardData(GetClipboardFormatHTML(), hMem)) {
        GlobalFree(hMem);
        return WIN_SetError("Couldn't set clipboard data");
    }
    return true;
}

static void *WIN_ConvertHDropToURI(const DROPFILES *files, size_t hdrop_size, size_t *size)
{
    SDL_VideoData *viddata = SDL_GetVideoDevice()->internal;
    size_t len = 0;

    if (!files || hdrop_size < sizeof(DROPFILES) || files->pFiles < sizeof(DROPFILES) || files->pFiles >= hdrop_size) {
        WIN_SetError("Invalid DROPFILES data");
        return NULL;
    }

    const BYTE *base = (const BYTE *)files;
    const BYTE *end = base + hdrop_size;

    // Compute the total size.
    if (files->fWide) {
        WCHAR url[INTERNET_MAX_URL_LENGTH];
        if (!viddata->UrlCreateFromPathW) {
            SDL_Unsupported();
            return NULL;
        }
        const WCHAR *fs = (const WCHAR *)(base + files->pFiles);
        const WCHAR *fend = (const WCHAR *)(base + ((hdrop_size - files->pFiles) / sizeof(WCHAR)) * sizeof(WCHAR) + files->pFiles);
        while (fs < fend && *fs) {
            const WCHAR *nul = fs;
            while (nul < fend && *nul) {
                ++nul;
            }
            if (nul >= fend) {
                break;
            }
            DWORD urlLen = SDL_arraysize(url);
            if (SUCCEEDED(viddata->UrlCreateFromPathW(fs, url, &urlLen, 0))) {
                const int utf8Len = WIN_WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, url, -1, NULL, 0, NULL, NULL);
                if (utf8Len > 0) {
                    if (!SDL_size_add_check_overflow(len, (size_t)utf8Len + 1u, &len)) {
                        SDL_OutOfMemory();
                        return NULL;
                    }
                }
            }
            fs = nul + 1;
        }
    } else {
        CHAR url[INTERNET_MAX_URL_LENGTH];
        if (!viddata->UrlCreateFromPathA) {
            SDL_Unsupported();
            return NULL;
        }
        const CHAR *fs = (const CHAR *)(base + files->pFiles);
        const CHAR *fend = (const CHAR *)end;
        while (fs < fend && *fs) {
            const CHAR *nul = fs;
            while (nul < fend && *nul) {
                ++nul;
            }
            if (nul >= fend) {
                break;
            }
            DWORD urlLen = SDL_arraysize(url);
            if (SUCCEEDED(viddata->UrlCreateFromPathA(fs, url, &urlLen, 0))) {
                if (!SDL_size_add_check_overflow(len, (size_t)urlLen + 2u, &len)) {
                    SDL_OutOfMemory();
                    return NULL;
                }
            }
            fs = nul + 1;
        }
    }

    if (!len) {
        WIN_SetError("Invalid DROPFILES data");
        return NULL;
    }

    size_t alloc_len = 0;
    if (!SDL_size_add_check_overflow(len, 1u, &alloc_len)) {
        SDL_OutOfMemory();
        return NULL;
    }
    char *buf = (char *)SDL_malloc(alloc_len);
    if (!buf) {
        return NULL;
    }
    char *pos = buf;
    size_t remaining = alloc_len;

    // Build the URI list.
    if (files->fWide) {
        WCHAR url[INTERNET_MAX_URL_LENGTH];
        const WCHAR *fs = (const WCHAR *)(base + files->pFiles);
        const WCHAR *fend = (const WCHAR *)(base + ((hdrop_size - files->pFiles) / sizeof(WCHAR)) * sizeof(WCHAR) + files->pFiles);
        while (fs < fend && *fs) {
            const WCHAR *nul = fs;
            while (nul < fend && *nul) {
                ++nul;
            }
            if (nul >= fend) {
                break;
            }
            DWORD urlLen = SDL_arraysize(url);
            if (SUCCEEDED(viddata->UrlCreateFromPathW(fs, url, &urlLen, 0))) {
                const int max_bytes = (remaining > (size_t)SDL_MAX_SINT32) ? SDL_MAX_SINT32 : (int)remaining;
                const int utf8Len = WIN_WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, url, -1, pos, max_bytes, NULL, NULL);
                if (utf8Len > 0 && (size_t)utf8Len + 2u <= remaining) {
                    pos += utf8Len - 1; // Overwrite the trailing zero
                    *pos++ = '\r';
                    *pos++ = '\n';
                    remaining -= (size_t)utf8Len + 1u;
                }
            }
            fs = nul + 1;
        }
    } else {
        CHAR url[INTERNET_MAX_URL_LENGTH];
        const CHAR *fs = (const CHAR *)(base + files->pFiles);
        const CHAR *fend = (const CHAR *)end;
        while (fs < fend && *fs) {
            const CHAR *nul = fs;
            while (nul < fend && *nul) {
                ++nul;
            }
            if (nul >= fend) {
                break;
            }
            DWORD urlLen = SDL_arraysize(url);
            if (SUCCEEDED(viddata->UrlCreateFromPathA(fs, url, &urlLen, 0))) {
                if ((size_t)urlLen + 3u <= remaining) {
                    SDL_memcpy(pos, url, urlLen);
                    pos += urlLen;
                    *pos++ = '\r';
                    *pos++ = '\n';
                    remaining -= (size_t)urlLen + 2u;
                }
            }
            fs = nul + 1;
        }
    }

    *pos++ = '\0';
    *size = (size_t)(pos - buf);
    return buf;
}

static bool WIN_SetClipboardHDrop(SDL_VideoDevice *_this)
{
    SDL_VideoData *viddata = SDL_GetVideoDevice()->internal;
    size_t len = 0;
    WCHAR url[INTERNET_MAX_URL_LENGTH];
    WCHAR path[MAX_PATH];

    if (!viddata->PathCreateFromUrlW) {
        return false;
    }

    size_t clipboard_data_size = 0;
    const char *uri = _this->clipboard_callback(_this->clipboard_userdata, "text/uri-list", &clipboard_data_size);
    if (!uri || !clipboard_data_size) {
        return false;
    }

    char *str = SDL_strndup(uri, clipboard_data_size);
    if (!str) {
        return false;
    }

    // Calculate the total length first.
    char *saveptr = NULL;
    char *token = SDL_strtok_r(str, "\r\n", &saveptr);
    while (token) {
        if (SDL_strncasecmp(token, "file:/", 6) == 0) {
            if (MultiByteToWideChar(CP_UTF8, 0, token, -1, url, SDL_arraysize(url))) {
                DWORD pathLen = SDL_arraysize(path);
                if (SUCCEEDED(viddata->PathCreateFromUrlW(url, path, &pathLen, 0))) {
                    if (!SDL_size_add_check_overflow(len, (size_t)pathLen + 1u, &len)) {
                        SDL_free(str);
                        return SDL_OutOfMemory();
                    }
                }
            }
        }
        token = SDL_strtok_r(NULL, "\r\n", &saveptr);
    }
    SDL_free(str);

    // No "file:/" URLs? Nothing to do.
    if (!len) {
        return false;
    }

    // The DROPFILES list terminates with a double trailing null.
    size_t total_chars = 0;
    size_t total_wbytes = 0;
    size_t total_alloc = 0;
    if (!SDL_size_add_check_overflow(len, 1u, &total_chars) ||
        !SDL_size_mul_check_overflow(total_chars, sizeof(WCHAR), &total_wbytes) ||
        !SDL_size_add_check_overflow(sizeof(DROPFILES), total_wbytes, &total_alloc)) {
        return SDL_OutOfMemory();
    }

    // Allocate for the fill pass.
    str = SDL_strndup(uri, clipboard_data_size);
    if (!str) {
        return false;
    }

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, total_alloc);
    if (!hMem) {
        SDL_OutOfMemory();
        SDL_free(str);
        return false;
    }

    DROPFILES *files = (DROPFILES *)GlobalLock(hMem);
    if (!files) {
        WIN_SetError("GlobalLock()");
        GlobalFree(hMem);
        SDL_free(str);
        return false;
    }

    files->fWide = TRUE;
    files->pFiles = sizeof(DROPFILES);
    WCHAR *fs = (WCHAR *)((BYTE *)files + files->pFiles);
    size_t rem_chars = len;

    saveptr = NULL;
    token = SDL_strtok_r(str, "\r\n", &saveptr);
    while (token && rem_chars > 0) {
        if (SDL_strncasecmp(token, "file:/", 6) == 0) {
            if (MultiByteToWideChar(CP_UTF8, 0, token, -1, url, SDL_arraysize(url))) {
                DWORD pathLen = (DWORD)SDL_min((size_t)SDL_arraysize(path), rem_chars);
                if (SUCCEEDED(viddata->PathCreateFromUrlW(url, fs, &pathLen, 0))) {
                    if ((size_t)pathLen + 1u <= rem_chars) {
                        fs += pathLen + 1u; // pathLen does not contain the terminating null character.
                        rem_chars -= (size_t)pathLen + 1u;
                    }
                }
            }
        }

        token = SDL_strtok_r(NULL, "\r\n", &saveptr);
    }
    SDL_free(str);
    GlobalUnlock(hMem);

    if (!SetClipboardData(CF_HDROP, hMem)) {
        GlobalFree(hMem);
        WIN_SetError("Couldn't set clipboard data");
        return false;
    }

    return true;
}

static bool WIN_SetClipboardImage(SDL_VideoDevice *_this, const char *mime_type)
{
    UINT format = 0;
    HANDLE hMem = NULL;
    size_t clipboard_data_size;
    const void *clipboard_data;
    bool result = true;

    clipboard_data = _this->clipboard_callback(_this->clipboard_userdata, mime_type, &clipboard_data_size);
    if (clipboard_data && clipboard_data_size > 0) {
        if (SDL_strcmp(mime_type, "image/bmp") == 0) {
            hMem = WIN_ConvertBMPtoDIB(clipboard_data, clipboard_data_size, &format);
        } else if (SDL_strcmp(mime_type, "image/png") == 0) {
            format = GetClipboardFormatPNG();
            hMem = GlobalAlloc(GMEM_MOVEABLE, clipboard_data_size);
            if (hMem) {
                LPVOID dst = GlobalLock(hMem);
                if (dst) {
                    SDL_memcpy(dst, clipboard_data, clipboard_data_size);
                    GlobalUnlock(hMem);
                } else {
                    result = WIN_SetError("GlobalLock()");
                    GlobalFree(hMem);
                    hMem = NULL;
                }
            } else {
                result = SDL_OutOfMemory();
            }
        } else {
            result = SDL_SetError("Unknown image format");
        }
        if (hMem) {
            // Save the image to the clipboard
            if (!SetClipboardData(format, hMem)) {
                GlobalFree(hMem);
                result = WIN_SetError("Couldn't set clipboard data");
            }
        } else {
            // WIN_ConvertBMPtoDIB() set the error
            result = false;
        }
    }
    return result;
}

static bool WIN_SetClipboardText(SDL_VideoDevice *_this, const char *mime_type)
{
    HANDLE hMem;
    size_t clipboard_data_size;
    const void *clipboard_data;
    bool result = true;

    clipboard_data = _this->clipboard_callback(_this->clipboard_userdata, mime_type, &clipboard_data_size);
    if (clipboard_data && clipboard_data_size > 0) {
        SIZE_T i, size;
        LPWSTR tstr = (WCHAR *)SDL_iconv_string("UTF-16LE", "UTF-8", (const char *)clipboard_data, clipboard_data_size);
        if (!tstr) {
            return SDL_SetError("Couldn't convert text from UTF-8");
        }

        // Find out the size of the data
        for (size = 0, i = 0; tstr[i]; ++i, ++size) {
            if (tstr[i] == '\n' && (i == 0 || tstr[i - 1] != '\r')) {
                // We're going to insert a carriage return
                ++size;
            }
        }
        size = (size + 1) * sizeof(*tstr);

        // Save the data to the clipboard
        hMem = GlobalAlloc(GMEM_MOVEABLE, size);
        if (hMem) {
            LPWSTR dst = (LPWSTR)GlobalLock(hMem);
            if (dst) {
                // Copy the text over, adding carriage returns as necessary
                for (i = 0; tstr[i]; ++i) {
                    if (tstr[i] == '\n' && (i == 0 || tstr[i - 1] != '\r')) {
                        *dst++ = '\r';
                    }
                    *dst++ = tstr[i];
                }
                *dst = 0;
                GlobalUnlock(hMem);
                if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
                    GlobalFree(hMem);
                    result = WIN_SetError("Couldn't set clipboard data");
                }
            } else {
                GlobalFree(hMem);
                result = WIN_SetError("GlobalLock()");
            }
        } else {
            result = SDL_OutOfMemory();
        }
        SDL_free(tstr);
    }
    return result;
}

bool WIN_SetClipboardData(SDL_VideoDevice *_this)
{
    SDL_VideoData *data = _this->internal;
    size_t i;
    bool result = true;

    /* I investigated delayed clipboard rendering, and at least with text and image
     * formats you have to use an output window, not SDL_HelperWindow, and the system
     * requests them being rendered immediately, so there isn't any benefit.
     */

    if (WIN_OpenClipboard(_this)) {
        EmptyClipboard();

        // Set the clipboard text
        for (i = 0; i < _this->num_clipboard_mime_types; ++i) {
            const char *mime_type = _this->clipboard_mime_types[i];
            if (SDL_strcmp(mime_type, "text/html") == 0) {
                // This is set separately below
                continue;
            }

            bool is_uri_file_list = SDL_strcmp(mime_type, "text/uri-list") == 0;

            /* If a list of URLs is present, try to set CF_HDROP from them.
             * If no "file:/" URLs are present, just treat it as text.
             */
            if (is_uri_file_list) {
                is_uri_file_list = WIN_SetClipboardHDrop(_this);
            }
            if (SDL_IsTextMimeType(mime_type) && !is_uri_file_list) {
                if (!WIN_SetClipboardText(_this, mime_type)) {
                    result = false;
                }
                // Only set the first clipboard text
                break;
            }
        }

        // Set the clipboard HTML
        for (i = 0; i < _this->num_clipboard_mime_types; ++i) {
            if (SDL_strcmp(_this->clipboard_mime_types[i], "text/html") == 0) {
                if (!WIN_SetClipboardHTML(_this)) {
                    result = false;
                }
                break;
            }
        }

        // Set the clipboard image
        for (i = 0; i < _this->num_clipboard_mime_types; ++i) {
            const char *mime_type = _this->clipboard_mime_types[i];

            if (SDL_strcmp(mime_type, "image/bmp") == 0 ||
                SDL_strcmp(mime_type, "image/png") == 0) {
                if (!WIN_SetClipboardImage(_this, mime_type)) {
                    result = false;
                }
                break;
            }
        }

        data->clipboard_count = GetClipboardSequenceNumber();
        WIN_CloseClipboard();
    } else {
        result = WIN_SetError("Couldn't open clipboard");
    }
    return result;
}

void *WIN_GetClipboardData(SDL_VideoDevice *_this, const char *mime_type, size_t *size)
{
    void *data = NULL;

    if (SDL_strcmp(mime_type, "text/uri-list") == 0) {
        if (IsClipboardFormatAvailable(CF_HDROP)) {
            if (WIN_OpenClipboard(_this)) {
                HANDLE hMem = GetClipboardData(CF_HDROP);
                if (hMem) {
                    const size_t hdrop_size = GlobalSize(hMem);
                    data = GlobalLock(hMem);
                    if (data) {
                        data = WIN_ConvertHDropToURI((const DROPFILES *)data, hdrop_size, size);
                        GlobalUnlock(hMem);
                    }
                } else {
                    WIN_SetError("Couldn't get clipboard data");
                }
                WIN_CloseClipboard();
            } else {
                WIN_SetError("Couldn't open clipboard");
            }
        }
    } else if (SDL_strcmp(mime_type, "text/html") == 0) {
        if (IsClipboardFormatAvailable(GetClipboardFormatHTML())) {
            if (WIN_OpenClipboard(_this)) {
                HANDLE hMem = GetClipboardData(GetClipboardFormatHTML());
                if (hMem) {
                    data = WIN_ConvertCFHTMLToHTML(hMem, size);
                } else {
                    WIN_SetError("Couldn't get clipboard data");
                }
                WIN_CloseClipboard();
            } else {
                WIN_SetError("Couldn't open clipboard");
            }
        }
    } else if (SDL_IsTextMimeType(mime_type)) {
        char *text = NULL;

        if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
            if (WIN_OpenClipboard(_this)) {
                HANDLE hMem;
                LPTSTR str;

                hMem = GetClipboardData(CF_UNICODETEXT);
                if (hMem) {
                    str = (LPTSTR)GlobalLock(hMem);
                    if (str) {
                        text = WIN_StringToUTF8W(str);
                        GlobalUnlock(hMem);
                    } else {
                        WIN_SetError("Couldn't lock clipboard data");
                    }
                } else {
                    WIN_SetError("Couldn't get clipboard data");
                }
                WIN_CloseClipboard();
            } else {
                WIN_SetError("Couldn't open clipboard");
            }
        } else if (IsClipboardFormatAvailable(CF_TEXT)) {
            if (WIN_OpenClipboard(_this)) {
                HANDLE hMem;
                LPCSTR str;

                hMem = GetClipboardData(CF_TEXT);
                if (hMem) {
                    str = (LPCSTR)GlobalLock(hMem);
                    if (str) {
                        text = SDL_strdup(str);
                        GlobalUnlock(hMem);
                    } else {
                        WIN_SetError("Couldn't lock clipboard data");
                    }
                } else {
                    WIN_SetError("Couldn't get clipboard data");
                }
                WIN_CloseClipboard();
            } else {
                WIN_SetError("Couldn't open clipboard");
            }
        }
        if (!text) {
            text = SDL_strdup("");
        }
        data = text;
        *size = SDL_strlen(text);
    } else if (SDL_strcmp(mime_type, "image/bmp") == 0) {
        if (IsClipboardFormatAvailable(CF_DIBV5)) {
            if (WIN_OpenClipboard(_this)) {
                HANDLE hMem = GetClipboardData(CF_DIBV5);
                if (hMem) {
                    data = WIN_ConvertDIBtoBMP(hMem, size);
                } else {
                    WIN_SetError("Couldn't get clipboard data");
                }
                WIN_CloseClipboard();
            } else {
                WIN_SetError("Couldn't open clipboard");
            }
        } else if (IsClipboardFormatAvailable(CF_DIB)) {
            if (WIN_OpenClipboard(_this)) {
                HANDLE hMem = GetClipboardData(CF_DIB);
                if (hMem) {
                    data = WIN_ConvertDIBtoBMP(hMem, size);
                } else {
                    WIN_SetError("Couldn't get clipboard data");
                }
                WIN_CloseClipboard();
            } else {
                WIN_SetError("Couldn't open clipboard");
            }
        }

    } else if (SDL_strcmp(mime_type, "image/png") == 0) {
        if (IsClipboardFormatAvailable(GetClipboardFormatPNG())) {
            if (WIN_OpenClipboard(_this)) {
                HANDLE hMem = GetClipboardData(GetClipboardFormatPNG());
                if (hMem) {
                    size_t mem_size = GlobalSize(hMem);
                    void *mem = GlobalLock(hMem);
                    if (mem) {
                        data = SDL_malloc(mem_size);
                        if (data) {
                            SDL_memcpy(data, mem, mem_size);
                            *size = mem_size;
                        }
                        GlobalUnlock(hMem);
                    } else {
                        WIN_SetError("Couldn't lock clipboard data");
                    }
                } else {
                    WIN_SetError("Couldn't get clipboard data");
                }
                WIN_CloseClipboard();
            } else {
                WIN_SetError("Couldn't open clipboard");
            }
        }

    } else {
        data = SDL_GetInternalClipboardData(_this, mime_type, size);
    }
    return data;
}

bool WIN_HasClipboardData(SDL_VideoDevice *_this, const char *mime_type)
{
    if (SDL_strcmp(mime_type, "text/html") == 0) {
        if (IsClipboardFormatAvailable(GetClipboardFormatHTML())) {
            return true;
        }
    } else if (SDL_strcmp(mime_type, "text/uri-list") == 0) {
        if (IsClipboardFormatAvailable(CF_HDROP)) {
            return true;
        }
    } else if (SDL_IsTextMimeType(mime_type)) {
        if (IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_TEXT)) {
            return true;
        }
    } else if (SDL_strcmp(mime_type, "image/bmp") == 0) {
        if (IsClipboardFormatAvailable(CF_DIBV5) || IsClipboardFormatAvailable(CF_DIB)) {
            return true;
        }
    } else if (SDL_strcmp(mime_type, "image/png") == 0) {
        if (IsClipboardFormatAvailable(GetClipboardFormatPNG())) {
            return true;
        }
    }
    return SDL_HasInternalClipboardData(_this, mime_type);
}

static int GetClipboardFormatMimeType(UINT format, char *name)
{
    const char *mime_type = NULL;

    switch (format) {
    case CF_TEXT:
        mime_type = "text/plain";
        break;
    case CF_UNICODETEXT:
        mime_type = "text/plain;charset=utf-8";
        break;
    case CF_DIB:
    case CF_DIBV5:
        mime_type = "image/bmp";
        break;
    case CF_HDROP:
        mime_type = "text/uri-list";
        break;
    default:
        if (format == GetClipboardFormatPNG()) {
            mime_type = "image/png";
        } else if (format == GetClipboardFormatHTML()) {
            mime_type = "text/html";
        }
        break;
    }
    if (mime_type) {
        size_t len = SDL_strlen(mime_type) + 1;
        if (name) {
            SDL_memcpy(name, mime_type, len);
        }
        return (int)len;
    }
    return 0;
}

static char **GetMimeTypes(int *pnformats)
{
    char **new_mime_types = NULL;

    *pnformats = 0;

    if (WIN_OpenClipboard(SDL_GetVideoDevice())) {
        int nformats = 0;
        UINT format = 0;
        int formatsSz = 0;
        bool have_image_bmp = false;
        for ( ; ; ) {
            format = EnumClipboardFormats(format);
            if (!format) {
                break;
            }

#ifdef DEBUG_CLIPBOARD
            char name[128] = { 0 };
            GetClipboardFormatNameA(format, name, sizeof(name));
            SDL_Log("Clipboard format: %d (0x%x), '%s'", format, format, name);
#endif

            if (format == CF_DIB || format == CF_DIBV5) {
                if (have_image_bmp) {
                    // We have already registered this format
                    continue;
                }
                have_image_bmp = true;
            }

            int len = GetClipboardFormatMimeType(format, NULL);
            if (len > 0) {
                ++nformats;
                formatsSz += len;
            }
        }

        have_image_bmp = false;
        new_mime_types = SDL_AllocateTemporaryMemory((nformats + 1) * sizeof(char *) + formatsSz);
        if (new_mime_types) {
            format = 0;
            char *strPtr = (char *)(new_mime_types + nformats + 1);
            int i = 0;
            for ( ; ; ) {
                format = EnumClipboardFormats(format);
                if (!format) {
                    break;
                }

                if (format == CF_DIB || format == CF_DIBV5) {
                    if (have_image_bmp) {
                        // We have already registered this format
                        continue;
                    }
                    have_image_bmp = true;
                }

                int len = GetClipboardFormatMimeType(format, strPtr);
                if (len > 0) {
                    new_mime_types[i++] = strPtr;
                    strPtr += len;
                }
            }

            new_mime_types[nformats] = NULL;
            *pnformats = nformats;
        }
        WIN_CloseClipboard();
    }
    return new_mime_types;
}

void WIN_CheckClipboardUpdate(struct SDL_VideoData *data)
{
    DWORD count = GetClipboardSequenceNumber();
    if (count != data->clipboard_count) {
        if (count) {
            int nformats = 0;
            char **new_mime_types = GetMimeTypes(&nformats);
            if (new_mime_types) {
                SDL_SendClipboardUpdate(false, new_mime_types, nformats);
            }
        }
        data->clipboard_count = count;
    }
}

#endif // SDL_VIDEO_DRIVER_WINDOWS
