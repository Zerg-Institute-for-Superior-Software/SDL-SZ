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

/*
 * To list the properties of a device, try something like:
 * udevadm info -a -n snd/hwC0D0 (for a sound card)
 * udevadm info --query=all -n input/event3 (for a keyboard, mouse, etc)
 * udevadm info --query=property -n input/event2
 */
#include "SDL_udev.h"

#ifdef SDL_USE_LIBUDEV

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/usb/ch9.h>
#include <sys/stat.h>
#include <unistd.h>

#include "SDL_evdev_capabilities.h"
#include "../unix/SDL_poll.h"

#define SDL_UDEV_FALLBACK_LIBS "libudev.so.1", "libudev.so.0"

static const char *SDL_UDEV_LIBS[] = { SDL_UDEV_FALLBACK_LIBS };

#ifdef SDL_UDEV_DYNAMIC

#define SDL_UDEV_DLNOTE_LIBS SDL_UDEV_DYNAMIC, SDL_UDEV_FALLBACK_LIBS

SDL_ELF_NOTE_DLOPEN(
    "events-udev",
    "Support for events through libudev",
    SDL_ELF_NOTE_DLOPEN_PRIORITY_RECOMMENDED,
    SDL_UDEV_DLNOTE_LIBS
)
#endif

typedef struct SDL_UDEV_Context
{
    SDL_SpinLock syms_lock;
    int syms_ref_count;
    SDL_SharedObject *udev_handle;
    SDL_UDEV_Symbols syms;

    // The udev context for the main thread
    int udev_ref_count;
    struct udev *udev;
    struct udev_monitor *udev_mon;
    SDL_UDEV_CallbackList *first, *last;

} SDL_UDEV_Context;

static SDL_UDEV_Context SDL_udev_context, *_this = &SDL_udev_context;

#ifdef SDL_UDEV_DYNAMIC
static bool SDL_UDEV_load_sym(const char *fn, void **addr);
#endif
static bool SDL_UDEV_hotplug_update_available(void);
static void get_caps(struct udev_device *dev, struct udev_device *pdev, const char *attr, unsigned long *bitmask, size_t bitmask_len);
static int guess_device_class(struct udev_device *dev);
static int device_class(struct udev_device *dev);
static void device_event(SDL_UDEV_deviceevent type, struct udev_device *dev);

#ifdef SDL_UDEV_DYNAMIC
static bool SDL_UDEV_load_sym(const char *fn, void **addr)
{
    *addr = SDL_LoadFunction(_this->udev_handle, fn);
    if (!*addr) {
        // Don't call SDL_SetError(): SDL_LoadFunction already did.
        return false;
    }

    return true;
}
#endif

