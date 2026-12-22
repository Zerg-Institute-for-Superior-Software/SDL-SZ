/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the Symbian kernel that the tests need, on top of SDL's threads */
#ifndef fake_e32std_h_
#define fake_e32std_h_

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <new>

typedef void TAny;
typedef int TInt;
typedef unsigned int TUint;
typedef int TBool;
typedef Uint8 TUint8;
typedef Uint16 TUint16;
typedef Sint32 TInt32;
typedef Uint32 TUint32;

#define EFalse 0
#define ETrue  1

#define KErrNone        0
#define KErrNoMemory    (-4)
#define KErrUnderflow   (-10)
#define KErrInUse       (-14)
#define KErrTimedOut    (-33)
#define KErrAbort       (-39)
#define KRequestPending (-0x7FFFFFFF)

#define KDefaultStackSize 0x2000

#define GLDEF_C

/* The phone would hang */
static inline void FakeHang(const char *reason)
{
    printf("%s\n", reason);
    fflush(stdout);
    _Exit(1);
}

class Mem
{
public:
    static void Copy(TAny *aTarget, const TAny *aSource, TInt aLength) { memcpy(aTarget, aSource, aLength); }
};

/* Descriptors */

class TDesC8
{
public:
    const TUint8 *Ptr() const { return iPtr; }
    TInt Length() const { return iLength; }

protected:
    TDesC8(TUint8 *aPtr, TInt aLength) : iPtr(aPtr), iLength(aLength) {}

    TUint8 *iPtr;
    TInt iLength;
};

class TPtr8 : public TDesC8
{
public:
    TPtr8(TUint8 *aPtr, TInt aMaxLength) : TDesC8(aPtr, 0) {}
    void Set(TUint8 *aPtr, TInt aLength, TInt aMaxLength)
    {
        iPtr = aPtr;
        iLength = aLength;
    }
};

class TPtrC
{
public:
    explicit TPtrC(const char *aText) : iText(aText) {}
    const char *iText;
};

#define _L(text)         TPtrC(text)
#define _LIT(name, text) static const TPtrC name(text)

/* Leaving is an early form of exceptions */

enum TLeave
{
    ELeave
};

struct FakeLeave
{
    TInt iReason;
};

#define TRAP(result, statement)      \
    {                                \
        result = KErrNone;           \
        try {                        \
            statement;               \
        } catch (FakeLeave &leave) { \
            result = leave.iReason;  \
        }                            \
        (void)result;                \
    }

#define TRAPD(result, statement) \
    TInt result;                 \
    TRAP(result, statement)

inline void *operator new(size_t aSize, TLeave)
{
    void *memory = ::operator new(aSize, std::nothrow);
    if (!memory) {
        FakeLeave leave;
        leave.iReason = KErrNoMemory;
        throw leave;
    }
    return memory;
}

inline void operator delete(void *aMemory, TLeave)
{
    ::operator delete(aMemory);
}

