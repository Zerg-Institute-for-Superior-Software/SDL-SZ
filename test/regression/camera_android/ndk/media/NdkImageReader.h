/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#ifndef fake_NdkImageReader_h_
#define fake_NdkImageReader_h_

#include "NdkImage.h"

typedef struct AImageReader AImageReader;

typedef void (*AImageReader_ImageCallback)(void *context, AImageReader *reader);

typedef struct AImageReader_ImageListener
{
    void *context;
    AImageReader_ImageCallback onImageAvailable;
} AImageReader_ImageListener;

#endif /* fake_NdkImageReader_h_ */
