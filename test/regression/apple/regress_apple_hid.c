/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The HID code for macOS, with a fake HID manager */

#include "SDL_internal.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "joystick/SDL_joystick_c.h"

/* The library has these functions of the host */
#define hid_close                    MAC_hid_close
#define hid_enumerate                MAC_hid_enumerate
#define hid_error                    MAC_hid_error
#define hid_exit                     MAC_hid_exit
#define hid_free_enumeration         MAC_hid_free_enumeration
#define hid_get_device_info          MAC_hid_get_device_info
#define hid_get_feature_report       MAC_hid_get_feature_report
#define hid_get_indexed_string       MAC_hid_get_indexed_string
#define hid_get_input_report         MAC_hid_get_input_report
#define hid_get_manufacturer_string  MAC_hid_get_manufacturer_string
#define hid_get_product_string       MAC_hid_get_product_string
#define hid_get_report_descriptor    MAC_hid_get_report_descriptor
#define hid_get_serial_number_string MAC_hid_get_serial_number_string
#define hid_init                     MAC_hid_init
#define hid_open                     MAC_hid_open
#define hid_open_path                MAC_hid_open_path
#define hid_read                     MAC_hid_read
#define hid_read_timeout             MAC_hid_read_timeout
#define hid_send_feature_report      MAC_hid_send_feature_report
#define hid_set_nonblocking          MAC_hid_set_nonblocking
#define hid_version                  MAC_hid_version
#define hid_version_str              MAC_hid_version_str
#define hid_write                    MAC_hid_write

/* macOS doesn't have these */
#define pthread_barrier         mac_barrier
#define pthread_barrier_t       mac_barrier_t
#define pthread_barrierattr_t   mac_barrierattr_t
#define pthread_barrier_init    mac_barrier_init
#define pthread_barrier_destroy mac_barrier_destroy
#define pthread_barrier_wait    mac_barrier_wait

/* What SDL_HIDAPI_ShouldIgnoreDevice() does by default */
static bool only_controllers = true;

static bool IgnoreDevice(bool bluetooth, int usage_page, int usage)
{
    return only_controllers && bluetooth && !(usage_page == 1 && (usage == 4 || usage == 5));
}

#define HIDAPI_USING_SDL_RUNTIME
#define HIDAPI_IGNORE_DEVICE(BUS, VID, PID, USAGE_PAGE, USAGE, LIBUSB, LIBUSB_XBOX) IgnoreDevice((BUS) == HID_API_BUS_BLUETOOTH, USAGE_PAGE, USAGE)

#include "hidapi/mac/hid.c"

#include "regression.h"

/* CoreFoundation */

enum
{
    TYPE_STRING = 1,
    TYPE_NUMBER,
    TYPE_ARRAY,
    TYPE_DICTIONARY,
    TYPE_SET,
    TYPE_DATA,
    TYPE_DEVICE,
    TYPE_MANAGER,
    TYPE_SOURCE
};

/* Strings only have a text, all other objects begin with their type */
static struct __CFString strings[32];
static int num_strings;

struct __CFNumber
{
    CFTypeID type;
    int value;
};

struct __CFDictionary
{
    CFTypeID type;
    struct __CFNumber usage_page;
    struct __CFNumber usage;
    int vendor;
    int product;
    uint64_t entry_id;
};

struct __CFArray
{
    CFTypeID type;
    int count;
    struct __CFDictionary values[3];
};

struct __CFSet
{
    CFTypeID type;
    int count;
    IOHIDDeviceRef values[4];
};

struct __CFRunLoopSource
{
    CFTypeID type;
    CFRunLoopSourceContext context;
};

const double kCFCoreFoundationVersionNumber = 2000.0;
const CFBooleanRef kCFBooleanTrue = NULL;
const CFDictionaryKeyCallBacks kCFTypeDictionaryKeyCallBacks = { 0 };
const CFDictionaryValueCallBacks kCFTypeDictionaryValueCallBacks = { 0 };

static CFStringRef create_string(const char *text)
{
    REQUIRE(num_strings < (int)SDL_arraysize(strings));
    strings[num_strings].text = text;
    return &strings[num_strings++];
}

static void *create_object(size_t size, CFTypeID type)
{
    CFTypeID *object = (CFTypeID *)calloc(1, size);

    REQUIRE(object != NULL);
    *object = type;
    return object;
}

