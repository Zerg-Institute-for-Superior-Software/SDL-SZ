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

#include "SDL_hints_c.h"
#include "SDL_properties_c.h"
#include "core/linux/SDL_ubuntu_touch.h"


typedef struct
{
    SDL_PropertyType type;

    union {
        void *pointer_value;
        char *string_value;
        Sint64 number_value;
        float float_value;
        bool boolean_value;
    } value;

    char *string_storage;

    SDL_CleanupPropertyCallback cleanup;
    void *userdata;
} SDL_Property;

typedef struct
{
    SDL_HashTable *props;
    SDL_Mutex *lock;
} SDL_Properties;

#define SDL_PROPERTIES_FAST_SLOTS 1024u

static SDL_InitState SDL_properties_init;
static SDL_HashTable *SDL_properties;
static void *SDL_properties_fast[SDL_PROPERTIES_FAST_SLOTS];
static SDL_AtomicU32 SDL_last_properties_id;
static SDL_AtomicU32 SDL_global_properties;

static SDL_FORCE_INLINE SDL_Properties *SDL_LookupProperties(SDL_PropertiesID props)
{
    if (props < SDL_PROPERTIES_FAST_SLOTS) {
        return (SDL_Properties *)SDL_AtomicLoadPtrAcquire(&SDL_properties_fast[props]);
    }
    SDL_Properties *properties = NULL;
    SDL_FindInHashTable(SDL_properties, (const void *)(uintptr_t)props, (const void **)&properties);
    return properties;
}


// The cleanup function might change the group that the property is in, so when replacing the contents
//  of a property, store the new ones first and then call this with a copy of the old ones.
static void SDL_FreePropertyContents(SDL_Property *property, bool cleanup)
{
    switch (property->type) {
    case SDL_PROPERTY_TYPE_POINTER:
        if (property->cleanup && cleanup) {
            property->cleanup(property->userdata, property->value.pointer_value);
        }
        property->cleanup = NULL;
        property->userdata = NULL;
        break;
    case SDL_PROPERTY_TYPE_STRING:
        if (property->value.string_value) {
            SDL_free(property->value.string_value);
            property->value.string_value = NULL;
        }
        break;
    default:
        break;
    }
    if (property->string_storage) {
        SDL_free(property->string_storage);
        property->string_storage = NULL;
    }
}

static void SDL_FreePropertyWithCleanup(const void *key, const void *value, void *data, bool cleanup)
{
    SDL_Property *property = (SDL_Property *)value;
    if (property) {
        SDL_FreePropertyContents(property, cleanup);
    }
    SDL_free((void *)key);
    SDL_free((void *)value);
}

static void SDLCALL SDL_FreeProperty(void *data, const void *key, const void *value)
{
    SDL_FreePropertyWithCleanup(key, value, data, true);
}

static void SDL_FreeProperties(SDL_Properties *properties)
{
    if (properties) {
        SDL_DestroyHashTable(properties->props);
        SDL_DestroyMutex(properties->lock);
        SDL_free(properties);
    }
}

bool SDL_InitProperties(void)
{
    // A cleanup function that is called by SDL_QuitProperties() can't wait for it to complete.
    if (SDL_GetAtomicInt(&SDL_properties_init.status) == SDL_INIT_STATUS_UNINITIALIZING &&
        SDL_properties_init.thread == SDL_GetCurrentThreadID()) {
        return SDL_SetError("Properties are shutting down");
    }

    if (!SDL_ShouldInit(&SDL_properties_init)) {
        return true;
    }

    SDL_properties = SDL_CreateHashTable(0, true, SDL_HashID, SDL_KeyMatchID, NULL, NULL);
    const bool initialized = (SDL_properties != NULL);
    SDL_SetInitialized(&SDL_properties_init, initialized);
    return initialized;
}

static bool SDLCALL FreeOneProperties(void *userdata, const SDL_HashTable *table, const void *key, const void *value)
{
    SDL_FreeProperties((SDL_Properties *)value);
    return true;  // keep iterating.
}

