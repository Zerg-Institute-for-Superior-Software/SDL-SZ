/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A small Objective-C runtime, so that the tests don't need one from the system.
 *
 * It implements what clang calls for the simplest ABI that has automatic reference counting,
 * -fobjc-runtime=objfw. It is slow, it only works on one thread, and it stops the program for
 * everything that a real runtime would throw an exception for. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What the compiler generates */

typedef void (*FakeIMP)(void);

typedef struct FakeSelector
{
    const char *name;
    const char *types;
} FakeSelector;

typedef struct FakeMethod
{
    const char *name;
    const char *types;
    FakeIMP imp;
} FakeMethod;

typedef struct FakeMethodList
{
    struct FakeMethodList *next;
    int count;
    FakeMethod methods[];
} FakeMethodList;

typedef struct FakeIvar
{
    const char *name;
    const char *type;
    int offset;
} FakeIvar;

typedef struct FakeIvarList
{
    int count;
    FakeIvar ivars[];
} FakeIvarList;

#define CLASS_IS_META  0x02
#define CLASS_RESOLVED 0x10000 /* Not used by the compiler */

typedef struct FakeClass
{
    struct FakeClass *isa;
    struct FakeClass *superclass; /* This is the name of the class until the class is resolved */
    const char *name;
    long version;
    unsigned long info;
    long instance_size; /* This is negative and without the size of the superclass until the class is resolved */
    FakeIvarList *ivars;
    FakeMethodList *methods;
    void *unused[5];
    long abi_version;
    int **ivar_offsets;
    void *properties;
} FakeClass;

typedef struct FakeCategory
{
    const char *name;
    const char *class_name;
    FakeMethodList *instance_methods;
    FakeMethodList *class_methods;
    void *protocols;
} FakeCategory;

typedef struct FakeSymbols
{
    long num_selectors;
    FakeSelector *selectors;
    unsigned short num_classes;
    unsigned short num_categories;
    void *definitions[];
} FakeSymbols;

typedef struct FakeModule
{
    long version;
    long size;
    const char *name;
    FakeSymbols *symbols;
} FakeModule;

typedef struct FakeSuper
{
    void *receiver;
    FakeClass *superclass;
} FakeSuper;

/* The start of every object that isn't a class, a string constant or a block, see NSObject in fakefoundation.h */
typedef struct FakeObject
{
    FakeClass *isa;
    long references;
} FakeObject;

static void fail(const char *format, const char *a, const char *b)
{
    printf("fakeobjc: ");
    printf(format, a, b);
    printf("\n");
    fflush(stdout);
    abort();
}

static void *check_alloc(void *memory)
{
    if (!memory) {
        fail("out of memory", "", "");
    }
    return memory;
}

/* Classes */

static FakeClass *classes[256];
static int num_classes;
static FakeCategory *categories[64];
static int num_categories;

void __objc_exec_class(FakeModule *module);
void __objc_exec_class(FakeModule *module)
{
    const FakeSymbols *symbols = module->symbols;
    int i;

    for (i = 0; i < symbols->num_classes; ++i) {
        if (num_classes == (int)(sizeof(classes) / sizeof(classes[0]))) {
            fail("too many classes", "", "");
        }
        classes[num_classes++] = (FakeClass *)symbols->definitions[i];
    }
    for (i = 0; i < symbols->num_categories; ++i) {
        if (num_categories == (int)(sizeof(categories) / sizeof(categories[0]))) {
            fail("too many categories", "", "");
        }
        categories[num_categories++] = (FakeCategory *)symbols->definitions[symbols->num_classes + i];
    }
}

static FakeClass *find_class(const char *name)
{
    int i;

    for (i = 0; i < num_classes; ++i) {
        if (strcmp(classes[i]->name, name) == 0) {
            return classes[i];
        }
    }
    fail("there is no class %s", name, "");
    return NULL;
}

