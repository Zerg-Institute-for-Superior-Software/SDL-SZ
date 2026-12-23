/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* See objc_runtime.h. The names and the layouts are those that clang uses for
 * the GNUstep runtime 1.9. Selectors are compared by name, which is slow, but
 * needs no registration.
 */
#include "objc_runtime.h"

#include <SDL3/SDL_stdinc.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Class Class;
typedef void (*Method)(void);

typedef struct Selector
{
    const char *name;
    const char *types;
} Selector;

typedef struct MethodList
{
    struct MethodList *next;
    int count;
    struct
    {
        const char *name;
        const char *types;
        Method method;
    } methods[];
} MethodList;

#define CLASS_IS_META     0x2
#define CLASS_IS_RESOLVED 0x8

struct Class
{
    Class *isa;
    Class *super; /* the compiler stores the name here */
    const char *name;
    long version;
    unsigned long info;
    long instance_size; /* the compiler stores the negated size without the superclass here */
    int *ivars;         /* starts with the count */
    MethodList *methods;
    void *unused[5];
    long abi_version;
    int **ivar_offsets;
};

typedef struct Module
{
    unsigned long version;
    unsigned long size;
    const char *name;
    struct
    {
        unsigned long num_selectors;
        void *selectors;
        unsigned short num_classes;
        unsigned short num_categories;
        void *definitions[];
    } *symbols;
} Module;

typedef struct Slot
{
    void *unused[3];
    int version;
    Method method;
} Slot;

typedef struct Super
{
    void *receiver;
    Class *super;
} Super;

/* In front of every object */
typedef struct Header
{
    int refcount;
    int class_index;
    void *padding;
} Header;

#define HEADER(object) ((Header *)(object)-1)

static Class *classes[128];
static int num_objects[SDL_arraysize(classes)];
static int num_classes;
static pthread_once_t classes_once = PTHREAD_ONCE_INIT;

static void Fail(const char *message, const char *detail)
{
    fprintf(stderr, "objc_runtime: %s %s\n", message, detail);
    abort();
}

/* Classes */

extern void __objc_exec_class(Module *module);
extern void *objc_lookup_class(const char *name);
extern void *objc_get_class(const char *name);
extern Slot *objc_msg_lookup_sender(void **receiver, Selector *selector, void *sender);
extern Slot *objc_slot_lookup_super(Super *super, Selector *selector);
extern const char *sel_getName(Selector *selector);
extern void objc_enumerationMutation(void *collection);

/* This is called by a constructor of every source file */
void __objc_exec_class(Module *module)
{
    int i;

    for (i = 0; i < module->symbols->num_classes; ++i) {
        if (num_classes == (int)SDL_arraysize(classes)) {
            Fail("too many classes in", module->name);
        }
        classes[num_classes++] = (Class *)module->symbols->definitions[i];
    }
}

static Class *FindClass(const char *name)
{
    int i;

    for (i = 0; i < num_classes; ++i) {
        if (strcmp(classes[i]->name, name) == 0) {
            return classes[i];
        }
    }
    return NULL;
}

/* The compiler doesn't know the size of the superclass */
static void ResolveClass(Class *c)
{
    int i;

    if (c->info & CLASS_IS_RESOLVED) {
        return; /* it is the superclass of an earlier one */
    }
    c->info |= CLASS_IS_RESOLVED;
    c->instance_size = -c->instance_size;

    if (c->super) {
        const char *name = (const char *)c->super;
        const long alignment = 16;
        long size;

        c->super = FindClass(name);
        if (!c->super) {
            Fail("missing superclass", name);
        }
        ResolveClass(c->super);
        c->isa->super = c->super->isa;
        size = (c->super->instance_size + alignment - 1) & ~(alignment - 1);
        for (i = 0; i < (c->ivars ? *c->ivars : 0); ++i) {
            *c->ivar_offsets[i] += (int)size;
        }
        c->instance_size += size;
    } else {
        c->isa->super = c; /* the class methods of a root class include its instance methods */
    }
}

static void ResolveClasses(void)
{
    int i;

    for (i = 0; i < num_classes; ++i) {
        ResolveClass(classes[i]);
    }
}

void *objc_lookup_class(const char *name)
{
    Class *c;

    pthread_once(&classes_once, ResolveClasses);
    c = FindClass(name);
    if (!c) {
        Fail("missing class", name);
    }
    return c;
}

