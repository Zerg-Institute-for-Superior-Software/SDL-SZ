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
#include "SDL_internal.h"

#ifdef SDL_VIDEO_DRIVER_EMSCRIPTEN

#include <emscripten/emscripten.h>

#include "SDL_emscriptenvideo.h"
#include "SDL_emscriptenclipboard.h"
#include "../SDL_clipboard_c.h"
#include "../../events/SDL_events_c.h"
#include "../../events/SDL_clipboardevents_c.h"

EM_JS_DEPS(sdlclipboard, "$stringToUTF8,$lengthBytesUTF8,$UTF8ToString");

void Emscripten_InitClipboard(SDL_VideoDevice *device)
{
    (void)device;

    MAIN_THREAD_EM_ASM({
        if (typeof Module['SDL3'] === 'undefined') {
            Module['SDL3'] = {};
        }

        const SDL3 = Module['SDL3'];
        const cb = {};
        cb.active = true;
        cb.contents = Object.create(null);
        cb.pending_contents = null;
        cb.pending_mime_list = null;
        cb.polling_id = -1;
        cb.generation = 0;
        cb.dirty = 0;
        cb.prepared = false;
        cb.eventHandlerClipboardChange = undefined;

        const contentsEqual = function(a, b) {
            const keysA = Object.keys(a);
            const keysB = Object.keys(b);
            if (keysA.length !== keysB.length) {
                return false;
            }
            for (let i = 0; i < keysA.length; ++i) {
                const k = keysA[i];
                const va = a[k];
                const vb = b[k];
                if (!(va instanceof Uint8Array) || !(vb instanceof Uint8Array)) {
                    return false;
                }
                if (va.byteLength !== vb.byteLength) {
                    return false;
                }
                for (let j = 0; j < va.byteLength; ++j) {
                    if (va[j] !== vb[j]) {
                        return false;
                    }
                }
            }
            return true;
        };

        // Defer touching navigator.clipboard until the application queries it so we do not
        // spuriously trigger browser clipboard permission prompts or background polling.
        cb.prepare = function() {
            if (cb.prepared || !cb.active) {
                return;
            }
            cb.prepared = true;

            if (typeof navigator === 'undefined' || !navigator.clipboard || typeof navigator.clipboard.read !== 'function') {
                return;
            }

            cb.refresh = function() {
                if (!cb.active || typeof navigator === 'undefined' || !navigator.clipboard || typeof navigator.clipboard.read !== 'function') {
                    return;
                }
                const gen = ++cb.generation;
                navigator.clipboard.read().then((clipboardItems) => {
                    if (!cb.active || gen !== cb.generation) {
                        return;
                    }
                    const nextContents = Object.create(null);
                    const tasks = [];
                    for (const clipboardItem of clipboardItems) {
                        for (const mimeType of clipboardItem.types) {
                            const capturedMime = mimeType;
                            tasks.push(
                                clipboardItem.getType(capturedMime).then((blob) => blob.arrayBuffer()).then((buffer) => {
                                    nextContents[capturedMime] = new Uint8Array(buffer);
                                }).catch(() => {
                                    // Ignore individual MIME read rejections.
                                })
                            );
                        }
                    }
                    return Promise.all(tasks).then(() => {
                        if (!cb.active || gen !== cb.generation) {
                            return;
                        }
                        if (!contentsEqual(cb.contents, nextContents)) {
                            cb.contents = nextContents;
                            cb.dirty = 1;
                        }
                    });
                }).catch(() => {
                    // Permission denied, document unfocused, or insecure context.
                });
            };

            cb.refresh();

            if ('onclipboardchange' in navigator.clipboard && typeof navigator.clipboard.addEventListener === 'function') {
                cb.eventHandlerClipboardChange = function() {
                    cb.refresh();
                };
                navigator.clipboard.addEventListener('clipboardchange', cb.eventHandlerClipboardChange);
            } else if (typeof setInterval === 'function') {
                cb.polling_id = setInterval(cb.refresh, 1000);
            }
        };

        SDL3.clipboard = cb;
    });
}

const char *const *Emscripten_GetTextMimeTypes(SDL_VideoDevice *device, size_t *num_mime_types)
{
    static const char *const text_plain[] = { "text/plain", "text/plain;charset=utf-8" };
    (void)device;
    *num_mime_types = SDL_arraysize(text_plain);
    return text_plain;
}

