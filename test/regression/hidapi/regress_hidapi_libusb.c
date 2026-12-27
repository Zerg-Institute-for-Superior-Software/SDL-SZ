/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The HIDAPI functions with the libusb backend, which gets a fake libusb with one gamepad */
#include "SDL_internal.h"

#include <libusb.h>

#include "core/linux/SDL_udev.h"

/* The opaque objects of libusb */
struct libusb_context
{
    int unused;
};

struct libusb_device
{
    int unused;
};

struct libusb_device_handle
{
    int unused;
};

static struct
{
    libusb_context context;
    libusb_device device;
    libusb_device_handle handle;
    int num_contexts;
    int num_open;
    int num_claimed;

    int serial_number_index;
    bool fail_device_list;
    bool fail_transfer_allocation;

    SDL_Mutex *lock;
    SDL_Condition *changed;
    bool interrupted;
    bool unplugged;
    struct libusb_transfer *transfer; /* The one that was submitted */
    bool completed;
    enum libusb_transfer_status status;
    Uint8 data[61];
    int data_size;
} usb;

static int LIBUSB_CALL FakeInit(libusb_context **context)
{
    ++usb.num_contexts;
    *context = &usb.context;
    return 0;
}

static void LIBUSB_CALL FakeExit(libusb_context *context)
{
    --usb.num_contexts;
}

static ssize_t LIBUSB_CALL FakeGetDeviceList(libusb_context *context, libusb_device ***list)
{
    static libusb_device *devices[2];

    if (usb.fail_device_list) {
        return LIBUSB_ERROR_NO_MEM;
    }
    devices[0] = &usb.device;
    *list = devices;
    return 1;
}

static void LIBUSB_CALL FakeFreeDeviceList(libusb_device **list, int unref_devices)
{
}

static int LIBUSB_CALL FakeGetDeviceDescriptor(libusb_device *device, struct libusb_device_descriptor *descriptor)
{
    SDL_zerop(descriptor);
    descriptor->bLength = LIBUSB_DT_DEVICE_SIZE;
    descriptor->bDescriptorType = LIBUSB_DT_DEVICE;
    descriptor->idVendor = 0x1209;
    descriptor->idProduct = 0x0001;
    descriptor->iManufacturer = 1;
    descriptor->iProduct = 2;
    descriptor->iSerialNumber = (uint8_t)usb.serial_number_index;
    descriptor->bNumConfigurations = 1;
    return 0;
}

/* Usage page Generic Desktop, usage Game Pad */
static const unsigned char gamepad_descriptor[] = { 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0xC0 };

static int LIBUSB_CALL FakeGetConfigDescriptor(libusb_device *device, struct libusb_config_descriptor **config)
{
    static const unsigned char hid_descriptor[] = { 9, LIBUSB_DT_HID, 0x11, 0x01, 0, 1, LIBUSB_DT_REPORT, sizeof(gamepad_descriptor), 0 };
    static struct libusb_endpoint_descriptor endpoint;
    static struct libusb_interface_descriptor setting;
    static struct libusb_interface interface;
    static struct libusb_config_descriptor descriptor;

    endpoint.bEndpointAddress = LIBUSB_ENDPOINT_IN | 1;
    endpoint.bmAttributes = LIBUSB_TRANSFER_TYPE_INTERRUPT;
    endpoint.wMaxPacketSize = sizeof(usb.data);
    setting.bInterfaceClass = LIBUSB_CLASS_HID;
    setting.bNumEndpoints = 1;
    setting.endpoint = &endpoint;
    setting.extra = hid_descriptor;
    setting.extra_length = sizeof(hid_descriptor);
    interface.altsetting = &setting;
    interface.num_altsetting = 1;
    descriptor.bNumInterfaces = 1;
    descriptor.bConfigurationValue = 1;
    descriptor.interface = &interface;
    *config = &descriptor;
    return 0;
}

static int LIBUSB_CALL FakeGetConfigDescriptorByIndex(libusb_device *device, uint8_t index, struct libusb_config_descriptor **config)
{
    return FakeGetConfigDescriptor(device, config);
}

static void LIBUSB_CALL FakeFreeConfigDescriptor(struct libusb_config_descriptor *config)
{
}

static uint8_t LIBUSB_CALL FakeGetBusNumber(libusb_device *device)
{
    return 3;
}