void SDL_QuitProperties(void)
{
    if (!SDL_ShouldQuit(&SDL_properties_init)) {
        return;
    }

    SDL_PropertiesID props;
    do {
        props = SDL_GetAtomicU32(&SDL_global_properties);
    } while (!SDL_CompareAndSwapAtomicU32(&SDL_global_properties, props, 0));

    if (props) {
        SDL_DestroyProperties(props);
    }

    // this can't just DestroyHashTable with SDL_FreeProperties as the destructor, because
    //  other destructors under this might cause use to attempt a recursive lock on SDL_properties,
    //  which isn't allowed with rwlocks. So manually iterate and free everything.
    SDL_HashTable *properties = SDL_properties;
    SDL_properties = NULL;
    for (Uint32 i = 0; i < SDL_PROPERTIES_FAST_SLOTS; ++i) {
        SDL_SetAtomicPointer(&SDL_properties_fast[i], NULL);
    }
    SDL_IterateHashTable(properties, FreeOneProperties, NULL);
    SDL_DestroyHashTable(properties);

    SDL_SetInitialized(&SDL_properties_init, false);
}

static bool SDL_CheckInitProperties(void)
{
    return SDL_InitProperties();
}

SDL_PropertiesID SDL_GetGlobalProperties(void)
{
    SDL_PropertiesID props = SDL_GetAtomicU32(&SDL_global_properties);
    if (!props) {
        props = SDL_CreateProperties();

        // Set global platform properties
#ifdef SDL_PLATFORM_LINUX
        if (SDL_IsUbuntuTouch()) {
            if (!SDL_SetupUbuntuTouchGlobalProperties(props)) {
                SDL_DestroyProperties(props);
                return 0;
            }
        }
#endif

        if (!SDL_CompareAndSwapAtomicU32(&SDL_global_properties, 0, props)) {
            // Somebody else created global properties before us, just use those
            SDL_DestroyProperties(props);
            props = SDL_GetAtomicU32(&SDL_global_properties);
        }
    }
    return props;
}

SDL_PropertiesID SDL_CreateProperties(void)
{
    if (!SDL_CheckInitProperties()) {
        return 0;
    }

    SDL_Properties *properties = (SDL_Properties *)SDL_calloc(1, sizeof(*properties));
    if (!properties) {
        return 0;
    }

    properties->lock = SDL_CreateMutex();
    if (!properties->lock) {
        SDL_free(properties);
        return 0;
    }

    properties->props = SDL_CreateHashTable(0, false, SDL_HashString, SDL_KeyMatchString, SDL_FreeProperty, NULL);
    if (!properties->props) {
        SDL_DestroyMutex(properties->lock);
        SDL_free(properties);
        return 0;
    }

    SDL_PropertiesID props = 0;
    while (true) {
        const Uint32 cur = SDL_GetAtomicU32(&SDL_last_properties_id);
        props = (cur == SDL_MAX_UINT32) ? 1u : (cur + 1u);
        if (SDL_CompareAndSwapAtomicU32(&SDL_last_properties_id, cur, props)) {
            if (!SDL_FindInHashTable(SDL_properties, (const void *)(uintptr_t)props, NULL)) {
                break;
            }
        }
    }

    if (!SDL_InsertIntoHashTable(SDL_properties, (const void *)(uintptr_t)props, properties, false)) {
        SDL_FreeProperties(properties);
        return 0;
    }

    if (props < SDL_PROPERTIES_FAST_SLOTS) {
        SDL_SetAtomicPointer(&SDL_properties_fast[props], properties);
    }

    return props;  // All done!
}

static bool SDLCALL AddPropertyNameSize(void *userdata, const SDL_HashTable *table, const void *key, const void *value)
{
    size_t *size = (size_t *)userdata;
    *size += SDL_strlen((const char *)key) + 1;
    return true;  // keep iterating.
}

static bool SDLCALL CopyPropertyName(void *userdata, const SDL_HashTable *table, const void *key, const void *value)
{
    char **dst = (char **)userdata;
    const size_t size = SDL_strlen((const char *)key) + 1;
    SDL_memcpy(*dst, key, size);
    *dst += size;
    return true;  // keep iterating.
}