/* Connects a class with its superclass, and moves its instance variables behind those of the superclass */
static void resolve_class(FakeClass *cls)
{
    const char *super_name = (const char *)cls->superclass;
    FakeClass *super = NULL;
    long base = 0;
    int i;

    if (cls->info & CLASS_RESOLVED) {
        return;
    }
    cls->info |= CLASS_RESOLVED;

    if (super_name) {
        super = find_class(super_name);
        resolve_class(super);
        base = (super->instance_size + 15) & ~15L;
    }
    cls->superclass = super;
    cls->isa->superclass = super ? super->isa : cls;

    cls->instance_size = base - cls->instance_size;
    if (cls->ivars) {
        for (i = 0; i < cls->ivars->count; ++i) {
            cls->ivars->ivars[i].offset += (int)base;
            *cls->ivar_offsets[i] += (int)base;
        }
    }
}

static FakeIMP find_in_list(const FakeMethodList *list, const char *name)
{
    int i;

    for (; list; list = list->next) {
        for (i = 0; i < list->count; ++i) {
            if (strcmp(list->methods[i].name, name) == 0) {
                return list->methods[i].imp;
            }
        }
    }
    return NULL;
}

static FakeIMP find_method(const FakeClass *cls, const char *name)
{
    FakeIMP imp;
    int i;

    for (; cls; cls = cls->superclass) {
        for (i = 0; i < num_categories; ++i) {
            if (strcmp(categories[i]->class_name, cls->name) == 0) {
                imp = find_in_list((cls->info & CLASS_IS_META) ? categories[i]->class_methods : categories[i]->instance_methods, name);
                if (imp) {
                    return imp;
                }
            }
        }
        imp = find_in_list(cls->methods, name);
        if (imp) {
            return imp;
        }
    }
    return NULL;
}

static bool is_class(const void *receiver)
{
    return (((const FakeClass *)receiver)->isa->info & CLASS_IS_META) != 0;
}

static void *nil_method(void)
{
    return NULL;
}

FakeIMP objc_msg_lookup(void *receiver, const FakeSelector *selector);
FakeIMP objc_msg_lookup(void *receiver, const FakeSelector *selector)
{
    FakeClass *cls;
    FakeIMP imp;

    if (!receiver) {
        return (FakeIMP)nil_method;
    }

    cls = ((FakeClass *)receiver)->isa;
    resolve_class(is_class(receiver) ? (FakeClass *)receiver : cls);
    imp = find_method(cls, selector->name);
    if (!imp) {
        fail(is_class(receiver) ? "+[%s %s]: unrecognized selector" : "-[%s %s]: unrecognized selector", cls->name, selector->name);
    }
    return imp;
}

FakeIMP objc_msg_lookup_stret(void *receiver, const FakeSelector *selector);
FakeIMP objc_msg_lookup_stret(void *receiver, const FakeSelector *selector)
{
    return objc_msg_lookup(receiver, selector);
}

FakeIMP objc_msg_lookup_super(FakeSuper *super, const FakeSelector *selector);
FakeIMP objc_msg_lookup_super(FakeSuper *super, const FakeSelector *selector)
{
    const FakeIMP imp = find_method(super->superclass, selector->name);

    if (!imp) {
        fail("[super %s]: unrecognized selector in %s", selector->name, super->superclass->name);
    }
    return imp;
}

FakeIMP objc_msg_lookup_super_stret(FakeSuper *super, const FakeSelector *selector);
FakeIMP objc_msg_lookup_super_stret(FakeSuper *super, const FakeSelector *selector)
{
    return objc_msg_lookup_super(super, selector);
}

/* For -isKindOfClass: and -respondsToSelector: */
bool FakeObjC_IsKindOfClass(const void *object, const void *cls);
bool FakeObjC_IsKindOfClass(const void *object, const void *cls)
{
    const FakeClass *i;

    for (i = ((const FakeObject *)object)->isa; i; i = i->superclass) {
        if (i == cls) {
            return true;
        }
    }
    return false;
}

bool FakeObjC_RespondsToSelector(const void *object, const FakeSelector *selector);
bool FakeObjC_RespondsToSelector(const void *object, const FakeSelector *selector)
{
    return find_method(((const FakeObject *)object)->isa, selector->name) != NULL;
}

/* Calls a method that has an object as its only parameter */
void FakeObjC_SendMessage(void *receiver, const FakeSelector *selector, void *argument);
void FakeObjC_SendMessage(void *receiver, const FakeSelector *selector, void *argument)
{
    ((void (*)(void *, const FakeSelector *, void *))objc_msg_lookup(receiver, selector))(receiver, selector, argument);
}

/* Objects */

typedef struct LiveObject
{
    const FakeObject *object;
    const char *class_name;
} LiveObject;

