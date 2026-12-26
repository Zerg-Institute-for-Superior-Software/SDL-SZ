/*******************************************************
 HIDAPI - Multi-Platform library for
 communication with HID devices.

 Alan Ott
 Signal 11 Software

 libusb/hidapi Team

 Copyright 2022, All Rights Reserved.

 At the discretion of the user of this library,
 this software may be licensed under the terms of the
 GNU General Public License v3, a BSD-Style license, or the
 original HIDAPI license as outlined in the LICENSE.txt,
 LICENSE-gpl3.txt, LICENSE-bsd.txt, and LICENSE-orig.txt
 files located at the root of the source distribution.
 These files may also be found in the public source
 code repository located at:
        https://github.com/libusb/hidapi .
********************************************************/

#include "../hidapi/hidapi.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <emscripten/html5.h>
#include <emscripten/emscripten.h>

EM_JS_DEPS(hidapi, "$stringToUTF32");

struct hid_device_ {
    int device_id;
    int nonblocking;
    struct hid_device_info *device_info;
};

static struct hid_api_version api_version = {
    .major = HID_API_VERSION_MAJOR,
    .minor = HID_API_VERSION_MINOR,
    .patch = HID_API_VERSION_PATCH
};

static int initialized = 0;
static int webhid_supported = 0;

static hid_device *new_hid_device(void)
{
    hid_device *dev = (hid_device *)calloc(1, sizeof(hid_device));
    if (dev == NULL) {
        return NULL;
    }

    dev->device_id = -1;
    dev->nonblocking = 1;
    dev->device_info = NULL;

    return dev;
}

HID_API_EXPORT const struct hid_api_version *HID_API_CALL hid_version(void)
{
    return &api_version;
}

HID_API_EXPORT const char *HID_API_CALL hid_version_str(void)
{
    return HID_API_VERSION_STR;
}

int HID_API_EXPORT hid_init(void)
{
    if (!initialized) {
        webhid_supported = MAIN_THREAD_EM_ASM_INT({
            if (typeof navigator === 'undefined' || !('hid' in navigator) || !navigator['hid']) {
                return 0;
            }
            if (!Module['SDL3']) {
                Module['SDL3'] = {};
            }
            let wh = Module['SDL3']['webhid'];
            if (!wh) {
                wh = ({
                    nextId: 1,
                    devices: Object.create(null),
                    order: [],
                    deviceToId: (typeof WeakMap !== 'undefined') ? new WeakMap() : null,
                    connectHandler: null,
                    disconnectHandler: null,
                    initialized: false,
                    maxQueue: 64
                });
                wh['registerDevice'] = function(dev) {
                    if (!dev) {
                        return 0;
                    }
                    let existingId = wh.deviceToId ? wh.deviceToId.get(dev) : 0;
                    if (!existingId) {
                        for (let i = 0; i < wh.order.length; ++i) {
                            const entry = wh.devices[wh.order[i]];
                            if (entry && entry.device === dev) {
                                existingId = entry.id;
                                break;
                            }
                        }
                    }
                    if (existingId && wh.devices[existingId]) {
                        return existingId;
                    }
                    const id = wh.nextId++;
                    wh.devices[id] = ({
                        id: id,
                        device: dev,
                        open: false,
                        queue: [],
                        featureReports: Object.create(null),
                        inputListener: null
                    });
                    wh.order.push(id);
                    if (wh.deviceToId) {
                        wh.deviceToId.set(dev, id);
                    }
                    return id;
                };
                wh['unregisterDevice'] = function(dev) {
                    if (!dev) {
                        return;
                    }
                    let id = wh.deviceToId ? wh.deviceToId.get(dev) : 0;
                    if (!id) {
                        for (let i = 0; i < wh.order.length; ++i) {
                            const entry = wh.devices[wh.order[i]];
                            if (entry && entry.device === dev) {
                                id = entry.id;
                                break;
                            }
                        }
                    }
                    if (!id) {
                        return;
                    }
                    const entry = wh.devices[id];
                    if (entry) {
                        entry.open = false;
                        if (entry.inputListener && entry.device && typeof entry.device['removeEventListener'] === 'function') {
                            entry.device['removeEventListener']('inputreport', entry.inputListener);
                        }
                        entry.inputListener = null;
                        entry.queue.length = 0;
                        delete wh.devices[id];
                    }
                    const idx = wh.order.indexOf(id);
                    if (idx >= 0) {
                        wh.order.splice(idx, 1);
                    }
                    if (wh.deviceToId) {
                        wh.deviceToId.delete(dev);
                    }
                };
                Module['SDL3']['webhid'] = wh;
            }
            if (!wh.initialized) {
                wh.initialized = true;
                wh.connectHandler = function(event) {
                    if (event && event['device']) {
                        wh['registerDevice'](event['device']);
                    }
                };
                wh.disconnectHandler = function(event) {
                    if (event && event['device']) {
                        wh['unregisterDevice'](event['device']);
                    }
                };
                if (typeof navigator['hid']['addEventListener'] === 'function') {
                    navigator['hid']['addEventListener']('connect', wh.connectHandler);
                    navigator['hid']['addEventListener']('disconnect', wh.disconnectHandler);
                }
                if (typeof navigator['hid']['getDevices'] === 'function') {
                    Promise.resolve(navigator['hid']['getDevices']()).then(function(list) {
                        if (!wh.initialized || !Array.isArray(list)) {
                            return;
                        }
                        for (let i = 0; i < list.length; ++i) {
                            wh['registerDevice'](list[i]);
                        }
                    }).catch(function() {});
                }
            }
            return 1;
        });
        initialized = 1;
    }
    return webhid_supported ? 0 : -1;
}