// Copy the names of all properties, one after the other, into a buffer that the caller has to free.
// Application callbacks might add or remove properties, which isn't allowed while iterating the hash table,
//  so loops that call them go through this list instead.
static char *GetPropertyNames(const SDL_Properties *properties, size_t *size)
{
    *size = 0;
    SDL_IterateHashTable(properties->props, AddPropertyNameSize, size);

    char *names = (char *)SDL_malloc(*size);
    if (names) {
        char *dst = names;
        SDL_IterateHashTable(properties->props, CopyPropertyName, &dst);
    }
    return names;
}

typedef struct CopyOnePropertyData
{
    SDL_Properties *dst_properties;
    bool result;
} CopyOnePropertyData;

static bool SDLCALL CopyOneProperty(void *userdata, const SDL_HashTable *table, const void *key, const void *value)
{
    const SDL_Property *src_property = (const SDL_Property *)value;
    if (src_property->cleanup) {
        // Can't copy properties with cleanup functions, we don't know how to duplicate the data
        return true;  // keep iterating.
    }

    CopyOnePropertyData *data = (CopyOnePropertyData *) userdata;
    SDL_Properties *dst_properties = data->dst_properties;
    const char *src_name = (const char *)key;
    SDL_Property *dst_property;

    char *dst_name = SDL_strdup(src_name);
    if (!dst_name) {
        data->result = false;
        return true; // keep iterating (I guess...?)
    }

    dst_property = (SDL_Property *)SDL_malloc(sizeof(*dst_property));
    if (!dst_property) {
        SDL_free(dst_name);
        data->result = false;
        return true; // keep iterating (I guess...?)
    }

    SDL_copyp(dst_property, src_property);
    dst_property->string_storage = NULL;  // the cached string belongs to the source property.
    if (src_property->type == SDL_PROPERTY_TYPE_STRING) {
        dst_property->value.string_value = SDL_strdup(src_property->value.string_value);
        if (!dst_property->value.string_value) {
            SDL_free(dst_name);
            SDL_free(dst_property);
            data->result = false;
            return true; // keep iterating (I guess...?)
        }
    }

    if (!SDL_InsertIntoHashTable(dst_properties->props, dst_name, dst_property, true)) {
        SDL_FreePropertyWithCleanup(dst_name, dst_property, NULL, false);
        data->result = false;
    }

    return true;  // keep iterating.
}

bool SDL_CopyProperties(SDL_PropertiesID src, SDL_PropertiesID dst)
{
    CHECK_PARAM(!src) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!dst) {
        return SDL_InvalidParamError("dst");
    }

    SDL_Properties *src_properties = SDL_LookupProperties(src);
    CHECK_PARAM(!src_properties) {
        return SDL_InvalidParamError("src");
    }
    SDL_Properties *dst_properties = SDL_LookupProperties(dst);
    CHECK_PARAM(!dst_properties) {
        return SDL_InvalidParamError("dst");
    }

    // Always lock in the same order, another thread might be copying in the other direction.
    SDL_Mutex *first_lock = (src < dst) ? src_properties->lock : dst_properties->lock;
    SDL_Mutex *second_lock = (src < dst) ? dst_properties->lock : src_properties->lock;

    bool result = false;
    SDL_LockMutex(first_lock);
    SDL_LockMutex(second_lock);
    {
        // The cleanup functions of overwritten properties might change the source
        size_t size;
        char *names = GetPropertyNames(src_properties, &size);
        if (names) {
            CopyOnePropertyData data = { dst_properties, true };
            for (const char *name = names; name < names + size; name += SDL_strlen(name) + 1) {
                const SDL_Property *src_property = NULL;
                if (SDL_FindInHashTable(src_properties->props, name, (const void **)&src_property)) {
                    CopyOneProperty(&data, src_properties->props, name, src_property);
                }
            }
            SDL_free(names);
            result = data.result;
        }
    }
    SDL_UnlockMutex(second_lock);
    SDL_UnlockMutex(first_lock);

    return result;
}

bool SDL_LockProperties(SDL_PropertiesID props)
{
    CHECK_PARAM(!props) {
        return SDL_InvalidParamError("props");
    }

    SDL_Properties *properties = SDL_properties ? SDL_LookupProperties(props) : NULL;
    CHECK_PARAM(!properties) {
        return SDL_InvalidParamError("props");
    }

    SDL_LockMutex(properties->lock);
    return true;
}

