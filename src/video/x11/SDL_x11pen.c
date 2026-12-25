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
#include "../../SDL_internal.h"

#include "../../events/SDL_pen_c.h"
#include "../SDL_sysvideo.h"
#include "SDL_x11pen.h"
#include "SDL_x11video.h"
#include "SDL_x11xinput2.h"

#ifdef SDL_VIDEO_DRIVER_X11_XINPUT2

// Does this device have a valuator for pressure sensitivity?
static bool X11_XInput2DeviceIsPen(SDL_VideoDevice *_this, const XIDeviceInfo *dev)
{
    const SDL_VideoData *data = _this->internal;
    for (int i = 0; i < dev->num_classes; i++) {
        const XIAnyClassInfo *classinfo = dev->classes[i];
        if (classinfo->type == XIValuatorClass) {
            const XIValuatorClassInfo *val_classinfo = (const XIValuatorClassInfo *)classinfo;
            if (val_classinfo->label == data->atoms.pen_atom_abs_pressure) {
                return true;
            }
        }
    }

    return false;
}

// Heuristically determines if device is an eraser
static bool X11_XInput2PenIsEraser(SDL_VideoDevice *_this, int deviceid, char *devicename)
{
    #define PEN_ERASER_NAME_TAG  "eraser" // String constant to identify erasers
    SDL_VideoData *data = _this->internal;

    if (data->atoms.pen_atom_wacom_tool_type != None) {
        Atom type_return;
        int format_return;
        unsigned long num_items_return;
        unsigned long bytes_after_return;
        unsigned char *tooltype_name_info = NULL;

        // Try Wacom-specific method
        if (Success == X11_XIGetProperty(data->display, deviceid,
                                         data->atoms.pen_atom_wacom_tool_type,
                                         0, 32, False,
                                         AnyPropertyType, &type_return, &format_return,
                                         &num_items_return, &bytes_after_return,
                                         &tooltype_name_info) &&
            tooltype_name_info != NULL && num_items_return > 0) {

            bool result = false;
            char *tooltype_name = NULL;

            if (type_return == XA_ATOM && format_return == 32) {
                // Atom instead of string?  Un-intern
                // Unlike XGetWindowProperty(), XIGetProperty() doesn't return an array of long for this format.
                const Atom atom = *((const Uint32 *)tooltype_name_info);
                if (atom != None) {
                    tooltype_name = X11_XGetAtomName(data->display, atom);
                }
            } else if (type_return == XA_STRING && format_return == 8) {
                tooltype_name = (char *)tooltype_name_info;
            }

            if (tooltype_name) {
                if (SDL_strcasecmp(tooltype_name, PEN_ERASER_NAME_TAG) == 0) {
                    result = true;
                }
                if (tooltype_name != (char *)tooltype_name_info) {
                    X11_XFree(tooltype_name_info);
                }
                X11_XFree(tooltype_name);

                return result;
            }
        }
        if (tooltype_name_info) {
            X11_XFree(tooltype_name_info);
        }
    }

    // Non-Wacom device?

    /* We assume that a device is an eraser if its name contains the string "eraser".
     * Unfortunately there doesn't seem to be a clean way to distinguish these cases (as of 2022-03). */
    return (SDL_strcasestr(devicename, PEN_ERASER_NAME_TAG)) ? true : false;
}

// Read out an integer property and store into a preallocated Sint32 array, extending 8 and 16 bit values suitably.
// Returns number of Sint32s written (<= max_words), or 0 on error.
static size_t X11_XInput2PenGetIntProperty(SDL_VideoDevice *_this, int deviceid, Atom property, Sint32 *dest, size_t max_words)
{
    const SDL_VideoData *data = _this->internal;
    Atom type_return;
    int format_return;
    unsigned long num_items_return;
    unsigned long bytes_after_return;
    unsigned char *output = NULL;

    if (property == None) {
        return 0;
    }

    if (Success != X11_XIGetProperty(data->display, deviceid,
                                     property,
                                     0, max_words, False,
                                     XA_INTEGER, &type_return, &format_return,
                                     &num_items_return, &bytes_after_return,
                                     &output) ||
        num_items_return == 0 || output == NULL) {
        if (output) {
            X11_XFree(output);
        }
        return 0;
    }

    if (type_return == XA_INTEGER) {
        int k;
        const int to_copy = SDL_min(max_words, num_items_return);

        if (format_return == 8) {
            Sint8 *numdata = (Sint8 *)output;
            for (k = 0; k < to_copy; ++k) {
                dest[k] = numdata[k];
            }
        } else if (format_return == 16) {
            Sint16 *numdata = (Sint16 *)output;
            for (k = 0; k < to_copy; ++k) {
                dest[k] = numdata[k];
            }
        } else {
            SDL_memcpy(dest, output, sizeof(Sint32) * to_copy);
        }
        X11_XFree(output);
        return to_copy;
    }

    X11_XFree(output);
    return 0; // type mismatch
}