int HID_API_EXPORT hid_exit(void)
{
    if (initialized) {
        MAIN_THREAD_EM_ASM({
            const wh = Module['SDL3'] && Module['SDL3']['webhid'];
            if (!wh) {
                return;
            }
            wh.initialized = false;
            if (typeof navigator !== 'undefined' && navigator['hid'] && typeof navigator['hid']['removeEventListener'] === 'function') {
                if (wh.connectHandler) {
                    navigator['hid']['removeEventListener']('connect', wh.connectHandler);
                }
                if (wh.disconnectHandler) {
                    navigator['hid']['removeEventListener']('disconnect', wh.disconnectHandler);
                }
            }
            wh.connectHandler = null;
            wh.disconnectHandler = null;
            for (let i = 0; i < wh.order.length; ++i) {
                const entry = wh.devices[wh.order[i]];
                if (entry) {
                    entry.open = false;
                    if (entry.inputListener && entry.device && typeof entry.device['removeEventListener'] === 'function') {
                        entry.device['removeEventListener']('inputreport', entry.inputListener);
                    }
                    entry.inputListener = null;
                    entry.queue.length = 0;
                    if (entry.device && entry.device['opened'] && typeof entry.device['close'] === 'function') {
                        Promise.resolve(entry.device['close']()).catch(function() {});
                    }
                }
            }
            wh.devices = Object.create(null);
            wh.order.length = 0;
            if (typeof WeakMap !== 'undefined') {
                wh.deviceToId = new WeakMap();
            }
        });
        initialized = 0;
        webhid_supported = 0;
    }
    return 0;
}

static struct hid_device_info *create_device_info_for_device(int device_id)
{
    struct hid_device_info *root = NULL;
    char path[32];
    wchar_t product_string[128];
    int exists;
    int input_report_count;

    exists = MAIN_THREAD_EM_ASM_INT({
        const wh = Module['SDL3'] && Module['SDL3']['webhid'];
        return (wh && wh.devices[$0] && wh.devices[$0].device) ? 1 : 0;
    }, device_id);

    if (!exists) {
        return NULL;
    }

    root = (struct hid_device_info *)calloc(1, sizeof(struct hid_device_info));
    if (!root) {
        return NULL;
    }

    snprintf(path, sizeof(path), "hid%d", device_id);
    root->path = strdup(path);
    if (!root->path) {
        free(root);
        return NULL;
    }

    root->vendor_id = (unsigned short)MAIN_THREAD_EM_ASM_INT({
        const entry = Module['SDL3']['webhid'].devices[$0];
        return (entry && entry.device && entry.device['vendorId']) ? (entry.device['vendorId'] & 0xFFFF) : 0;
    }, device_id);

    root->product_id = (unsigned short)MAIN_THREAD_EM_ASM_INT({
        const entry = Module['SDL3']['webhid'].devices[$0];
        return (entry && entry.device && entry.device['productId']) ? (entry.device['productId'] & 0xFFFF) : 0;
    }, device_id);

