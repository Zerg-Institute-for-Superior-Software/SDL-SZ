/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of Haiku's kernel kit that the test needs */
#ifndef fake_haiku_os_h_
#define fake_haiku_os_h_

#include <stdint.h>

#define B_OK        0
#define B_PAGE_SIZE 4096

typedef int32_t status_t;

typedef struct
{
    uint64_t max_pages;     /* total number of accessible pages */
    uint64_t ignored_pages; /* number of inaccessible pages */
} system_info;

extern status_t get_system_info(system_info *info);

#endif /* fake_haiku_os_h_ */
