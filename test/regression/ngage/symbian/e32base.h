/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Classes with a cleanup stack, and active objects: the event loops of Symbian */
#ifndef fake_e32base_h_
#define fake_e32base_h_

#include <e32std.h>

#include <vector>

// Symbian's CBase::operator new zeroes the object before construction.
// Keep those stores in GCC without passing a GCC-only flag to clang-tidy.
#if defined(__GNUC__) && !defined(__clang__) && !defined(__INTEL_COMPILER) && __GNUC__ >= 6
#pragma GCC optimize ("no-lifetime-dse")
#endif

/* The members of these classes start as zero */
class CBase
{
public:
    virtual ~CBase() {}

    static void *operator new(size_t aSize) noexcept { return calloc(1, aSize); }
    static void *operator new(size_t aSize, TLeave)
    {
        void *memory = calloc(1, aSize);
        if (!memory) {
            User::Leave(KErrNoMemory);
        }
        return memory;
    }
    static void operator delete(void *aMemory) { free(aMemory); }
    static void operator delete(void *aMemory, TLeave) { free(aMemory); }
};

class CTrapCleanup : public CBase
{
public:
    static CTrapCleanup *New() { return new CTrapCleanup; }
};

class CleanupStack
{
public:
    static void PushL(TAny *aObject) { Items().push_back(aObject); }
    static void Pop(TAny *aExpected)
    {
        if (Items().empty() || Items().back() != aExpected) {
            FakeHang("wrong object on the cleanup stack");
        }
        Items().pop_back();
    }
    template <class T> static void PopAndDestroy(T *aExpected)
    {
        Pop(aExpected);
        delete aExpected;
    }

private:
    static std::vector<TAny *> &Items()
    {
        static thread_local std::vector<TAny *> items;
        return items;
    }
};

class CActive : public CBase
{
public:
    enum TPriority
    {
        EPriorityIdle = -100,
        EPriorityStandard = 0
    };

    virtual ~CActive();
    void SetActive() { iActive = ETrue; }
    TBool IsActive() const { return iActive; }
    void Cancel()
    {
        if (iActive) {
            DoCancel();
            iActive = EFalse;
        }
    }

    TRequestStatus iStatus;

protected:
    explicit CActive(TInt aPriority) : iPriority(aPriority) {}
    virtual void DoCancel() = 0;
    virtual void RunL() = 0;

private:
    friend class CActiveScheduler;

    TInt iPriority;
    TBool iActive;
};

/* Every thread has its own scheduler, which calls RunL() for completed requests */
class CActiveScheduler : public CBase
{
public:
    static void Install(CActiveScheduler *aScheduler) { Current() = aScheduler; }
    static void Add(CActive *aObject) { Current()->iObjects.push_back(aObject); }
    static void Remove(CActive *aObject)
    {
        std::vector<CActive *> &objects = Current()->iObjects;
        for (size_t i = 0; i < objects.size(); ++i) {
            if (objects[i] == aObject) {
                objects.erase(objects.begin() + i);
                break;
            }
        }
    }
    static TBool RunIfReady(TInt &aError, TInt aMinimumPriority)
    {
        std::vector<CActive *> &objects = Current()->iObjects;
        aError = KErrNone;
        for (size_t i = 0; i < objects.size(); ++i) {
            CActive *object = objects[i];
            if (object->iActive && object->iStatus != KRequestPending && object->iPriority >= aMinimumPriority) {
                object->iActive = EFalse;
                TRAP(aError, object->RunL());
                return ETrue;
            }
        }
        return EFalse;
    }

    static void Start()
    {
        CActiveScheduler *scheduler = Current();
        TInt error;

        scheduler->iStopped = EFalse;
        while (!scheduler->iStopped) {
            if (!RunIfReady(error, CActive::EPriorityIdle)) {
                FakeHang("deadlock: no active object will ever run again");
            }
        }
    }
    static void Stop() { Current()->iStopped = ETrue; }

private:
    static CActiveScheduler *&Current()
    {
        static thread_local CActiveScheduler *current;
        return current;
    }

    std::vector<CActive *> iObjects;
    TBool iStopped;
};

inline CActive::~CActive()
{
    CActiveScheduler::Remove(this);
}

#endif /* fake_e32base_h_ */