    root->serial_number = NULL;
    root->release_number = 0;
    root->manufacturer_string = NULL;

    memset(product_string, 0, sizeof(product_string));
    MAIN_THREAD_EM_ASM({
        const entry = Module['SDL3']['webhid'].devices[$0];
        const name = (entry && entry.device && typeof entry.device['productName'] === 'string') ? entry.device['productName'] : "";
        stringToUTF32(name, Number($1), Number($2));
    }, device_id, product_string, (int)sizeof(product_string));

    root->product_string = wcsdup(product_string);
    if (!root->product_string) {
        free(root->path);
        free(root);
        return NULL;
    }

    root->usage_page = (unsigned short)MAIN_THREAD_EM_ASM_INT({
        const entry = Module['SDL3']['webhid'].devices[$0];
        const cols = (entry && entry.device) ? entry.device['collections'] : null;
        return (cols && cols.length > 0 && cols[0] && cols[0]['usagePage']) ? (cols[0]['usagePage'] & 0xFFFF) : 0;
    }, device_id);

    root->usage = (unsigned short)MAIN_THREAD_EM_ASM_INT({
        const entry = Module['SDL3']['webhid'].devices[$0];
        const cols = (entry && entry.device) ? entry.device['collections'] : null;
        return (cols && cols.length > 0 && cols[0] && cols[0]['usage']) ? (cols[0]['usage'] & 0xFFFF) : 0;
    }, device_id);

    root->interface_number = 0;

    input_report_count = MAIN_THREAD_EM_ASM_INT({
        const entry = Module['SDL3']['webhid'].devices[$0];
        const cols = (entry && entry.device) ? entry.device['collections'] : null;
        if (cols && cols.length > 0 && cols[0] && Array.isArray(cols[0]['inputReports'])) {
            return cols[0]['inputReports'].length;
        }
        return 0;
    }, device_id);

    /* WebHID doesn't provide the bus type, so infer conservatively from report count */
    if (input_report_count >= 5) {
        root->bus_type = HID_API_BUS_BLUETOOTH;
    } else {
        root->bus_type = HID_API_BUS_USB;
    }

    root->next = NULL;
    return root;
}

struct hid_device_info HID_API_EXPORT *hid_enumerate(unsigned short vendor_id, unsigned short product_id)
{
    int device_count;
    int idx;
    struct hid_device_info *root = NULL;
    struct hid_device_info *cur_dev = NULL;

    if (hid_init() < 0) {
        return NULL;
    }

    device_count = MAIN_THREAD_EM_ASM_INT({
        const wh = Module['SDL3'] && Module['SDL3']['webhid'];
        if (!wh) {
            return 0;
        }
        if (typeof navigator !== 'undefined' && navigator['hid'] && typeof navigator['hid']['getDevices'] === 'function') {
            Promise.resolve(navigator['hid']['getDevices']()).then(function(list) {
                if (!wh.initialized || !Array.isArray(list)) {
                    return;
                }
                for (let i = 0; i < list.length; ++i) {
                    wh['registerDevice'](list[i]);
                }
            }).catch(function() {});
        }
        return wh.order.length;
    });

    for (idx = 0; idx < device_count; ++idx) {
        int device_id = MAIN_THREAD_EM_ASM_INT({
            const wh = Module['SDL3'] && Module['SDL3']['webhid'];
            return (wh && $0 >= 0 && $0 < wh.order.length) ? wh.order[$0] : -1;
        }, idx);

        if (device_id <= 0) {
            continue;
        }

        struct hid_device_info *tmp = create_device_info_for_device(device_id);
        if (!tmp) {
            continue;
        }

        if ((vendor_id != 0 && tmp->vendor_id != vendor_id) ||
            (product_id != 0 && tmp->product_id != product_id)) {
            hid_free_enumeration(tmp);
            continue;
        }

        if (cur_dev) {
            cur_dev->next = tmp;
        } else {
            root = tmp;
        }
        cur_dev = tmp;
        while (cur_dev->next != NULL) {
            cur_dev = cur_dev->next;
        }
    }

    return root;
}

