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

#include "fakehid.h"

struct SDL_hid_device
{
    FakeHidDevice *device;
    int connection;
    SDL_PropertiesID props;
};

static FakeHidDevice *devices;
static SDL_AtomicInt change_count;

/* SDL writes from several threads */
static SDL_SpinLock packet_lock;

void FakeHid_Plug(FakeHidDevice *device)
{
    FakeHidDevice *entry;

    for (entry = devices; entry && entry != device; entry = entry->next) {
    }
    if (!entry) {
        device->next = devices;
        devices = device;
    }
    device->plugged = true;
    SDL_AddAtomicInt(&change_count, 1);
}

void FakeHid_Unplug(FakeHidDevice *device)
{
    SDL_LockSpinlock(&packet_lock);
    device->plugged = false;
    device->num_packets = 0;
    ++device->connection;
    SDL_UnlockSpinlock(&packet_lock);

    SDL_AddAtomicInt(&change_count, 1);
}

void FakeHid_QueuePacket(FakeHidDevice *device, const void *data, int size)
{
    int i;

    SDL_LockSpinlock(&packet_lock);
    if (device->num_packets == FAKEHID_MAX_PACKETS || size > (int)sizeof(device->packets[0])) {
        SDL_Log("The test queued too much");
        SDL_abort();
    }
    i = (device->first_packet + device->num_packets) % FAKEHID_MAX_PACKETS;
    SDL_memcpy(device->packets[i], data, size);
    device->packet_sizes[i] = size;
    ++device->num_packets;
    SDL_UnlockSpinlock(&packet_lock);
}

int FakeHid_CountPackets(FakeHidDevice *device)
{
    int result;

    SDL_LockSpinlock(&packet_lock);
    result = device->num_packets;
    SDL_UnlockSpinlock(&packet_lock);
    return result;
}

static bool IsConnected(SDL_hid_device *handle)
{
    bool result;

    SDL_LockSpinlock(&packet_lock);
    result = (handle->device->plugged && handle->connection == handle->device->connection);
    SDL_UnlockSpinlock(&packet_lock);
    if (!result) {
        SDL_SetError("The device was unplugged");
    }
    return result;
}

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
    return 1 + (Uint32)SDL_GetAtomicInt(&change_count);
}

SDL_hid_device_info *SDL_hid_enumerate(unsigned short vendor_id, unsigned short product_id)
{
    SDL_hid_device_info *result = NULL;
    FakeHidDevice *device;

    for (device = devices; device; device = device->next) {
        SDL_hid_device_info *info;

        if (!device->plugged ||
            (vendor_id && vendor_id != device->vendor_id) ||
            (product_id && product_id != device->product_id)) {
            continue;
        }

        info = (SDL_hid_device_info *)SDL_calloc(1, sizeof(*info));
        if (!info) {
            break;
        }
        info->path = SDL_strdup(device->path);
        info->vendor_id = device->vendor_id;
        info->product_id = device->product_id;
        info->product_string = SDL_wcsdup(device->name);
        info->bus_type = device->bluetooth ? SDL_HID_API_BUS_BLUETOOTH : SDL_HID_API_BUS_USB;
        info->next = result;
        result = info;
    }
    return result;
}

void SDL_hid_free_enumeration(SDL_hid_device_info *devs)
{
    while (devs) {
        SDL_hid_device_info *next = devs->next;
        SDL_free(devs->path);
        SDL_free(devs->product_string);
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
    FakeHidDevice *device;

    for (device = devices; device; device = device->next) {
        if (device->plugged && SDL_strcmp(path, device->path) == 0) {
            SDL_hid_device *handle = (SDL_hid_device *)SDL_calloc(1, sizeof(*handle));
            if (handle) {
                handle->device = device;
                handle->connection = device->connection;
                ++device->num_opens;
            }
            return handle;
        }
    }
    SDL_SetError("No such device");
    return NULL;
}

int SDL_hid_close(SDL_hid_device *handle)
{
    SDL_DestroyProperties(handle->props);
    SDL_free(handle);
    return 0;
}

SDL_PropertiesID SDL_hid_get_properties(SDL_hid_device *handle)
{
    if (!handle->props) {
        handle->props = SDL_CreateProperties();
        SDL_SetPointerProperty(handle->props, SDL_PROP_HIDAPI_LIBUSB_DEVICE_HANDLE_POINTER, handle->device->libusb_handle);
    }
    return handle->props;
}

int SDL_hid_write(SDL_hid_device *handle, const unsigned char *data, size_t length)
{
    if (!IsConnected(handle)) {
        return -1;
    }
    if (handle->device->HandleWrite) {
        handle->device->HandleWrite(handle->device, data, (int)length);
    }
    return (int)length;
}

int SDL_hid_read_timeout(SDL_hid_device *handle, unsigned char *data, size_t length, int milliseconds)
{
    FakeHidDevice *device = handle->device;
    int size = 0;

    if (!IsConnected(handle)) {
        return -1;
    }

    SDL_LockSpinlock(&packet_lock);
    if (device->num_packets > 0) {
        size = SDL_min(device->packet_sizes[device->first_packet], (int)length);
        SDL_memcpy(data, device->packets[device->first_packet], size);
        device->first_packet = (device->first_packet + 1) % FAKEHID_MAX_PACKETS;
        --device->num_packets;
    }
    SDL_UnlockSpinlock(&packet_lock);
    return size;
}

int SDL_hid_read(SDL_hid_device *handle, unsigned char *data, size_t length)
{
    return SDL_hid_read_timeout(handle, data, length, 0);
}

int SDL_hid_set_nonblocking(SDL_hid_device *handle, int nonblock)
{
    return 0;
}

int SDL_hid_send_feature_report(SDL_hid_device *handle, const unsigned char *data, size_t length)
{
    return Unsupported();
}

int SDL_hid_get_feature_report(SDL_hid_device *handle, unsigned char *data, size_t length)
{
    return Unsupported();
}

int SDL_hid_get_input_report(SDL_hid_device *handle, unsigned char *data, size_t length)
{
    return Unsupported();
}

int SDL_hid_get_manufacturer_string(SDL_hid_device *handle, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

int SDL_hid_get_product_string(SDL_hid_device *handle, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

int SDL_hid_get_serial_number_string(SDL_hid_device *handle, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

int SDL_hid_get_indexed_string(SDL_hid_device *handle, int string_index, wchar_t *string, size_t maxlen)
{
    return Unsupported();
}

SDL_hid_device_info *SDL_hid_get_device_info(SDL_hid_device *handle)
{
    SDL_Unsupported();
    return NULL;
}

int SDL_hid_get_report_descriptor(SDL_hid_device *handle, unsigned char *buf, size_t buf_size)
{
    return Unsupported();
}

void SDL_hid_ble_scan(bool active)
{
}
