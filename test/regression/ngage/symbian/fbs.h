/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Bitmaps and drawing. Everything really draws into the memory of the bitmap. */
#ifndef fake_fbs_h_
#define fake_fbs_h_

#include <e32base.h>

struct TPoint
{
    TPoint() : iX(0), iY(0) {}
    TPoint(TInt aX, TInt aY) : iX(aX), iY(aY) {}

    TInt iX, iY;
};

struct TSize
{
    TSize() : iWidth(0), iHeight(0) {}
    TSize(TInt aWidth, TInt aHeight) : iWidth(aWidth), iHeight(aHeight) {}

    TInt iWidth, iHeight;
};

/* The bottom right corner is not in the rectangle */
struct TRect
{
    TRect() {}
    TRect(TInt aLeft, TInt aTop, TInt aRight, TInt aBottom) : iTl(aLeft, aTop), iBr(aRight, aBottom) {}
    TRect(const TPoint &aPoint, const TSize &aSize) : iTl(aPoint), iBr(aPoint.iX + aSize.iWidth, aPoint.iY + aSize.iHeight) {}

    TPoint iTl, iBr;
};

struct TRgb
{
    TRgb(TUint32 aValue = 0) : iValue(aValue) {} /* 0x00BBGGRR */
    TRgb(TInt aRed, TInt aGreen, TInt aBlue) : iValue((TUint32)(aRed | (aGreen << 8) | (aBlue << 16))) {}

    /* 0x0RGB */
    TUint16 Color4K() const
    {
        return (TUint16)(((iValue & 0xF0) << 4) | ((iValue & 0xF000) >> 8) | ((iValue & 0xF00000) >> 20));
    }

    TUint32 iValue;
};

#define KRgbBlack TRgb(0x000000)
#define KRgbCyan  TRgb(0xFFFF00)
#define KRgbWhite TRgb(0xFFFFFF)

enum TDisplayMode
{
    EColor4K
};

struct CFbsBitmap : public CBase
{
    ~CFbsBitmap() { Reset(); }

    /* In bytes. Lines are aligned to 32 bits. */
    static TInt ScanLineLength(TInt aLength, TDisplayMode aMode) { return ((aLength * 2) + 3) & ~3; }

    TInt Create(const TSize &aSize, TDisplayMode aMode)
    {
        Reset();
        iData = (TUint32 *)calloc(aSize.iHeight, ScanLineLength(aSize.iWidth, aMode));
        if (!iData) {
            return KErrNoMemory;
        }
        iSize = aSize;
        return KErrNone;
    }
    void Reset()
    {
        free(iData);
        iData = NULL;
        iSize = TSize();
    }
    TUint32 *DataAddress() const { return iData; }
    TSize SizeInPixels() const { return iSize; }

    TUint16 *FakePixel(TInt aX, TInt aY) const
    {
        if (aX < 0 || aY < 0 || aX >= iSize.iWidth || aY >= iSize.iHeight) {
            return NULL;
        }
        return (TUint16 *)iData + aY * (ScanLineLength(iSize.iWidth, EColor4K) / 2) + aX;
    }

    TUint32 *iData;
    TSize iSize;
};

struct CFbsDevice : public CBase
{
    CFbsBitmap *iBitmap;
};

struct CFbsBitmapDevice : public CFbsDevice
{
    static CFbsBitmapDevice *NewL(CFbsBitmap *aBitmap)
    {
        CFbsBitmapDevice *device = new (ELeave) CFbsBitmapDevice;
        device->iBitmap = aBitmap;
        return device;
    }
};

struct CFont : public CBase
{
    TInt HeightInPixels() const { return 12; }
};

struct CGraphicsContext : public CBase
{
    enum TBrushStyle
    {
        ENullBrush,
        ESolidBrush
    };
    enum TPenStyle
    {
        ENullPen,
        ESolidPen
    };
};

struct CFbsBitGc : public CGraphicsContext
{
    static CFbsBitGc *NewL() { return new (ELeave) CFbsBitGc; }