void HID_API_EXPORT hid_free_enumeration(struct hid_device_info *devs)
{
    struct hid_device_info *d = devs;
    while (d) {
        struct hid_device_info *next = d->next;
        free(d->path);
        free(d->serial_number);
        free(d->manufacturer_string);
        free(d->product_string);
        free(d);
        d = next;
    }
}

hid_device *HID_API_EXPORT hid_open(unsigned short vendor_id, unsigned short product_id, const wchar_t *serial_number)
{
    struct hid_device_info *devs, *cur_dev;
    const char *path_to_open = NULL;
    hid_device *handle = NULL;

    devs = hid_enumerate(vendor_id, product_id);
    if (devs == NULL) {
        return NULL;
    }

    cur_dev = devs;
    while (cur_dev) {
        if (cur_dev->vendor_id == vendor_id &&
            cur_dev->product_id == product_id) {
            if (serial_number) {
                if (cur_dev->serial_number && wcscmp(serial_number, cur_dev->serial_number) == 0) {
                    path_to_open = cur_dev->path;
                    break;
                }
            } else {
                path_to_open = cur_dev->path;
                break;
            }
        }
        cur_dev = cur_dev->next;
    }

    if (path_to_open) {
        handle = hid_open_path(path_to_open);
    }

    hid_free_enumeration(devs);
    return handle;
}

hid_device *HID_API_EXPORT hid_open_path(const char *path)
{
    hid_device *dev = NULL;
    int device_id = 0;
    char trailing = '\0';
    int opened;

    if (!path || hid_init() < 0) {
        return NULL;
    }

    if (sscanf(path, "hid%d%c", &device_id, &trailing) != 1 || device_id <= 0) {
        return NULL;
    }

    opened = MAIN_THREAD_EM_ASM_INT({
        const wh = Module['SDL3'] && Module['SDL3']['webhid'];
        const entry = wh && wh.devices[$0];
        if (!entry || !entry.device) {
            return 0;
        }
        if (entry.inputListener && typeof entry.device['removeEventListener'] === 'function') {
            entry.device['removeEventListener']('inputreport', entry.inputListener);
            entry.inputListener = null;
        }
        entry.open = true;
        entry.queue.length = 0;
        entry.inputListener = function(event) {
            if (!entry.open || !event || !event['data']) {
                return;
            }
            const data = event['data'];
            const byteLen = data['byteLength'] | 0;
            if (byteLen < 0) {
                return;
            }
            const packet = new Uint8Array(byteLen + 1);
            packet[0] = (event['reportId'] | 0) & 0xFF;
            for (let i = 0; i < byteLen; ++i) {
                packet[i + 1] = data['getUint8'](i);
            }
            if (entry.queue.length >= wh.maxQueue) {
                entry.queue.shift();
            }
            entry.queue.push(packet);
        };
        const myListener = entry.inputListener;
        const attach = function() {
            if (entry.inputListener !== myListener || !entry.open) {
                if (!entry.open && entry.device && entry.device['opened'] && typeof entry.device['close'] === 'function') {
                    Promise.resolve(entry.device['close']()).catch(function() {});
                }
                return;
            }
            if (entry.device && typeof entry.device['addEventListener'] === 'function') {
                entry.device['addEventListener']('inputreport', myListener);
            }
        };
        if (entry.device['opened']) {
            attach();
        } else if (typeof entry.device['open'] === 'function') {
            Promise.resolve(entry.device['open']()).then(attach).catch(function() {
                if (entry.inputListener === myListener) {
                    entry.open = false;
                    entry.inputListener = null;
                }
            });
        } else {
            attach();
        }
        return 1;
    }, device_id);

    if (!opened) {
        return NULL;
    }

    dev = new_hid_device();
    if (!dev) {
        MAIN_THREAD_EM_ASM({
            const wh = Module['SDL3'] && Module['SDL3']['webhid'];
            const entry = wh && wh.devices[$0];
            if (entry) {
                entry.open = false;
                if (entry.inputListener && entry.device && typeof entry.device['removeEventListener'] === 'function') {
                    entry.device['removeEventListener']('inputreport', entry.inputListener);
                }
                entry.inputListener = null;
                entry.queue.length = 0;
            }
        }, device_id);
        return NULL;
    }

    dev->device_id = device_id;
    dev->device_info = create_device_info_for_device(device_id);
    return dev;
}

