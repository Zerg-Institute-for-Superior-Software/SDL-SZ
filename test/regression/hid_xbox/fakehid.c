/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/
#include "SDL_internal.h"

#include "hidapi/SDL_hidapi_c.h"
#include "misc/SDL_libusb.h"

#include "fakehid.h"

#define MAX_PACKETS 64
#define MAX_WRITES  256

struct SDL_hid_device
{
    SDL_PropertiesID props;
};

static struct
{
    SDL_hid_device_info info;
    Uint8 filler;

    SDL_SpinLock packet_lock;
    Uint8 packets[MAX_PACKETS][128];
    int packet_sizes[MAX_PACKETS];
    int first_packet;
    int num_packets;

    /* Rumble is written by its own thread */
    SDL_SpinLock write_lock;
    FakeHidWrite writes[MAX_WRITES];
    int num_writes;
    FakeHidWriteHook write_hook;

    FakeHidFeatureReader feature_reader;
    FakeHidEnumerateHook enumerate_hook;
    FakeHidOpenHook open_hook;
    SDL_AtomicInt fail_next_open;
} fake;

void FakeHid_Plug(Uint16 vendor_id, Uint16 product_id, int interface_class, int interface_subclass, int interface_protocol)
{
    fake.info.vendor_id = vendor_id;
    fake.info.product_id = product_id;
    fake.info.interface_class = interface_class;
    fake.info.interface_subclass = interface_subclass;
    fake.info.interface_protocol = interface_protocol;
    if (!fake.info.bus_type) {
        fake.info.bus_type = SDL_HID_API_BUS_USB;
    }
}

static SDL_AtomicInt num_fake_devices = { 1 };
static SDL_AtomicInt fake_change_count = { 1 };

void FakeHid_SetNumDevices(int num_devices)
{
    SDL_SetAtomicInt(&num_fake_devices, num_devices);
}

void FakeHid_BumpChangeCount(void)
{
    SDL_AddAtomicInt(&fake_change_count, 1);
}

void FakeHid_FailNextOpen(bool fail)
{
    SDL_SetAtomicInt(&fake.fail_next_open, fail ? 1 : 0);
}

void FakeHid_SetBusType(SDL_hid_bus_type bus_type)
{
    fake.info.bus_type = bus_type;
}

SDL_hid_device_info *FakeHid_GetInfo(void)
{
    return &fake.info;
}

void FakeHid_QueuePacket(const void *data, int size)
{
    int i;

    SDL_LockSpinlock(&fake.packet_lock);
    i = (fake.first_packet + fake.num_packets) % MAX_PACKETS;

    if (fake.num_packets == MAX_PACKETS || size > (int)sizeof(fake.packets[i])) {
        SDL_UnlockSpinlock(&fake.packet_lock);
        SDL_Log("The test queued too much");
        SDL_abort();
    }
    SDL_memcpy(fake.packets[i], data, size);
    fake.packet_sizes[i] = size;
    ++fake.num_packets;
    SDL_UnlockSpinlock(&fake.packet_lock);
}

void FakeHid_SetFiller(Uint8 filler)
{
    fake.filler = filler;
}

bool FakeHid_NextWrite(FakeHidWrite *write)
{
    bool result = false;

    SDL_LockSpinlock(&fake.write_lock);
    if (fake.num_writes > 0) {
        *write = fake.writes[0];
        --fake.num_writes;
        SDL_memmove(&fake.writes[0], &fake.writes[1], fake.num_writes * sizeof(fake.writes[0]));
        result = true;
    }
    SDL_UnlockSpinlock(&fake.write_lock);
    return result;
}

void FakeHid_SetWriteHook(FakeHidWriteHook hook)
{
    fake.write_hook = hook;
}

void FakeHid_SetFeatureReader(FakeHidFeatureReader reader)
{
    fake.feature_reader = reader;
}

void FakeHid_SetEnumerateHook(FakeHidEnumerateHook hook)
{
    fake.enumerate_hook = hook;
}

void FakeHid_SetOpenHook(FakeHidOpenHook hook)
{
    fake.open_hook = hook;
}

#ifdef HAVE_LIBUSB
/* libusb only hands out pointers to these, so they can be anything */
static int fake_libusb_device;
static int fake_libusb_handle;

static Uint8 num_libusb_interfaces = 1;
static int num_config_descriptors;

