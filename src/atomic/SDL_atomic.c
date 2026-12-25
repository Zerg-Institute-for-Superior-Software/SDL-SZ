/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#if defined(_MSC_VER) && (_MSC_VER >= 1900)
#include <intrin.h>
#define HAVE_MSC_ATOMICS 1
#if defined(_M_ARM) || defined(_M_ARM64) || defined(_M_ARM64EC)
#define HAVE_MSC_ORDERED_ATOMICS 1
#endif
#endif

#ifdef SDL_PLATFORM_MACOS // !!! FIXME: should we favor gcc atomics?
#include <libkern/OSAtomic.h>
#endif

#if !defined(HAVE_GCC_ATOMICS) && defined(SDL_PLATFORM_SOLARIS)
#include <atomic.h>
#endif

// The __atomic intrinsics showed up in different times for different compilers.
#if (defined(__GNUC__) && (__GNUC__ >= 5)) || (defined(__clang__) && defined(HAVE_GCC_ATOMICS))
#define HAVE_ATOMIC_LOAD_N 1
#define HAVE_ATOMIC_EXCHANGE_N 1
#ifndef SDL_PLATFORM_PS2
#define HAVE_ATOMIC_COMPARE_EXCHANGE_N 1
#define HAVE_ATOMIC_FETCH_ADD 1
#endif
#else
#if SDL_HAS_BUILTIN(__atomic_load_n)
#define HAVE_ATOMIC_LOAD_N 1
#endif
#if SDL_HAS_BUILTIN(__atomic_exchange_n)
#define HAVE_ATOMIC_EXCHANGE_N 1
#endif
#if SDL_HAS_BUILTIN(__atomic_compare_exchange_n)
#define HAVE_ATOMIC_COMPARE_EXCHANGE_N 1
#endif
#if SDL_HAS_BUILTIN(__atomic_fetch_add)
#define HAVE_ATOMIC_FETCH_ADD 1
#endif
#endif

/*
  If any of the operations are not provided then we must emulate some
  of them. That means we need a nice implementation of spin locks
  that avoids the "one big lock" problem. We use a vector of spin
  locks and pick which one to use based on the address of the operand
  of the function.

  To generate the index of the lock we first shift by 3 bits to get
  rid on the zero bits that result from 32 and 64 bit alignment of
  data. We then mask off all but 5 bits and use those 5 bits as an
  index into the table.

  Picking the lock this way insures that accesses to the same data at
  the same time will go to the same lock. OTOH, accesses to different
  data have only a 1/32 chance of hitting the same lock. That should
  pretty much eliminate the chances of several atomic operations on
  different data from waiting on the same "big lock". If it isn't
  then the table of locks can be expanded to a new size so long as
  the new size is a power of two.

  Contributed by Bob Pendleton, bob@pendleton.com
*/

#if !defined(HAVE_MSC_ATOMICS) && !defined(HAVE_GCC_ATOMICS) && !defined(SDL_PLATFORM_MACOS) && !defined(SDL_PLATFORM_SOLARIS)
#define EMULATE_CAS 1
#endif

#ifdef EMULATE_CAS
static SDL_SpinLock locks[32];

static SDL_INLINE void enterLock(void *a)
{
    uintptr_t index = ((((uintptr_t)a) >> 3) & 0x1f);

    SDL_LockSpinlock(&locks[index]);
}

static SDL_INLINE void leaveLock(void *a)
{
    uintptr_t index = ((((uintptr_t)a) >> 3) & 0x1f);

    SDL_UnlockSpinlock(&locks[index]);
}
#endif

#ifdef HAVE_ATOMIC_COMPARE_EXCHANGE_N
// __atomic ordering arguments should be compile-time constants
#define COMPARE_AND_SWAP_INT_WITH_ORDER(value, oldval, newval, weak, successord, failord) \
    switch (successord) { \
    case SDL_MEMORY_ORDER_RELAXED: \
        switch (failord) { \
        case SDL_MEMORY_ORDER_RELAXED: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_RELAXED, __ATOMIC_RELAXED); \
        default: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
        } \
    case SDL_MEMORY_ORDER_ACQUIRE: \
        switch (failord) { \
        case SDL_MEMORY_ORDER_RELAXED: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED); \
        case SDL_MEMORY_ORDER_ACQUIRE: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE); \
        default: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
        } \
    case SDL_MEMORY_ORDER_RELEASE: \
        switch (failord) { \
        case SDL_MEMORY_ORDER_RELAXED: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_RELEASE, __ATOMIC_RELAXED); \
        default: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
        } \
    case SDL_MEMORY_ORDER_ACQ_REL: \
        switch (failord) { \
        case SDL_MEMORY_ORDER_RELAXED: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED); \
        case SDL_MEMORY_ORDER_ACQUIRE: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); \
        default: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
        } \
    default: \
        switch (failord) { \
        case SDL_MEMORY_ORDER_RELAXED: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED); \
        case SDL_MEMORY_ORDER_ACQUIRE: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE); \
        default: \
            return __atomic_compare_exchange_n(value, &oldval, newval, weak, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
        } \
    }