enum TLanguage
{
    ELangFrench, ELangSwissFrench, ELangBelgianFrench, ELangInternationalFrench, ELangGerman,
    ELangSwissGerman, ELangAustrian, ELangSpanish, ELangInternationalSpanish,
    ELangLatinAmericanSpanish, ELangItalian, ELangSwissItalian, ELangSwedish, ELangFinlandSwedish,
    ELangDanish, ELangNorwegian, ELangNorwegianNynorsk, ELangFinnish, ELangPortuguese,
    ELangBrazilianPortuguese, ELangTurkish, ELangCyprusTurkish, ELangIcelandic, ELangRussian,
    ELangHungarian, ELangDutch, ELangBelgianFlemish, ELangCzech, ELangSlovak, ELangPolish,
    ELangSlovenian, ELangTaiwanChinese, ELangHongKongChinese, ELangPrcChinese, ELangJapanese,
    ELangThai, ELangAfrikaans, ELangAlbanian, ELangAmharic, ELangArabic, ELangArmenian,
    ELangAzerbaijani, ELangBelarussian, ELangBengali, ELangBulgarian, ELangBurmese, ELangCatalan,
    ELangCroatian, ELangEstonian, ELangFarsi, ELangScotsGaelic, ELangGeorgian, ELangGreek,
    ELangCyprusGreek, ELangGujarati, ELangHebrew, ELangHindi, ELangIndonesian, ELangIrish,
    ELangKannada, ELangKazakh, ELangKhmer, ELangKorean, ELangLao, ELangLatvian, ELangLithuanian,
    ELangMacedonian, ELangMalay, ELangMalayalam, ELangMarathi, ELangMoldavian, ELangMongolian,
    ELangPunjabi, ELangRomanian, ELangSerbian, ELangSinhalese, ELangSomali, ELangSwahili,
    ELangTajik, ELangTamil, ELangTelugu, ELangTibetan, ELangTigrinya, ELangTurkmen, ELangUkrainian,
    ELangUrdu, ELangUzbek, ELangVietnamese, ELangWelsh, ELangZulu, ELangAmerican,
    ELangCanadianEnglish, ELangInternationalEnglish, ELangSouthAfricanEnglish, ELangAustralian,
    ELangNewZealand, ELangCanadianFrench, ELangEnglish, ELangOther
};

/* Time. These tests don't need a clock or a calendar. */

class TInt64
{
public:
    TInt64(TInt aValue = 0) : iValue(aValue) {}
    TInt64(TUint aValue) : iValue(aValue) {}
    TInt64(TInt aHigh, TUint aLow) : iValue((Sint64)(((Uint64)(TUint)aHigh << 32) | aLow)) {}
    TInt High() const { return (TInt)(iValue >> 32); }
    TUint Low() const { return (TUint)iValue; }
    TInt64 operator*(TInt aFactor) const
    {
        TInt64 result;
        result.iValue = iValue * aFactor;
        return result;
    }
    bool operator>=(const TInt64 &aOther) const { return iValue >= aOther.iValue; }

    Sint64 iValue;
};

class TTimeIntervalMicroSeconds
{
public:
    const TInt64 &Int64() const { return iInterval; }

    TInt64 iInterval;
};

class TDateTime
{
public:
    TInt Year() const { return 0; }
    TInt Month() const { return 0; }
    TInt Day() const { return 0; }
    TInt Hour() const { return 0; }
    TInt Minute() const { return 0; }
    TInt Second() const { return 0; }
};

class TTime
{
public:
    TTime() {}
    TTime(const TInt64 &aTime) {}
    TInt Set(const TPtrC &aTime) { return KErrNone; }
    void HomeTime() {}
    void UniversalTime() {}
    TDateTime DateTime() const { return TDateTime(); }
    TInt DayNoInWeek() const { return 0; }
    TTimeIntervalMicroSeconds MicroSecondsFrom(TTime aTime) const { return TTimeIntervalMicroSeconds(); }
};

/* Threads */

typedef TInt (*TThreadFunction)(TAny *);

enum TThreadPriority
{
    EPriorityMuchLess = 10,
    EPriorityLess = 20,
    EPriorityNormal = 30
};

struct FakeThread
{
    TThreadFunction iFunction;
    TAny *iArgument;
    SDL_AtomicInt iKilled;
    SDL_AtomicInt iEnded;
};

static thread_local FakeThread *fake_current_thread; /* NULL for the main thread */

static inline int SDLCALL FakeThreadMain(void *data)
{
    fake_current_thread = (FakeThread *)data;
    fake_current_thread->iFunction(fake_current_thread->iArgument);
    SDL_SetAtomicInt(&fake_current_thread->iEnded, 1);
    return 0;
}