void *objc_get_class(const char *name)
{
    return objc_lookup_class(name);
}

static Method FindMethod(Class *c, const char *name)
{
    pthread_once(&classes_once, ResolveClasses);
    for (; c; c = c->super) {
        const MethodList *list;
        int i;

        for (list = c->methods; list; list = list->next) {
            for (i = 0; i < list->count; ++i) {
                if (strcmp(list->methods[i].name, name) == 0) {
                    return list->methods[i].method;
                }
            }
        }
    }
    return NULL;
}

/* What a message to nil returns */
static long ReturnZero(void)
{
    return 0;
}

static Slot *GetSlot(Class *c, const char *name)
{
    static __thread Slot slot;

    slot.method = FindMethod(c, name);
    if (!slot.method) {
        fprintf(stderr, "objc_runtime: %s%s doesn't respond to %s\n", (c->info & CLASS_IS_META) ? "class " : "", c->name, name);
        abort();
    }
    return &slot;
}

Slot *objc_msg_lookup_sender(void **receiver, Selector *selector, void *sender)
{
    static Slot nil_slot = { { NULL, NULL, NULL }, 0, (Method)ReturnZero };

    (void)sender;
    if (!*receiver) {
        return &nil_slot;
    }
    return GetSlot(*(Class **)*receiver, selector->name);
}

Slot *objc_slot_lookup_super(Super *super, Selector *selector)
{
    return GetSlot(super->super, selector->name);
}

const char *sel_getName(Selector *selector)
{
    return selector->name;
}

void objc_enumerationMutation(void *collection)
{
    Fail("changed during the enumeration:", (*(Class **)collection)->name);
}

/* Blocks */

#define BLOCK_HAS_COPY_DISPOSE (1 << 25)
#define BLOCK_FIELD_IS_OBJECT  3
#define BLOCK_FIELD_IS_BLOCK   7

typedef struct Block
{
    void **isa;
    int flags;
    int refcount;
    void (*invoke)(void);
    struct
    {
        unsigned long reserved;
        unsigned long size;
        void (*copy)(void *dst, const void *src);
        void (*dispose)(const void *block);
    } *descriptor;
} Block;

extern void *_NSConcreteStackBlock[32];
extern void *_NSConcreteGlobalBlock[32];
void *_NSConcreteStackBlock[32];
void *_NSConcreteGlobalBlock[32];
static void *heap_block_class[32];

extern void *_Block_copy(const void *block);
extern void _Block_release(const void *block);
extern void _Block_object_assign(void *dst, const void *object, const int flags);
extern void _Block_object_dispose(const void *object, const int flags);
extern void *objc_retainBlock(void *block);

static bool IsBlock(const void *object)
{
    void *isa = *(void *const *)object;
    return isa == _NSConcreteStackBlock || isa == _NSConcreteGlobalBlock || isa == heap_block_class;
}

void *_Block_copy(const void *source)
{
    Block *block = (Block *)source;
    Block *copy;

    if (!block || block->isa == _NSConcreteGlobalBlock) {
        return block;
    }
    if (block->isa == heap_block_class) {
        __atomic_add_fetch(&block->refcount, 1, __ATOMIC_SEQ_CST);
        return block;
    }
    copy = (Block *)malloc(block->descriptor->size);
    if (!copy) {
        Fail("out of memory", "");
    }
    memcpy(copy, block, block->descriptor->size);
    copy->isa = heap_block_class;
    copy->refcount = 1;
    if (block->flags & BLOCK_HAS_COPY_DISPOSE) {
        block->descriptor->copy(copy, block);
    }
    return copy;
}

void _Block_release(const void *source)
{
    Block *block = (Block *)source;

    if (block && block->isa == heap_block_class && __atomic_sub_fetch(&block->refcount, 1, __ATOMIC_SEQ_CST) == 0) {
        if (block->flags & BLOCK_HAS_COPY_DISPOSE) {
            block->descriptor->dispose(block);
        }
        free(block);
    }
}

void *objc_retainBlock(void *block)
{
    return _Block_copy(block);
}

/* Reference counting */