static int LIBUSB_CALL FakeGetPortNumbers(libusb_device *device, uint8_t *port_numbers, int port_numbers_len)
{
    port_numbers[0] = 2;
    return 1;
}

static int LIBUSB_CALL FakeOpen(libusb_device *device, libusb_device_handle **handle)
{
    ++usb.num_open;
    *handle = &usb.handle;
    return 0;
}

static void LIBUSB_CALL FakeClose(libusb_device_handle *handle)
{
    --usb.num_open;
}

static libusb_device *LIBUSB_CALL FakeGetDevice(libusb_device_handle *handle)
{
    return &usb.device;
}

static int LIBUSB_CALL FakeInterfaceFunction(libusb_device_handle *handle, int interface_number)
{
    return 0;
}

static int LIBUSB_CALL FakeClaimInterface(libusb_device_handle *handle, int interface_number)
{
    ++usb.num_claimed;
    return 0;
}

static int LIBUSB_CALL FakeReleaseInterface(libusb_device_handle *handle, int interface_number)
{
    --usb.num_claimed;
    return 0;
}

static int LIBUSB_CALL FakeSetInterfaceAltSetting(libusb_device_handle *handle, int interface_number, int alternate_setting)
{
    return 0;
}

static struct libusb_transfer *LIBUSB_CALL FakeAllocTransfer(int iso_packets)
{
    if (usb.fail_transfer_allocation) {
        return NULL;
    }
    return (struct libusb_transfer *)SDL_calloc(1, sizeof(struct libusb_transfer));
}

static void LIBUSB_CALL FakeFreeTransfer(struct libusb_transfer *transfer)
{
    SDL_free(transfer);
}

static int LIBUSB_CALL FakeSubmitTransfer(struct libusb_transfer *transfer)
{
    int result = 0;

    SDL_LockMutex(usb.lock);
    if (usb.unplugged) {
        result = LIBUSB_ERROR_NO_DEVICE;
    } else {
        usb.transfer = transfer;
        usb.completed = false;
        SDL_BroadcastCondition(usb.changed);
    }
    SDL_UnlockMutex(usb.lock);
    return result;
}

/* Completes the transfer that was submitted, if any. Its callback is called by the thread that handles the events. */
static bool CompleteTransfer(enum libusb_transfer_status status)
{
    bool result = false;

    SDL_LockMutex(usb.lock);
    if (usb.transfer && !usb.completed) {
        usb.completed = true;
        usb.status = status;
        SDL_BroadcastCondition(usb.changed);
        result = true;
    }
    SDL_UnlockMutex(usb.lock);
    return result;
}

static int LIBUSB_CALL FakeCancelTransfer(struct libusb_transfer *transfer)
{
    return CompleteTransfer(LIBUSB_TRANSFER_CANCELLED) ? 0 : LIBUSB_ERROR_NOT_FOUND;
}

static int LIBUSB_CALL FakeHandleEventsCompleted(libusb_context *context, int *completed)
{
    struct libusb_transfer *transfer = NULL;

    SDL_LockMutex(usb.lock);
    while (!usb.completed && !usb.interrupted && (!completed || !*completed)) {
        SDL_WaitConditionTimeout(usb.changed, usb.lock, 10);
    }
    usb.interrupted = false;
    if (usb.completed) {
        transfer = usb.transfer;
        transfer->status = usb.status;
        transfer->actual_length = 0;
        if (usb.status == LIBUSB_TRANSFER_COMPLETED) {
            SDL_memcpy(transfer->buffer, usb.data, usb.data_size);
            transfer->actual_length = usb.data_size;
        }
        usb.transfer = NULL;
        usb.completed = false;
    }
    SDL_UnlockMutex(usb.lock);

    if (transfer) {
        transfer->callback(transfer);
    }
    return 0;
}

static int LIBUSB_CALL FakeHandleEvents(libusb_context *context)
{
    return FakeHandleEventsCompleted(context, NULL);
}

static void LIBUSB_CALL FakeInterruptEventHandler(libusb_context *context)
{
    SDL_LockMutex(usb.lock);
    usb.interrupted = true;
    SDL_BroadcastCondition(usb.changed);
    SDL_UnlockMutex(usb.lock);
}

static int LIBUSB_CALL FakeHasCapability(uint32_t capability)
{
    return 0;
}