typedef struct WeakReference
{
    void **location;
    void *object;
} WeakReference;

static LiveObject *live_objects;
static int num_live_objects;
static int max_live_objects;
static WeakReference *weak_references;
static int num_weak_references;
static int max_weak_references;

/* Like Apple's runtime, this gets the memory from calloc(), and the object is at the start of it */
void *FakeObjC_CreateInstance(FakeClass *cls);
void *FakeObjC_CreateInstance(FakeClass *cls)
{
    FakeObject *object;

    resolve_class(cls);
    object = (FakeObject *)check_alloc(calloc(1, (size_t)cls->instance_size));
    object->isa = cls;
    object->references = 1;

    if (num_live_objects == max_live_objects) {
        max_live_objects += 256;
        live_objects = (LiveObject *)check_alloc(realloc(live_objects, max_live_objects * sizeof(*live_objects)));
    }
    live_objects[num_live_objects].object = object;
    live_objects[num_live_objects].class_name = cls->name;
    ++num_live_objects;
    return object;
}

/* The number of objects of a class that were created and not deallocated */
int FakeObjC_CountObjects(const char *class_name);
int FakeObjC_CountObjects(const char *class_name)
{
    int i, count = 0;

    for (i = 0; i < num_live_objects; ++i) {
        if (strcmp(live_objects[i].class_name, class_name) == 0) {
            ++count;
        }
    }
    return count;
}

static void destroy_object(FakeObject *object)
{
    static const FakeSelector dealloc_selector = { "dealloc", NULL };
    static const FakeSelector destruct_selector = { ".cxx_destruct", NULL };
    const FakeClass *cls;
    int i;

    for (i = 0; i < num_weak_references; ++i) {
        if (weak_references[i].object == object) {
            *weak_references[i].location = NULL;
            weak_references[i].object = NULL;
        }
    }

    ((void (*)(void *, const FakeSelector *))find_method(object->isa, dealloc_selector.name))(object, &dealloc_selector);

    /* This releases the instance variables */
    for (cls = object->isa; cls; cls = cls->superclass) {
        const FakeIMP imp = find_in_list(cls->methods, destruct_selector.name);
        if (imp) {
            ((void (*)(void *, const FakeSelector *))imp)(object, &destruct_selector);
        }
    }

    for (i = num_live_objects - 1; i >= 0; --i) {
        if (live_objects[i].object == object) {
            live_objects[i] = live_objects[--num_live_objects];
            break;
        }
    }
    free(object);
}

/* Blocks */

#define BLOCK_REFERENCES       0x0000fffe
#define BLOCK_REFERENCE        0x00000002
#define BLOCK_IS_ON_HEAP       0x01000000
#define BLOCK_HAS_COPY_DISPOSE 0x02000000
#define BLOCK_IS_GLOBAL        0x10000000

#define FIELD_IS_OBJECT 3
#define FIELD_IS_BLOCK  7
#define FIELD_IS_BYREF  8

typedef struct FakeBlock
{
    void *isa;
    int flags;
    int reserved;
    void (*invoke)(void *block, ...);
    struct
    {
        unsigned long reserved;
        unsigned long size;
        void (*copy)(void *dst, const void *src);
        void (*dispose)(const void *block);
    } *descriptor;
} FakeBlock;

/* A __block variable */
typedef struct FakeByref
{
    void *isa;
    struct FakeByref *forwarding;
    int flags;
    int size;
    void (*keep)(struct FakeByref *dst, struct FakeByref *src);
    void (*destroy)(struct FakeByref *byref);
} FakeByref;

void *_NSConcreteStackBlock[32];
void *_NSConcreteGlobalBlock[32];

static bool is_block(const void *object)
{
    const void *isa = ((const FakeBlock *)object)->isa;
    return isa == _NSConcreteStackBlock || isa == _NSConcreteGlobalBlock;
}