CFTypeID CFGetTypeID(CFTypeRef object)
{
    const struct __CFString *string = (const struct __CFString *)object;

    if (string >= strings && string < strings + num_strings) {
        return TYPE_STRING;
    }
    return *(const CFTypeID *)object;
}

CFTypeID CFStringGetTypeID(void)
{
    return TYPE_STRING;
}

CFTypeID CFNumberGetTypeID(void)
{
    return TYPE_NUMBER;
}

CFTypeID CFArrayGetTypeID(void)
{
    return TYPE_ARRAY;
}

CFTypeID CFDictionaryGetTypeID(void)
{
    return TYPE_DICTIONARY;
}

CFTypeID CFDataGetTypeID(void)
{
    return TYPE_DATA;
}

void CFRelease(CFTypeRef object)
{
    const CFTypeID type = CFGetTypeID(object);

    if (type != TYPE_STRING && type != TYPE_DEVICE) {
        free((void *)object);
    }
}

CFStringRef CFStringCreateWithCString(CFAllocatorRef allocator, const char *text, CFStringEncoding encoding)
{
    return create_string("mode");
}

CFIndex CFStringGetLength(CFStringRef string)
{
    return (CFIndex)strlen(string->text);
}

/* Only for ASCII characters */
CFIndex CFStringGetBytes(CFStringRef string, CFRange range, CFStringEncoding encoding, UInt8 loss_byte, Boolean external, UInt8 *buffer, CFIndex size, CFIndex *used_size)
{
    Uint32 *characters = (Uint32 *)buffer;
    CFIndex i;

    CHECK_INT(encoding, kCFStringEncodingUTF32LE);
    for (i = 0; i < range.length && (i + 1) * (CFIndex)sizeof(*characters) <= size; ++i) {
        characters[i] = (Uint32)string->text[range.location + i];
    }
    *used_size = i * (CFIndex)sizeof(*characters);
    return i;
}

CFComparisonResult CFStringCompare(CFStringRef a, CFStringRef b, CFOptionFlags options)
{
    const int result = strcmp(a->text, b->text);

    return (result < 0) ? kCFCompareLessThan : (result > 0) ? kCFCompareGreaterThan : kCFCompareEqualTo;
}

Boolean CFStringHasPrefix(CFStringRef string, CFStringRef prefix)
{
    return strncmp(string->text, prefix->text, strlen(prefix->text)) == 0;
}

CFNumberRef CFNumberCreate(CFAllocatorRef allocator, CFNumberType type, const void *value)
{
    struct __CFNumber *number = (struct __CFNumber *)create_object(sizeof(*number), TYPE_NUMBER);

    CHECK_INT(type, kCFNumberShortType);
    number->value = *(const Uint16 *)value;
    return number;
}

Boolean CFNumberGetValue(CFNumberRef number, CFNumberType type, void *value)
{
    CHECK_INT(type, kCFNumberSInt32Type);
    *(SInt32 *)value = number->value;
    return 1;
}

CFIndex CFArrayGetCount(CFArrayRef array)
{
    return array->count;
}

const void *CFArrayGetValueAtIndex(CFArrayRef array, CFIndex index)
{
    return &array->values[index];
}

CFMutableDictionaryRef CFDictionaryCreateMutable(CFAllocatorRef allocator, CFIndex capacity, const CFDictionaryKeyCallBacks *key_callbacks, const CFDictionaryValueCallBacks *value_callbacks)
{
    return (CFMutableDictionaryRef)create_object(sizeof(struct __CFDictionary), TYPE_DICTIONARY);
}

void CFDictionarySetValue(CFMutableDictionaryRef dictionary, const void *key, const void *value)
{
    const char *name = ((CFStringRef)key)->text;
    const int number = ((CFNumberRef)value)->value;

    if (strcmp(name, kIOHIDVendorIDKey) == 0) {
        dictionary->vendor = number;
    } else {
        CHECK(strcmp(name, kIOHIDProductIDKey) == 0);
        dictionary->product = number;
    }
}

Boolean CFDictionaryGetValueIfPresent(CFDictionaryRef dictionary, const void *key, const void **value)
{
    const char *name = ((CFStringRef)key)->text;

    *value = (strcmp(name, kIOHIDDeviceUsagePageKey) == 0) ? &dictionary->usage_page : &dictionary->usage;
    return 1;
}

CFIndex CFSetGetCount(CFSetRef set)
{
    return set->count;
}

