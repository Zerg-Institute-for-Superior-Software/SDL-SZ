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
#include "joystick/hidapi/SDL_report_descriptor.c"

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size);

static SDL_malloc_func g_orig_malloc;
static SDL_calloc_func g_orig_calloc;
static SDL_realloc_func g_orig_realloc;
static SDL_free_func g_orig_free;

#define FUZZ_HID_MAX_ALLOC (256u * 1024u)

static void *SDLCALL fuzz_limited_realloc(void *mem, size_t size)
{
    if (size > FUZZ_HID_MAX_ALLOC) {
        return NULL;
    }
    return g_orig_realloc(mem, size);
}

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size)
{
    if (!data || size == 0 || size > 32768u) {
        return 0;
    }

    SDL_GetMemoryFunctions(&g_orig_malloc, &g_orig_calloc, &g_orig_realloc, &g_orig_free);
    SDL_SetMemoryFunctions(g_orig_malloc, g_orig_calloc, fuzz_limited_realloc, g_orig_free);

    SDL_ReportDescriptor *desc = SDL_ParseReportDescriptor(data, size);

    SDL_SetMemoryFunctions(g_orig_malloc, g_orig_calloc, g_orig_realloc, g_orig_free);

    if (desc) {
        /* Exercise descriptor field queries and bitfield extraction */
        for (int i = 0; i < desc->field_count && i < 16; ++i) {
            const Uint16 page = (Uint16)(desc->fields[i].usage >> 16);
            const Uint16 usage = (Uint16)(desc->fields[i].usage & 0xFFFFu);
            Uint32 extracted = 0;
            (void)SDL_DescriptorHasUsage(desc, page, usage);
            (void)SDL_ReadReportData(data, size, desc->fields[i].bit_offset, desc->fields[i].bit_size, &extracted);
        }
        /* Exercise collection usage queries */
        for (int i = 0; i < desc->collection_count && i < 16; ++i) {
            const Uint16 page = (Uint16)(desc->collections[i].usage >> 16);
            const Uint16 usage = (Uint16)(desc->collections[i].usage & 0xFFFFu);
            (void)SDL_DescriptorHasCollectionUsage(desc, page, usage, desc->collections[i].type);
        }
        if (size >= 4u) {
            const Uint16 probe_page = (Uint16)(((Uint16)data[0] << 8) | data[1]);
            const Uint16 probe_usage = (Uint16)(((Uint16)data[2] << 8) | data[3]);
            (void)SDL_DescriptorHasUsage(desc, probe_page, probe_usage);
            (void)SDL_DescriptorHasCollectionUsage(desc, probe_page, probe_usage, data[0]);
        }
        SDL_DestroyDescriptor(desc);
    }

    return 0;
}