#define COMPARE_AND_SWAP_POINTER_WITH_ORDER(value, oldval, newval, weak, successord, failord) \
    COMPARE_AND_SWAP_INT_WITH_ORDER(value, oldval, newval, weak, successord, failord)
#elif defined(HAVE_MSC_ORDERED_ATOMICS)
#define COMPARE_AND_SWAP_INT_WITH_ORDER(value, oldval, newval, weak, successord, failord) \
    SDL_COMPILE_TIME_ASSERT(atomic_cas, sizeof(long) == sizeof(*value)); \
    (void)(weak); \
    if (successord == SDL_MEMORY_ORDER_RELAXED && failord == SDL_MEMORY_ORDER_RELAXED) { \
        return _InterlockedCompareExchange_nf((long *)(value), (long)(newval), (long)(oldval)) == (long)(oldval); \
    } else if (successord == SDL_MEMORY_ORDER_ACQUIRE && (failord == SDL_MEMORY_ORDER_RELAXED || failord == SDL_MEMORY_ORDER_ACQUIRE)) { \
        return _InterlockedCompareExchange_acq((long *)(value), (long)(newval), (long)(oldval)) == (long)(oldval); \
    } else if (successord == SDL_MEMORY_ORDER_RELEASE && failord == SDL_MEMORY_ORDER_RELAXED) { \
        return _InterlockedCompareExchange_rel((long *)(value), (long)(newval), (long)(oldval)) == (long)(oldval); \
    } else { \
        return _InterlockedCompareExchange((long *)(value), (long)(newval), (long)(oldval)) == (long)(oldval); \
    }
#define COMPARE_AND_SWAP_POINTER_WITH_ORDER(value, oldval, newval, weak, successord, failord) \
    (void)(weak); \
    if (successord == SDL_MEMORY_ORDER_RELAXED && failord == SDL_MEMORY_ORDER_RELAXED) { \
        return _InterlockedCompareExchangePointer_nf(value, newval, oldval) == oldval; \
    } else if (successord == SDL_MEMORY_ORDER_ACQUIRE && (failord == SDL_MEMORY_ORDER_RELAXED || failord == SDL_MEMORY_ORDER_ACQUIRE)) { \
        return _InterlockedCompareExchangePointer_acq(value, newval, oldval) == oldval; \
    } else if (successord == SDL_MEMORY_ORDER_RELEASE && failord == SDL_MEMORY_ORDER_RELAXED) { \
        return _InterlockedCompareExchangePointer_rel(value, newval, oldval) == oldval; \
    } else { \
        return _InterlockedCompareExchangePointer(value, newval, oldval) == oldval; \
    }
#endif

bool SDL_CompareAndSwapAtomicInt(SDL_AtomicInt *a, int oldval, int newval)
{
#ifdef HAVE_ATOMIC_COMPARE_EXCHANGE_N
    return __atomic_compare_exchange_n(&a->value, &oldval, newval, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_cas, sizeof(long) == sizeof(a->value));
    return _InterlockedCompareExchange((long *)&a->value, (long)newval, (long)oldval) == (long)oldval;
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_bool_compare_and_swap(&a->value, oldval, newval);
#elif defined(SDL_PLATFORM_MACOS) // this is deprecated in 10.12 sdk; favor gcc atomics.
    return OSAtomicCompareAndSwap32Barrier(oldval, newval, &a->value);
#elif defined(SDL_PLATFORM_SOLARIS)
    SDL_COMPILE_TIME_ASSERT(atomic_cas, sizeof(uint_t) == sizeof(a->value));
    return ((int)atomic_cas_uint((volatile uint_t *)&a->value, (uint_t)oldval, (uint_t)newval) == oldval);
#elif defined(EMULATE_CAS)
    bool result = false;

    enterLock(a);
    if (a->value == oldval) {
        a->value = newval;
        result = true;
    }
    leaveLock(a);

    return result;
#else
#error Please define your platform.
#endif
}