void SDL_UnlockProperties(SDL_PropertiesID props)
{
    if (!props || !SDL_properties) {
        return;
    }

    SDL_Properties *properties = SDL_LookupProperties(props);
    if (!properties) {
        return;
    }

    SDL_UnlockMutex(properties->lock);
}

static bool SDL_SetupPropertyAssignment(SDL_PropertiesID props, const char *name, SDL_Properties **properties)
{
    CHECK_PARAM(!props) {
        return SDL_InvalidParamError("props");
    }
    CHECK_PARAM(!name || !*name) {
        return SDL_InvalidParamError("name");
    }

    *properties = SDL_properties ? SDL_LookupProperties(props) : NULL;
    if (!(*properties)) {
        return SDL_InvalidParamError("props");
    }

    SDL_LockMutex((*properties)->lock);
    return true;
}

static void SDL_CleanupPropertyAssignment(SDL_Properties *properties)
{
    SDL_UnlockMutex(properties->lock);
}

bool SDL_SetPointerPropertyWithCleanup(SDL_PropertiesID props, const char *name, void *value, SDL_CleanupPropertyCallback cleanup, void *userdata)
{
    SDL_Properties *properties = NULL;
    bool result;

    if (value) {
        result = SDL_SetupPropertyAssignment(props, name, &properties);
        if (result) {
            SDL_Property *existing;
            if (SDL_FindInHashTable(properties->props, name, (const void **)&existing)) {
                if (existing->type == SDL_PROPERTY_TYPE_POINTER &&
                    existing->value.pointer_value == value &&
                    existing->cleanup == cleanup &&
                    existing->userdata == userdata) {
                    // The value is already set
                } else {
                    SDL_Property old = *existing;
                    SDL_zerop(existing);
                    existing->type = SDL_PROPERTY_TYPE_POINTER;
                    existing->value.pointer_value = value;
                    existing->cleanup = cleanup;
                    existing->userdata = userdata;
                    SDL_FreePropertyContents(&old, true);
                }
            } else {
                char *key = SDL_strdup(name);
                SDL_Property *property = (SDL_Property *)SDL_calloc(1, sizeof(*property));
                if (property) {
                    property->type = SDL_PROPERTY_TYPE_POINTER;
                    property->value.pointer_value = value;
                    property->cleanup = cleanup;
                    property->userdata = userdata;
                }
                if (!key || !property ||
                    !SDL_InsertIntoHashTable(properties->props, key, property, false)) {
                    SDL_FreePropertyWithCleanup(key, property, NULL, false); // the cleanup function is called below
                    result = false;
                }
            }
            SDL_CleanupPropertyAssignment(properties);
        }
    } else {
        result = SDL_ClearProperty(props, name);
    }

    if (!result && cleanup) {
        cleanup(userdata, value);
    }
    return result;
}

bool SDL_SetPointerProperty(SDL_PropertiesID props, const char *name, void *value)
{
    return SDL_SetPointerPropertyWithCleanup(props, name, value, NULL, NULL);
}

static void SDLCALL CleanupFreeableProperty(void *userdata, void *value)
{
    SDL_free(value);
}

bool SDL_SetFreeableProperty(SDL_PropertiesID props, const char *name, void *value)
{
    return SDL_SetPointerPropertyWithCleanup(props, name, value, CleanupFreeableProperty, NULL);
}

static void SDLCALL CleanupSurface(void *userdata, void *value)
{
    SDL_Surface *surface = (SDL_Surface *)value;

    SDL_DestroySurface(surface);
}

bool SDL_SetSurfaceProperty(SDL_PropertiesID props, const char *name, SDL_Surface *surface)
{
    return SDL_SetPointerPropertyWithCleanup(props, name, surface, CleanupSurface, NULL);
}