static bool SDL_UDEV_load_syms(void)
{
#ifdef SDL_UDEV_DYNAMIC
/* cast funcs to char* first, to please GCC's strict aliasing rules. */
#define SDL_UDEV_SYM(x)                                          \
    if (!SDL_UDEV_load_sym(#x, (void **)(char *)&_this->syms.x)) \
        return false

#define SDL_UDEV_SYM_OPTIONAL(x)                                 \
    SDL_UDEV_load_sym(#x, (void **)(char *)&_this->syms.x);
#else
#define SDL_UDEV_SYM(x)                                          \
    _this->syms.x = x;

#define SDL_UDEV_SYM_OPTIONAL(x)                                 \
    _this->syms.x = x;
#endif

    SDL_UDEV_SYM(udev_device_get_action);
    SDL_UDEV_SYM(udev_device_get_devnode);
    SDL_UDEV_SYM(udev_device_get_driver);
    SDL_UDEV_SYM(udev_device_get_syspath);
    SDL_UDEV_SYM(udev_device_get_subsystem);
    SDL_UDEV_SYM(udev_device_get_parent_with_subsystem_devtype);
    SDL_UDEV_SYM(udev_device_get_property_value);
    SDL_UDEV_SYM(udev_device_get_sysattr_value);
    SDL_UDEV_SYM(udev_device_new_from_syspath);
    SDL_UDEV_SYM(udev_device_unref);
    SDL_UDEV_SYM(udev_enumerate_add_match_property);
    SDL_UDEV_SYM(udev_enumerate_add_match_subsystem);
    SDL_UDEV_SYM(udev_enumerate_get_list_entry);
    SDL_UDEV_SYM(udev_enumerate_new);
    SDL_UDEV_SYM(udev_enumerate_scan_devices);
    SDL_UDEV_SYM(udev_enumerate_unref);
    SDL_UDEV_SYM(udev_list_entry_get_name);
    SDL_UDEV_SYM(udev_list_entry_get_value);
    SDL_UDEV_SYM(udev_list_entry_get_next);
    SDL_UDEV_SYM(udev_monitor_enable_receiving);
    SDL_UDEV_SYM(udev_monitor_filter_add_match_subsystem_devtype);
    SDL_UDEV_SYM(udev_monitor_get_fd);
    SDL_UDEV_SYM(udev_monitor_new_from_netlink);
    SDL_UDEV_SYM(udev_monitor_receive_device);
    SDL_UDEV_SYM(udev_monitor_unref);
    SDL_UDEV_SYM(udev_new);
    SDL_UDEV_SYM(udev_unref);
    SDL_UDEV_SYM(udev_device_new_from_devnum);
    SDL_UDEV_SYM(udev_device_get_devnum);

    SDL_UDEV_SYM_OPTIONAL(udev_hwdb_new);
    SDL_UDEV_SYM_OPTIONAL(udev_hwdb_unref);
    SDL_UDEV_SYM_OPTIONAL(udev_hwdb_get_properties_list_entry);

#undef SDL_UDEV_SYM

    return true;
}

static bool SDL_UDEV_hotplug_update_available(void)
{
    if (_this->udev_mon) {
        const int fd = _this->syms.udev_monitor_get_fd(_this->udev_mon);
        if (SDL_IOReady(fd, SDL_IOR_READ, 0)) {
            return true;
        }
    }
    return false;
}

bool SDL_UDEV_Init(void)
{
    if (_this->udev_ref_count == 0) {
        if (!SDL_UDEV_GetUdevSyms()) {
            return false;
        }
    }

    ++_this->udev_ref_count;
    if (_this->udev_ref_count == 1) {
        /* Set up udev monitoring
         * Listen for input devices (mouse, keyboard, joystick, etc) and sound devices
         */

        _this->udev = _this->syms.udev_new();
        if (!_this->udev) {
            SDL_UDEV_Quit();
            return SDL_SetError("udev_new() failed");
        }

        _this->udev_mon = _this->syms.udev_monitor_new_from_netlink(_this->udev, "udev");
        if (!_this->udev_mon) {
            SDL_UDEV_Quit();
            return SDL_SetError("udev_monitor_new_from_netlink() failed");
        }

        _this->syms.udev_monitor_filter_add_match_subsystem_devtype(_this->udev_mon, "input", NULL);
        _this->syms.udev_monitor_filter_add_match_subsystem_devtype(_this->udev_mon, "sound", NULL);
        _this->syms.udev_monitor_filter_add_match_subsystem_devtype(_this->udev_mon, "video4linux", NULL);
        _this->syms.udev_monitor_enable_receiving(_this->udev_mon);
    }
    return true;
}

void SDL_UDEV_Quit(void)
{
    SDL_assert(_this->udev_ref_count > 0);

    --_this->udev_ref_count;
    if (_this->udev_ref_count == 0) {
        if (_this->udev_mon) {
            _this->syms.udev_monitor_unref(_this->udev_mon);
            _this->udev_mon = NULL;
        }
        if (_this->udev) {
            _this->syms.udev_unref(_this->udev);
            _this->udev = NULL;
        }

        // Remove existing callbacks
        while (_this->first) {
            SDL_UDEV_CallbackList *item = _this->first;
            _this->first = _this->first->next;
            SDL_free(item);
        }
        _this->last = NULL;

        SDL_UDEV_ReleaseUdevSyms();
    }
}

bool SDL_UDEV_Scan(void)
{
    struct udev_enumerate *enumerate = NULL;
    struct udev_list_entry *devs = NULL;
    struct udev_list_entry *item = NULL;

    if (!_this->udev) {
        return true;
    }

    enumerate = _this->syms.udev_enumerate_new(_this->udev);
    if (!enumerate) {
        return SDL_SetError("udev_enumerate_new() failed");
    }

    _this->syms.udev_enumerate_add_match_subsystem(enumerate, "input");
    _this->syms.udev_enumerate_add_match_subsystem(enumerate, "sound");
    _this->syms.udev_enumerate_add_match_subsystem(enumerate, "video4linux");

    _this->syms.udev_enumerate_scan_devices(enumerate);
    devs = _this->syms.udev_enumerate_get_list_entry(enumerate);
    for (item = devs; item; item = _this->syms.udev_list_entry_get_next(item)) {
        const char *path = _this->syms.udev_list_entry_get_name(item);
        struct udev_device *dev = _this->syms.udev_device_new_from_syspath(_this->udev, path);
        if (dev) {
            device_event(SDL_UDEV_DEVICEADDED, dev);
            _this->syms.udev_device_unref(dev);
        }
    }

    _this->syms.udev_enumerate_unref(enumerate);
    return true;
}

static void input_dev_get_product_info(struct udev_device *dev, struct udev_device *pdev, struct input_id *inpid)
{
    const char *val = NULL;
    struct udev_device *id_dev = pdev ? pdev : dev;

    if (!inpid) {
        return;
    }

    val = _this->syms.udev_device_get_sysattr_value(id_dev, "id/bustype");
    if (!val && id_dev != dev) {
        val = _this->syms.udev_device_get_sysattr_value(dev, "id/bustype");
    }
    if (val) {
        inpid->bustype = (Uint16)SDL_strtol(val, NULL, 16);
    }

    val = _this->syms.udev_device_get_property_value(dev, "ID_VENDOR_ID");
    if (!val) {
        val = _this->syms.udev_device_get_sysattr_value(id_dev, "id/vendor");
    }
    if (val) {
        inpid->vendor = (Uint16)SDL_strtol(val, NULL, 16);
    }

    val = _this->syms.udev_device_get_property_value(dev, "ID_MODEL_ID");
    if (!val) {
        val = _this->syms.udev_device_get_sysattr_value(id_dev, "id/product");
    }
    if (val) {
        inpid->product = (Uint16)SDL_strtol(val, NULL, 16);
    }

    val = _this->syms.udev_device_get_property_value(dev, "ID_REVISION");
    if (!val) {
        val = _this->syms.udev_device_get_sysattr_value(id_dev, "id/version");
    }
    if (val) {
        inpid->version = (Uint16)SDL_strtol(val, NULL, 16);
    }
}

bool SDL_UDEV_GetProductInfo(const char *device_path, struct input_id *inpid, int *class, char **driver)
{
    struct stat statbuf;
    char type;
    struct udev_device *dev;
    struct udev_device *pdev;
    const char *val;
    int class_temp;

    if (!_this->udev) {
        return false;
    }

    if (stat(device_path, &statbuf) < 0) {
        return false;
    }

    if (S_ISBLK(statbuf.st_mode)) {
        type = 'b';
    } else if (S_ISCHR(statbuf.st_mode)) {
        type = 'c';
    } else {
        return false;
    }

    dev = _this->syms.udev_device_new_from_devnum(_this->udev, type, statbuf.st_rdev);
    if (!dev) {
        return false;
    }

    pdev = _this->syms.udev_device_get_parent_with_subsystem_devtype(dev, "input", NULL);
    input_dev_get_product_info(dev, pdev, inpid);

    if (driver) {
        val = _this->syms.udev_device_get_driver(dev);
        if (!val) {
            val = _this->syms.udev_device_get_property_value(dev, "ID_USB_DRIVER");
        }
        if (val) {
            *driver = SDL_strdup(val);
        }
    }

    class_temp = device_class(dev);
    if (class_temp) {
        *class = class_temp;
    }

    _this->syms.udev_device_unref(dev);

    return true;
}

char *SDL_UDEV_GetProductSerial(const char *device_path)
{
    struct stat statbuf;
    char type;
    struct udev_device *dev;
    const char *val;
    char *result = NULL;

    if (!_this->udev) {
        return NULL;
    }

    if (stat(device_path, &statbuf) < 0) {
        return NULL;
    }

    if (S_ISBLK(statbuf.st_mode)) {
        type = 'b';
    } else if (S_ISCHR(statbuf.st_mode)) {
        type = 'c';
    } else {
        return NULL;
    }

    dev = _this->syms.udev_device_new_from_devnum(_this->udev, type, statbuf.st_rdev);
    if (!dev) {
        return NULL;
    }

    val = _this->syms.udev_device_get_property_value(dev, "ID_SERIAL_SHORT");
    if (val && *val) {
        result = SDL_strdup(val);
    }

    _this->syms.udev_device_unref(dev);

    return result;
}

bool SDL_UDEV_ParseUSBJoystickDescriptor(const Uint8 *data, size_t len, int iface_number, int alt_setting, bool is_xpad, bool is_santroller2, Uint8 *joystick_type, Uint8 *signature)
{
    bool found_iface = false;
    size_t offset = 0;

    SDL_COMPILE_TIME_ASSERT(usb_iface_num_offset, offsetof(struct usb_interface_descriptor, bInterfaceNumber) == 2);
    SDL_COMPILE_TIME_ASSERT(usb_iface_alt_offset, offsetof(struct usb_interface_descriptor, bAlternateSetting) == 3);

    if (!data || !joystick_type || !signature) {
        return false;
    }

    while (offset + 2 <= len) {
        Uint8 desc_len = data[offset];
        Uint8 desc_type = data[offset + 1];

        // Guard against malformed zero/1-byte or truncated descriptors
        if (desc_len < 2 || desc_len > len - offset) {
            break;
        }

        if (desc_type == USB_DT_INTERFACE) {
            if (desc_len >= sizeof(struct usb_interface_descriptor)) {
                int cur_iface = (int)data[offset + 2];
                int cur_alt = (int)data[offset + 3];
                found_iface = (cur_iface == iface_number && cur_alt == alt_setting);
            } else {
                found_iface = false;
            }
        } else if (found_iface) {
            // Look for the XInput vendor descriptor (type 0x21, subtype at byte 4)
            if (is_xpad && desc_type == 0x21 && desc_len >= 5) {
                *joystick_type = data[offset + 4];
                *signature = 'k';
                return true;
            }
            // Look for the Santroller 2 vendor descriptor (type 0xFF, "SANT" at bytes 2..5, subtype at byte 7)
            if (is_santroller2 && desc_type == 0xFF && desc_len >= 8 &&
                SDL_memcmp(data + offset + 2, "SANT", 4) == 0) {
                *joystick_type = data[offset + 7];
                *signature = 's';
                return true;
            }
        }

        offset += desc_len;
    }

    return false;
}

bool SDL_UDEV_GetJoystickType(const char *device_path, Uint8 *joystick_type, Uint8 *signature)
{
    enum { MAX_USB_DESCRIPTORS_SIZE = 65536 };
    struct stat statbuf;
    char type;
    struct udev_device *dev;
    struct udev_device *usb_iface_dev = NULL;
    const char *val;
    int iface_number = -1;
    int alt_setting = -1;
    bool found = false;
    bool santroller2 = false;
    bool xpad = false;

    if (!_this || !_this->udev || !device_path || !joystick_type || !signature) {
        return false;
    }

    if (stat(device_path, &statbuf) < 0) {
        return false;
    }

    if (S_ISBLK(statbuf.st_mode)) {
        type = 'b';
    } else if (S_ISCHR(statbuf.st_mode)) {
        type = 'c';
    } else {
        return false;
    }

    dev = _this->syms.udev_device_new_from_devnum(_this->udev, type, statbuf.st_rdev);
    if (!dev) {
        return false;
    }

    usb_iface_dev = _this->syms.udev_device_get_parent_with_subsystem_devtype(dev, "usb", "usb_interface");
    if (usb_iface_dev) {
        val = _this->syms.udev_device_get_sysattr_value(usb_iface_dev, "bInterfaceNumber");
        if (val) {
            iface_number = (int)SDL_strtol(val, NULL, 16);
        }
        val = _this->syms.udev_device_get_sysattr_value(usb_iface_dev, "bAlternateSetting");
        if (val) {
            alt_setting = (int)SDL_strtol(val, NULL, 16);
        }
    } else {
        val = _this->syms.udev_device_get_property_value(dev, "ID_BUS");
        if (val && SDL_strcmp(val, "bluetooth") == 0) {
            struct udev_device *input_dev = _this->syms.udev_device_get_parent_with_subsystem_devtype(dev, "input", NULL);
            if (input_dev) {
                val = _this->syms.udev_device_get_sysattr_value(input_dev, "id/vendor");
                if (val && SDL_strcmp(val, "1209") == 0) {
                    val = _this->syms.udev_device_get_sysattr_value(input_dev, "id/product");
                    if (val && (SDL_strcmp(val, "2883") == 0 || SDL_strcmp(val, "2882") == 0)) {
                        // Santroller bluetooth devices encode the device subtype in the high byte of id/version
                        val = _this->syms.udev_device_get_sysattr_value(input_dev, "id/version");
                        if (val) {
                            *joystick_type = (Uint8)(((Uint16)SDL_strtol(val, NULL, 16)) >> 8);
                            *signature = 's';
                            found = true;
                        }
                    }
                }
            }
        }
    }

    if (!found) {
        val = _this->syms.udev_device_get_driver(dev);
        if (!val) {
            val = _this->syms.udev_device_get_property_value(dev, "ID_USB_DRIVER");
        }
        if (usb_iface_dev && val && (SDL_strcmp(val, "xpad") == 0 || SDL_strcmp(val, "xpad-noone") == 0)) {
            // Look for a wired XInput interface (class 0xFF, subclass 0x5D, protocol 0x01)
            val = _this->syms.udev_device_get_sysattr_value(usb_iface_dev, "bInterfaceClass");
            if (val && SDL_strcmp(val, "ff") == 0) {
                val = _this->syms.udev_device_get_sysattr_value(usb_iface_dev, "bInterfaceSubClass");
                if (val && SDL_strcmp(val, "5d") == 0) {
                    val = _this->syms.udev_device_get_sysattr_value(usb_iface_dev, "bInterfaceProtocol");
                    if (val && SDL_strcmp(val, "01") == 0) {
                        xpad = true;
                    }
                }
            }
        } else if (val && SDL_strcmp(val, "usbhid") == 0) {
            // Look for a Santroller interface
            val = _this->syms.udev_device_get_property_value(dev, "ID_VENDOR_ID");
            if (val && SDL_strcmp(val, "1209") == 0) {
                val = _this->syms.udev_device_get_property_value(dev, "ID_MODEL_ID");
                if (val && SDL_strcmp(val, "2883") == 0) {
                    // Santroller 2 devices act like a hub and expose per-interface vendor descriptors
                    santroller2 = true;
                } else if (val && SDL_strcmp(val, "2882") == 0) {
                    // Santroller 1 devices encode the device subtype in the high byte of ID_REVISION
                    val = _this->syms.udev_device_get_property_value(dev, "ID_REVISION");
                    if (val) {
                        *joystick_type = (Uint8)(((Uint16)SDL_strtol(val, NULL, 16)) >> 8);
                        *signature = 's';
                        found = true;
                    }
                }
            }
        }
    }

    if ((xpad || santroller2) && iface_number >= 0 && alt_setting >= 0) {
        struct udev_device *usb_dev = _this->syms.udev_device_get_parent_with_subsystem_devtype(dev, "usb", "usb_device");
        if (usb_dev) {
            const char *syspath = _this->syms.udev_device_get_syspath(usb_dev);
            if (syspath) {
                char *descriptors_path = NULL;
                if (SDL_asprintf(&descriptors_path, "%s/descriptors", syspath) >= 0 && descriptors_path) {
                    int flags = O_RDONLY;
#ifdef O_CLOEXEC
                    flags |= O_CLOEXEC;
#endif
                    int desc_fd = open(descriptors_path, flags);
                    SDL_free(descriptors_path);
                    if (desc_fd >= 0) {
                        Uint8 *desc_buf = (Uint8 *)SDL_malloc(MAX_USB_DESCRIPTORS_SIZE);
                        if (desc_buf) {
                            size_t total_read = 0;
                            while (total_read < MAX_USB_DESCRIPTORS_SIZE) {
                                ssize_t n = read(desc_fd, desc_buf + total_read, MAX_USB_DESCRIPTORS_SIZE - total_read);
                                if (n > 0) {
                                    total_read += (size_t)n;
                                } else if (n == 0) {
                                    break;
                                } else if (errno != EINTR) {
                                    total_read = 0;
                                    break;
                                }
                            }
                            if (total_read > 0) {
                                found = SDL_UDEV_ParseUSBJoystickDescriptor(desc_buf, total_read, iface_number, alt_setting, xpad, santroller2, joystick_type, signature);
                            }
                            SDL_free(desc_buf);
                        }
                        close(desc_fd);
                    }
                }
            }
        }
    }

    _this->syms.udev_device_unref(dev);
    return found;
}

static void SDL_UDEV_UnloadLibrary(void)
{
    if (_this->udev_handle) {
        SDL_UnloadObject(_this->udev_handle);
        _this->udev_handle = NULL;
    }
    SDL_zero(_this->syms);
}

static bool SDL_UDEV_LoadLibrary(void)
{
    if (_this->syms.udev_new) {
        return true;
    }

    // See if there is a udev library already loaded
    if (SDL_UDEV_load_syms()) {
        return true;
    }
    SDL_UDEV_UnloadLibrary();

#ifdef SDL_UDEV_DYNAMIC
    // Check for the build environment's libudev first
    _this->udev_handle = SDL_LoadObject(SDL_UDEV_DYNAMIC);
    if (_this->udev_handle) {
        if (SDL_UDEV_load_syms()) {
            return true;
        }
        SDL_UDEV_UnloadLibrary();
    }
#endif

    for (int i = 0; i < SDL_arraysize(SDL_UDEV_LIBS); i++) {
        _this->udev_handle = SDL_LoadObject(SDL_UDEV_LIBS[i]);
        if (_this->udev_handle) {
            if (SDL_UDEV_load_syms()) {
                return true;
            }
            SDL_UDEV_UnloadLibrary();
        }
    }

    // Don't call SDL_SetError(): SDL_LoadObject or SDL_LoadFunction already did.
    return false;
}

static void get_caps(struct udev_device *dev, struct udev_device *pdev, const char *attr, unsigned long *bitmask, size_t bitmask_len)
{
    const char *value;
    char text[4096];
    char *word;
    int i;
    unsigned long v;

    SDL_memset(bitmask, 0, bitmask_len * sizeof(*bitmask));
    value = _this->syms.udev_device_get_sysattr_value(pdev, attr);
    if (!value) {
        return;
    }

    SDL_strlcpy(text, value, sizeof(text));
    i = 0;
    while ((word = SDL_strrchr(text, ' ')) != NULL) {
        v = SDL_strtoul(word + 1, NULL, 16);
        if (i < bitmask_len) {
            bitmask[i] = v;
        }
        ++i;
        *word = '\0';
    }
    v = SDL_strtoul(text, NULL, 16);
    if (i < bitmask_len) {
        bitmask[i] = v;
    }
}

static int guess_device_class(struct udev_device *dev)
{
    struct udev_device *pdev;
    struct input_id inpid;
    unsigned long bitmask_props[NBITS(INPUT_PROP_MAX)];
    unsigned long bitmask_ev[NBITS(EV_MAX)];
    unsigned long bitmask_abs[NBITS(ABS_MAX)];
    unsigned long bitmask_key[NBITS(KEY_MAX)];
    unsigned long bitmask_rel[NBITS(REL_MAX)];

    /* walk up the parental chain until we find the real input device; the
     * argument is very likely a subdevice of this, like eventN */
    pdev = dev;
    while (pdev && !_this->syms.udev_device_get_sysattr_value(pdev, "capabilities/ev")) {
        pdev = _this->syms.udev_device_get_parent_with_subsystem_devtype(pdev, "input", NULL);
    }
    if (!pdev) {
        return 0;
    }

    SDL_zero(inpid);
    input_dev_get_product_info(dev, pdev, &inpid);
    get_caps(dev, pdev, "properties", bitmask_props, SDL_arraysize(bitmask_props));
    get_caps(dev, pdev, "capabilities/ev", bitmask_ev, SDL_arraysize(bitmask_ev));
    get_caps(dev, pdev, "capabilities/abs", bitmask_abs, SDL_arraysize(bitmask_abs));
    get_caps(dev, pdev, "capabilities/rel", bitmask_rel, SDL_arraysize(bitmask_rel));
    get_caps(dev, pdev, "capabilities/key", bitmask_key, SDL_arraysize(bitmask_key));

    return SDL_EVDEV_GuessDeviceClass(inpid.bustype,
                                      inpid.vendor,
                                      inpid.product,
                                      inpid.version,
                                      &bitmask_props[0],
                                      &bitmask_ev[0],
                                      &bitmask_abs[0],
                                      &bitmask_key[0],
                                      &bitmask_rel[0]);
}

static int device_class(struct udev_device *dev)
{
    const char *subsystem;
    const char *val = NULL;
    const char *attr = NULL;
    int devclass = 0;

    subsystem = _this->syms.udev_device_get_subsystem(dev);
    if (!subsystem) {
        return 0;
    }

    if (SDL_strcmp(subsystem, "sound") == 0) {
        devclass = SDL_UDEV_DEVICE_SOUND;
    } else if (SDL_strcmp(subsystem, "video4linux") == 0) {
        val = _this->syms.udev_device_get_property_value(dev, "ID_V4L_CAPABILITIES");
        if (val) {
            if (SDL_strcasestr(val, "capture")) {
                devclass = SDL_UDEV_DEVICE_VIDEO_CAPTURE;
            }
            // v4l2loopback may report output caps before reporting capture caps
            // and ID_V4L_CAPABILITIES is never updated
            else if (SDL_strcasestr(val, "video_output")) {
                attr = _this->syms.udev_device_get_sysattr_value(dev, "state");
                if (attr && SDL_strcmp(attr, "capture") == 0) {
                    devclass = SDL_UDEV_DEVICE_VIDEO_CAPTURE;
                }
            }
        }
    } else if (SDL_strcmp(subsystem, "input") == 0) {
        // udev rules reference: http://cgit.freedesktop.org/systemd/systemd/tree/src/udev/udev-builtin-input_id.c

        val = _this->syms.udev_device_get_property_value(dev, "ID_INPUT_JOYSTICK");
        if (val && SDL_strcmp(val, "1") == 0) {
            devclass |= SDL_UDEV_DEVICE_JOYSTICK;
        }

        val = _this->syms.udev_device_get_property_value(dev, "ID_INPUT_ACCELEROMETER");
        if (val && SDL_strcmp(val, "1") == 0) {
            devclass |= SDL_UDEV_DEVICE_ACCELEROMETER;
        }

        val = _this->syms.udev_device_get_property_value(dev, "ID_INPUT_MOUSE");
        if (val && SDL_strcmp(val, "1") == 0) {
            devclass |= SDL_UDEV_DEVICE_MOUSE;
        }

        val = _this->syms.udev_device_get_property_value(dev, "ID_INPUT_TOUCHSCREEN");
        if (val && SDL_strcmp(val, "1") == 0) {
            devclass |= SDL_UDEV_DEVICE_TOUCHSCREEN;
        }

        /* The undocumented rule is:
           - All devices with keys get ID_INPUT_KEY
           - From this subset, if they have ESC, numbers, and Q to D, it also gets ID_INPUT_KEYBOARD

           Ref: http://cgit.freedesktop.org/systemd/systemd/tree/src/udev/udev-builtin-input_id.c#n183
        */
        val = _this->syms.udev_device_get_property_value(dev, "ID_INPUT_KEY");
        if (val && SDL_strcmp(val, "1") == 0) {
            devclass |= SDL_UDEV_DEVICE_HAS_KEYS;
        }

        val = _this->syms.udev_device_get_property_value(dev, "ID_INPUT_KEYBOARD");
        if (val && SDL_strcmp(val, "1") == 0) {
            devclass |= SDL_UDEV_DEVICE_KEYBOARD;
        }

        if (devclass == 0) {
            // Fall back to old style input classes
            val = _this->syms.udev_device_get_property_value(dev, "ID_CLASS");
            if (val) {
                if (SDL_strcmp(val, "joystick") == 0) {
                    devclass = SDL_UDEV_DEVICE_JOYSTICK;
                } else if (SDL_strcmp(val, "mouse") == 0) {
                    devclass = SDL_UDEV_DEVICE_MOUSE;
                } else if (SDL_strcmp(val, "kbd") == 0) {
                    devclass = SDL_UDEV_DEVICE_HAS_KEYS | SDL_UDEV_DEVICE_KEYBOARD;
                }
            } else {
                // We could be linked with libudev on a system that doesn't have udev running
                devclass = guess_device_class(dev);
            }
        }
    }

    return devclass;
}

static void device_event(SDL_UDEV_deviceevent type, struct udev_device *dev)
{
    int devclass = 0;
    const char *path;
    SDL_UDEV_CallbackList *item;

    path = _this->syms.udev_device_get_devnode(dev);
    if (!path) {
        return;
    }

    if (type == SDL_UDEV_DEVICEADDED) {
        devclass = device_class(dev);
        if (!devclass) {
            return;
        }
    } else {
        // The device has been removed, the class isn't available
    }

    // Process callbacks
    for (item = _this->first; item; item = item->next) {
        item->callback(type, devclass, path);
    }
}

void SDL_UDEV_Poll(void)
{
    struct udev_device *dev = NULL;
    const char *action = NULL;

    while (SDL_UDEV_hotplug_update_available()) {
        dev = _this->syms.udev_monitor_receive_device(_this->udev_mon);
        if (!dev) {
            break;
        }
        action = _this->syms.udev_device_get_action(dev);

        if (action) {
            if (SDL_strcmp(action, "add") == 0) {
                device_event(SDL_UDEV_DEVICEADDED, dev);
            } else if (SDL_strcmp(action, "remove") == 0) {
                device_event(SDL_UDEV_DEVICEREMOVED, dev);
            }
        }

        _this->syms.udev_device_unref(dev);
    }
}

bool SDL_UDEV_AddCallback(SDL_UDEV_Callback cb)
{
    SDL_UDEV_CallbackList *item;

    if (_this->udev_ref_count < 1) {
        return SDL_SetError("UDEV not initialized");
    }

    item = (SDL_UDEV_CallbackList *)SDL_calloc(1, sizeof(SDL_UDEV_CallbackList));
    if (!item) {
        return false;
    }

    item->callback = cb;

    if (!_this->last) {
        _this->first = _this->last = item;
    } else {
        _this->last->next = item;
        _this->last = item;
    }

    return true;
}

void SDL_UDEV_DelCallback(SDL_UDEV_Callback cb)
{
    SDL_UDEV_CallbackList *item;
    SDL_UDEV_CallbackList *prev = NULL;

    for (item = _this->first; item; item = item->next) {
        // found it, remove it.
        if (item->callback == cb) {
            if (prev) {
                prev->next = item->next;
            } else {
                SDL_assert(_this->first == item);
                _this->first = item->next;
            }
            if (item == _this->last) {
                _this->last = prev;
            }
            SDL_free(item);
            return;
        }
        prev = item;
    }
}

const SDL_UDEV_Symbols *SDL_UDEV_GetUdevSyms(void)
{
    const SDL_UDEV_Symbols *syms = NULL;

    SDL_LockSpinlock(&_this->syms_lock);
    if (SDL_UDEV_LoadLibrary()) {
        ++_this->syms_ref_count;
        syms = &_this->syms;
    }
    SDL_UnlockSpinlock(&_this->syms_lock);

    return syms;
}

void SDL_UDEV_ReleaseUdevSyms(void)
{
    SDL_LockSpinlock(&_this->syms_lock);
    SDL_assert(_this->syms_ref_count > 0);

    --_this->syms_ref_count;
    if (_this->syms_ref_count == 0) {
        SDL_UDEV_UnloadLibrary();
    }
    SDL_UnlockSpinlock(&_this->syms_lock);
}

#endif // SDL_USE_LIBUDEV