static void *copy_block(const void *object)
{
    FakeBlock *block = (FakeBlock *)object;
    FakeBlock *copy;

    if (!block || (block->flags & BLOCK_IS_GLOBAL)) {
        return block;
    }
    if (block->flags & BLOCK_IS_ON_HEAP) {
        block->flags += BLOCK_REFERENCE;
        return block;
    }
    copy = (FakeBlock *)check_alloc(malloc(block->descriptor->size));
    memcpy(copy, block, block->descriptor->size);
    copy->flags = (block->flags & ~BLOCK_REFERENCES) | BLOCK_IS_ON_HEAP | BLOCK_REFERENCE;
    if (copy->flags & BLOCK_HAS_COPY_DISPOSE) {
        copy->descriptor->copy(copy, block);
    }
    return copy;
}

static void release_block(FakeBlock *block)
{
    if (!(block->flags & BLOCK_IS_ON_HEAP)) {
        return;
    }
    block->flags -= BLOCK_REFERENCE;
    if (!(block->flags & BLOCK_REFERENCES)) {
        if (block->flags & BLOCK_HAS_COPY_DISPOSE) {
            block->descriptor->dispose(block);
        }
        free(block);
    }
}

/* Reference counting */

static bool is_counted(const void *object)
{
    const FakeClass *isa = ((const FakeObject *)object)->isa;
    return strcmp(isa->name, "NSConstantString") != 0 && !(isa->info & CLASS_IS_META);
}

void *objc_retain(void *object);
void *objc_retain(void *object)
{
    if (object) {
        if (is_block(object)) {
            return copy_block(object);
        }
        if (is_counted(object)) {
            ++((FakeObject *)object)->references;
        }
    }
    return object;
}

void objc_release(void *object);
void objc_release(void *object)
{
    if (object) {
        if (is_block(object)) {
            release_block((FakeBlock *)object);
        } else if (is_counted(object) && --((FakeObject *)object)->references == 0) {
            destroy_object((FakeObject *)object);
        }
    }
}

void *objc_retainBlock(void *object);
void *objc_retainBlock(void *object)
{
    return copy_block(object);
}

void objc_storeStrong(void **location, void *object);
void objc_storeStrong(void **location, void *object)
{
    void *old = *location;

    objc_retain(object);
    *location = object;
    objc_release(old);
}

static void *pool[4096];
static size_t pool_size;

void *objc_autoreleasePoolPush(void);
void *objc_autoreleasePoolPush(void)
{
    return &pool[pool_size];
}

void objc_autoreleasePoolPop(void *start);
void objc_autoreleasePoolPop(void *start)
{
    while (&pool[pool_size] != (void **)start) {
        objc_release(pool[--pool_size]);
    }
}

void *objc_autorelease(void *object);
void *objc_autorelease(void *object)
{
    if (object) {
        if (pool_size == sizeof(pool) / sizeof(pool[0])) {
            fail("the autorelease pool is full", "", "");
        }
        pool[pool_size++] = object;
    }
    return object;
}

void *objc_autoreleaseReturnValue(void *object);
void *objc_autoreleaseReturnValue(void *object)
{
    return objc_autorelease(object);
}

void *objc_retainAutorelease(void *object);
void *objc_retainAutorelease(void *object)
{
    return objc_autorelease(objc_retain(object));
}

void *objc_retainAutoreleaseReturnValue(void *object);
void *objc_retainAutoreleaseReturnValue(void *object)
{
    return objc_retainAutorelease(object);
}

void *objc_retainAutoreleasedReturnValue(void *object);
void *objc_retainAutoreleasedReturnValue(void *object)
{
    return objc_retain(object);
}

void *objc_unsafeClaimAutoreleasedReturnValue(void *object);
void *objc_unsafeClaimAutoreleasedReturnValue(void *object)
{
    return object;
}

/* Weak references */

static WeakReference *find_weak_reference(void **location)
{
    int i;

    for (i = 0; i < num_weak_references; ++i) {
        if (weak_references[i].location == location) {
            return &weak_references[i];
        }
    }
    return NULL;
}

void *objc_storeWeak(void **location, void *object);
void *objc_storeWeak(void **location, void *object)
{
    WeakReference *reference = find_weak_reference(location);

    if (!reference) {
        if (num_weak_references == max_weak_references) {
            max_weak_references += 64;
            weak_references = (WeakReference *)check_alloc(realloc(weak_references, max_weak_references * sizeof(*weak_references)));
        }
        reference = &weak_references[num_weak_references++];
        reference->location = location;
    }
    reference->object = object;
    *location = object;
    return object;
}

void *objc_initWeak(void **location, void *object);
void *objc_initWeak(void **location, void *object)
{
    return objc_storeWeak(location, object);
}