int HID_API_EXPORT hid_write(hid_device *dev, const unsigned char *data, size_t length)
{
    int sent;

    if (!webhid_supported || !dev || !data || length < 1 || length > (size_t)INT_MAX) {
        return -1;
    }

    sent = MAIN_THREAD_EM_ASM_INT({
        const wh = Module['SDL3'] && Module['SDL3']['webhid'];
        const entry = wh && wh.devices[$0];
        if (!entry || !entry.open || !entry.device || !entry.device['opened'] || typeof entry.device['sendReport'] !== 'function') {
            return -1;
        }
        const heapU8 = (typeof HEAPU8 !== 'undefined') ? HEAPU8 : Module['HEAPU8'];
        const ptr = Number($2);
        const payloadLen = Number($3);
        const payload = new Uint8Array(payloadLen);
        for (let i = 0; i < payloadLen; ++i) {
            payload[i] = heapU8[ptr + i];
        }
        Promise.resolve(entry.device['sendReport']($1 & 0xFF, payload)).catch(function() {});
        return payloadLen + 1;
    }, dev->device_id, (int)data[0], data + 1, length - 1);

    return sent;
}

int HID_API_EXPORT hid_read_timeout(hid_device *dev, unsigned char *data, size_t length, int milliseconds)
{
    (void)milliseconds;

    if (!webhid_supported || !dev || !data || length < 1) {
        return -1;
    }
    if (length > (size_t)INT_MAX) {
        length = (size_t)INT_MAX;
    }

    return MAIN_THREAD_EM_ASM_INT({
        const wh = Module['SDL3'] && Module['SDL3']['webhid'];
        const entry = wh && wh.devices[$0];
        if (!entry || !entry.open) {
            return -1;
        }
        if (entry.queue.length === 0) {
            return 0;
        }
        const packet = entry.queue.shift();
        const heapU8 = (typeof HEAPU8 !== 'undefined') ? HEAPU8 : Module['HEAPU8'];
        const ptr = Number($1);
        const maxLen = Number($2);
        const copyLen = (packet.length < maxLen) ? packet.length : maxLen;
        for (let i = 0; i < copyLen; ++i) {
            heapU8[ptr + i] = packet[i];
        }
        return copyLen;
    }, dev->device_id, data, length);
}

int HID_API_EXPORT hid_read(hid_device *dev, unsigned char *data, size_t length)
{
    return hid_read_timeout(dev, data, length, 0);
}

int HID_API_EXPORT hid_set_nonblocking(hid_device *dev, int nonblock)
{
    if (!dev) {
        return -1;
    }
    dev->nonblocking = nonblock ? 1 : 0;
    return 0;
}

int HID_API_EXPORT hid_send_feature_report(hid_device *dev, const unsigned char *data, size_t length)
{
    if (!webhid_supported || !dev || !data || length < 1 || length > (size_t)INT_MAX) {
        return -1;
    }

    return MAIN_THREAD_EM_ASM_INT({
        const wh = Module['SDL3'] && Module['SDL3']['webhid'];
        const entry = wh && wh.devices[$0];
        if (!entry || !entry.open || !entry.device || !entry.device['opened'] || typeof entry.device['sendFeatureReport'] !== 'function') {
            return -1;
        }
        const heapU8 = (typeof HEAPU8 !== 'undefined') ? HEAPU8 : Module['HEAPU8'];
        const ptr = Number($2);
        const payloadLen = Number($3);
        const payload = new Uint8Array(payloadLen);
        for (let i = 0; i < payloadLen; ++i) {
            payload[i] = heapU8[ptr + i];
        }
        Promise.resolve(entry.device['sendFeatureReport']($1 & 0xFF, payload)).catch(function() {});
        return payloadLen + 1;
    }, dev->device_id, (int)data[0], data + 1, length - 1);
}