void FakeLibUSB_SetNumInterfaces(Uint8 num_interfaces)
{
    num_libusb_interfaces = num_interfaces;
}

int FakeLibUSB_CountConfigDescriptors(void)
{
    return num_config_descriptors;
}

static libusb_device *LIBUSB_CALL FakeLibUSB_get_device(libusb_device_handle *handle)
{
    return (libusb_device *)&fake_libusb_device;
}

static int LIBUSB_CALL FakeLibUSB_get_active_config_descriptor(libusb_device *device, struct libusb_config_descriptor **config)
{
    static const Uint8 extra[17] = { 17, 0x21, 0, 1, 6 };
    static struct libusb_interface_descriptor altsetting;
    static struct libusb_interface interface;

    altsetting.extra = extra;
    altsetting.extra_length = sizeof(extra);
    interface.altsetting = &altsetting;
    interface.num_altsetting = 1;

    *config = (struct libusb_config_descriptor *)SDL_calloc(1, sizeof(**config));
    if (!*config) {
        return LIBUSB_ERROR_NO_MEM;
    }
    (*config)->bNumInterfaces = num_libusb_interfaces;
    (*config)->interface = &interface;
    ++num_config_descriptors;
    return 0;
}

static void LIBUSB_CALL FakeLibUSB_free_config_descriptor(struct libusb_config_descriptor *config)
{
    if (config) {
        SDL_free(config);
        --num_config_descriptors;
    }
}

static int LIBUSB_CALL FakeLibUSB_control_transfer(libusb_device_handle *handle, uint8_t request_type, uint8_t request, uint16_t value, uint16_t index, unsigned char *data, uint16_t length, unsigned int timeout)
{
    return LIBUSB_ERROR_PIPE;
}

bool SDL_InitLibUSB(SDL_LibUSBContext **ctx)
{
    static SDL_LibUSBContext libusb;

    libusb.get_device = FakeLibUSB_get_device;
    libusb.get_active_config_descriptor = FakeLibUSB_get_active_config_descriptor;
    libusb.free_config_descriptor = FakeLibUSB_free_config_descriptor;
    libusb.control_transfer = FakeLibUSB_control_transfer;
    *ctx = &libusb;
    return true;
}

void SDL_QuitLibUSB(void)
{
}
#endif /* HAVE_LIBUSB */

static int Unsupported(void)
{
    SDL_Unsupported();
    return -1;
}

bool SDL_HIDAPI_HasDeviceNotifications(void)
{
    return true;
}

bool SDL_HIDAPI_ShouldIgnoreDevice(int bus_type, Uint16 vendor_id, Uint16 product_id, Uint16 usage_page, Uint16 usage, bool libusb, bool is_xbox)
{
    return false;
}

void SDL_HIDAPI_DeviceChanged(void)
{
}

int SDL_hid_init(void)
{
    return 0;
}

int SDL_hid_exit(void)
{
    return 0;
}

Uint32 SDL_hid_device_change_count(void)
{
    return (Uint32)SDL_GetAtomicInt(&fake_change_count);
}

SDL_hid_device_info *SDL_hid_enumerate(unsigned short vendor_id, unsigned short product_id)
{
    SDL_hid_device_info *devs = NULL;
    int i;
    int count;

    if (fake.enumerate_hook) {
        fake.enumerate_hook();
    }

    if (!fake.info.vendor_id ||
        (vendor_id && vendor_id != fake.info.vendor_id) ||
        (product_id && product_id != fake.info.product_id)) {
        return NULL;
    }

    count = SDL_GetAtomicInt(&num_fake_devices);
    for (i = count; i > 0; --i) {
        SDL_hid_device_info *info = (SDL_hid_device_info *)SDL_malloc(sizeof(*info));
        if (info) {
            char path[32];

            SDL_snprintf(path, sizeof(path), "%s-%d", FAKEHID_PATH, i);
            *info = fake.info;
            info->path = SDL_strdup(i == 1 ? FAKEHID_PATH : path);
            info->next = devs;
            devs = info;
        }
    }
    return devs;
}

void SDL_hid_free_enumeration(SDL_hid_device_info *devs)
{
    while (devs) {
        SDL_hid_device_info *next = devs->next;

        SDL_free(devs->path);
        SDL_free(devs);
        devs = next;
    }
}