static int LIBUSB_CALL FakeControlTransfer(libusb_device_handle *handle, uint8_t request_type, uint8_t request, uint16_t value, uint16_t index, unsigned char *data, uint16_t length, unsigned int timeout)
{
    static const char *strings[] = { NULL, "Vendor", "Gamepad", "S1" };
    const int descriptor_type = (value >> 8);
    const int descriptor_index = (value & 0xFF);
    unsigned char descriptor[64];
    int i, size;

    if (request != LIBUSB_REQUEST_GET_DESCRIPTOR) {
        return LIBUSB_ERROR_PIPE;
    }
    if (descriptor_type == LIBUSB_DT_REPORT) {
        size = SDL_min(length, sizeof(gamepad_descriptor));
        SDL_memcpy(data, gamepad_descriptor, size);
        return size;
    }
    if (descriptor_type != LIBUSB_DT_STRING || descriptor_index >= SDL_arraysize(strings)) {
        return LIBUSB_ERROR_PIPE;
    }

    descriptor[1] = LIBUSB_DT_STRING;
    if (descriptor_index == 0) {
        /* This isn't a string but the list of the languages */
        descriptor[2] = 0x09;
        descriptor[3] = 0x04;
        size = 4;
    } else {
        size = 2;
        for (i = 0; strings[descriptor_index][i]; ++i) {
            descriptor[size++] = (unsigned char)strings[descriptor_index][i];
            descriptor[size++] = 0;
        }
    }
    descriptor[0] = (unsigned char)size;
    size = SDL_min(size, length);
    SDL_memcpy(data, descriptor, size);
    return size;
}

static const char *LIBUSB_CALL FakeErrorName(int error)
{
    return "ERROR";
}

#define SDL_InitLibUSB             FakeInitLibUSB
#define SDL_QuitLibUSB             FakeQuitLibUSB
#define SDL_UDEV_GetUdevSyms()     NULL
#define SDL_UDEV_ReleaseUdevSyms() /* There are none */

#include "hidapi/SDL_hidapi.c"

#include "objecttable.h"
#include "regression.h"

bool FakeInitLibUSB(SDL_LibUSBContext **context)
{
    static SDL_LibUSBContext functions;

    functions.init = FakeInit;
    functions.exit = FakeExit;
    functions.get_device_list = FakeGetDeviceList;
    functions.free_device_list = FakeFreeDeviceList;
    functions.get_device_descriptor = FakeGetDeviceDescriptor;
    functions.get_active_config_descriptor = FakeGetConfigDescriptor;
    functions.get_config_descriptor = FakeGetConfigDescriptorByIndex;
    functions.free_config_descriptor = FakeFreeConfigDescriptor;
    functions.get_bus_number = FakeGetBusNumber;
    functions.get_port_numbers = FakeGetPortNumbers;
    functions.get_device_address = FakeGetBusNumber;
    functions.open = FakeOpen;
    functions.close = FakeClose;
    functions.get_device = FakeGetDevice;
    functions.claim_interface = FakeClaimInterface;
    functions.release_interface = FakeReleaseInterface;
    functions.kernel_driver_active = FakeInterfaceFunction;
    functions.detach_kernel_driver = FakeInterfaceFunction;
    functions.attach_kernel_driver = FakeInterfaceFunction;
    functions.set_auto_detach_kernel_driver = FakeInterfaceFunction;
    functions.set_interface_alt_setting = FakeSetInterfaceAltSetting;
    functions.alloc_transfer = FakeAllocTransfer;
    functions.submit_transfer = FakeSubmitTransfer;
    functions.cancel_transfer = FakeCancelTransfer;
    functions.free_transfer = FakeFreeTransfer;
    functions.control_transfer = FakeControlTransfer;
    functions.handle_events = FakeHandleEvents;
    functions.handle_events_completed = FakeHandleEventsCompleted;
    functions.interrupt_event_handler = FakeInterruptEventHandler;
    functions.has_capability = FakeHasCapability;
    functions.error_name = FakeErrorName;
    *context = &functions;
    return true;
}

void FakeQuitLibUSB(void)
{
}

static char device_path[64];