// Identify Wacom devices (if true is returned) and extract their device type and serial IDs
static bool X11_XInput2PenWacomDeviceID(SDL_VideoDevice *_this, int deviceid, Uint32 *wacom_devicetype_id, Uint32 *wacom_serial)
{
    SDL_VideoData *data = _this->internal;
    Sint32 serial_id_buf[3];
    int result;

    if ((result = X11_XInput2PenGetIntProperty(_this, deviceid, data->atoms.pen_atom_wacom_serial_ids, serial_id_buf, 3)) == 3) {
        *wacom_devicetype_id = serial_id_buf[2];
        *wacom_serial = serial_id_buf[1];
        return true;
    }

    *wacom_devicetype_id = *wacom_serial = 0;
    return false;
}

// Check if a Wacom device is in proximity of the tablet
static bool X11_XInput2PenIsInProximity(SDL_VideoDevice *_this, int deviceid, bool *in_proximity)
{
    SDL_VideoData *data = _this->internal;
    Sint32 serial_id_buf[5];
    if (X11_XInput2PenGetIntProperty(_this, deviceid, data->atoms.pen_atom_wacom_serial_ids, serial_id_buf, 5) == 5) {
        *in_proximity = serial_id_buf[4] != 0 || serial_id_buf[3] != 0;
        return true;
    }
    return false;
}


typedef struct FindPenByDeviceIDData
{
    int x11_deviceid;
    void *handle;
} FindPenByDeviceIDData;

static bool FindPenByDeviceID(void *handle, void *userdata)
{
    const X11_PenHandle *x11_handle = (const X11_PenHandle *) handle;
    FindPenByDeviceIDData *data = (FindPenByDeviceIDData *) userdata;
    if (x11_handle->x11_deviceid != data->x11_deviceid) {
        return false;
    }
    data->handle = handle;
    return true;
}

X11_PenHandle *X11_FindPenByDeviceID(int deviceid)
{
    FindPenByDeviceIDData data;
    data.x11_deviceid = deviceid;
    data.handle = NULL;
    SDL_FindPenByCallback(FindPenByDeviceID, &data);
    return (X11_PenHandle *) data.handle;
}

static bool X11_PenIsFinite(double value)
{
    return !SDL_isnan(value) && !SDL_isinf(value);
}

static bool X11_PenIsFiniteF(float value)
{
    return !SDL_isnanf(value) && !SDL_isinff(value);
}