SDL_hid_device *SDL_hid_open(unsigned short vendor_id, unsigned short product_id, const wchar_t *serial_number)
{
    SDL_Unsupported();
    return NULL;
}

SDL_hid_device *SDL_hid_open_path(const char *path)
{
    if (fake.open_hook) {
        fake.open_hook(path);
    }
    if (SDL_CompareAndSwapAtomicInt(&fake.fail_next_open, 1, 0)) {
        SDL_SetError("Simulated open failure");
        return NULL;
    }
    if (SDL_strncmp(path, FAKEHID_PATH, SDL_strlen(FAKEHID_PATH)) != 0) {
        SDL_SetError("No such device");
        return NULL;
    }
    return (SDL_hid_device *)SDL_calloc(1, sizeof(SDL_hid_device));
}

int SDL_hid_close(SDL_hid_device *device)
{
    SDL_DestroyProperties(device->props);
    SDL_free(device);
    return 0;
}

SDL_PropertiesID SDL_hid_get_properties(SDL_hid_device *device)
{
    if (!device->props) {
        device->props = SDL_CreateProperties();
#ifdef HAVE_LIBUSB
        SDL_SetPointerProperty(device->props, SDL_PROP_HIDAPI_LIBUSB_DEVICE_HANDLE_POINTER, &fake_libusb_handle);
#endif
    }
    return device->props;
}

int SDL_hid_write(SDL_hid_device *device, const unsigned char *data, size_t length)
{
    SDL_LockSpinlock(&fake.write_lock);
    if (fake.num_writes < MAX_WRITES && length <= sizeof(fake.writes[0].data)) {
        FakeHidWrite *write = &fake.writes[fake.num_writes++];
        SDL_zerop(write);
        SDL_memcpy(write->data, data, length);
        write->size = (int)length;
    }
    SDL_UnlockSpinlock(&fake.write_lock);

    if (fake.write_hook) {
        fake.write_hook(data, (int)length);
    }
    return (int)length;
}

int SDL_hid_read_timeout(SDL_hid_device *device, unsigned char *data, size_t length, int milliseconds)
{
    int size;

    SDL_LockSpinlock(&fake.packet_lock);
    if (!fake.num_packets) {
        SDL_UnlockSpinlock(&fake.packet_lock);
        return 0;
    }
    size = SDL_min(fake.packet_sizes[fake.first_packet], (int)length);
    SDL_memset(data, fake.filler, length);
    SDL_memcpy(data, fake.packets[fake.first_packet], size);
    fake.first_packet = (fake.first_packet + 1) % MAX_PACKETS;
    --fake.num_packets;
    SDL_UnlockSpinlock(&fake.packet_lock);
    return size;
}

int SDL_hid_read(SDL_hid_device *device, unsigned char *data, size_t length)
{
    return SDL_hid_read_timeout(device, data, length, 0);
}

int SDL_hid_set_nonblocking(SDL_hid_device *device, int nonblock)
{
    return 0;
}

static FakeHidFeatureWriter feature_writer;

void FakeHid_SetFeatureWriter(FakeHidFeatureWriter writer)
{
    feature_writer = writer;
}

int SDL_hid_send_feature_report(SDL_hid_device *device, const unsigned char *data, size_t length)
{
    if (feature_writer) {
        return feature_writer(data, (int)length);
    }
    return Unsupported();
}

int SDL_hid_get_feature_report(SDL_hid_device *device, unsigned char *data, size_t length)
{
    if (fake.feature_reader) {
        return fake.feature_reader(data, (int)length);
    }
    return Unsupported();
}

int SDL_hid_get_input_report(SDL_hid_device *device, unsigned char *data, size_t length)
{
    return Unsupported();
}

int SDL_hid_get_manufacturer_string(SDL_hid_device *device, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

int SDL_hid_get_product_string(SDL_hid_device *device, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

int SDL_hid_get_serial_number_string(SDL_hid_device *device, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

int SDL_hid_get_indexed_string(SDL_hid_device *device, int string_index, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

SDL_hid_device_info *SDL_hid_get_device_info(SDL_hid_device *device)
{
    return &fake.info;
}

int SDL_hid_get_report_descriptor(SDL_hid_device *device, unsigned char *buf, size_t buf_size)
{
    return Unsupported();
}

void SDL_hid_ble_scan(bool active)
{
}
