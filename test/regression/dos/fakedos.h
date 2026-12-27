/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A minimal PC to run SDL's DOS code on: physical memory, conventional memory allocation and interrupt
 * vectors. The tests add the hardware that they need with inportb(), outportb() and __dpmi_int().
 *
 * Include this after SDL_internal.h and before any source file from a "dos" directory.
 */
#ifndef fakedos_h_
#define fakedos_h_

#include <limits.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <sys/farptr.h>
#include <sys/nearptr.h>

#define SDL_PLATFORM_DOS 1

unsigned char fake_memory[FAKE_MEMORY_SIZE];

/* Privileged instructions. This replaces inline assembly in everything that is included from here on. */
static void FakeInstruction(const char *code)
{
    if (strncmp(code, "hlt", 3) == 0) {
        printf("deadlock: waiting for an interrupt, but none can happen\n");
        fflush(stdout);
        _Exit(1);
    }
}
/* Simulate the DOS pause instruction even when the host uses another assembly dialect. */
#undef SDL_CPUPauseInstruction
#define SDL_CPUPauseInstruction() FakeInstruction("pause\n")
#define __asm__
#define __volatile__(code) FakeInstruction(code)

unsigned char _farpeekb(unsigned short selector, unsigned long offset)
{
    return fake_memory[offset];
}

unsigned short _farpeekw(unsigned short selector, unsigned long offset)
{
    return (unsigned short)(fake_memory[offset] | (fake_memory[offset + 1] << 8));
}

unsigned long _farpeekl(unsigned short selector, unsigned long offset)
{
    return _farpeekw(selector, offset) | ((unsigned long)_farpeekw(selector, offset + 2) << 16);
}

int _go32_dpmi_lock_code(void *address, unsigned long size)
{
    return 0;
}

int _go32_dpmi_lock_data(void *address, unsigned long size)
{
    return 0;
}

/* Conventional memory from 64 KB to 640 KB, freed when nothing is in use anymore */
static unsigned long fake_dos_memory_top = 0x1000;
static int fake_dos_memory_blocks = 0;

int _go32_dpmi_allocate_dos_memory(_go32_dpmi_seginfo *info)
{
    if (info->size > 0xA000 - fake_dos_memory_top) {
        return -1;
    }
    info->rm_segment = (unsigned short)fake_dos_memory_top;
    fake_dos_memory_top += info->size;
    ++fake_dos_memory_blocks;
    return 0;
}

int _go32_dpmi_free_dos_memory(_go32_dpmi_seginfo *info)
{
    if (--fake_dos_memory_blocks == 0) {
        fake_dos_memory_top = 0x1000;
    }
    return 0;
}

static bool fake_vector_hooked[256];

int _go32_dpmi_get_protected_mode_interrupt_vector(int vector, _go32_dpmi_seginfo *info)
{
    return 0;
}

int _go32_dpmi_set_protected_mode_interrupt_vector(int vector, _go32_dpmi_seginfo *info)
{
    fake_vector_hooked[vector] = false;
    return 0;
}

int _go32_dpmi_chain_protected_mode_interrupt_vector(int vector, _go32_dpmi_seginfo *info)
{
    fake_vector_hooked[vector] = true;
    return 0;
}

#include "../../../src/core/dos/SDL_dos.c"

#endif /* fakedos_h_ */