static void InitHIDAPI(void)
{
    SDL_hid_device_info *devs;

    usb.serial_number_index = 3;
    usb.lock = SDL_CreateMutex();
    usb.changed = SDL_CreateCondition();
    REQUIRE(usb.lock != NULL && usb.changed != NULL);

    /* Use libusb for all devices */
    SDL_SetHint(SDL_HINT_HIDAPI_LIBUSB, "1");
    SDL_SetHint(SDL_HINT_HIDAPI_LIBUSB_WHITELIST, "0");
    REQUIRE(SDL_hid_init() == 0);

    devs = SDL_hid_enumerate(0, 0);
    REQUIRE(devs != NULL && devs->next == NULL);
    SDL_strlcpy(device_path, devs->path, sizeof(device_path));
    SDL_hid_free_enumeration(devs);
}

static void QuitHIDAPI(void)
{
    CHECK_INT(SDL_hid_exit(), 0);
    CHECK_INT(usb.num_contexts, 0);
    CHECK_INT(usb.num_open, 0);
    CHECK_INT(usb.num_claimed, 0);
    SDL_DestroyMutex(usb.lock);
    SDL_DestroyCondition(usb.changed);
    SDL_zero(usb);
    SDL_Quit();
}

static SDL_hid_device *OpenDevice(void)
{
    SDL_hid_device *dev;

    InitHIDAPI();
    dev = SDL_hid_open_path(device_path);
    REQUIRE(dev != NULL);
    return dev;
}

static void CloseDevice(SDL_hid_device *dev)
{
    CHECK_INT(SDL_hid_close(dev), 0);
    QuitHIDAPI();
}

typedef struct ReadRequest
{
    SDL_hid_device *dev;
    int timeout;
    SDL_Semaphore *started;
    SDL_Semaphore *done;
    int result;
    Uint8 data[16];
} ReadRequest;

static int SDLCALL ReadThread(void *userdata)
{
    ReadRequest *request = (ReadRequest *)userdata;

    SDL_SignalSemaphore(request->started);
    request->result = SDL_hid_read_timeout(request->dev, request->data, sizeof(request->data), request->timeout);
    SDL_SignalSemaphore(request->done);
    return 0;
}

/* Lets a thread wait for data while the transfer ends, and returns the result of the read function */
static int ReadWhileTransferEnds(enum libusb_transfer_status status, bool unplug, int timeout)
{
    ReadRequest request;
    SDL_Thread *thread;

    SDL_zero(request);
    request.dev = OpenDevice();
    request.timeout = timeout;
    request.started = SDL_CreateSemaphore(0);
    request.done = SDL_CreateSemaphore(0);
    REQUIRE(request.started != NULL && request.done != NULL);
    thread = SDL_CreateThread(ReadThread, "Read", &request);
    REQUIRE(thread != NULL);
    SDL_WaitSemaphore(request.started);
    CHECK(!SDL_WaitSemaphoreTimeout(request.done, 50));

    SDL_memcpy(usb.data, "\x01\x02\x03", 3);
    usb.data_size = 3;
    usb.unplugged = unplug;
    REQUIRE(CompleteTransfer(status));
    REQUIRE(SDL_WaitSemaphoreTimeout(request.done, 5000));
    SDL_WaitThread(thread, NULL);
    if (request.result == 3) {
        CHECK(SDL_memcmp(request.data, usb.data, 3) == 0);
    }
    if (unplug) {
        CHECK_INT(SDL_hid_read_timeout(request.dev, request.data, sizeof(request.data), timeout), -1);
    }

    SDL_DestroySemaphore(request.started);
    SDL_DestroySemaphore(request.done);
    CloseDevice(request.dev);
    return request.result;
}

static void unplug_while_reading(void)
{
    CHECK_INT(ReadWhileTransferEnds(LIBUSB_TRANSFER_NO_DEVICE, true, -1), -1);
    CHECK_INT(ReadWhileTransferEnds(LIBUSB_TRANSFER_NO_DEVICE, true, 60000), -1);
}

/* The transfer timed out as usual, but then the device is gone and there is no new transfer */
static void unplug_between_transfers(void)
{
    CHECK_INT(ReadWhileTransferEnds(LIBUSB_TRANSFER_TIMED_OUT, true, -1), -1);
    CHECK_INT(ReadWhileTransferEnds(LIBUSB_TRANSFER_TIMED_OUT, true, 60000), -1);
}

static void read_data(void)
{
    SDL_hid_device *dev;
    Uint8 data[16];
    int i;

    CHECK_INT(ReadWhileTransferEnds(LIBUSB_TRANSFER_COMPLETED, false, -1), 3);
    CHECK_INT(ReadWhileTransferEnds(LIBUSB_TRANSFER_COMPLETED, false, 60000), 3);

    for (i = 0; i < 50; ++i) {
        dev = OpenDevice();
        CHECK_INT(SDL_hid_read_timeout(dev, data, sizeof(data), 0), 0);
        CloseDevice(dev);
    }
}

