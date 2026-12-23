/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The back buffer from the N-Gage SDK */
#ifndef fake_NRenderer_h_
#define fake_NRenderer_h_

#include <w32std.h>

class CNRenderer : public CBase
{
public:
    static CNRenderer *NewL()
    {
        CNRenderer *renderer = new (ELeave) CNRenderer;
        CFbsBitmapDevice *device = CFbsBitmapDevice::NewL(&renderer->iBitmap);

        User::LeaveIfError(renderer->iBitmap.Create(TSize(176, 208), EColor4K));
        renderer->iGc.Activate(device);
        delete device;
        return renderer;
    }
    CFbsBitGc *Gc() { return &iGc; }
    CFbsBitmap *Bitmap() { return &iBitmap; }
    void Flip(CDirectScreenAccess *aScreen) {}
    void SetCurrentColor(TUint32 aColor) {}

private:
    CFbsBitmap iBitmap;
    CFbsBitGc iGc;
};

#endif /* fake_NRenderer_h_ */