extern void *objc_retain(void *object);
extern void objc_release(void *object);
extern void *objc_autorelease(void *object);
extern void *objc_autoreleaseReturnValue(void *object);
extern void *objc_retainAutorelease(void *object);
extern void *objc_retainAutoreleaseReturnValue(void *object);
extern void *objc_retainAutoreleasedReturnValue(void *object);
extern void *objc_unsafeClaimAutoreleasedReturnValue(void *object);
extern void *objc_claimAutoreleasedReturnValue(void *object);
extern void objc_storeStrong(void **variable, void *object);
extern void objc_setProperty_nonatomic_copy(void *object, Selector *selector, void *value, ptrdiff_t offset);
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *pool);
extern void *objc_storeWeak(void **variable, void *object);
extern void *objc_initWeak(void **variable, void *object);
extern void objc_destroyWeak(void **variable);
extern void *objc_loadWeak(void **variable);
extern void *objc_loadWeakRetained(void **variable);
extern void objc_copyWeak(void **dst, void **src);
extern void objc_moveWeak(void **dst, void **src);

/* Classes and constant strings live forever */
static bool IsCounted(void *object)
{
    const Class *c = *(Class **)object;
    return !(c->info & CLASS_IS_META) && strcmp(c->name, "NSConstantString") != 0;
}

void *objc_retain(void *object)
{
    if (!object) {
        return NULL;
    }
    if (IsBlock(object)) {
        return _Block_copy(object);
    }
    if (IsCounted(object)) {
        __atomic_add_fetch(&HEADER(object)->refcount, 1, __ATOMIC_SEQ_CST);
    }
    return object;
}

void objc_release(void *object)
{
    if (!object) {
        return;
    }
    if (IsBlock(object)) {
        _Block_release(object);
    } else if (IsCounted(object)) {
        const int refcount = __atomic_sub_fetch(&HEADER(object)->refcount, 1, __ATOMIC_SEQ_CST);

        if (refcount < 0) {
            Fail("released too often:", (*(Class **)object)->name);
        }
        if (refcount == 0) {
            ((void (*)(void *, Selector *))GetSlot(*(Class **)object, "dealloc")->method)(object, NULL);
        }
    }
}

void objc_storeStrong(void **variable, void *object)
{
    void *old = *variable;

    objc_retain(object);
    *variable = object;
    objc_release(old);
}

void objc_setProperty_nonatomic_copy(void *object, Selector *selector, void *value, ptrdiff_t offset)
{
    void **variable = (void **)((char *)object + offset);
    void *old = *variable;

    if (value && !IsBlock(value)) {
        Fail("only blocks can be copied:", selector->name);
    }
    *variable = _Block_copy(value);
    objc_release(old);
}

void _Block_object_assign(void *dst, const void *object, const int flags)
{
    if (flags == BLOCK_FIELD_IS_OBJECT || flags == BLOCK_FIELD_IS_BLOCK) {
        *(void **)dst = objc_retain((void *)object);
    } else {
        Fail("unsupported capture in a block", "");
    }
}

void _Block_object_dispose(const void *object, const int flags)
{
    (void)flags;
    objc_release((void *)object);
}

static __thread void **pool;
static __thread size_t pool_count;
static __thread size_t pool_capacity;

void *objc_autoreleasePoolPush(void)
{
    return (void *)pool_count;
}

void objc_autoreleasePoolPop(void *mark)
{
    while (pool_count > (size_t)mark) {
        objc_release(pool[--pool_count]);
    }
    if (pool_count == 0) {
        free(pool);
        pool = NULL;
        pool_capacity = 0;
    }
}

void *objc_autorelease(void *object)
{
    if (!object) {
        return NULL;
    }
    if (pool_count == pool_capacity) {
        pool_capacity = pool_capacity ? pool_capacity * 2 : 64;
        pool = (void **)realloc(pool, pool_capacity * sizeof(*pool));
        if (!pool) {
            Fail("out of memory", "");
        }
    }
    pool[pool_count++] = object;
    return object;
}

void *objc_autoreleaseReturnValue(void *object)
{
    return objc_autorelease(object);
}

void *objc_retainAutorelease(void *object)
{
    return objc_autorelease(objc_retain(object));
}

void *objc_retainAutoreleaseReturnValue(void *object)
{
    return objc_retainAutorelease(object);
}

void *objc_retainAutoreleasedReturnValue(void *object)
{
    return objc_retain(object);
}