bool Emscripten_SetClipboardData(SDL_VideoDevice *device)
{
    if (!device) {
        return SDL_InvalidParamError("device");
    }

    MAIN_THREAD_EM_ASM({
        const SDL3 = Module['SDL3'];
        if (!SDL3 || !SDL3.clipboard) {
            return;
        }
        SDL3.clipboard.generation += 1;
        SDL3.clipboard.dirty = 0;
        SDL3.clipboard.contents = Object.create(null);
        SDL3.clipboard.pending_contents = Object.create(null);
    });

    size_t staged_count = 0;
    bool overflow_oom = false;
    for (size_t i = 0; i < device->num_clipboard_mime_types; ++i) {
        const char *mime_type = device->clipboard_mime_types[i];
        if (!mime_type || !device->clipboard_callback) {
            continue;
        }
        size_t clipboard_data_size = 0;
        const void *clipboard_data = device->clipboard_callback(device->clipboard_userdata, mime_type, &clipboard_data_size);
        if (clipboard_data && clipboard_data_size > 0) {
            if (clipboard_data_size > (size_t)0x7FFFFFFF) {
                overflow_oom = true;
                break;
            }
            MAIN_THREAD_EM_ASM({
                const SDL3 = Module['SDL3'];
                if (!SDL3 || !SDL3.clipboard || !SDL3.clipboard.pending_contents) {
                    return;
                }
                const mimeType = UTF8ToString($0);
                const ptr = (typeof $1 === 'bigint') ? Number($1) : ($1 >>> 0);
                const len = Number($2);
                const heapU8 = (typeof HEAPU8 !== 'undefined') ? HEAPU8 : Module.HEAPU8;
                // slice() allocates an independent non-SharedArrayBuffer copy safe for Blob & pthreads.
                const ui8array = heapU8.slice(ptr, ptr + len);
                SDL3.clipboard.contents[mimeType] = ui8array;
                if (typeof Blob !== 'undefined') {
                    SDL3.clipboard.pending_contents[mimeType] = new Blob([ui8array], { type: mimeType });
                }
            }, mime_type, clipboard_data, (int)clipboard_data_size);
            ++staged_count;
        }
    }

    const int commit_mode = overflow_oom ? -1 : (staged_count > 0 ? 1 : 0);
    MAIN_THREAD_EM_ASM({
        const SDL3 = Module['SDL3'];
        if (!SDL3 || !SDL3.clipboard) {
            return;
        }
        const pending = SDL3.clipboard.pending_contents;
        SDL3.clipboard.pending_contents = null;
        if ($0 < 0) {
            SDL3.clipboard.contents = Object.create(null);
            return;
        }
        if (!pending || $0 === 0) {
            return;
        }
        if (typeof navigator !== 'undefined' && navigator.clipboard &&
            typeof navigator.clipboard.write === 'function' &&
            typeof ClipboardItem !== 'undefined') {
            try {
                const clipboardItem = new ClipboardItem(pending);
                navigator.clipboard.write([clipboardItem]).catch(() => {
                    // Browser rejected async write (e.g., missing user gesture or unsupported MIME).
                });
            } catch (e) {
                // Ignore unsupported MIME types for ClipboardItem.
            }
        }
    }, commit_mode);

    if (overflow_oom) {
        return SDL_OutOfMemory();
    }

    return true;
}

void *Emscripten_GetClipboardData(SDL_VideoDevice *device, const char *mime_type, size_t *length)
{
    if (!device || !mime_type || !length) {
        return NULL;
    }

    *length = 0;

    if (!Emscripten_HasClipboardData(device, mime_type)) {
        return NULL;
    }

    const int raw_len = MAIN_THREAD_EM_ASM_INT({
        const SDL3 = Module['SDL3'];
        if (!SDL3 || !SDL3.clipboard || !SDL3.clipboard.contents) {
            return -1;
        }
        const entry = SDL3.clipboard.contents[UTF8ToString($0)];
        if (!(entry instanceof Uint8Array)) {
            return -1;
        }
        if (entry.byteLength > 0x7FFFFFFF) {
            return -1;
        }
        return entry.byteLength;
    }, mime_type);

    if (raw_len < 0) {
        return NULL;
    }

    const size_t buflen = (size_t)raw_len;
    if (buflen > SDL_SIZE_MAX - 1) {
        SDL_OutOfMemory();
        return NULL;
    }

    void *retval = SDL_malloc(buflen + 1);
    if (!retval) {
        return NULL;
    }

    if (buflen > 0) {
        const int copied = MAIN_THREAD_EM_ASM_INT({
            const SDL3 = Module['SDL3'];
            if (!SDL3 || !SDL3.clipboard || !SDL3.clipboard.contents) {
                return 0;
            }
            const entry = SDL3.clipboard.contents[UTF8ToString($0)];
            const expectedLen = Number($2);
            if (!(entry instanceof Uint8Array) || entry.byteLength !== expectedLen) {
                return 0;
            }
            const heapU8 = (typeof HEAPU8 !== 'undefined') ? HEAPU8 : Module.HEAPU8;
            const ptr = (typeof $1 === 'bigint') ? Number($1) : ($1 >>> 0);
            heapU8.set(entry, ptr);
            return 1;
        }, mime_type, retval, (int)buflen);

        if (!copied) {
            SDL_free(retval);
            return NULL;
        }
    }

    ((char *)retval)[buflen] = '\0';
    *length = buflen;
    return retval;
}