bool SDL_CompareAndSwapAtomicIntStrongWithOrder(SDL_AtomicInt *a, int oldval, int newval, SDL_MemoryOrder successord, SDL_MemoryOrder failord)
{
#ifdef COMPARE_AND_SWAP_INT_WITH_ORDER
    COMPARE_AND_SWAP_INT_WITH_ORDER(&a->value, oldval, newval, false, successord, failord)
#else
    (void)successord;
    (void)failord;
    return SDL_CompareAndSwapAtomicInt(a, oldval, newval);
#endif
}

bool SDL_CompareAndSwapAtomicIntWeakWithOrder(SDL_AtomicInt *a, int oldval, int newval, SDL_MemoryOrder successord, SDL_MemoryOrder failord)
{
#ifdef COMPARE_AND_SWAP_INT_WITH_ORDER
    COMPARE_AND_SWAP_INT_WITH_ORDER(&a->value, oldval, newval, true, successord, failord)
#else
    (void)successord;
    (void)failord;
    return SDL_CompareAndSwapAtomicInt(a, oldval, newval);
#endif
}

bool SDL_CompareAndSwapAtomicU32(SDL_AtomicU32 *a, Uint32 oldval, Uint32 newval)
{
#ifdef HAVE_ATOMIC_COMPARE_EXCHANGE_N
    return __atomic_compare_exchange_n(&a->value, &oldval, newval, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_cas, sizeof(long) == sizeof(a->value));
    return _InterlockedCompareExchange((long *)&a->value, (long)newval, (long)oldval) == (long)oldval;
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_bool_compare_and_swap(&a->value, oldval, newval);
#elif defined(SDL_PLATFORM_MACOS) // this is deprecated in 10.12 sdk; favor gcc atomics.
    return OSAtomicCompareAndSwap32Barrier((int32_t)oldval, (int32_t)newval, (int32_t *)&a->value);
#elif defined(SDL_PLATFORM_SOLARIS)
    SDL_COMPILE_TIME_ASSERT(atomic_cas, sizeof(uint_t) == sizeof(a->value));
    return ((Uint32)atomic_cas_uint((volatile uint_t *)&a->value, (uint_t)oldval, (uint_t)newval) == oldval);
#elif defined(EMULATE_CAS)
    bool result = false;

    enterLock(a);
    if (a->value == oldval) {
        a->value = newval;
        result = true;
    }
    leaveLock(a);

    return result;
#else
#error Please define your platform.
#endif
}

bool SDL_CompareAndSwapAtomicU32StrongWithOrder(SDL_AtomicU32 *a, Uint32 oldval, Uint32 newval, SDL_MemoryOrder successord, SDL_MemoryOrder failord)
{
#ifdef COMPARE_AND_SWAP_INT_WITH_ORDER
    COMPARE_AND_SWAP_INT_WITH_ORDER(&a->value, oldval, newval, false, successord, failord)
#else
    (void)successord;
    (void)failord;
    return SDL_CompareAndSwapAtomicU32(a, oldval, newval);
#endif
}

bool SDL_CompareAndSwapAtomicU32WeakWithOrder(SDL_AtomicU32 *a, Uint32 oldval, Uint32 newval, SDL_MemoryOrder successord, SDL_MemoryOrder failord)
{
#ifdef COMPARE_AND_SWAP_INT_WITH_ORDER
    COMPARE_AND_SWAP_INT_WITH_ORDER(&a->value, oldval, newval, true, successord, failord)
#else
    (void)successord;
    (void)failord;
    return SDL_CompareAndSwapAtomicU32(a, oldval, newval);
#endif
}