static void open_without_device_list(void)
{
    InitHIDAPI();
    usb.fail_device_list = true;
    CHECK(SDL_hid_open_path(device_path) == NULL);
    CHECK(SDL_hid_open(0x1209, 0x0001, NULL) == NULL);
    CHECK_INT(usb.num_open, 0);

    usb.fail_device_list = false;
    CloseDevice(SDL_hid_open_path(device_path));
}

static void indexed_string_without_buffer(void)
{
    SDL_hid_device *dev = OpenDevice();
    wchar_t string[10];

    SDL_wcslcpy(string, L"ABCDEFGHI", SDL_arraysize(string));
    CHECK_INT(SDL_hid_get_indexed_string(dev, 2, &string[1], 0), -1);
    CHECK_INT(SDL_hid_get_product_string(dev, &string[1], 0), -1);
    CHECK_INT(SDL_hid_get_product_string(dev, NULL, 10), -1);
    CHECK(SDL_wcscmp(string, L"ABCDEFGHI") == 0);

    CHECK_INT(SDL_hid_get_indexed_string(dev, 2, &string[1], 1), 0);
    CHECK(SDL_wcscmp(string, L"A") == 0);
    CHECK_INT(SDL_hid_get_indexed_string(dev, 2, &string[1], 5), 0);
    CHECK(SDL_wcscmp(string, L"AGame") == 0);
    CHECK(SDL_wcscmp(&string[6], L"GHI") == 0);
    CloseDevice(dev);
}

static void missing_serial_number(void)
{
    SDL_hid_device *dev;
    wchar_t string[16];

    dev = OpenDevice();
    CHECK_INT(SDL_hid_get_manufacturer_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"Vendor") == 0);
    CHECK_INT(SDL_hid_get_product_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"Gamepad") == 0);
    CHECK_INT(SDL_hid_get_serial_number_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"S1") == 0);
    CHECK_INT(SDL_hid_close(dev), 0);

    /* The index is 0 if a device doesn't have the string */
    usb.serial_number_index = 0;
    dev = SDL_hid_open_path(device_path);
    REQUIRE(dev != NULL);
    CHECK_INT(SDL_hid_get_serial_number_string(dev, string, SDL_arraysize(string)), 0);
    CHECK(SDL_wcscmp(string, L"") == 0);
    CHECK_INT(SDL_hid_get_serial_number_string(dev, string, 1), 0);
    CHECK_INT(SDL_hid_get_serial_number_string(dev, string, 0), -1);
    CHECK_INT(SDL_hid_get_serial_number_string(dev, NULL, 16), -1);
    CloseDevice(dev);
}

static SDL_calloc_func original_calloc;
static size_t failing_size;
static int num_failed;

static void *SDLCALL FailingCalloc(size_t nmemb, size_t size)
{
    if (size == failing_size) {
        ++num_failed;
        return NULL;
    }
    return original_calloc(nmemb, size);
}

static void CheckOpenWithoutMemory(size_t size)
{
    failing_size = size;
    num_failed = 0;
    CHECK(SDL_hid_open_path(device_path) == NULL);
    CHECK(SDL_GetError()[0] != '\0');
    CHECK_INT(num_failed, 1);
    CHECK_INT(usb.num_open, 0);
    CHECK(SDL_hid_open(0x1209, 0x0001, NULL) == NULL);
    CHECK(SDL_GetError()[0] != '\0');
    CHECK_INT(num_failed, 2);
    CHECK_INT(usb.num_open, 0);
}

static SDL_malloc_func original_malloc;
static size_t failing_malloc_size;
static SDL_AtomicInt num_failed_mallocs;

static void *SDLCALL FailingMalloc(size_t size)
{
    if (size == failing_malloc_size) {
        SDL_AddAtomicInt(&num_failed_mallocs, 1);
        return NULL;
    }
    return original_malloc(size);
}

/* The device sends a report, and then waits for the next transfer */
static void SendReport(void)
{
    bool waiting = false;
    int i;

    REQUIRE(CompleteTransfer(LIBUSB_TRANSFER_COMPLETED));
    for (i = 0; i < 5000 && !waiting; ++i) {
        SDL_Delay(1);
        SDL_LockMutex(usb.lock);
        waiting = (usb.transfer && !usb.completed);
        SDL_UnlockMutex(usb.lock);
    }
    CHECK(waiting);
}