static inline void FakeWaitForThread(FakeThread *thread)
{
    const Uint64 timeout = SDL_GetTicks() + 5000;
    while (!SDL_GetAtomicInt(&thread->iEnded)) {
        if (SDL_GetTicks() > timeout) {
            FakeHang("deadlock: waiting for a thread that doesn't end");
        }
        SDL_Delay(1);
    }
}

class TRequestStatus
{
public:
    TRequestStatus() : iStatus(KErrNone), iThread(NULL) {}
    TRequestStatus &operator=(TInt aStatus)
    {
        iStatus = aStatus;
        return *this;
    }
    bool operator==(TInt aStatus) const { return iStatus == aStatus; }
    bool operator!=(TInt aStatus) const { return iStatus != aStatus; }

    TInt iStatus;
    FakeThread *iThread; /* completes the request when it ends */
};

class RThread
{
public:
    RThread() : iThread(NULL) {} /* a handle of the current thread */

    TInt Create(const TPtrC &aName, TThreadFunction aFunction, TInt aStackSize, TAny *aHeap, TAny *aArgument)
    {
        iThread = (FakeThread *)calloc(1, sizeof(*iThread));
        iThread->iFunction = aFunction;
        iThread->iArgument = aArgument;
        return KErrNone;
    }
    TInt Create(const TPtrC &aName, TThreadFunction aFunction, TInt aStackSize, TInt aHeapMinSize, TInt aHeapMaxSize, TAny *aArgument)
    {
        return Create(aName, aFunction, aStackSize, NULL, aArgument);
    }
    void SetPriority(TThreadPriority aPriority) const {}
    void Resume()
    {
        SDL_DetachThread(SDL_CreateThread(FakeThreadMain, "symbian", iThread));
    }
    void Kill(TInt aReason)
    {
        if (!iThread) {
            FakeHang("the current thread kills itself");
        }
        SDL_SetAtomicInt(&iThread->iKilled, 1);
        FakeWaitForThread(iThread);
    }
    void Logon(TRequestStatus &aStatus) const
    {
        aStatus = KRequestPending;
        aStatus.iThread = iThread;
    }
    void Close()
    {
        if (iThread && SDL_GetAtomicInt(&iThread->iEnded) && !SDL_GetAtomicInt(&iThread->iKilled)) {
            free(iThread);
        }
        iThread = NULL;
    }

private:
    FakeThread *iThread;
};

class RTimer
{
public:
    TInt CreateLocal() { return KErrNone; }
    void Cancel() {}
};

class RHeap
{
};

class User
{
public:
    static TLanguage Language(); /* defined by the test */
    static RHeap *ChunkHeap(const TPtrC *aName, TInt aMinLength, TInt aMaxLength, TInt aGrowBy) { return new RHeap; }
    static RHeap *SwitchHeap(RHeap *aHeap)
    {
        static RHeap *current;
        RHeap *old = current;
        current = aHeap;
        return old;
    }
    static void Leave(TInt aReason)
    {
        FakeLeave leave;
        leave.iReason = aReason;
        throw leave;
    }
    static void LeaveIfError(TInt aReason)
    {
        if (aReason < 0) {
            Leave(aReason);
        }
    }
    static void After(TInt aMicroSeconds)
    {
        SDL_DelayNS(SDL_US_TO_NS(aMicroSeconds));
        if (fake_current_thread && SDL_GetAtomicInt(&fake_current_thread->iKilled)) {
            /* This is where threads die, they never run again */
            SDL_SetAtomicInt(&fake_current_thread->iEnded, 1);
            for (;;) {
                SDL_Delay(1000);
            }
        }
    }
    static void RequestComplete(TRequestStatus *&aStatus, TInt aReason)
    {
        *aStatus = aReason;
        aStatus = NULL;
    }
    static void ResetInactivityTime() {}
    static void WaitForRequest(TRequestStatus &aStatus)
    {
        FakeWaitForThread(aStatus.iThread);
        aStatus = KErrNone;
    }
};

#endif /* fake_e32std_h_ */