bool SDL_CompareAndSwapAtomicPointer(void **a, void *oldval, void *newval)
{
#ifdef HAVE_ATOMIC_COMPARE_EXCHANGE_N
    return __atomic_compare_exchange_n(a, &oldval, newval, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    return _InterlockedCompareExchangePointer(a, newval, oldval) == oldval;
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_bool_compare_and_swap(a, oldval, newval);
#elif defined(SDL_PLATFORM_MACOS) && defined(__LP64__)  // this is deprecated in 10.12 sdk; favor gcc atomics.
    return OSAtomicCompareAndSwap64Barrier((int64_t)oldval, (int64_t)newval, (int64_t *)a);
#elif defined(SDL_PLATFORM_MACOS) && !defined(__LP64__) // this is deprecated in 10.12 sdk; favor gcc atomics.
    return OSAtomicCompareAndSwap32Barrier((int32_t)oldval, (int32_t)newval, (int32_t *)a);
#elif defined(SDL_PLATFORM_SOLARIS)
    return (atomic_cas_ptr(a, oldval, newval) == oldval);
#elif defined(EMULATE_CAS)
    bool result = false;

    enterLock(a);
    if (*a == oldval) {
        *a = newval;
        result = true;
    }
    leaveLock(a);

    return result;
#else
#error Please define your platform.
#endif
}

bool SDL_CompareAndSwapAtomicPointerStrongWithOrder(void **a, void *oldval, void *newval, SDL_MemoryOrder successord, SDL_MemoryOrder failord)
{
#ifdef COMPARE_AND_SWAP_POINTER_WITH_ORDER
    COMPARE_AND_SWAP_POINTER_WITH_ORDER(a, oldval, newval, false, successord, failord)
#else
    (void)successord;
    (void)failord;
    return SDL_CompareAndSwapAtomicPointer(a, oldval, newval);
#endif
}

bool SDL_CompareAndSwapAtomicPointerWeakWithOrder(void **a, void *oldval, void *newval, SDL_MemoryOrder successord, SDL_MemoryOrder failord)
{
#ifdef COMPARE_AND_SWAP_POINTER_WITH_ORDER
    COMPARE_AND_SWAP_POINTER_WITH_ORDER(a, oldval, newval, true, successord, failord)
#else
    (void)successord;
    (void)failord;
    return SDL_CompareAndSwapAtomicPointer(a, oldval, newval);
#endif
}

int SDL_SetAtomicInt(SDL_AtomicInt *a, int v)
{
#ifdef HAVE_ATOMIC_EXCHANGE_N
    return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_set, sizeof(long) == sizeof(a->value));
    return _InterlockedExchange((long *)&a->value, v);
#elif defined(HAVE_GCC_ATOMICS)
    // __sync_lock_test_and_set() is designed for locking rather than a
    // generic atomic exchange, so it only provides an acquire barrier
    // and may not store the exact value on all architectures. We prefer
    // __atomic_exchange_n() instead on all modern compilers.
    __sync_synchronize();
    return __sync_lock_test_and_set(&a->value, v);
#elif defined(SDL_PLATFORM_SOLARIS)
    SDL_COMPILE_TIME_ASSERT(atomic_set, sizeof(uint_t) == sizeof(a->value));
    return (int)atomic_swap_uint((volatile uint_t *)&a->value, v);
#else
    int value;
    do {
        value = a->value;
    } while (!SDL_CompareAndSwapAtomicInt(a, value, v));
    return value;
#endif
}

int SDL_SetAtomicIntWithOrder(SDL_AtomicInt *a, int v, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_EXCHANGE_N
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_ACQUIRE);
    case SDL_MEMORY_ORDER_RELEASE:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_RELEASE);
    case SDL_MEMORY_ORDER_ACQ_REL:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_ACQ_REL);
    default:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ORDERED_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_set, sizeof(long) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return _InterlockedExchange_nf((long *)&a->value, v);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return _InterlockedExchange_acq((long *)&a->value, v);
    case SDL_MEMORY_ORDER_RELEASE:
        return _InterlockedExchange_rel((long *)&a->value, v);
    default:
        return _InterlockedExchange((long *)&a->value, v);
    }
#else
    (void)order;
    return SDL_SetAtomicInt(a, v);
#endif
}

Uint32 SDL_SetAtomicU32(SDL_AtomicU32 *a, Uint32 v)
{
#ifdef HAVE_ATOMIC_EXCHANGE_N
    return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_set, sizeof(long) == sizeof(a->value));
    return _InterlockedExchange((long *)&a->value, v);
#elif defined(HAVE_GCC_ATOMICS)
    // __sync_lock_test_and_set() is designed for locking rather than a
    // generic atomic exchange, so it only provides an acquire barrier
    // and may not store the exact value on all architectures. We prefer
    // __atomic_exchange_n() instead on all modern compilers.
    __sync_synchronize();
    return __sync_lock_test_and_set(&a->value, v);