bool SDL_SetStringProperty(SDL_PropertiesID props, const char *name, const char *value)
{
    SDL_Properties *properties = NULL;
    bool result;

    if (value) {
        result = SDL_SetupPropertyAssignment(props, name, &properties);
        if (result) {
            SDL_Property *existing;
            if (SDL_FindInHashTable(properties->props, name, (const void **)&existing)) {
                if (existing->type == SDL_PROPERTY_TYPE_STRING &&
                    SDL_strcmp(existing->value.string_value, value) == 0) {
                    // The value is already set
                } else {
                    char *string = SDL_strdup(value);
                    if (string) {
                        SDL_Property old = *existing;
                        SDL_zerop(existing);
                        existing->type = SDL_PROPERTY_TYPE_STRING;
                        existing->value.string_value = string;
                        SDL_FreePropertyContents(&old, true);
                    } else {
                        result = false;
                    }
                }
            } else {
                char *key = SDL_strdup(name);
                SDL_Property *property = (SDL_Property *)SDL_calloc(1, sizeof(*property));
                char *string = SDL_strdup(value);
                if (property) {
                    property->type = SDL_PROPERTY_TYPE_STRING;
                    property->value.string_value = string;
                }
                if (!key || !property || !string ||
                    !SDL_InsertIntoHashTable(properties->props, key, property, false)) {
                    if (property) {
                        property->value.string_value = NULL;
                    }
                    SDL_free(string);
                    SDL_FreePropertyWithCleanup(key, property, NULL, true);
                    result = false;
                }
            }
            SDL_CleanupPropertyAssignment(properties);
        }
    } else {
        return SDL_ClearProperty(props, name);
    }

    return result;
}

bool SDL_SetNumberProperty(SDL_PropertiesID props, const char *name, Sint64 value)
{
    SDL_Properties *properties = NULL;
    bool result;

    result = SDL_SetupPropertyAssignment(props, name, &properties);
    if (result) {
        SDL_Property *existing;
        if (SDL_FindInHashTable(properties->props, name, (const void **)&existing)) {
            if (existing->type == SDL_PROPERTY_TYPE_NUMBER &&
                existing->value.number_value == value) {
                // The value is already set
            } else {
                SDL_Property old = *existing;
                SDL_zerop(existing);
                existing->type = SDL_PROPERTY_TYPE_NUMBER;
                existing->value.number_value = value;
                SDL_FreePropertyContents(&old, true);
            }
        } else {
            char *key = SDL_strdup(name);
            SDL_Property *property = (SDL_Property *)SDL_calloc(1, sizeof(*property));
            if (property) {
                property->type = SDL_PROPERTY_TYPE_NUMBER;
                property->value.number_value = value;
            }
            if (!key || !property ||
                !SDL_InsertIntoHashTable(properties->props, key, property, false)) {
                SDL_FreePropertyWithCleanup(key, property, NULL, true);
                result = false;
            }
        }
        SDL_CleanupPropertyAssignment(properties);
    }

    return result;
}

bool SDL_SetFloatProperty(SDL_PropertiesID props, const char *name, float value)
{
    SDL_Properties *properties = NULL;
    bool result;

    result = SDL_SetupPropertyAssignment(props, name, &properties);
    if (result) {
        SDL_Property *existing;
        if (SDL_FindInHashTable(properties->props, name, (const void **)&existing)) {
            if (existing->type == SDL_PROPERTY_TYPE_FLOAT &&
                SDL_memcmp(&existing->value.float_value, &value, sizeof(value)) == 0) {
                // The value is already set. This compares the bits because 0.0f == -0.0f.
            } else {
                SDL_Property old = *existing;
                SDL_zerop(existing);
                existing->type = SDL_PROPERTY_TYPE_FLOAT;
                existing->value.float_value = value;
                SDL_FreePropertyContents(&old, true);
            }
        } else {
            char *key = SDL_strdup(name);
            SDL_Property *property = (SDL_Property *)SDL_calloc(1, sizeof(*property));
            if (property) {
                property->type = SDL_PROPERTY_TYPE_FLOAT;
                property->value.float_value = value;
            }
            if (!key || !property ||
                !SDL_InsertIntoHashTable(properties->props, key, property, false)) {
                SDL_FreePropertyWithCleanup(key, property, NULL, true);
                result = false;
            }
        }
        SDL_CleanupPropertyAssignment(properties);
    }

    return result;
}