void CFSetGetValues(CFSetRef set, const void **values)
{
    int i;

    for (i = 0; i < set->count; ++i) {
        values[i] = set->values[i];
    }
}

const UInt8 *CFDataGetBytePtr(CFDataRef data)
{
    return NULL;
}

CFIndex CFDataGetLength(CFDataRef data)
{
    return 0;
}

/* Run loops. There is one for the test, and one for the thread of the open device, which waits for a signal. */

struct __CFRunLoop
{
    CFRunLoopSourceRef source;
    bool signaled;
    bool stopped;
    bool is_transient;
    bool alive;
};

static struct __CFRunLoop main_loop = { NULL, false, false, false, true };
static struct __CFRunLoop device_loop = { NULL, false, false, false, true };
static pthread_t main_thread;
static pthread_key_t transient_loop_key;
static bool transient_loop_key_initialized;
static pthread_mutex_t loop_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t loop_condition = PTHREAD_COND_INITIALIZER;

CFRunLoopRef CFRunLoopGetMain(void)
{
    return &main_loop;
}

CFRunLoopRef CFRunLoopGetCurrent(void)
{
    if (transient_loop_key_initialized) {
        CFRunLoopRef transient = (CFRunLoopRef)pthread_getspecific(transient_loop_key);
        if (transient) {
            return transient;
        }
    }
    return pthread_equal(pthread_self(), main_thread) ? &main_loop : &device_loop;
}

SInt32 CFRunLoopRunInMode(CFStringRef mode, CFTimeInterval seconds, Boolean return_after_source)
{
    CFRunLoopRef loop = CFRunLoopGetCurrent();

    if (loop == &main_loop || loop->is_transient) {
        return kCFRunLoopRunTimedOut;
    }

    pthread_mutex_lock(&loop_mutex);
    while (!loop->signaled) {
        pthread_cond_wait(&loop_condition, &loop_mutex);
    }
    loop->signaled = false;
    pthread_mutex_unlock(&loop_mutex);
    loop->source->context.perform(loop->source->context.info);
    CHECK(loop->stopped);
    return kCFRunLoopRunStopped;
}

void CFRunLoopStop(CFRunLoopRef loop)
{
    loop->stopped = true;
}

void CFRunLoopWakeUp(CFRunLoopRef loop)
{
    pthread_mutex_lock(&loop_mutex);
    pthread_cond_broadcast(&loop_condition);
    pthread_mutex_unlock(&loop_mutex);
}

CFRunLoopSourceRef CFRunLoopSourceCreate(CFAllocatorRef allocator, CFIndex order, CFRunLoopSourceContext *context)
{
    CFRunLoopSourceRef source = (CFRunLoopSourceRef)create_object(sizeof(*source), TYPE_SOURCE);

    source->context = *context;
    return source;
}

void CFRunLoopAddSource(CFRunLoopRef loop, CFRunLoopSourceRef source, CFStringRef mode)
{
    loop->source = source;
    loop->signaled = false;
    loop->stopped = false;
}

void CFRunLoopSourceSignal(CFRunLoopSourceRef source)
{
    pthread_mutex_lock(&loop_mutex);
    device_loop.signaled = true;
    pthread_mutex_unlock(&loop_mutex);
}

/* IOKit */

struct __IOHIDManager
{
    CFTypeID type;
    int vendor;
    int product;
    CFRunLoopRef scheduled_loop;
    int schedule_count;
};

struct __IOHIDDevice
{
    CFTypeID type;
    struct __CFNumber vendor;
    struct __CFNumber product;
    struct __CFNumber version;
    struct __CFNumber usage_page;
    struct __CFNumber usage;
    struct __CFNumber report_size;
    struct __CFArray usage_pairs;
    CFStringRef transport;
    CFStringRef product_string;
    CFStringRef manufacturer_string;
    CFStringRef serial_number;
    bool open;
};

/* The service of a device is its index + 1 */
static struct __IOHIDDevice devices[2];

#define FIRST_ENTRY_ID 4294967400ull

static void set_number(struct __CFNumber *number, int value)
{
    number->type = TYPE_NUMBER;
    number->value = value;
}