#elif defined(SDL_PLATFORM_SOLARIS)
    SDL_COMPILE_TIME_ASSERT(atomic_set, sizeof(uint_t) == sizeof(a->value));
    return (Uint32)atomic_swap_uint((volatile uint_t *)&a->value, v);
#else
    Uint32 value;
    do {
        value = a->value;
    } while (!SDL_CompareAndSwapAtomicU32(a, value, v));
    return value;
#endif
}

Uint32 SDL_SetAtomicU32WithOrder(SDL_AtomicU32 *a, Uint32 v, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_EXCHANGE_N
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_ACQUIRE);
    case SDL_MEMORY_ORDER_RELEASE:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_RELEASE);
    case SDL_MEMORY_ORDER_ACQ_REL:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_ACQ_REL);
    default:
        return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ORDERED_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_set, sizeof(long) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (Uint32)_InterlockedExchange_nf((long *)&a->value, (long)v);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return (Uint32)_InterlockedExchange_acq((long *)&a->value, (long)v);
    case SDL_MEMORY_ORDER_RELEASE:
        return (Uint32)_InterlockedExchange_rel((long *)&a->value, (long)v);
    default:
        return (Uint32)_InterlockedExchange((long *)&a->value, (long)v);
    }
#else
    (void)order;
    return SDL_SetAtomicU32(a, v);
#endif
}

void *SDL_SetAtomicPointer(void **a, void *v)
{
#ifdef HAVE_ATOMIC_EXCHANGE_N
    return __atomic_exchange_n(a, v, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    return _InterlockedExchangePointer(a, v);
#elif defined(HAVE_GCC_ATOMICS)
    // __sync_lock_test_and_set() is designed for locking rather than a
    // generic atomic exchange, so it only provides an acquire barrier
    // and may not store the exact value on all architectures. We prefer
    // __atomic_exchange_n() instead on all modern compilers.
    __sync_synchronize();
    return __sync_lock_test_and_set(a, v);
#elif defined(SDL_PLATFORM_SOLARIS)
    return atomic_swap_ptr(a, v);
#else
    void *value;
    do {
        value = *a;
    } while (!SDL_CompareAndSwapAtomicPointer(a, value, v));
    return value;
#endif
}

void *SDL_SetAtomicPointerWithOrder(void **a, void *v, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_EXCHANGE_N
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_exchange_n(a, v, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_exchange_n(a, v, __ATOMIC_ACQUIRE);
    case SDL_MEMORY_ORDER_RELEASE:
        return __atomic_exchange_n(a, v, __ATOMIC_RELEASE);
    case SDL_MEMORY_ORDER_ACQ_REL:
        return __atomic_exchange_n(a, v, __ATOMIC_ACQ_REL);
    default:
        return __atomic_exchange_n(a, v, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ORDERED_ATOMICS)
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return _InterlockedExchangePointer_nf(a, v);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return _InterlockedExchangePointer_acq(a, v);
    case SDL_MEMORY_ORDER_RELEASE:
        return _InterlockedExchangePointer_rel(a, v);
    default:
        return _InterlockedExchangePointer(a, v);
    }
#else
    (void)order;
    return SDL_SetAtomicPointer(a, v);
#endif
}

int SDL_AddAtomicInt(SDL_AtomicInt *a, int v)
{
#ifdef HAVE_ATOMIC_FETCH_ADD
    return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_add, sizeof(long) == sizeof(a->value));
    return _InterlockedExchangeAdd((long *)&a->value, v);
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_fetch_and_add(&a->value, v);
#elif defined(SDL_PLATFORM_SOLARIS)
    int pv = a->value;
    membar_consumer();
    atomic_add_int((volatile uint_t *)&a->value, v);
    return pv;
#else
    int value;
    do {
        value = a->value;
    } while (!SDL_CompareAndSwapAtomicInt(a, value, (value + v)));
    return value;
#endif
}

int SDL_AddAtomicIntWithOrder(SDL_AtomicInt *a, int v, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_FETCH_ADD
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_ACQUIRE);
    case SDL_MEMORY_ORDER_RELEASE:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_RELEASE);
    case SDL_MEMORY_ORDER_ACQ_REL:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_ACQ_REL);
    default:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ORDERED_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_add, sizeof(long) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return _InterlockedExchangeAdd_nf((long *)&a->value, v);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return _InterlockedExchangeAdd_acq((long *)&a->value, v);
    case SDL_MEMORY_ORDER_RELEASE:
        return _InterlockedExchangeAdd_rel((long *)&a->value, v);
    default:
        return _InterlockedExchangeAdd((long *)&a->value, v);
    }