bool SDL_SetBooleanProperty(SDL_PropertiesID props, const char *name, bool value)
{
    SDL_Properties *properties = NULL;
    bool result;

    result = SDL_SetupPropertyAssignment(props, name, &properties);
    if (result) {
        SDL_Property *existing;
        if (SDL_FindInHashTable(properties->props, name, (const void **)&existing)) {
            if (existing->type == SDL_PROPERTY_TYPE_BOOLEAN) {
                existing->value.boolean_value = value;
            } else {
                SDL_Property old = *existing;
                SDL_zerop(existing);
                existing->type = SDL_PROPERTY_TYPE_BOOLEAN;
                existing->value.boolean_value = value;
                SDL_FreePropertyContents(&old, true);
            }
        } else {
            char *key = SDL_strdup(name);
            SDL_Property *property = (SDL_Property *)SDL_calloc(1, sizeof(*property));
            if (property) {
                property->type = SDL_PROPERTY_TYPE_BOOLEAN;
                property->value.boolean_value = value;
            }
            if (!key || !property ||
                !SDL_InsertIntoHashTable(properties->props, key, property, false)) {
                SDL_FreePropertyWithCleanup(key, property, NULL, true);
                result = false;
            }
        }
        SDL_CleanupPropertyAssignment(properties);
    }

    return result;
}

bool SDL_HasProperty(SDL_PropertiesID props, const char *name)
{
    return (SDL_GetPropertyType(props, name) != SDL_PROPERTY_TYPE_INVALID);
}

static SDL_FORCE_INLINE bool SDL_SetupPropertyQuery(SDL_PropertiesID props, const char *name, SDL_Properties **properties)
{
    if (!props || !SDL_properties) {
        return false;
    }
    CHECK_PARAM(!name || !*name) {
        return false;
    }

    SDL_Properties *p = SDL_LookupProperties(props);
    if (!p) {
        return false;
    }

    SDL_LockMutex(p->lock);
    *properties = p;
    return true;
}

static SDL_FORCE_INLINE void SDL_CleanupPropertyQuery(SDL_Properties *properties)
{
    SDL_UnlockMutex(properties->lock);
}

void *SDL_LockAndGetPointerProperty(SDL_PropertiesID props, const char *name, void **out_handle)
{
    SDL_Properties *properties = NULL;
    if (!SDL_SetupPropertyQuery(props, name, &properties)) {
        *out_handle = NULL;
        return NULL;
    }
    *out_handle = properties;
    SDL_Property *property = NULL;
    if (SDL_FindInHashTableString(properties->props, name, (const void **)&property)) {
        if (property->type == SDL_PROPERTY_TYPE_POINTER) {
            return property->value.pointer_value;
        }
    }
    return NULL;
}

void SDL_UnlockPropertiesHandle(void *handle)
{
    if (handle) {
        SDL_CleanupPropertyQuery((SDL_Properties *)handle);
    }
}

SDL_PropertyType SDL_GetPropertyType(SDL_PropertiesID props, const char *name)
{
    SDL_Properties *properties = NULL;
    SDL_PropertyType type = SDL_PROPERTY_TYPE_INVALID;

    if (SDL_SetupPropertyQuery(props, name, &properties)) {
        SDL_Property *property = NULL;
        if (SDL_FindInHashTableString(properties->props, name, (const void **)&property)) {
            type = property->type;
        }
        SDL_CleanupPropertyQuery(properties);
    }

    return type;
}

void *SDL_GetPointerProperty(SDL_PropertiesID props, const char *name, void *default_value)
{
    SDL_Properties *properties = NULL;
    void *value = default_value;

    // Note that taking the lock here only guarantees that we won't read the
    // hashtable while it's being modified. The value itself can easily be
    // freed from another thread after it is returned here.
    if (SDL_SetupPropertyQuery(props, name, &properties)) {
        SDL_Property *property = NULL;
        if (SDL_FindInHashTableString(properties->props, name, (const void **)&property)) {
            if (property->type == SDL_PROPERTY_TYPE_POINTER) {
                value = property->value.pointer_value;
            }
        }
        SDL_CleanupPropertyQuery(properties);
    }

    return value;
}