static void read_out_of_memory(void)
{
    size_t sizes[2];
    SDL_realloc_func original_realloc;
    SDL_free_func original_free;
    SDL_hid_device *dev = OpenDevice();
    Uint8 data[16];
    int i;

    usb.data_size = 13;
    sizes[0] = sizeof(struct LIBUSB_input_report);
    sizes[1] = usb.data_size;
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(FailingMalloc, original_calloc, original_realloc, original_free);

    for (i = 0; i < 2; ++i) {
        /* This report is lost, but not the next one */
        failing_malloc_size = sizes[i];
        SDL_SetAtomicInt(&num_failed_mallocs, 0);
        usb.data[0] = 1;
        SendReport();
        CHECK_INT(SDL_GetAtomicInt(&num_failed_mallocs), 1);
        failing_malloc_size = 0;
        usb.data[0] = 2;
        SendReport();
        CHECK_INT(SDL_hid_read_timeout(dev, data, sizeof(data), 0), 13);
        CHECK_INT(data[0], 2);
        CHECK_INT(SDL_hid_read_timeout(dev, data, sizeof(data), 0), 0);
    }

    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    CloseDevice(dev);
}

static void open_out_of_memory(void)
{
    SDL_realloc_func original_realloc;
    SDL_free_func original_free;

    InitHIDAPI();
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(original_malloc, FailingCalloc, original_realloc, original_free);
    CheckOpenWithoutMemory(sizeof(struct SDL_hid_device));
    CheckOpenWithoutMemory(sizeof(LIBUSB_hid_device));
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    QuitHIDAPI();
}

static void *OpenPath(void)
{
    return SDL_hid_open_path(device_path);
}

/* See ../objects */
static void full_object_table(void)
{
    InitHIDAPI();

    FillObjectTable(0);
    CheckCreateFails(OpenPath);
    CHECK_INT(usb.num_open, 0);
    EmptyObjectTable();

    CloseDevice(OpenPath());
}

static void open_without_transfer(void)
{
    SDL_realloc_func original_realloc;
    SDL_free_func original_free;

    InitHIDAPI();

    /* There is no memory for the buffer, which has the maximum packet size of the endpoint */
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(FailingMalloc, original_calloc, original_realloc, original_free);
    failing_malloc_size = sizeof(usb.data);
    SDL_SetAtomicInt(&num_failed_mallocs, 0);
    CHECK(SDL_hid_open_path(device_path) == NULL);
    CHECK_INT(SDL_GetAtomicInt(&num_failed_mallocs), 1);
    CHECK_INT(usb.num_open, 0);
    CHECK_INT(usb.num_claimed, 0);
    failing_malloc_size = 0;
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);

    /* Or libusb has none for the transfer */
    usb.fail_transfer_allocation = true;
    CHECK(SDL_hid_open_path(device_path) == NULL);
    CHECK_INT(usb.num_open, 0);
    CHECK_INT(usb.num_claimed, 0);
    usb.fail_transfer_allocation = false;

    CloseDevice(SDL_hid_open_path(device_path));
}

static void init_without_event_thread(void)
{
    SDL_realloc_func original_realloc;
    SDL_free_func original_free;

    /* This works, and finds the path of the device */
    InitHIDAPI();
    CHECK_INT(SDL_hid_exit(), 0);

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(FailingMalloc, FailingCalloc, original_realloc, original_free);

    /* There is no memory for the parameters of the thread */
    failing_malloc_size = sizeof(RunInputThreadParam);
    SDL_SetAtomicInt(&num_failed_mallocs, 0);
    failing_size = 0;
    SDL_ClearError();
    CHECK_INT(SDL_hid_init(), -1);
    CHECK(SDL_GetError()[0] != '\0');
    CHECK(SDL_GetAtomicInt(&num_failed_mallocs) > 0);
    CHECK_INT(usb.num_contexts, 0);
    failing_malloc_size = 0;

    /* Or for the thread itself */
    failing_size = sizeof(SDL_Thread);
    num_failed = 0;
    SDL_ClearError();
    CHECK_INT(SDL_hid_init(), -1);
    CHECK(SDL_GetError()[0] != '\0');
    CHECK(num_failed > 0);
    CHECK_INT(usb.num_contexts, 0);
    failing_size = 0;

    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    REQUIRE(SDL_hid_init() == 0);
    CloseDevice(SDL_hid_open_path(device_path));
}