    void Activate(CFbsDevice *aDevice)
    {
        iBitmap = aDevice->iBitmap;
        iClip = TRect(TPoint(0, 0), iBitmap->SizeInPixels());
    }
    void SetClippingRect(const TRect &aRect) { iClip = aRect; }
    void SetPenStyle(TPenStyle aStyle) { iPenStyle = aStyle; }
    void SetPenColor(const TRgb &aColor) { iPenColor = aColor; }
    void SetBrushStyle(TBrushStyle aStyle) { iBrushStyle = aStyle; }
    void SetBrushColor(const TRgb &aColor) { iBrushColor = aColor; }

    void Clear() { FakeFill(TRect(TPoint(0, 0), iBitmap->SizeInPixels()), iBrushColor); }
    void Plot(const TPoint &aPoint) { FakePlot(aPoint.iX, aPoint.iY, iPenColor.Color4K()); }
    void DrawRect(const TRect &aRect)
    {
        if (iBrushStyle == ESolidBrush) {
            FakeFill(aRect, iBrushColor);
        }
        if (iPenStyle == ESolidPen) {
            FakeFill(TRect(aRect.iTl.iX, aRect.iTl.iY, aRect.iBr.iX, aRect.iTl.iY + 1), iPenColor);
            FakeFill(TRect(aRect.iTl.iX, aRect.iBr.iY - 1, aRect.iBr.iX, aRect.iBr.iY), iPenColor);
            FakeFill(TRect(aRect.iTl.iX, aRect.iTl.iY, aRect.iTl.iX + 1, aRect.iBr.iY), iPenColor);
            FakeFill(TRect(aRect.iBr.iX - 1, aRect.iTl.iY, aRect.iBr.iX, aRect.iBr.iY), iPenColor);
        }
    }
    /* The last pixel of a line isn't drawn */
    void DrawLine(const TPoint &aStart, const TPoint &aEnd)
    {
        const TInt width = aEnd.iX - aStart.iX;
        const TInt height = aEnd.iY - aStart.iY;
        const TInt length = SDL_max(SDL_abs(width), SDL_abs(height));

        if (iPenStyle == ESolidPen) {
            for (TInt i = 0; i < length; ++i) {
                FakePlot(aStart.iX + width * i / length, aStart.iY + height * i / length, iPenColor.Color4K());
            }
        }
    }
    void BitBlt(const TPoint &aPoint, const CFbsBitmap *aBitmap, const TRect &aSource)
    {
        for (TInt y = aSource.iTl.iY; y < aSource.iBr.iY; ++y) {
            for (TInt x = aSource.iTl.iX; x < aSource.iBr.iX; ++x) {
                const TUint16 *pixel = aBitmap->FakePixel(x, y);
                if (pixel) {
                    FakePlot(aPoint.iX + x - aSource.iTl.iX, aPoint.iY + y - aSource.iTl.iY, *pixel);
                }
            }
        }
    }

    void UseFont(const CFont *aFont) {}
    void DiscardFont() {}
    template <class T> void DrawText(const T &aText, const TPoint &aPoint) {}

    void FakePlot(TInt aX, TInt aY, TUint16 aPixel)
    {
        TUint16 *pixel = iBitmap->FakePixel(aX, aY);
        if (pixel && aX >= iClip.iTl.iX && aY >= iClip.iTl.iY && aX < iClip.iBr.iX && aY < iClip.iBr.iY) {
            *pixel = aPixel;
        }
    }
    void FakeFill(const TRect &aRect, const TRgb &aColor)
    {
        for (TInt y = aRect.iTl.iY; y < aRect.iBr.iY; ++y) {
            for (TInt x = aRect.iTl.iX; x < aRect.iBr.iX; ++x) {
                FakePlot(x, y, aColor.Color4K());
            }
        }
    }

    CFbsBitmap *iBitmap;
    TRect iClip;
    TPenStyle iPenStyle;
    TRgb iPenColor;
    TBrushStyle iBrushStyle;
    TRgb iBrushColor;
};

#endif /* fake_fbs_h_ */