void objc_destroyWeak(void **location);
void objc_destroyWeak(void **location)
{
    WeakReference *reference = find_weak_reference(location);

    if (reference) {
        *reference = weak_references[--num_weak_references];
    }
}

void *objc_loadWeakRetained(void **location);
void *objc_loadWeakRetained(void **location)
{
    return objc_retain(*location);
}

void *objc_loadWeak(void **location);
void *objc_loadWeak(void **location)
{
    return objc_retainAutorelease(*location);
}

void objc_copyWeak(void **dst, void **src);
void objc_copyWeak(void **dst, void **src)
{
    objc_storeWeak(dst, *src);
}

void objc_moveWeak(void **dst, void **src);
void objc_moveWeak(void **dst, void **src)
{
    objc_storeWeak(dst, *src);
    objc_destroyWeak(src);
}

/* The variables that a block captures */

void _Block_object_assign(void *dst, const void *object, int flags);
void _Block_object_assign(void *dst, const void *object, int flags)
{
    if (flags & FIELD_IS_BYREF) {
        FakeByref *byref = ((FakeByref *)object)->forwarding;

        if (!(byref->flags & BLOCK_IS_ON_HEAP)) {
            FakeByref *copy = (FakeByref *)check_alloc(malloc((size_t)byref->size));

            memcpy(copy, byref, (size_t)byref->size);
            copy->flags |= BLOCK_IS_ON_HEAP | BLOCK_REFERENCE; /* The reference of the function that has the variable */
            copy->forwarding = copy;
            byref->forwarding = copy;
            if (copy->flags & BLOCK_HAS_COPY_DISPOSE) {
                copy->keep(copy, byref);
            }
            byref = copy;
        }
        byref->flags += BLOCK_REFERENCE;
        *(void **)dst = byref;
    } else if ((flags & FIELD_IS_BLOCK) == FIELD_IS_BLOCK) {
        *(void **)dst = copy_block(object);
    } else if ((flags & FIELD_IS_OBJECT) == FIELD_IS_OBJECT) {
        *(void **)dst = objc_retain((void *)object);
    }
}

void _Block_object_dispose(const void *object, int flags);
void _Block_object_dispose(const void *object, int flags)
{
    if (flags & FIELD_IS_BYREF) {
        FakeByref *byref = ((FakeByref *)object)->forwarding;

        if (byref->flags & BLOCK_IS_ON_HEAP) {
            byref->flags -= BLOCK_REFERENCE;
            if (!(byref->flags & BLOCK_REFERENCES)) {
                if (byref->flags & BLOCK_HAS_COPY_DISPOSE) {
                    byref->destroy(byref);
                }
                free(byref);
            }
        }
    } else {
        objc_release((void *)object);
    }
}

/* Properties that the compiler doesn't access directly */

void *objc_getProperty(void *self, const FakeSelector *selector, ptrdiff_t offset, bool atomic);
void *objc_getProperty(void *self, const FakeSelector *selector, ptrdiff_t offset, bool atomic)
{
    return objc_retainAutorelease(*(void **)((char *)self + offset));
}

void objc_setProperty(void *self, const FakeSelector *selector, ptrdiff_t offset, void *value, bool atomic, signed char copy);
void objc_setProperty(void *self, const FakeSelector *selector, ptrdiff_t offset, void *value, bool atomic, signed char copy)
{
    static const FakeSelector copy_selector = { "copy", NULL };
    void **location = (void **)((char *)self + offset);
    void *old = *location;

    if (copy && value) {
        *location = is_block(value) ? copy_block(value) : ((void *(*)(void *, const FakeSelector *))objc_msg_lookup(value, &copy_selector))(value, &copy_selector);
    } else {
        *location = objc_retain(value);
    }
    objc_release(old);
}

/* Errors */

void objc_enumerationMutation(void *object);
void objc_enumerationMutation(void *object)
{
    fail("a collection was changed while it was enumerated", "", "");
}

void objc_exception_throw(void *exception);
void objc_exception_throw(void *exception)
{
    fail("an exception was thrown", "", "");
}

int __gnu_objc_personality_v0(void);
int __gnu_objc_personality_v0(void)
{
    fail("exceptions are not supported", "", "");
    return 0;
}