const char *SDL_GetStringProperty(SDL_PropertiesID props, const char *name, const char *default_value)
{
    SDL_Properties *properties = NULL;
    const char *value = default_value;

    if (SDL_SetupPropertyQuery(props, name, &properties)) {
        SDL_Property *property = NULL;
        if (SDL_FindInHashTableString(properties->props, name, (const void **)&property)) {
            switch (property->type) {
            case SDL_PROPERTY_TYPE_STRING:
                value = property->value.string_value;
                break;
            case SDL_PROPERTY_TYPE_NUMBER:
                if (property->string_storage) {
                    value = property->string_storage;
                } else {
                    SDL_asprintf(&property->string_storage, "%" SDL_PRIs64, property->value.number_value);
                    if (property->string_storage) {
                        value = property->string_storage;
                    }
                }
                break;
            case SDL_PROPERTY_TYPE_FLOAT:
                if (property->string_storage) {
                    value = property->string_storage;
                } else {
                    SDL_asprintf(&property->string_storage, "%f", property->value.float_value);
                    if (property->string_storage) {
                        value = property->string_storage;
                    }
                }
                break;
            case SDL_PROPERTY_TYPE_BOOLEAN:
                value = property->value.boolean_value ? "true" : "false";
                break;
            default:
                break;
            }
        }
        SDL_CleanupPropertyQuery(properties);
    }

    return value;
}

Sint64 SDL_GetNumberProperty(SDL_PropertiesID props, const char *name, Sint64 default_value)
{
    SDL_Properties *properties = NULL;
    Sint64 value = default_value;

    if (SDL_SetupPropertyQuery(props, name, &properties)) {
        SDL_Property *property = NULL;
        if (SDL_FindInHashTableString(properties->props, name, (const void **)&property)) {
            switch (property->type) {
            case SDL_PROPERTY_TYPE_STRING:
                value = (Sint64)SDL_strtoll(property->value.string_value, NULL, 0);
                break;
            case SDL_PROPERTY_TYPE_NUMBER:
                value = property->value.number_value;
                break;
            case SDL_PROPERTY_TYPE_FLOAT:
                value = (Sint64)SDL_round((double)property->value.float_value);
                break;
            case SDL_PROPERTY_TYPE_BOOLEAN:
                value = property->value.boolean_value;
                break;
            default:
                break;
            }
        }
        SDL_CleanupPropertyQuery(properties);
    }

    return value;
}

float SDL_GetFloatProperty(SDL_PropertiesID props, const char *name, float default_value)
{
    SDL_Properties *properties = NULL;
    float value = default_value;

    if (SDL_SetupPropertyQuery(props, name, &properties)) {
        SDL_Property *property = NULL;
        if (SDL_FindInHashTableString(properties->props, name, (const void **)&property)) {
            switch (property->type) {
            case SDL_PROPERTY_TYPE_STRING:
                value = (float)SDL_atof(property->value.string_value);
                break;
            case SDL_PROPERTY_TYPE_NUMBER:
                value = (float)property->value.number_value;
                break;
            case SDL_PROPERTY_TYPE_FLOAT:
                value = property->value.float_value;
                break;
            case SDL_PROPERTY_TYPE_BOOLEAN:
                value = (float)property->value.boolean_value;
                break;
            default:
                break;
            }
        }
        SDL_CleanupPropertyQuery(properties);
    }

    return value;
}

bool SDL_GetBooleanProperty(SDL_PropertiesID props, const char *name, bool default_value)
{
    SDL_Properties *properties = NULL;
    bool value = default_value ? true : false;

    if (SDL_SetupPropertyQuery(props, name, &properties)) {
        SDL_Property *property = NULL;
        if (SDL_FindInHashTableString(properties->props, name, (const void **)&property)) {
            switch (property->type) {
            case SDL_PROPERTY_TYPE_STRING:
                value = SDL_GetStringBoolean(property->value.string_value, default_value);
                break;
            case SDL_PROPERTY_TYPE_NUMBER:
                value = (property->value.number_value != 0);
                break;
            case SDL_PROPERTY_TYPE_FLOAT:
                value = (property->value.float_value != 0.0f);
                break;
            case SDL_PROPERTY_TYPE_BOOLEAN:
                value = property->value.boolean_value;
                break;
            default:
                break;
            }
        }
        SDL_CleanupPropertyQuery(properties);
    }

    return value;
}