/* The usages are on the page for desktop controls, and end with 0 */
static void add_device(int i, int vendor, int product, const char *product_string, const char *serial_number, const int *usages)
{
    struct __IOHIDDevice *device = &devices[i];

    device->type = TYPE_DEVICE;
    set_number(&device->vendor, vendor);
    set_number(&device->product, product);
    set_number(&device->version, 0x100);
    set_number(&device->usage_page, 1);
    set_number(&device->usage, usages[0]);
    set_number(&device->report_size, 8);
    device->usage_pairs.type = TYPE_ARRAY;
    for (device->usage_pairs.count = 0; usages[device->usage_pairs.count]; ++device->usage_pairs.count) {
        struct __CFDictionary *pair = &device->usage_pairs.values[device->usage_pairs.count];
        pair->type = TYPE_DICTIONARY;
        set_number(&pair->usage_page, 1);
        set_number(&pair->usage, usages[device->usage_pairs.count]);
    }
    device->transport = create_string("Bluetooth");
    device->product_string = create_string(product_string);
    device->manufacturer_string = create_string("Company");
    device->serial_number = create_string(serial_number);
}

const char *mach_error_string(int error)
{
    return "error";
}

IOHIDManagerRef IOHIDManagerCreate(CFAllocatorRef allocator, IOOptionBits options)
{
    return (IOHIDManagerRef)create_object(sizeof(struct __IOHIDManager), TYPE_MANAGER);
}

IOReturn IOHIDManagerClose(IOHIDManagerRef manager, IOOptionBits options)
{
    return kIOReturnSuccess;
}

void IOHIDManagerSetDeviceMatching(IOHIDManagerRef manager, CFDictionaryRef matching)
{
    /* Mirrors macOS 15.2 __IOHIDManagerDeviceAdded -> CFRunLoopAddSource -> __CFCheckCFInfoPACSignature:
     * dereferencing a scheduled CFRunLoop belonging to an exited thread triggers UAF / crash. */
    if (manager->scheduled_loop != NULL) {
        CHECK(manager->scheduled_loop->alive);
    }
    manager->vendor = matching ? matching->vendor : 0;
    manager->product = matching ? matching->product : 0;
}

void IOHIDManagerScheduleWithRunLoop(IOHIDManagerRef manager, CFRunLoopRef loop, CFStringRef mode)
{
    REQUIRE(loop != NULL);
    CHECK(loop->alive);
    manager->scheduled_loop = loop;
    manager->schedule_count++;
}

void IOHIDManagerUnscheduleFromRunLoop(IOHIDManagerRef manager, CFRunLoopRef loop, CFStringRef mode)
{
    CHECK(manager->scheduled_loop == loop);
    manager->scheduled_loop = NULL;
}

CFSetRef IOHIDManagerCopyDevices(IOHIDManagerRef manager)
{
    struct __CFSet *set = (struct __CFSet *)create_object(sizeof(*set), TYPE_SET);
    int i;

    for (i = 0; i < (int)SDL_arraysize(devices); ++i) {
        if (devices[i].type &&
            (!manager->vendor || manager->vendor == devices[i].vendor.value) &&
            (!manager->product || manager->product == devices[i].product.value)) {
            set->values[set->count++] = &devices[i];
        }
    }
    return set;
}

IOHIDDeviceRef IOHIDDeviceCreate(CFAllocatorRef allocator, io_service_t service)
{
    return &devices[service - 1];
}

io_service_t IOHIDDeviceGetService(IOHIDDeviceRef device)
{
    return (io_service_t)(device - devices + 1);
}

CFTypeRef IOHIDDeviceGetProperty(IOHIDDeviceRef device, CFStringRef key)
{
    const struct
    {
        const char *key;
        CFTypeRef value;
    } properties[] = {
        { kIOHIDVendorIDKey, &device->vendor },
        { kIOHIDProductIDKey, &device->product },
        { kIOHIDVersionNumberKey, &device->version },
        { kIOHIDPrimaryUsagePageKey, &device->usage_page },
        { kIOHIDPrimaryUsageKey, &device->usage },
        { kIOHIDMaxInputReportSizeKey, &device->report_size },
        { kIOHIDDeviceUsagePairsKey, &device->usage_pairs },
        { kIOHIDTransportKey, device->transport },
        { kIOHIDProductKey, device->product_string },
        { kIOHIDManufacturerKey, device->manufacturer_string },
        { kIOHIDSerialNumberKey, device->serial_number }
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(properties); ++i) {
        if (strcmp(key->text, properties[i].key) == 0) {
            return properties[i].value;
        }
    }
    return NULL;
}

IOReturn IOHIDDeviceOpen(IOHIDDeviceRef device, IOOptionBits options)
{
    CHECK(!device->open);
    device->open = true;
    return kIOReturnSuccess;
}