void *objc_claimAutoreleasedReturnValue(void *object)
{
    return objc_retain(object);
}

void *objc_unsafeClaimAutoreleasedReturnValue(void *object)
{
    return object;
}

/* Weak references, there are few of them */

static void **weak_variables[256];
static pthread_mutex_t weak_mutex = PTHREAD_MUTEX_INITIALIZER;

void *objc_storeWeak(void **variable, void *object)
{
    int i, unused = -1;

    pthread_mutex_lock(&weak_mutex);
    *variable = object;
    for (i = 0; i < (int)SDL_arraysize(weak_variables); ++i) {
        if (weak_variables[i] == variable) {
            break;
        }
        if (!weak_variables[i] && unused < 0) {
            unused = i;
        }
    }
    if (i == (int)SDL_arraysize(weak_variables)) {
        i = unused;
    }
    if (i >= 0) {
        weak_variables[i] = object ? variable : NULL;
    } else if (object) {
        Fail("too many weak references", "");
    }
    pthread_mutex_unlock(&weak_mutex);
    return object;
}

void *objc_initWeak(void **variable, void *object)
{
    return objc_storeWeak(variable, object);
}

void objc_destroyWeak(void **variable)
{
    objc_storeWeak(variable, NULL);
}

void *objc_loadWeakRetained(void **variable)
{
    void *object;

    pthread_mutex_lock(&weak_mutex);
    object = objc_retain(*variable);
    pthread_mutex_unlock(&weak_mutex);
    return object;
}

void *objc_loadWeak(void **variable)
{
    return objc_autorelease(objc_loadWeakRetained(variable));
}

void objc_copyWeak(void **dst, void **src)
{
    objc_storeWeak(dst, *src);
}

void objc_moveWeak(void **dst, void **src)
{
    objc_storeWeak(dst, *src);
    objc_storeWeak(src, NULL);
}

static void ClearWeakReferences(void *object)
{
    int i;

    pthread_mutex_lock(&weak_mutex);
    for (i = 0; i < (int)SDL_arraysize(weak_variables); ++i) {
        if (weak_variables[i] && *weak_variables[i] == object) {
            *weak_variables[i] = NULL;
            weak_variables[i] = NULL;
        }
    }
    pthread_mutex_unlock(&weak_mutex);
}

/* For NSObject */

void *FakeObjC_Alloc(void *class_object)
{
    Class *c = (Class *)class_object;
    Header *header;
    int i = 0;

    while (classes[i] != c) {
        ++i;
    }
    header = (Header *)calloc(1, sizeof(*header) + c->instance_size);
    if (!header) {
        Fail("out of memory", "");
    }
    header->refcount = 1;
    header->class_index = i;
    __atomic_add_fetch(&num_objects[i], 1, __ATOMIC_SEQ_CST);
    *(Class **)(header + 1) = c;
    return header + 1;
}

void FakeObjC_Dealloc(void *object)
{
    const Class *c;

    ClearWeakReferences(object);

    /* Release what the instance variables hold */
    for (c = *(Class **)object; c; c = c->super) {
        const MethodList *list;
        int i;

        for (list = c->methods; list; list = list->next) {
            for (i = 0; i < list->count; ++i) {
                if (strcmp(list->methods[i].name, ".cxx_destruct") == 0) {
                    ((void (*)(void *, Selector *))list->methods[i].method)(object, NULL);
                }
            }
        }
    }
    __atomic_sub_fetch(&num_objects[HEADER(object)->class_index], 1, __ATOMIC_SEQ_CST);
    free(HEADER(object));
}

void *FakeObjC_GetClass(void *object)
{
    return *(Class **)object;
}

bool FakeObjC_IsKindOf(void *object, void *class_object)
{
    const Class *c;

    for (c = *(Class **)object; c; c = c->super) {
        if (c == class_object) {
            return true;
        }
    }
    return false;
}

bool FakeObjC_RespondsTo(void *object, const char *selector)
{
    return FindMethod(*(Class **)object, selector) != NULL;
}

int FakeObjC_CountObjects(const char *class_name)
{
    int i;

    for (i = 0; i < num_classes; ++i) {
        if (strcmp(classes[i]->name, class_name) == 0) {
            return __atomic_load_n(&num_objects[i], __ATOMIC_SEQ_CST);
        }
    }
    Fail("missing class", class_name);
    return 0;
}