#else
    (void)order;
    return SDL_AddAtomicInt(a, v);
#endif
}

Uint32 SDL_AddAtomicU32(SDL_AtomicU32 *a, int v)
{
#ifdef HAVE_ATOMIC_FETCH_ADD
    return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_add, sizeof(long) == sizeof(a->value));
    return (Uint32)_InterlockedExchangeAdd((long *)&a->value, v);
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_fetch_and_add(&a->value, v);
#elif defined(SDL_PLATFORM_SOLARIS)
    Uint32 pv = a->value;
    membar_consumer();
    atomic_add_int((volatile uint_t *)&a->value, v);
    return pv;
#else
    Uint32 value;
    do {
        value = a->value;
    } while (!SDL_CompareAndSwapAtomicU32(a, value, (value + v)));
    return value;
#endif
}

Uint32 SDL_AddAtomicU32WithOrder(SDL_AtomicU32 *a, int v, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_FETCH_ADD
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_ACQUIRE);
    case SDL_MEMORY_ORDER_RELEASE:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_RELEASE);
    case SDL_MEMORY_ORDER_ACQ_REL:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_ACQ_REL);
    default:
        return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ORDERED_ATOMICS)
    SDL_COMPILE_TIME_ASSERT(atomic_add, sizeof(long) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (Uint32)_InterlockedExchangeAdd_nf((long *)&a->value, v);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return (Uint32)_InterlockedExchangeAdd_acq((long *)&a->value, v);
    case SDL_MEMORY_ORDER_RELEASE:
        return (Uint32)_InterlockedExchangeAdd_rel((long *)&a->value, v);
    default:
        return (Uint32)_InterlockedExchangeAdd((long *)&a->value, v);
    }
#else
    (void)order;
    return SDL_AddAtomicU32(a, v);
#endif
}

int SDL_GetAtomicInt(SDL_AtomicInt *a)
{
#ifdef HAVE_ATOMIC_LOAD_N
    return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_ARM64) || defined(_M_ARM64EC))
    SDL_COMPILE_TIME_ASSERT(atomic_get_int, sizeof(__int32) == sizeof(a->value));
    return (int)__ldar32((unsigned __int32 *)&a->value);
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_X64) || defined(_M_IX86))
    SDL_COMPILE_TIME_ASSERT(atomic_get_int, sizeof(int) == sizeof(a->value));
    SDL_CompilerBarrier();
    int value = *(volatile int *)&a->value;
    SDL_CompilerBarrier();
    return value;
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_or_and_fetch(&a->value, 0);
#elif defined(SDL_PLATFORM_MACOS) // this is deprecated in 10.12 sdk; favor gcc atomics.
    return sizeof(a->value) == sizeof(uint32_t) ? OSAtomicOr32Barrier(0, (volatile uint32_t *)&a->value) : OSAtomicAdd64Barrier(0, (volatile int64_t *)&a->value);
#elif defined(SDL_PLATFORM_SOLARIS)
    return atomic_or_uint_nv((volatile uint_t *)&a->value, 0);
#else
    int value;
    do {
        value = a->value;
    } while (!SDL_CompareAndSwapAtomicInt(a, value, value));
    return value;
#endif
}

int SDL_GetAtomicIntWithOrder(SDL_AtomicInt *a, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_LOAD_N
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_load_n(&a->value, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_load_n(&a->value, __ATOMIC_ACQUIRE);
    default:
        return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_ARM64) || defined(_M_ARM64EC))
    SDL_COMPILE_TIME_ASSERT(atomic_get_int, sizeof(__int32) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (int)__iso_volatile_load32((const volatile __int32 *)&a->value);
    case SDL_MEMORY_ORDER_ACQUIRE:
    default:
        return (int)__ldar32((unsigned __int32 *)&a->value);
    }