IOReturn IOHIDDeviceClose(IOHIDDeviceRef device, IOOptionBits options)
{
    CHECK(device->open);
    device->open = false;
    return kIOReturnSuccess;
}

void IOHIDDeviceRegisterInputReportCallback(IOHIDDeviceRef device, uint8_t *report, CFIndex length, IOHIDReportCallback callback, void *context)
{
}

void IOHIDDeviceRegisterRemovalCallback(IOHIDDeviceRef device, IOHIDCallback callback, void *context)
{
}

void IOHIDDeviceScheduleWithRunLoop(IOHIDDeviceRef device, CFRunLoopRef loop, CFStringRef mode)
{
}

void IOHIDDeviceUnscheduleFromRunLoop(IOHIDDeviceRef device, CFRunLoopRef loop, CFStringRef mode)
{
}

IOReturn IOHIDDeviceSetReport(IOHIDDeviceRef device, IOHIDReportType type, CFIndex id, const uint8_t *report, CFIndex length)
{
    return kIOReturnError;
}

IOReturn IOHIDDeviceGetReport(IOHIDDeviceRef device, IOHIDReportType type, CFIndex id, uint8_t *report, CFIndex *length)
{
    return kIOReturnError;
}

kern_return_t IORegistryEntryGetRegistryEntryID(io_registry_entry_t entry, uint64_t *id)
{
    *id = FIRST_ENTRY_ID + entry;
    return KERN_SUCCESS;
}

CFMutableDictionaryRef IORegistryEntryIDMatching(uint64_t id)
{
    CFMutableDictionaryRef dictionary = (CFMutableDictionaryRef)create_object(sizeof(*dictionary), TYPE_DICTIONARY);

    dictionary->entry_id = id;
    return dictionary;
}

io_service_t IOServiceGetMatchingService(mach_port_t port, CFDictionaryRef matching)
{
    const uint64_t index = matching->entry_id - FIRST_ENTRY_ID;

    CFRelease(matching);
    return (index >= 1 && index <= SDL_arraysize(devices)) ? (io_service_t)index : IO_OBJECT_NULL;
}

io_registry_entry_t IORegistryEntryFromPath(mach_port_t port, const char *path)
{
    return IO_OBJECT_NULL;
}

CFTypeRef IORegistryEntryCreateCFProperty(io_registry_entry_t entry, CFStringRef key, CFAllocatorRef allocator, IOOptionBits options)
{
    return NULL;
}

kern_return_t IORegistryEntryGetParentEntry(io_registry_entry_t entry, const char *plane, io_registry_entry_t *parent)
{
    return kIOReturnNoDevice;
}

kern_return_t IOObjectRelease(io_object_t object)
{
    return KERN_SUCCESS;
}

/* A keyboard, and a device that is a keyboard and a gamepad */
static void init_hid(void)
{
    static const int keyboard[] = { 6, 0 };
    static const int both[] = { 6, 5, 4, 0 };

    main_thread = pthread_self();
    add_device(0, 0x046D, 0xB342, "Keyboard", "k1", keyboard);
    add_device(1, 0x046D, 0xC216, "Both", "b1", both);
    REQUIRE(hid_init() == 0);
}

/* A program can open a device that SDL_hid_enumerate() leaves out by its path. */
static void test_info_of_filtered_device(void)
{
    struct hid_device_info *devs;
    struct hid_device_info *info;
    hid_device *dev;
    wchar_t string[32];
    char path[64];

    init_hid();
    only_controllers = false;
    devs = hid_enumerate(0x046D, 0xB342);
    REQUIRE(devs != NULL);
    SDL_strlcpy(path, devs->path, sizeof(path));
    hid_free_enumeration(devs);

    only_controllers = true;
    CHECK(hid_enumerate(0x046D, 0xB342) == NULL);
    dev = hid_open_path(path);
    REQUIRE(dev != NULL);
    info = hid_get_device_info(dev);
    REQUIRE(info != NULL);
    CHECK(SDL_strcmp(info->path, path) == 0);
    CHECK_INT(info->vendor_id, 0x046D);
    CHECK_INT(info->product_id, 0xB342);
    CHECK_INT(info->usage_page, 1);
    CHECK_INT(info->usage, 6);
    CHECK_INT(info->bus_type, HID_API_BUS_BLUETOOTH);
    CHECK(info->next == NULL);
    CHECK_INT(hid_get_product_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"Keyboard") == 0);
    CHECK_INT(hid_get_manufacturer_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"Company") == 0);
    CHECK_INT(hid_get_serial_number_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"k1") == 0);
    hid_close(dev);
    CHECK(!devices[0].open);
    hid_exit();
}

