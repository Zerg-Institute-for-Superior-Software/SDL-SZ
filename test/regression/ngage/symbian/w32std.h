/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A window server that shows nothing and has no events */
#ifndef fake_w32std_h_
#define fake_w32std_h_

#include <fbs.h>

enum TStdScanCode
{
    EStdKeyBackspace = 0x01,
    EStdKeyLeftArrow = 0x0E,
    EStdKeyRightArrow = 0x0F,
    EStdKeyUpArrow = 0x10,
    EStdKeyDownArrow = 0x11,
    EStdKeyHash = 0x7F,
    EStdKeyDevice0 = 0xA4,
    EStdKeyDevice1 = 0xA5,
    EStdKeyDevice3 = 0xA7,
    EStdKeyApplication0 = 0xB4,
    EStdKeyApplication1 = 0xB5
};

enum TEventCode
{
    EEventNull,
    EEventKeyUp,
    EEventKeyDown,
    EEventFocusLost,
    EEventFocusGained
};

struct TKeyEvent
{
    TUint iCode;
    TInt iScanCode;
};

class TWsEvent
{
public:
    TInt Type() const { return EEventNull; }
    TKeyEvent *Key() const { return NULL; }
};

class TRawEvent
{
public:
    enum TType
    {
        ENone
    };
    void Set(TType aType) {}
};

class RWsSession
{
public:
    TInt Connect() { return KErrNone; }
    void EventReady(TRequestStatus *aStatus) { *aStatus = KRequestPending; }
    void GetEvent(TWsEvent &aEvent) {}
    void SimulateRawEvent(TRawEvent aEvent) {}
};

class RWindowGroup
{
public:
    RWindowGroup() {}
    explicit RWindowGroup(RWsSession &aSession) {}
    TInt Construct(TUint32 aHandle) { return KErrNone; }
    void SetOrdinalPosition(TInt aPosition) {}
    template <class T> void SetName(const T &aName) {}
    TInt Identifier() const { return 1; }
};

class RWindow
{
public:
    RWindow() {}
    explicit RWindow(RWsSession &aSession) {}
    TInt Construct(const RWindowGroup &aParent, TUint32 aHandle) { return KErrNone; }
    void SetBackgroundColor(const TRgb &aColor) {}
    void SetRequiredDisplayMode(TDisplayMode aMode) {}
    void Activate() {}
    void SetSize(const TSize &aSize) {}
    void SetVisible(TBool aState) {}
};

class TFontSpec
{
public:
    TFontSpec(const TPtrC &aName, TInt aHeight) {}
};

class CWsScreenDevice : public CBase
{
public:
    explicit CWsScreenDevice(RWsSession &aSession) {}
    TInt Construct() { return KErrNone; }
    TSize SizeInPixels() const { return TSize(176, 208); }
    TInt GetNearestFontInTwips(CFont *&aFont, const TFontSpec &aSpec)
    {
        static CFont font;
        aFont = &font;
        return KErrNone;
    }
    void SetAutoUpdate(TBool aAutoUpdate) {}
};

class RDirectScreenAccess
{
public:
    enum TTerminationReasons
    {
        ETerminateCancel
    };
};

class MDirectScreenAccess
{
public:
    virtual void Restart(RDirectScreenAccess::TTerminationReasons aReason) = 0;
    virtual void AbortNow(RDirectScreenAccess::TTerminationReasons aReason) = 0;
};

class CDirectScreenAccess : public CBase
{
public:
    static CDirectScreenAccess *NewL(RWsSession &aSession, CWsScreenDevice &aDevice, RWindow &aWindow, MDirectScreenAccess &aClient)
    {
        CDirectScreenAccess *access = new (ELeave) CDirectScreenAccess;
        access->iDevice = &aDevice;
        return access;
    }
    void StartL() { iActive = ETrue; }
    void Cancel() { iActive = EFalse; }
    TBool IsActive() const { return iActive; }
    CWsScreenDevice *ScreenDevice() { return iDevice; }

private:
    CWsScreenDevice *iDevice;
    TBool iActive;
};

/* These are in headers that w32std.h includes */

class RProcess
{
public:
    TPtrC FileName() const { return TPtrC("E:\\game.app"); }
};

class TParse
{
public:
    TInt Set(const TPtrC &aName, const TPtrC *aRelated, const TPtrC *aDefault) { return KErrNone; }
    TPtrC Name() const { return TPtrC("game"); }
};

template <TInt S> class TBuf
{
public:
    template <class T> void Append(const T &aText) {}
    void Format(TPtrC aFormat, ...) {}
};

#endif /* fake_w32std_h_ */