#elif defined(HAVE_MSC_ATOMICS) && defined(_M_ARM)
    SDL_COMPILE_TIME_ASSERT(atomic_get_int, sizeof(__int32) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (int)__iso_volatile_load32((const volatile __int32 *)&a->value);
    case SDL_MEMORY_ORDER_ACQUIRE:
    default: {
        int value = (int)__iso_volatile_load32((const volatile __int32 *)&a->value);
        __dmb(_ARM_BARRIER_ISH);
        return value;
    }
    }
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_X64) || defined(_M_IX86))
    SDL_COMPILE_TIME_ASSERT(atomic_get_int, sizeof(__int32) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (int)__iso_volatile_load32((const volatile __int32 *)&a->value);
    case SDL_MEMORY_ORDER_ACQUIRE: {
        int value = (int)__iso_volatile_load32((const volatile __int32 *)&a->value);
        SDL_CompilerBarrier();
        return value;
    }
    default: {
        SDL_CompilerBarrier();
        int value = (int)__iso_volatile_load32((const volatile __int32 *)&a->value);
        SDL_CompilerBarrier();
        return value;
    }
    }
#else
    (void)order;
    return SDL_GetAtomicInt(a);
#endif
}

Uint32 SDL_GetAtomicU32(SDL_AtomicU32 *a)
{
#ifdef HAVE_ATOMIC_LOAD_N
    return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_ARM64) || defined(_M_ARM64EC))
    SDL_COMPILE_TIME_ASSERT(atomic_get_u32, sizeof(__int32) == sizeof(a->value));
    return __ldar32((unsigned __int32 *)&a->value);
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_X64) || defined(_M_IX86))
    SDL_COMPILE_TIME_ASSERT(atomic_get_u32, sizeof(Uint32) == sizeof(a->value));
    SDL_CompilerBarrier();
    Uint32 value = *(volatile Uint32 *)&a->value;
    SDL_CompilerBarrier();
    return value;
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_or_and_fetch(&a->value, 0);
#elif defined(SDL_PLATFORM_MACOS) // this is deprecated in 10.12 sdk; favor gcc atomics.
    return OSAtomicOr32Barrier(0, (volatile uint32_t *)&a->value);
#elif defined(SDL_PLATFORM_SOLARIS)
    SDL_COMPILE_TIME_ASSERT(atomic_get, sizeof(uint_t) == sizeof(a->value));
    return (Uint32)atomic_or_uint_nv((volatile uint_t *)&a->value, 0);
#else
    Uint32 value;
    do {
        value = a->value;
    } while (!SDL_CompareAndSwapAtomicU32(a, value, value));
    return value;
#endif
}

Uint32 SDL_GetAtomicU32WithOrder(SDL_AtomicU32 *a, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_LOAD_N
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_load_n(&a->value, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_load_n(&a->value, __ATOMIC_ACQUIRE);
    default:
        return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_ARM64) || defined(_M_ARM64EC))
    SDL_COMPILE_TIME_ASSERT(atomic_get_u32, sizeof(__int32) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (Uint32)__iso_volatile_load32((const volatile __int32 *)&a->value);
    case SDL_MEMORY_ORDER_ACQUIRE:
    default:
        return __ldar32((unsigned __int32 *)&a->value);
    }
#elif defined(HAVE_MSC_ATOMICS) && defined(_M_ARM)
    SDL_COMPILE_TIME_ASSERT(atomic_get_u32, sizeof(__int32) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (Uint32)__iso_volatile_load32((const volatile __int32 *)&a->value);
    case SDL_MEMORY_ORDER_ACQUIRE:
    default: {
        Uint32 value = (Uint32)__iso_volatile_load32((const volatile __int32 *)&a->value);
        __dmb(_ARM_BARRIER_ISH);
        return value;
    }
    }
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_X64) || defined(_M_IX86))
    SDL_COMPILE_TIME_ASSERT(atomic_get_u32, sizeof(__int32) == sizeof(a->value));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (Uint32)__iso_volatile_load32((const volatile __int32 *)&a->value);
    case SDL_MEMORY_ORDER_ACQUIRE: {
        Uint32 value = (Uint32)__iso_volatile_load32((const volatile __int32 *)&a->value);
        SDL_CompilerBarrier();
        return value;
    }
    default: {
        SDL_CompilerBarrier();
        Uint32 value = (Uint32)__iso_volatile_load32((const volatile __int32 *)&a->value);
        SDL_CompilerBarrier();
        return value;
    }
    }
#else
    (void)order;
    return SDL_GetAtomicU32(a);
#endif
}