static SDL_PenCapabilityFlags X11_PopulatePenValuators(SDL_VideoDevice *_this, X11_PenHandle *handle,
                                                       XIAnyClassInfo **classes, int num_classes,
                                                       int *out_total_buttons)
{
    const SDL_VideoData *data = _this->internal;
    SDL_PenCapabilityFlags capabilities = 0;
    int total_buttons = 0;

    for (int i = 0; i < SDL_arraysize(handle->valuator_for_axis); i++) {
        handle->valuator_for_axis[i] = SDL_X11_PEN_AXIS_VALUATOR_MISSING;
        handle->axis_is_relative[i] = false;
        handle->axis_accum[i] = 0.0;
        handle->axis_min[i] = 0.0f;
        handle->axis_max[i] = 0.0f;
    }

    for (int i = 0; i < num_classes; i++) {
        const XIAnyClassInfo *classinfo = classes[i];
        if (!classinfo) {
            continue;
        }
        if (classinfo->type == XIButtonClass) {
            const XIButtonClassInfo *button_classinfo = (const XIButtonClassInfo *)classinfo;
            total_buttons += button_classinfo->num_buttons;
        } else if (classinfo->type == XIValuatorClass) {
            const XIValuatorClassInfo *val_classinfo = (const XIValuatorClassInfo *)classinfo;
            const int valuator_nr = val_classinfo->number;
            const Atom vname = val_classinfo->label;
            const float min = (float)val_classinfo->min;
            const float max = (float)val_classinfo->max;
            bool use_this_axis = true;
            SDL_PenAxis axis = SDL_PEN_AXIS_COUNT;

            // afaict, SDL_PEN_AXIS_DISTANCE is never reported by XInput2 (Wayland can offer it, though)
            if (vname == data->atoms.pen_atom_abs_pressure) {
                axis = SDL_PEN_AXIS_PRESSURE;
            } else if (vname == data->atoms.pen_atom_abs_tilt_x) {
                axis = SDL_PEN_AXIS_XTILT;
            } else if (vname == data->atoms.pen_atom_abs_tilt_y) {
                axis = SDL_PEN_AXIS_YTILT;
            } else {
                use_this_axis = false;
            }

            // !!! FIXME: there are wacom-specific hacks for getting SDL_PEN_AXIS_(ROTATION|SLIDER) on some devices, but for simplicity, we're skipping all that for now.

            if (use_this_axis) {
                capabilities |= SDL_GetPenCapabilityFromAxis(axis);
                handle->valuator_for_axis[axis] = valuator_nr;
                handle->axis_min[axis] = X11_PenIsFiniteF(min) ? min : 0.0f;
                handle->axis_max[axis] = X11_PenIsFiniteF(max) ? max : 0.0f;
                handle->axis_is_relative[axis] = (val_classinfo->mode == XIModeRelative);
                handle->axis_accum[axis] = X11_PenIsFinite(val_classinfo->value) ? val_classinfo->value : (double)handle->axis_min[axis];
            }
        }
    }

    if (out_total_buttons) {
        *out_total_buttons = total_buttons;
    }
    return capabilities;
}

static X11_PenHandle *X11_MaybeAddPen(SDL_VideoDevice *_this, const XIDeviceInfo *dev)
{
    SDL_PenCapabilityFlags capabilities = 0;
    X11_PenHandle *handle = NULL;

    if ((dev->use != XISlavePointer && (dev->use != XIFloatingSlave)) || dev->enabled == 0 || !X11_XInput2DeviceIsPen(_this, dev)) {
        return NULL;  // Only track physical devices that are enabled and look like pens
    } else if ((handle = X11_FindPenByDeviceID(dev->deviceid)) != NULL) {
        return handle;  // already have this pen, skip it.
    } else if ((handle = SDL_calloc(1, sizeof(*handle))) == NULL) {
        return NULL;  // oh well.
    }

    int total_buttons = 0;
    capabilities = X11_PopulatePenValuators(_this, handle, dev->classes, dev->num_classes, &total_buttons);

    // We have a pen if and only if the device measures pressure.
    // We checked this in X11_XInput2DeviceIsPen, so just assert it here.
    SDL_assert(capabilities & SDL_PEN_CAPABILITY_PRESSURE);

    const bool is_eraser = X11_XInput2PenIsEraser(_this, dev->deviceid, dev->name);
    Uint32 wacom_devicetype_id = 0;
    Uint32 wacom_serial = 0;
    X11_XInput2PenWacomDeviceID(_this, dev->deviceid, &wacom_devicetype_id, &wacom_serial);

    SDL_PenInfo peninfo;
    SDL_zero(peninfo);
    peninfo.capabilities = capabilities;
    peninfo.max_tilt = -1;
    peninfo.wacom_id = wacom_devicetype_id;
    peninfo.num_buttons = total_buttons;
    peninfo.subtype = is_eraser ? SDL_PEN_TYPE_ERASER : SDL_PEN_TYPE_PEN;
    if (is_eraser) {
        peninfo.capabilities |= SDL_PEN_CAPABILITY_ERASER;
    }

    handle->is_eraser = is_eraser;
    handle->x11_deviceid = dev->deviceid;

    bool in_proximity = false;
    handle->has_wacom_proximity = X11_XInput2PenIsInProximity(_this, dev->deviceid, &in_proximity);
    if (!handle->has_wacom_proximity) {
        /* Drivers without Wacom Serial IDs (such as xf86-input-evdev) do not expose an
         * initial proximity property; start out of proximity until actual pen input arrives. */
        in_proximity = false;
    }
    handle->in_proximity = in_proximity;

    handle->pen = SDL_AddPenDevice(0, dev->name, NULL, &peninfo, handle, in_proximity);
    if (!handle->pen) {
        SDL_free(handle);
        return NULL;
    }

    return handle;
}

