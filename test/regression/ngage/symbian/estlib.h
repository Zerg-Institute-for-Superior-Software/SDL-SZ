/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The start of the C library */
#ifndef fake_estlib_h_
#define fake_estlib_h_

#include <e32std.h>

static inline TInt SpawnPosixServerThread(void)
{
    return KErrNone;
}

static inline void __crt0(int &argc, char **&argv, char **&envp)
{
}

#endif /* fake_estlib_h_ */
