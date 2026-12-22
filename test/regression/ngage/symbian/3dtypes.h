/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* 16.16 fixed-point numbers */
#ifndef fake_3dtypes_h_
#define fake_3dtypes_h_

#include <e32std.h>

typedef Sint32 TFixed;

#define Int2Fix(i)  ((TFixed)((Uint32)(i) << 16))
#define Fix2Int(i)  ((i) >> 16)
#define Real2Fix(i) ((TFixed)((i) * 65536.0))

static inline TFixed FixMul(TFixed a, TFixed b)
{
    return (TFixed)(((Sint64)a * b) >> 16);
}

static inline TFixed FixDiv(TFixed a, TFixed b)
{
    return (TFixed)(((Sint64)a * 65536) / b);
}

/* The angle is in degrees */
static inline void FixSinCos(TFixed angle, TFixed &sine, TFixed &cosine)
{
    const double radians = angle / 65536.0 * SDL_PI_D / 180.0;
    sine = Real2Fix(SDL_sin(radians));
    cosine = Real2Fix(SDL_cos(radians));
}

#endif /* fake_3dtypes_h_ */