static int failing_buffer; /* The buffer for a report descriptor that can't be allocated, counted from 0 */

static void *SDLCALL FailingDescriptorMalloc(size_t size)
{
    if (size == HID_API_MAX_REPORT_DESCRIPTOR_SIZE && failing_buffer-- == 0) {
        return NULL;
    }
    return original_malloc(size);
}

static void report_descriptor_out_of_memory(void)
{
    SDL_realloc_func original_realloc;
    SDL_free_func original_free;
    SDL_hid_device_info *info;
    SDL_hid_device *dev;
    Uint8 data[16];
    int i;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    for (i = 0; i < 3; ++i) {
        dev = OpenDevice();
        SDL_SetMemoryFunctions(FailingDescriptorMalloc, original_calloc, original_realloc, original_free);

        failing_buffer = 0;
        CHECK_INT(SDL_hid_get_report_descriptor(dev, data, sizeof(data)), -1);
        CHECK_INT(failing_buffer, -1);
        CHECK_INT(SDL_hid_get_report_descriptor(dev, data, sizeof(data)), sizeof(gamepad_descriptor));
        CHECK(SDL_memcmp(data, gamepad_descriptor, sizeof(gamepad_descriptor)) == 0);

        /* This needs two buffers. Without one of them the usage is unknown. */
        failing_buffer = i;
        info = SDL_hid_get_device_info(dev);
        REQUIRE(info != NULL);
        CHECK_INT(failing_buffer, (i < 2) ? -1 : 0);
        CHECK_INT(info->usage_page, (i < 2) ? 0 : 1);
        CHECK_INT(info->usage, (i < 2) ? 0 : 5);

        SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
        CloseDevice(dev);
    }
}

static void extra_libusb_devices_hint(void)
{
    const char *hint = SDL_HINT_HIDAPI_LIBUSB_WHITELIST_DEVICES;
    SDL_hid_device_info *devices;

    REQUIRE(SDL_SetHint(hint, "0x1209/0x0001,0xabcd/0x0002"));
    CHECK(!RequiresLibUSB(0x1209, 1, false));
    InitHIDAPI();
    use_libusb_whitelist = true;
    CHECK(RequiresLibUSB(0x1209, 1, false));
    CHECK(RequiresLibUSB(0xabcd, 2, false));
    CHECK(!RequiresLibUSB(0x1209, 2, false));
    CHECK(RequiresLibUSB(USB_VENDOR_NINTENDO, USB_PRODUCT_NINTENDO_GAMECUBE_ADAPTER, false));
    devices = SDL_hid_enumerate(0x1209, 1);
    REQUIRE(devices != NULL);
    SDL_hid_free_enumeration(devices);
    SDL_SetHint(SDL_HINT_HIDAPI_IGNORE_DEVICES, "0x1209/0x0001");
    CHECK(SDL_HIDAPI_ShouldIgnoreDevice(HID_API_BUS_USB, 0x1209, 1, 1, 5, true, false));
    SDL_ResetHint(SDL_HINT_HIDAPI_IGNORE_DEVICES);
    SDL_ResetHint(hint);
    CHECK(!RequiresLibUSB(0x1209, 1, false));
    SDL_SetHint(hint, "0x1209/0x0001");
    QuitHIDAPI();
    CHECK(!RequiresLibUSB(0x1209, 1, false));
    SDL_ResetHint(hint);
}

static const RegressionCase cases[] = {
    { "extra_libusb_devices_hint", extra_libusb_devices_hint },
    { "unplug_while_reading", unplug_while_reading },
    { "unplug_between_transfers", unplug_between_transfers },
    { "read_data", read_data },
    { "open_without_device_list", open_without_device_list },
    { "indexed_string_without_buffer", indexed_string_without_buffer },
    { "missing_serial_number", missing_serial_number },
    { "open_out_of_memory", open_out_of_memory },
    { "full_object_table", full_object_table },
    { "read_out_of_memory", read_out_of_memory },
    { "open_without_transfer", open_without_transfer },
    { "init_without_event_thread", init_without_event_thread },
    { "report_descriptor_out_of_memory", report_descriptor_out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