bool Emscripten_HasClipboardData(SDL_VideoDevice *device, const char *mime_type)
{
    (void)device;
    if (!mime_type) {
        return false;
    }

    return MAIN_THREAD_EM_ASM_INT({
        const SDL3 = Module['SDL3'];
        if (!SDL3 || !SDL3.clipboard) {
            return 0;
        }
        SDL3.clipboard.prepare();
        const entry = SDL3.clipboard.contents[UTF8ToString($0)];
        return (entry instanceof Uint8Array) ? 1 : 0;
    }, mime_type) != 0;
}

void Emscripten_PumpClipboardEvents(SDL_VideoDevice *device)
{
    (void)device;

    const int count = MAIN_THREAD_EM_ASM_INT({
        const SDL3 = Module['SDL3'];
        if (!SDL3 || !SDL3.clipboard || !SDL3.clipboard.dirty) {
            return -1;
        }
        SDL3.clipboard.dirty = 0;
        const keys = Object.keys(SDL3.clipboard.contents);
        SDL3.clipboard.pending_mime_list = keys;
        return keys.length;
    });

    if (count < 0) {
        return;
    }

    if (count == 0) {
        MAIN_THREAD_EM_ASM({
            const SDL3 = Module['SDL3'];
            if (SDL3 && SDL3.clipboard) {
                SDL3.clipboard.pending_mime_list = null;
            }
        });
        char **empty_mimes = SDL_CopyClipboardMimeTypes(NULL, 0, true);
        SDL_SendClipboardUpdate(false, empty_mimes, 0);
        return;
    }

    char **raw_types = (char **)SDL_calloc((size_t)count, sizeof(char *));
    if (!raw_types) {
        MAIN_THREAD_EM_ASM({
            const SDL3 = Module['SDL3'];
            if (SDL3 && SDL3.clipboard) {
                SDL3.clipboard.pending_mime_list = null;
            }
        });
        return;
    }

    size_t valid_count = 0;
    for (int i = 0; i < count; ++i) {
        const int byte_len = MAIN_THREAD_EM_ASM_INT({
            const SDL3 = Module['SDL3'];
            if (!SDL3 || !SDL3.clipboard || !SDL3.clipboard.pending_mime_list) {
                return -1;
            }
            const s = SDL3.clipboard.pending_mime_list[$0];
            return (typeof s === 'string') ? lengthBytesUTF8(s) : -1;
        }, i);

        if (byte_len < 0 || byte_len >= SDL_MAX_SINT32) {
            continue;
        }

        char *buf = (char *)SDL_malloc((size_t)byte_len + 1);
        if (!buf) {
            break;
        }

        MAIN_THREAD_EM_ASM({
            const SDL3 = Module['SDL3'];
            const s = SDL3.clipboard.pending_mime_list[$0];
            const ptr = (typeof $1 === 'bigint') ? Number($1) : ($1 >>> 0);
            stringToUTF8(s, ptr, Number($2));
        }, i, buf, byte_len + 1);

        raw_types[valid_count++] = buf;
    }

    MAIN_THREAD_EM_ASM({
        const SDL3 = Module['SDL3'];
        if (SDL3 && SDL3.clipboard) {
            SDL3.clipboard.pending_mime_list = null;
        }
    });

    if (valid_count == 0) {
        SDL_free(raw_types);
        return;
    }

    char **mime_types_copy = SDL_CopyClipboardMimeTypes((const char *const *)raw_types, valid_count, true);
    for (size_t i = 0; i < valid_count; ++i) {
        SDL_free(raw_types[i]);
    }
    SDL_free(raw_types);

    if (mime_types_copy) {
        SDL_SendClipboardUpdate(false, mime_types_copy, valid_count);
    }
}

void Emscripten_QuitClipboard(SDL_VideoDevice *device)
{
    (void)device;

    MAIN_THREAD_EM_ASM({
        const SDL3 = Module['SDL3'];
        if (!SDL3 || !SDL3.clipboard) {
            return;
        }
        SDL3.clipboard.active = false;
        SDL3.clipboard.generation += 1;
        if (SDL3.clipboard.eventHandlerClipboardChange !== undefined) {
            if (typeof navigator !== 'undefined' && navigator.clipboard && typeof navigator.clipboard.removeEventListener === 'function') {
                navigator.clipboard.removeEventListener('clipboardchange', SDL3.clipboard.eventHandlerClipboardChange);
            }
            SDL3.clipboard.eventHandlerClipboardChange = undefined;
        }
        if (SDL3.clipboard.polling_id !== -1) {
            if (typeof clearInterval === 'function') {
                clearInterval(SDL3.clipboard.polling_id);
            }
            SDL3.clipboard.polling_id = -1;
        }
        SDL3.clipboard = undefined;
    });
}

#endif // SDL_VIDEO_DRIVER_EMSCRIPTEN