void X11_UpdatePenFromDeviceChanged(SDL_VideoDevice *_this, int deviceid, XIAnyClassInfo **classes, int num_classes)
{
    X11_PenHandle *handle = X11_FindPenByDeviceID(deviceid);
    if (handle && classes && num_classes > 0) {
        X11_PopulatePenValuators(_this, handle, classes, num_classes, NULL);
    }
}

void X11_EnsurePenProximity(X11_PenHandle *pen, SDL_Window *window, bool in_proximity)
{
    if (!pen || pen->has_wacom_proximity) {
        return;
    }
    if (pen->in_proximity != in_proximity) {
        pen->in_proximity = in_proximity;
        SDL_SendPenProximity(0, pen->pen, window, in_proximity, in_proximity);
    }
}

X11_PenHandle *X11_MaybeAddPenByDeviceID(SDL_VideoDevice *_this, int deviceid)
{
    if (X11_Xinput2IsInitialized()) {
        SDL_VideoData *data = _this->internal;
        int num_device_info = 0;
        XErrorHandler prev_handler = X11_Xinput2SetBadDeviceHandler();
        XIDeviceInfo *device_info = X11_XIQueryDevice(data->display, deviceid, &num_device_info);
        X11_XSetErrorHandler(prev_handler);
        if (device_info) {
            SDL_assert(num_device_info == 1);
            X11_PenHandle *handle = X11_MaybeAddPen(_this, device_info);
            X11_XIFreeDeviceInfo(device_info);
            return handle;
        }
    }
    return NULL;
}

void X11_RemovePenByDeviceID(int deviceid)
{
    X11_PenHandle *handle = X11_FindPenByDeviceID(deviceid);
    if (handle) {
        SDL_RemovePenDevice(0, NULL, handle->pen);
        SDL_free(handle);
    }
}

void X11_NotifyPenProximityChange(SDL_VideoDevice *_this, SDL_Window *window, int deviceid)
{
    bool in_proximity;
    X11_PenHandle *pen = X11_FindPenByDeviceID(deviceid);
    if (pen && X11_XInput2PenIsInProximity(_this, deviceid, &in_proximity)) {
        pen->has_wacom_proximity = true;
        pen->in_proximity = in_proximity;
        SDL_SendPenProximity(0, pen->pen, window, in_proximity, in_proximity);
    }
}

void X11_InitPen(SDL_VideoDevice *_this)
{
    if (!X11_Xinput2IsInitialized()) {
        return;  // we need XIQueryDevice() for this.
    }

    SDL_VideoData *data = _this->internal;

    #define LOOKUP_PEN_ATOM(X) X11_XInternAtom(data->display, X, False)
    data->atoms.pen_atom_device_product_id = LOOKUP_PEN_ATOM("Device Product ID");
    data->atoms.pen_atom_wacom_serial_ids = LOOKUP_PEN_ATOM("Wacom Serial IDs");
    data->atoms.pen_atom_wacom_tool_type = LOOKUP_PEN_ATOM("Wacom Tool Type");
    data->atoms.pen_atom_abs_pressure = LOOKUP_PEN_ATOM("Abs Pressure");
    data->atoms.pen_atom_abs_tilt_x = LOOKUP_PEN_ATOM("Abs Tilt X");
    data->atoms.pen_atom_abs_tilt_y = LOOKUP_PEN_ATOM("Abs Tilt Y");
    #undef LOOKUP_PEN_ATOM

    // X11 requires the Unix-style mouse emulation mappings for pens.
    SDL_SetPenUnixMouseButtonMapping(true);

    // Do an initial check on devices. After this, we'll add/remove individual pens when XI_HierarchyChanged events alert us.
    int num_device_info = 0;
    XIDeviceInfo *device_info = X11_XIQueryDevice(data->display, XIAllDevices, &num_device_info);
    if (device_info) {
        for (int i = 0; i < num_device_info; i++) {
            X11_MaybeAddPen(_this, &device_info[i]);
        }
        X11_XIFreeDeviceInfo(device_info);
    }
}

static void X11_FreePenHandle(SDL_PenID instance_id, void *handle, void *userdata)
{
    SDL_free(handle);
}

void X11_QuitPen(SDL_VideoDevice *_this)
{
    SDL_RemoveAllPenDevices(X11_FreePenHandle, NULL);
}