int HID_API_EXPORT hid_get_feature_report(hid_device *dev, unsigned char *data, size_t length)
{
    int report_id;

    if (!webhid_supported || !dev || !data || length < 1) {
        return -1;
    }
    if (length > (size_t)INT_MAX) {
        length = (size_t)INT_MAX;
    }

    report_id = (int)data[0];

    return MAIN_THREAD_EM_ASM_INT({
        const wh = Module['SDL3'] && Module['SDL3']['webhid'];
        const entry = wh && wh.devices[$0];
        if (!entry || !entry.open || !entry.device) {
            return -1;
        }
        const reportId = $1 & 0xFF;
        const cached = entry.featureReports[reportId];
        if (cached) {
            delete entry.featureReports[reportId];
            const heapU8 = (typeof HEAPU8 !== 'undefined') ? HEAPU8 : Module['HEAPU8'];
            const ptr = Number($2);
            const maxLen = Number($3);
            const copyLen = (cached.length < maxLen) ? cached.length : maxLen;
            for (let i = 0; i < copyLen; ++i) {
                heapU8[ptr + i] = cached[i];
            }
            return copyLen;
        }
        if (entry.device['opened'] && typeof entry.device['receiveFeatureReport'] === 'function') {
            Promise.resolve(entry.device['receiveFeatureReport'](reportId)).then(function(dataView) {
                if (!entry.open || !dataView) {
                    return;
                }
                const byteLen = dataView['byteLength'] | 0;
                if (byteLen < 0) {
                    return;
                }
                const buf = new Uint8Array(byteLen);
                for (let i = 0; i < byteLen; ++i) {
                    buf[i] = dataView['getUint8'](i);
                }
                entry.featureReports[reportId] = buf;
            }).catch(function() {});
        }
        return -1;
    }, dev->device_id, report_id, data, length);
}

int HID_API_EXPORT HID_API_CALL hid_get_input_report(hid_device *dev, unsigned char *data, size_t length)
{
    (void)dev;
    (void)data;
    (void)length;
    return -1;
}

void HID_API_EXPORT hid_close(hid_device *dev)
{
    if (!dev) {
        return;
    }

    if (dev->device_id > 0) {
        MAIN_THREAD_EM_ASM({
            const wh = Module['SDL3'] && Module['SDL3']['webhid'];
            const entry = wh && wh.devices[$0];
            if (!entry) {
                return;
            }
            entry.open = false;
            if (entry.inputListener && entry.device && typeof entry.device['removeEventListener'] === 'function') {
                entry.device['removeEventListener']('inputreport', entry.inputListener);
            }
            entry.inputListener = null;
            entry.queue.length = 0;
            entry.featureReports = Object.create(null);
            if (entry.device && entry.device['opened'] && typeof entry.device['close'] === 'function') {
                Promise.resolve(entry.device['close']()).catch(function() {});
            }
        }, dev->device_id);
    }

    hid_free_enumeration(dev->device_info);
    free(dev);
}

int HID_API_EXPORT_CALL hid_get_manufacturer_string(hid_device *dev, wchar_t *string, size_t maxlen)
{
    (void)dev;
    if (!string || maxlen == 0) {
        return -1;
    }
    string[0] = L'\0';
    return 0;
}

int HID_API_EXPORT_CALL hid_get_product_string(hid_device *dev, wchar_t *string, size_t maxlen)
{
    if (!dev || !string || maxlen == 0) {
        return -1;
    }
    memset(string, 0, maxlen * sizeof(wchar_t));
    if (dev->device_info && dev->device_info->product_string) {
        wcsncpy(string, dev->device_info->product_string, maxlen - 1);
        string[maxlen - 1] = L'\0';
    }
    return 0;
}

int HID_API_EXPORT_CALL hid_get_serial_number_string(hid_device *dev, wchar_t *string, size_t maxlen)
{
    (void)dev;
    if (!string || maxlen == 0) {
        return -1;
    }
    string[0] = L'\0';
    return 0;
}

HID_API_EXPORT struct hid_device_info *HID_API_CALL hid_get_device_info(hid_device *dev)
{
    if (!dev) {
        return NULL;
    }
    return dev->device_info;
}

int HID_API_EXPORT_CALL hid_get_indexed_string(hid_device *dev, int string_index, wchar_t *string, size_t maxlen)
{
    (void)dev;
    (void)string_index;
    (void)string;
    (void)maxlen;
    return -1;
}

int HID_API_EXPORT_CALL hid_get_report_descriptor(hid_device *dev, unsigned char *buf, size_t buf_size)
{
    (void)dev;
    (void)buf;
    (void)buf_size;
    return -1;
}

HID_API_EXPORT const wchar_t *HID_API_CALL hid_error(hid_device *dev)
{
    (void)dev;
    return L"";
}