void *SDL_GetAtomicPointer(void **a)
{
#ifdef HAVE_ATOMIC_LOAD_N
    return __atomic_load_n(a, __ATOMIC_SEQ_CST);
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_ARM64) || defined(_M_ARM64EC))
    SDL_COMPILE_TIME_ASSERT(atomic_get_ptr, sizeof(__int64) == sizeof(*a));
    return (void *)__ldar64((unsigned __int64 *)a);
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_X64) || defined(_M_IX86))
    SDL_CompilerBarrier();
    void *value = *(void * volatile *)a;
    SDL_CompilerBarrier();
    return value;
#elif defined(HAVE_GCC_ATOMICS)
    return __sync_val_compare_and_swap(a, (void *)0, (void *)0);
#elif defined(SDL_PLATFORM_SOLARIS)
    return atomic_cas_ptr(a, (void *)0, (void *)0);
#else
    void *value;
    do {
        value = *a;
    } while (!SDL_CompareAndSwapAtomicPointer(a, value, value));
    return value;
#endif
}

void *SDL_GetAtomicPointerWithOrder(void **a, SDL_MemoryOrder order)
{
#ifdef HAVE_ATOMIC_LOAD_N
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return __atomic_load_n(a, __ATOMIC_RELAXED);
    case SDL_MEMORY_ORDER_ACQUIRE:
        return __atomic_load_n(a, __ATOMIC_ACQUIRE);
    default:
        return __atomic_load_n(a, __ATOMIC_SEQ_CST);
    }
#elif defined(HAVE_MSC_ATOMICS) && (defined(_M_ARM64) || defined(_M_ARM64EC))
    SDL_COMPILE_TIME_ASSERT(atomic_get_ptr, sizeof(__int64) == sizeof(*a));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (void *)(uintptr_t)__iso_volatile_load64((const volatile __int64 *)a);
    case SDL_MEMORY_ORDER_ACQUIRE:
    default:
        return (void *)__ldar64((unsigned __int64 *)a);
    }
#elif defined(HAVE_MSC_ATOMICS) && defined(_M_ARM)
    SDL_COMPILE_TIME_ASSERT(atomic_get_ptr, sizeof(__int32) == sizeof(*a));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (void *)(uintptr_t)__iso_volatile_load32((const volatile __int32 *)a);
    case SDL_MEMORY_ORDER_ACQUIRE:
    default: {
        void *value = (void *)(uintptr_t)__iso_volatile_load32((const volatile __int32 *)a);
        __dmb(_ARM_BARRIER_ISH);
        return value;
    }
    }
#elif defined(HAVE_MSC_ATOMICS) && defined(_M_X64)
    SDL_COMPILE_TIME_ASSERT(atomic_get_ptr, sizeof(__int64) == sizeof(*a));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (void *)(uintptr_t)__iso_volatile_load64((const volatile __int64 *)a);
    case SDL_MEMORY_ORDER_ACQUIRE: {
        void *value = (void *)(uintptr_t)__iso_volatile_load64((const volatile __int64 *)a);
        SDL_CompilerBarrier();
        return value;
    }
    default: {
        SDL_CompilerBarrier();
        void *value = (void *)(uintptr_t)__iso_volatile_load64((const volatile __int64 *)a);
        SDL_CompilerBarrier();
        return value;
    }
    }
#elif defined(HAVE_MSC_ATOMICS) && defined(_M_IX86)
    SDL_COMPILE_TIME_ASSERT(atomic_get_ptr, sizeof(__int32) == sizeof(*a));
    switch (order) {
    case SDL_MEMORY_ORDER_RELAXED:
        return (void *)(uintptr_t)__iso_volatile_load32((const volatile __int32 *)a);
    case SDL_MEMORY_ORDER_ACQUIRE: {
        void *value = (void *)(uintptr_t)__iso_volatile_load32((const volatile __int32 *)a);
        SDL_CompilerBarrier();
        return value;
    }
    default: {
        SDL_CompilerBarrier();
        void *value = (void *)(uintptr_t)__iso_volatile_load32((const volatile __int32 *)a);
        SDL_CompilerBarrier();
        return value;
    }
    }
#else
    (void)order;
    return SDL_GetAtomicPointer(a);
#endif
}

#ifdef SDL_MEMORY_BARRIER_USES_FUNCTION
#error This file should be built in arm mode so the mcr instruction is available for memory barriers
#endif

void SDL_MemoryBarrierReleaseFunction(void)
{
    SDL_MemoryBarrierRelease();
}

void SDL_MemoryBarrierAcquireFunction(void)
{
    SDL_MemoryBarrierAcquire();
}