/* The filter works for each of the usages of a device. */
static void test_enumerate_filtered_usages(void)
{
    struct hid_device_info *devs;

    init_hid();
    devs = hid_enumerate(0, 0);
    REQUIRE(devs != NULL && devs->next != NULL);
    CHECK_INT(devs->product_id, 0xC216);
    CHECK_INT(devs->usage, 5);
    CHECK_INT(devs->next->product_id, 0xC216);
    CHECK_INT(devs->next->usage, 4);
    CHECK(devs->next->next == NULL);
    hid_free_enumeration(devs);

    only_controllers = false;
    devs = hid_enumerate(0x046D, 0xC216);
    REQUIRE(devs != NULL && devs->next != NULL && devs->next->next != NULL);
    CHECK_INT(devs->usage, 6);
    CHECK(devs->next->next->next == NULL);
    hid_free_enumeration(devs);
    hid_exit();
}

static void *enumerate_worker_thread(void *arg)
{
    int *found_count = (int *)arg;
    struct __CFRunLoop *worker_loop = (struct __CFRunLoop *)calloc(1, sizeof(*worker_loop));
    struct hid_device_info *devs;
    struct hid_device_info *cur;
    int count = 0;

    REQUIRE(worker_loop != NULL);
    worker_loop->is_transient = true;
    worker_loop->alive = true;
    REQUIRE(pthread_setspecific(transient_loop_key, worker_loop) == 0);

    devs = hid_enumerate(0, 0);
    for (cur = devs; cur != NULL; cur = cur->next) {
        count++;
    }
    hid_free_enumeration(devs);
    *found_count = count;

    /* Simulate CoreFoundation destroying the thread's CFRunLoop on pthread exit */
    REQUIRE(pthread_setspecific(transient_loop_key, NULL) == 0);
    worker_loop->alive = false;
    free(worker_loop);
    return NULL;
}

/* Calling hid_enumerate() from a transient worker thread that subsequently exits must not
 * leave hid_mgr scheduled on that thread's destroyed CFRunLoopRef (#56 / macOS 15.2 PAC crash). */
static void test_enumerate_from_exited_worker_thread(void)
{
    static const int keyboard[] = { 6, 0 };
    static const int both[] = { 6, 5, 4, 0 };
    pthread_t worker1, worker2;
    int count1 = 0, count2 = 0;
    struct hid_device_info *devs;

    main_thread = pthread_self();
    REQUIRE(pthread_key_create(&transient_loop_key, NULL) == 0);
    transient_loop_key_initialized = true;
    add_device(0, 0x046D, 0xB342, "Keyboard", "k1", keyboard);
    add_device(1, 0x046D, 0xC216, "Both", "b1", both);

    /* Worker 1 initializes hid_mgr and enumerates, then exits and frees its CFRunLoop */
    REQUIRE(pthread_create(&worker1, NULL, enumerate_worker_thread, &count1) == 0);
    REQUIRE(pthread_join(worker1, NULL) == 0);
    CHECK_INT(count1, 2);
    REQUIRE(hid_mgr != NULL);
    CHECK(hid_mgr->scheduled_loop == NULL);

    /* Subsequent enumeration on main thread and another transient worker must not touch worker 1's freed runloop */
    devs = hid_enumerate(0x046D, 0xC216);
    REQUIRE(devs != NULL);
    hid_free_enumeration(devs);
    CHECK(hid_mgr->scheduled_loop == NULL);

    REQUIRE(pthread_create(&worker2, NULL, enumerate_worker_thread, &count2) == 0);
    REQUIRE(pthread_join(worker2, NULL) == 0);
    CHECK_INT(count2, 2);
    CHECK(hid_mgr->scheduled_loop == NULL);
    CHECK_INT(hid_mgr->schedule_count, 0);

    hid_exit();
    transient_loop_key_initialized = false;
    pthread_key_delete(transient_loop_key);
}

static const RegressionCase cases[] = {
    { "info_of_filtered_device", test_info_of_filtered_device },
    { "enumerate_filtered_usages", test_enumerate_filtered_usages },
    { "enumerate_from_exited_worker_thread", test_enumerate_from_exited_worker_thread },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