static void X11_XInput2NormalizePenAxes(const X11_PenHandle *pen, float *coords)
{
    // Normalise axes
    for (int axis = 0; axis < SDL_PEN_AXIS_COUNT; ++axis) {
        const int valuator = pen->valuator_for_axis[axis];
        if (valuator == SDL_X11_PEN_AXIS_VALUATOR_MISSING) {
            continue;
        }

        const float raw_value = coords[axis];
        if (!X11_PenIsFiniteF(raw_value)) {
            coords[axis] = 0.0f;
            continue;
        }

        float value = raw_value;
        const float min = pen->axis_min[axis];
        const float max = pen->axis_max[axis];

        if (axis == SDL_PEN_AXIS_XTILT || axis == SDL_PEN_AXIS_YTILT) {
            // the drivers already report degrees, use them as they are.
            coords[axis] = SDL_clamp(raw_value, -90.0f, 90.0f);
            continue;
        }

        if (axis == SDL_PEN_AXIS_SLIDER) {
            value += pen->slider_bias;
        }

        if (axis == SDL_PEN_AXIS_PRESSURE || axis == SDL_PEN_AXIS_DISTANCE || axis == SDL_PEN_AXIS_SLIDER) {
            const float span = max - min;
            if (!(span > 0.0f) || !X11_PenIsFiniteF(span)) {
                value = 0.0f;
            } else {
                value = (value - min) / span;
                if (!X11_PenIsFiniteF(value)) {
                    value = 0.0f;
                } else {
                    value = SDL_clamp(value, 0.0f, 1.0f);
                }
            }
        } else if (min < 0.0f) {
            // Normalise signed range min ... 0 ... max so that 0 remains 0.0
            if (value < 0.0f) {
                value = value / (-min);
            } else if (max > 0.0f) {
                value = value / max;
            } else {
                value = 0.0f;
            }
            if (!X11_PenIsFiniteF(value)) {
                value = 0.0f;
            } else {
                value = SDL_clamp(value, -1.0f, 1.0f);
            }
        } else {
            const float span = max - min;
            if (!(span > 0.0f) || !X11_PenIsFiniteF(span)) {
                value = 0.0f;
            } else {
                value = (value - min) / span;
                if (!X11_PenIsFiniteF(value)) {
                    value = 0.0f;
                } else {
                    value = SDL_clamp(value, 0.0f, 1.0f);
                }
            }
        }

        if (axis == SDL_PEN_AXIS_ROTATION) {
            // normalised to -1..1, so let's convert to degrees
            value *= 180.0f;
            value += pen->rotation_bias;

            // handle simple over/underflow
            if (value >= 180.0f) {
                value -= 360.0f;
            } else if (value < -180.0f) {
                value += 360.0f;
            }
        }

        coords[axis] = value;
    }
}

void X11_PenAxesFromValuators(X11_PenHandle *pen,
                              const double *input_values, const unsigned char *mask, int mask_len,
                              float axis_values[SDL_PEN_AXIS_COUNT], bool axis_present[SDL_PEN_AXIS_COUNT])
{
    for (int i = 0; i < SDL_PEN_AXIS_COUNT; i++) {
        axis_values[i] = 0.0f;
        axis_present[i] = false;
    }

    for (int valuator = 0; valuator < mask_len * 8; valuator++) {
        if (!XIMaskIsSet(mask, valuator)) {
            continue;
        }
        const double raw = *input_values++;  // there are only values for the valuators in the mask.
        for (int i = 0; i < SDL_PEN_AXIS_COUNT; i++) {
            if (pen->valuator_for_axis[i] == valuator) {
                if (pen->axis_is_relative[i]) {
                    if (X11_PenIsFinite(raw)) {
                        pen->axis_accum[i] += raw;
                        if (pen->axis_max[i] > pen->axis_min[i]) {
                            pen->axis_accum[i] = SDL_clamp(pen->axis_accum[i], (double)pen->axis_min[i], (double)pen->axis_max[i]);
                        }
                    }
                    axis_values[i] = (float)pen->axis_accum[i];
                } else {
                    axis_values[i] = (float)raw;
                }
                axis_present[i] = true;
            }
        }
    }
    X11_XInput2NormalizePenAxes(pen, axis_values);
}

#else

void X11_InitPen(SDL_VideoDevice *_this)
{
    (void) _this;
}

void X11_QuitPen(SDL_VideoDevice *_this)
{
    (void) _this;
}

#endif // SDL_VIDEO_DRIVER_X11_XINPUT2