bool SDL_ClearProperty(SDL_PropertiesID props, const char *name)
{
    SDL_Properties *properties = NULL;
    bool result;

    result = SDL_SetupPropertyAssignment(props, name, &properties);
    if (result) {
        SDL_RemoveFromHashTable(properties->props, name);
        SDL_CleanupPropertyAssignment(properties);
    }

    return result;
}

int SDL_GetNumProperties(SDL_PropertiesID props)
{
    if (!props || !SDL_properties) {
        return 0;
    }

    SDL_Properties *properties = SDL_LookupProperties(props);
    if (!properties) {
        return 0;
    }

    SDL_LockMutex(properties->lock);
    const int retval = SDL_GetNumHashTableItems(properties->props);
    SDL_UnlockMutex(properties->lock);
    return retval;
}


bool SDL_EnumerateProperties(SDL_PropertiesID props, SDL_EnumeratePropertiesCallback callback, void *userdata)
{
    CHECK_PARAM(!props) {
        return SDL_InvalidParamError("props");
    }
    CHECK_PARAM(!callback) {
        return SDL_InvalidParamError("callback");
    }

    SDL_Properties *properties = SDL_properties ? SDL_LookupProperties(props) : NULL;
    CHECK_PARAM(!properties) {
        return SDL_InvalidParamError("props");
    }

    bool result = false;
    SDL_LockMutex(properties->lock);
    {
        size_t size;
        char *names = GetPropertyNames(properties, &size);
        if (names) {
            for (const char *name = names; name < names + size; name += SDL_strlen(name) + 1) {
                if (SDL_FindInHashTable(properties->props, name, NULL)) {
                    callback(userdata, props, name);

                    // SDL_ResetHints() calls hint callbacks here, and one of them might have called SDL_Quit()
                    if (!SDL_properties || !SDL_FindInHashTable(SDL_properties, (const void *)(uintptr_t)props, NULL)) {
                        SDL_free(names);
                        return true;
                    }
                }
            }
            SDL_free(names);
            result = true;
        }
    }
    SDL_UnlockMutex(properties->lock);

    return result;
}

static void SDLCALL SDL_DumpPropertiesCallback(void *userdata, SDL_PropertiesID props, const char *name)
{
    switch (SDL_GetPropertyType(props, name)) {
    case SDL_PROPERTY_TYPE_POINTER:
        SDL_Log("%s: %p", name, SDL_GetPointerProperty(props, name, NULL));
        break;
    case SDL_PROPERTY_TYPE_STRING:
        SDL_Log("%s: \"%s\"", name, SDL_GetStringProperty(props, name, ""));
        break;
    case SDL_PROPERTY_TYPE_NUMBER:
        {
            Sint64 value = SDL_GetNumberProperty(props, name, 0);
            SDL_Log("%s: %" SDL_PRIs64 " (%" SDL_PRIx64 ")", name, value, (Uint64)value);
        }
        break;
    case SDL_PROPERTY_TYPE_FLOAT:
        SDL_Log("%s: %g", name, SDL_GetFloatProperty(props, name, 0.0f));
        break;
    case SDL_PROPERTY_TYPE_BOOLEAN:
        SDL_Log("%s: %s", name, SDL_GetBooleanProperty(props, name, false) ? "true" : "false");
        break;
    default:
        SDL_Log("%s UNKNOWN TYPE", name);
        break;
    }
}

bool SDL_DumpProperties(SDL_PropertiesID props)
{
    return SDL_EnumerateProperties(props, SDL_DumpPropertiesCallback, NULL);
}

void SDL_DestroyProperties(SDL_PropertiesID props)
{
    if (props && SDL_properties) {
        // this can't just use RemoveFromHashTable with SDL_FreeProperties as the destructor, because
        //  other destructors under this might cause us to attempt a recursive lock on SDL_properties,
        //  which isn't allowed with rwlocks. Atomically look up and remove under one write lock so
        //  concurrent SDL_DestroyProperties() calls cannot double-free.
        SDL_Properties *properties = NULL;
        if (SDL_RemoveFromHashTableValue(SDL_properties, (const void *)(uintptr_t)props, (const void **)&properties)) {
            if (props < SDL_PROPERTIES_FAST_SLOTS) {
                SDL_SetAtomicPointer(&SDL_properties_fast[props], NULL);
            }
            SDL_FreeProperties(properties);
        }
    }
}
