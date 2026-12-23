/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The functions of libunwind that SDL_test_memory.c uses, without unw_get_proc_name_by_ip(), which older
 * versions and the libunwind of LLVM don't have. Every call stack has the four functions in fake_frames.
 */
#ifndef fake_libunwind_h_
#define fake_libunwind_h_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define UNW_ENOINFO 10

typedef uintptr_t unw_word_t;
typedef int unw_regnum_t;

typedef struct
{
    int unused;
} unw_context_t;

typedef struct
{
    int frame;
} unw_cursor_t;

enum
{
    UNW_REG_IP
};

static const struct
{
    const char *name;   /* NULL if the function has no symbol */
    unw_word_t address;
} fake_frames[] = {
    { "tracker", 0x1000 },
    { "allocate", 0x2000 },
    { NULL, 0x3000 },
    { "caller", 0x4000 }
};

static inline int unw_getcontext(unw_context_t *context)
{
    context->unused = 0;
    return 0;
}

static inline int unw_init_local(unw_cursor_t *cursor, unw_context_t *context)
{
    (void)context;
    cursor->frame = -1;
    return 0;
}

static inline int unw_step(unw_cursor_t *cursor)
{
    ++cursor->frame;
    return cursor->frame < (int)(sizeof(fake_frames) / sizeof(fake_frames[0]));
}

static inline int unw_get_reg(unw_cursor_t *cursor, unw_regnum_t reg, unw_word_t *value)
{
    (void)reg;
    *value = fake_frames[cursor->frame].address + 0x10;
    return 0;
}

static inline int unw_get_proc_name(unw_cursor_t *cursor, char *name, size_t size, unw_word_t *offset)
{
    const char *symbol = fake_frames[cursor->frame].name;
    if (!symbol || strlen(symbol) >= size) {
        return -UNW_ENOINFO;
    }
    strcpy(name, symbol);
    *offset = 0x10;
    return 0;
}

#endif /* fake_libunwind_h_ */
