/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* XInput2 events of the X11 driver.
 *
 * An X server for tests has no mouse that somebody clicks and no graphics tablet, so the devices and their events are
 * made up here, in the form that libXi delivers them. No X server is needed, the windows belong to the dummy driver.
 */
#include "SDL_internal.h"

#include "video/x11/SDL_x11xinput2.c"

#include "regression.h"

/* What the X server knows */
enum
{
    MASTER_POINTER = 2,
    MOUSE_DEVICE = 10,
    PEN_DEVICE = 11,
    TOUCH_DEVICE = 12,
    TOUCHPAD_DEVICE = 13
};

enum
{
    ATOM_ABS_X = 1000,
    ATOM_ABS_Y,
    ATOM_ABS_PRESSURE,
    ATOM_ABS_TILT_X,
    ATOM_ABS_TILT_Y,
    ATOM_WACOM_SERIAL_IDS,
    ATOM_WACOM_TOOL_TYPE,
    ATOM_STYLUS,
    ATOM_ERASER
};

/* The axes of the pen, with the ranges that the wacom driver uses. The tilt is in degrees. */
static const struct
{
    Atom label;
    double min;
    double max;
} pen_axes[] = {
    { ATOM_ABS_X, 0.0, 44704.0 },
    { ATOM_ABS_Y, 0.0, 27940.0 },
    { ATOM_ABS_PRESSURE, 0.0, 2048.0 },
    { ATOM_ABS_TILT_X, -64.0, 63.0 },
    { ATOM_ABS_TILT_Y, -64.0, 63.0 }
};

typedef struct RecordedXISelection
{
    int deviceid;
    unsigned char mask[5];
} RecordedXISelection;

static RecordedXISelection recorded_xi_selections[16];
static int recorded_xi_selection_count;
static bool query_all_devices_mode;

static int FakeXISelectEvents(Display *display, Window win, XIEventMask *masks, int num_masks)
{
    (void)display;
    (void)win;
    for (int i = 0; i < num_masks; ++i) {
        int slot = -1;
        for (int j = 0; j < recorded_xi_selection_count; ++j) {
            if (recorded_xi_selections[j].deviceid == masks[i].deviceid) {
                slot = j;
                break;
            }
        }
        if (slot < 0) {
            REQUIRE(recorded_xi_selection_count < (int)SDL_arraysize(recorded_xi_selections));
            slot = recorded_xi_selection_count++;
            recorded_xi_selections[slot].deviceid = masks[i].deviceid;
        }
        SDL_zeroa(recorded_xi_selections[slot].mask);
        const int copy_len = SDL_min(masks[i].mask_len, (int)sizeof(recorded_xi_selections[slot].mask));
        if (copy_len > 0 && masks[i].mask) {
            SDL_memcpy(recorded_xi_selections[slot].mask, masks[i].mask, (size_t)copy_len);
        }
    }
    return Success;
}

static const RecordedXISelection *FindSelection(int deviceid)
{
    for (int i = 0; i < recorded_xi_selection_count; ++i) {
        if (recorded_xi_selections[i].deviceid == deviceid) {
            return &recorded_xi_selections[i];
        }
    }
    return NULL;
}

static XIDeviceInfo *FakeXIQueryDevice(Display *display, int deviceid, int *count)
{
    static char pen_name[] = "Test Pen";
    static char mouse_name[] = "Test Mouse";
    static char touch_name[] = "Test Touchscreen";
    static char touchpad_name[] = "Test Touchpad";
    static XIValuatorClassInfo valuators[SDL_arraysize(pen_axes)];
    static XIAnyClassInfo *classes[SDL_arraysize(pen_axes)];
    static XIDeviceInfo info;
    static XITouchClassInfo direct_touch_class;
    static XIAnyClassInfo *touch_classes[1];
    static XITouchClassInfo dep_touch_class;
    static XIScrollClassInfo scroll_class;
    static XIAnyClassInfo *touchpad_classes[2];
    static XIDeviceInfo all_devices[4];
    int i;

    (void)display;
    if (query_all_devices_mode && deviceid == XIAllDevices) {
        SDL_zeroa(all_devices);
        all_devices[0].deviceid = MOUSE_DEVICE;
        all_devices[0].name = mouse_name;
        all_devices[0].use = XISlavePointer;
        all_devices[0].attachment = MASTER_POINTER;
        all_devices[0].enabled = True;

        all_devices[1].deviceid = PEN_DEVICE;
        all_devices[1].name = pen_name;
        all_devices[1].use = XISlavePointer;
        all_devices[1].attachment = MASTER_POINTER;
        all_devices[1].enabled = True;

        SDL_zero(direct_touch_class);
        direct_touch_class.type = XITouchClass;
        direct_touch_class.sourceid = TOUCH_DEVICE;
        direct_touch_class.mode = XIDirectTouch;
        direct_touch_class.num_touches = 10;
        touch_classes[0] = (XIAnyClassInfo *)&direct_touch_class;
        all_devices[2].deviceid = TOUCH_DEVICE;
        all_devices[2].name = touch_name;
        all_devices[2].use = XISlavePointer;
        all_devices[2].attachment = MASTER_POINTER;
        all_devices[2].enabled = True;
        all_devices[2].num_classes = 1;
        all_devices[2].classes = touch_classes;

        SDL_zero(dep_touch_class);
        dep_touch_class.type = XITouchClass;
        dep_touch_class.sourceid = TOUCHPAD_DEVICE;
        dep_touch_class.mode = XIDependentTouch;
        dep_touch_class.num_touches = 5;
        SDL_zero(scroll_class);
        scroll_class.type = XIScrollClass;
        scroll_class.sourceid = TOUCHPAD_DEVICE;
        scroll_class.number = 2;
        scroll_class.scroll_type = XIScrollTypeVertical;
        scroll_class.increment = 15.0;
        touchpad_classes[0] = (XIAnyClassInfo *)&dep_touch_class;
        touchpad_classes[1] = (XIAnyClassInfo *)&scroll_class;
        all_devices[3].deviceid = TOUCHPAD_DEVICE;
        all_devices[3].name = touchpad_name;
        all_devices[3].use = XISlavePointer;
        all_devices[3].attachment = MASTER_POINTER;
        all_devices[3].enabled = True;
        all_devices[3].num_classes = 2;
        all_devices[3].classes = touchpad_classes;

        *count = 4;
        return all_devices;
    }

    REQUIRE(deviceid == PEN_DEVICE);
    for (i = 0; i < SDL_arraysize(pen_axes); ++i) {
        valuators[i].type = XIValuatorClass;
        valuators[i].sourceid = PEN_DEVICE;
        valuators[i].number = i;
        valuators[i].label = pen_axes[i].label;
        valuators[i].min = pen_axes[i].min;
        valuators[i].max = pen_axes[i].max;
        valuators[i].mode = XIModeAbsolute;
        classes[i] = (XIAnyClassInfo *)&valuators[i];
    }
    info.deviceid = PEN_DEVICE;
    info.name = pen_name;
    info.use = XISlavePointer;
    info.attachment = MASTER_POINTER;
    info.enabled = True;
    info.num_classes = SDL_arraysize(classes);
    info.classes = classes;
    *count = 1;
    return &info;
}

static void FakeXIFreeDeviceInfo(XIDeviceInfo *info)
{
}

static XErrorHandler FakeXSetErrorHandler(XErrorHandler handler)
{
    return NULL;
}

/* Memory of Xlib that wasn't freed yet */
static int x_allocations;

/* A property of the pen */
typedef struct
{
    Atom name;
    Atom type;
    int format;
    int count;
    const void *data;
} Property;

/* The last two numbers are the tool that is near the tablet, 0 if there is none */
static Sint32 wacom_serial_ids[] = { 0x357, 0x1234, 0x823, 0x1234, 0x823 };

static Uint32 wacom_tool_type = ATOM_STYLUS;

static Property pen_properties[] = {
    { ATOM_WACOM_SERIAL_IDS, XA_INTEGER, 32, SDL_arraysize(wacom_serial_ids), wacom_serial_ids },
    { ATOM_WACOM_TOOL_TYPE, XA_ATOM, 32, 1, &wacom_tool_type }
};

/* Unlike XGetWindowProperty(), this has 32 bits for each item of a property with that format, even if long has 64 bits.
 * There is a zero byte after the data, and then other data that nobody may use. */
static Status FakeXIGetProperty(Display *display, int deviceid, Atom property, long offset, long length, Bool delete_property,
                                Atom type, Atom *type_return, int *format_return, unsigned long *num_items_return,
                                unsigned long *bytes_after_return, unsigned char **data)
{
    int i;

    REQUIRE(deviceid == PEN_DEVICE);
    REQUIRE(offset == 0);
    for (i = 0; i < SDL_arraysize(pen_properties); ++i) {
        const Property *p = &pen_properties[i];
        if (p->name == property) {
            const size_t size = SDL_min((size_t)p->count * p->format / 8, (size_t)length * 4);

            *type_return = p->type;
            *format_return = p->format;
            *data = SDL_malloc(size + 1 + 16);
            REQUIRE(*data != NULL);
            ++x_allocations;
            SDL_memset(*data, 0xA5, size + 1 + 16);
            if (type != AnyPropertyType && type != p->type) {
                (*data)[0] = 0;
                *num_items_return = 0;
                *bytes_after_return = p->count * p->format / 8;
            } else {
                SDL_memcpy(*data, p->data, size);
                (*data)[size] = 0;
                *num_items_return = size / (p->format / 8);
                *bytes_after_return = p->count * p->format / 8 - size;
            }
            return Success;
        }
    }
    *type_return = None;
    *format_return = 0;
    *num_items_return = 0;
    *bytes_after_return = 0;
    *data = NULL;
    return Success;
}

/* The real one doesn't look at the upper half of the atom if that has 64 bits, which hides that it's wrong */
static char *FakeXGetAtomName(Display *display, Atom atom)
{
    switch (atom) {
    case ATOM_STYLUS:
        ++x_allocations;
        return SDL_strdup("STYLUS");
    case ATOM_ERASER:
        ++x_allocations;
        return SDL_strdup("ERASER");
    default:
        return NULL;
    }
}

static int FakeXFree(void *data)
{
    --x_allocations;
    SDL_free(data);
    return 1;
}

static SDL_VideoDevice x11_device;
static SDL_VideoData x11_data;

/* The IDs of two windows that SDL knows, and of one that it doesn't know */
#define KNOWN_WINDOW   0x200001
#define OTHER_WINDOW   0x200002
#define UNKNOWN_WINDOW 0x300001

static SDL_Window *window;
static SDL_Window *other_window;
static SDL_WindowData window_data;
static SDL_WindowData other_window_data;
static SDL_WindowData *window_list[] = { &window_data, &other_window_data };

static SDL_Window *AddWindow(SDL_WindowData *data, Window xwindow)
{
    SDL_Window *result = SDL_CreateWindow("x11xinput2", 640, 480, 0);
    REQUIRE(result != NULL);
    data->window = result;
    data->xwindow = xwindow;
    data->videodata = &x11_data;
    result->internal = data;
    return result;
}

static void StartXInput2(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    other_window = AddWindow(&other_window_data, OTHER_WINDOW);
    window = AddWindow(&window_data, KNOWN_WINDOW);

    x11_data.windowlist = window_list;
    x11_data.numwindows = SDL_arraysize(window_list);
    x11_data.xinput_master_pointer_device = MASTER_POINTER;
    x11_data.atoms.pen_atom_abs_pressure = ATOM_ABS_PRESSURE;
    x11_data.atoms.pen_atom_abs_tilt_x = ATOM_ABS_TILT_X;
    x11_data.atoms.pen_atom_abs_tilt_y = ATOM_ABS_TILT_Y;
    x11_data.atoms.pen_atom_wacom_serial_ids = ATOM_WACOM_SERIAL_IDS;
    x11_data.atoms.pen_atom_wacom_tool_type = ATOM_WACOM_TOOL_TYPE;
    x11_device.internal = &x11_data;

    X11_XIQueryDevice = FakeXIQueryDevice;
    X11_XIFreeDeviceInfo = FakeXIFreeDeviceInfo;
    X11_XSetErrorHandler = FakeXSetErrorHandler;
    X11_XIGetProperty = FakeXIGetProperty;
    X11_XGetAtomName = FakeXGetAtomName;
    X11_XFree = FakeXFree;

    xinput2_initialized = true;
    xinput2_opcode = 131;

    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void QuitXInput2(void)
{
    X11_QuitPen(&x11_device);
    window->internal = NULL;
    other_window->internal = NULL;
    SDL_Quit();
}

static void SendXIEvent(int type, void *data)
{
    XGenericEventCookie cookie;

    SDL_zero(cookie);
    cookie.type = GenericEvent;
    cookie.extension = xinput2_opcode;
    cookie.evtype = type;
    cookie.data = data;
    X11_HandleXinput2Event(&x11_device, &cookie);
}

/* Presses and releases the left mouse button and returns how many button events there are for the window */
static int Click(int deviceid, Window xwindow)
{
    XIDeviceEvent xev;
    SDL_Event event;
    int count = 0;

    SDL_zero(xev);
    xev.type = GenericEvent;
    xev.serial = 1;
    xev.extension = xinput2_opcode;
    xev.deviceid = deviceid;
    xev.sourceid = MOUSE_DEVICE;
    xev.detail = Button1;
    xev.event = xwindow;
    xev.event_x = 20.0;
    xev.event_y = 10.0;

    xev.evtype = XI_ButtonPress;
    SendXIEvent(XI_ButtonPress, &xev);
    xev.evtype = XI_ButtonRelease;
    SendXIEvent(XI_ButtonRelease, &xev);

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            CHECK_INT(event.button.windowID, SDL_GetWindowID(window));
            CHECK_INT(event.button.button, SDL_BUTTON_LEFT);
            ++count;
        }
    }
    return count;
}

static X11_PenHandle *AddPen(void)
{
    X11_PenHandle *pen = X11_MaybeAddPenByDeviceID(&x11_device, PEN_DEVICE);
    REQUIRE(pen != NULL);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    return pen;
}

/* The events for each axis of the pen that the last motion event has led to */
static struct
{
    int count;
    float value;
} axis_events[SDL_PEN_AXIS_COUNT];

/* Sends a motion event of the pen. The mask has a bit for each axis that is in the event, and there are only values
 * for those axes. */
static void MovePen(unsigned char mask, const double *values)
{
    XIDeviceEvent xev;
    SDL_Event event;
    double packed[SDL_arraysize(pen_axes)];

    SDL_memcpy(packed, values, sizeof(packed));

    SDL_zero(xev);
    xev.type = GenericEvent;
    xev.serial = 1;
    xev.extension = xinput2_opcode;
    xev.evtype = XI_Motion;
    xev.deviceid = PEN_DEVICE;
    xev.sourceid = PEN_DEVICE;
    xev.event = KNOWN_WINDOW;
    xev.event_x = 20.0;
    xev.event_y = 10.0;
    xev.valuators.mask_len = 1;
    xev.valuators.mask = &mask;
    xev.valuators.values = packed;
    SendXIEvent(XI_Motion, &xev);

    SDL_zeroa(axis_events);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_PEN_AXIS) {
            ++axis_events[event.paxis.axis].count;
            axis_events[event.paxis.axis].value = event.paxis.value;
        }
    }
}

/* Changes if the pen is near the tablet, and returns the window ID of the event for it, or -1 if there is none */
static int SetPenProximity(bool in)
{
    /* The structure for this event is smaller than the one for buttons and motion */
    union
    {
        XIPropertyEvent property;
        XIDeviceEvent device;
    } xev;
    SDL_Event event;
    int result = -1;

    SDL_COMPILE_TIME_ASSERT(event_smaller, sizeof(XIPropertyEvent) <= offsetof(XIDeviceEvent, event));

    wacom_serial_ids[3] = in ? 0x1234 : 0;
    wacom_serial_ids[4] = in ? 0x823 : 0;

    SDL_zero(xev);
    xev.device.event = OTHER_WINDOW;
    xev.property.type = GenericEvent;
    xev.property.serial = 1;
    xev.property.extension = xinput2_opcode;
    xev.property.evtype = XI_PropertyEvent;
    xev.property.deviceid = PEN_DEVICE;
    xev.property.property = ATOM_WACOM_SERIAL_IDS;
    xev.property.what = XIPropertyModified;
    SendXIEvent(XI_PropertyEvent, &xev);

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_PEN_PROXIMITY_IN || event.type == SDL_EVENT_PEN_PROXIMITY_OUT) {
            CHECK_INT(event.type, in ? SDL_EVENT_PEN_PROXIMITY_IN : SDL_EVENT_PEN_PROXIMITY_OUT);
            CHECK_INT(result, -1);
            result = (int)event.pproximity.windowID;
        }
    }
    return result;
}

/* SDL_DestroyWindow() leaves a window alone that the application has created with Xlib. Its events still arrive. */
static void click_in_forgotten_window(void)
{
    StartXInput2();

    CHECK_INT(Click(MASTER_POINTER, KNOWN_WINDOW), 2);
    CHECK_INT(Click(MASTER_POINTER, UNKNOWN_WINDOW), 0);
    CHECK_INT(Click(MOUSE_DEVICE, UNKNOWN_WINDOW), 0);
    CHECK_INT(Click(MASTER_POINTER, KNOWN_WINDOW), 2);

    QuitXInput2();
}

/* SDL_pen.h: the tilt goes from -90.0 to 90.0, in degrees */
static void pen_tilt_in_degrees(void)
{
    static const double tilted[] = { 100.0, 200.0, 1024.0, 45.0, -30.0 };
    static const double limits[] = { 100.0, 200.0, 1024.0, -64.0, 63.0 };
    static const double upright[] = { 100.0, 200.0, 1024.0, 0.0, 0.0 };

    StartXInput2();
    AddPen();

    MovePen(0x1F, tilted);
    CHECK(axis_events[SDL_PEN_AXIS_XTILT].value == 45.0f);
    CHECK(axis_events[SDL_PEN_AXIS_YTILT].value == -30.0f);
    CHECK(axis_events[SDL_PEN_AXIS_PRESSURE].value == 0.5f);

    MovePen(0x1F, limits);
    CHECK(axis_events[SDL_PEN_AXIS_XTILT].value == -64.0f);
    CHECK(axis_events[SDL_PEN_AXIS_YTILT].value == 63.0f);

    MovePen(0x1F, upright);
    CHECK_INT(axis_events[SDL_PEN_AXIS_XTILT].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_XTILT].value == 0.0f);
    CHECK_INT(axis_events[SDL_PEN_AXIS_YTILT].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_YTILT].value == 0.0f);

    QuitXInput2();
}

/* The X server only sends the axes that have changed, or a range that contains them. The application must get the right
 * axes, and nothing for the others. */
static void pen_motion_with_missing_axes(void)
{
    static const double all[] = { 100.0, 200.0, 1024.0, 45.0, -30.0 };
    static const double pressure[] = { 512.0, -1000.0, -1000.0, -1000.0, -1000.0 };
    static const double tilt[] = { 10.0, 20.0, -1000.0, -1000.0, -1000.0 };
    static const double y_and_tilt_y[] = { 300.0, 40.0, -1000.0, -1000.0, -1000.0 };
    static const double position[] = { 110.0, 210.0, -1000.0, -1000.0, -1000.0 };

    StartXInput2();
    AddPen();

    MovePen(0x1F, all);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_PRESSURE].value == 0.5f);
    CHECK_INT(axis_events[SDL_PEN_AXIS_XTILT].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_XTILT].value == 45.0f);
    CHECK_INT(axis_events[SDL_PEN_AXIS_YTILT].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_YTILT].value == -30.0f);

    MovePen(0x03, position);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_XTILT].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_YTILT].count, 0);

    MovePen(0x04, pressure);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_PRESSURE].value == 0.25f);
    CHECK_INT(axis_events[SDL_PEN_AXIS_XTILT].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_YTILT].count, 0);

    MovePen(0x18, tilt);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_XTILT].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_XTILT].value == 10.0f);
    CHECK_INT(axis_events[SDL_PEN_AXIS_YTILT].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_YTILT].value == 20.0f);

    MovePen(0x12, y_and_tilt_y);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_XTILT].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_YTILT].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_YTILT].value == 40.0f);

    MovePen(0x00, position);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_XTILT].count, 0);
    CHECK_INT(axis_events[SDL_PEN_AXIS_YTILT].count, 0);

    QuitXInput2();
}

/* A property event of a device doesn't have a window */
static void pen_proximity_window(void)
{
    StartXInput2();
    AddPen();

    SDL_SetMouseFocus(window);
    CHECK_INT(SetPenProximity(false), SDL_GetWindowID(window));
    CHECK_INT(SetPenProximity(true), SDL_GetWindowID(window));

    SDL_SetMouseFocus(NULL);
    CHECK_INT(SetPenProximity(false), 0);
    CHECK_INT(SetPenProximity(true), 0);
    CHECK_INT(SetPenProximity(true), -1);

    QuitXInput2();
}

/* The driver has a property with the type of the tool, the name of the device doesn't need to tell it */
static void pen_eraser_tool_type(void)
{
    StartXInput2();

    CHECK(!AddPen()->is_eraser);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    wacom_tool_type = ATOM_ERASER;
    CHECK(AddPen()->is_eraser);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    /* Not an atom that has a name */
    wacom_tool_type = None;
    CHECK(!AddPen()->is_eraser);

    QuitXInput2();
}

/* Xlib also allocates memory if a property is empty, has another type than requested or a value that isn't known */
static void pen_properties_are_freed(void)
{
    static Property *serial_ids = &pen_properties[0];
    static Property *tool_type = &pen_properties[1];

    StartXInput2();

    AddPen();
    CHECK_INT(x_allocations, 0);
    CHECK(SetPenProximity(false) != -1);
    CHECK_INT(x_allocations, 0);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    wacom_tool_type = None;
    AddPen();
    CHECK_INT(x_allocations, 0);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    x_allocations = 0;
    tool_type->type = XA_INTEGER;
    AddPen();
    CHECK_INT(x_allocations, 0);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    x_allocations = 0;
    tool_type->type = XA_STRING;
    tool_type->format = 8;
    tool_type->count = 0;
    AddPen();
    CHECK_INT(x_allocations, 0);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    x_allocations = 0;
    tool_type->count = 6;
    tool_type->data = "eraser";
    CHECK(AddPen()->is_eraser);
    CHECK_INT(x_allocations, 0);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    x_allocations = 0;
    serial_ids->type = XA_CARDINAL;
    AddPen();
    CHECK_INT(x_allocations, 0);
    X11_RemovePenByDeviceID(PEN_DEVICE);

    x_allocations = 0;
    serial_ids->type = XA_INTEGER;
    serial_ids->count = 0;
    AddPen();
    CHECK_INT(x_allocations, 0);

    QuitXInput2();
}

static void pen_evdev_pressure_and_proximity(void)
{
    X11_PenHandle *pen;
    SDL_Event event;
    int prox_in = 0;
    int prox_out = 0;
    XILeaveEvent leave_ev;
    XIDeviceChangedEvent dc_ev;
    XIValuatorClassInfo new_val;
    XIAnyClassInfo *new_classes[1];
    double vals[5];
    Property saved_serial = pen_properties[0];

    /* Simulate an evdev pen driver that has NO "Wacom Serial IDs" property */
    pen_properties[0].name = None;

    StartXInput2();
    pen = X11_MaybeAddPenByDeviceID(&x11_device, PEN_DEVICE);
    REQUIRE(pen != NULL);
    CHECK(!pen->has_wacom_proximity);
    CHECK(!pen->in_proximity);

    /* Plugging an evdev tablet must NOT immediately emit proximity-in */
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_PEN_PROXIMITY_IN) {
            ++prox_in;
        }
    }
    CHECK_INT(prox_in, 0);

    /* Non-zero min > 0 must normalize with (value - min) / (max - min) */
    pen->axis_min[SDL_PEN_AXIS_PRESSURE] = 100.0f;
    pen->axis_max[SDL_PEN_AXIS_PRESSURE] = 1100.0f;
    vals[0] = 600.0;
    MovePen(0x04, vals);
    CHECK(pen->in_proximity);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(SDL_fabsf(axis_events[SDL_PEN_AXIS_PRESSURE].value - 0.5f) < 0.001f);

    /* Degenerate range (max <= min) and non-finite/negative raw values must never emit Inf/NaN/<0/>1 */
    pen->axis_min[SDL_PEN_AXIS_PRESSURE] = 0.0f;
    pen->axis_max[SDL_PEN_AXIS_PRESSURE] = -1.0f;
    vals[0] = 512.0;
    MovePen(0x04, vals);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_PRESSURE].value == 0.0f);

    pen->axis_min[SDL_PEN_AXIS_PRESSURE] = 0.0f;
    pen->axis_max[SDL_PEN_AXIS_PRESSURE] = 8192.0f;
    vals[0] = 99999.0;
    MovePen(0x04, vals);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_PRESSURE].value == 1.0f);

    vals[0] = -1.0;
    MovePen(0x04, vals);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(axis_events[SDL_PEN_AXIS_PRESSURE].value == 0.0f);

    vals[0] = 4096.0;
    MovePen(0x04, vals);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(SDL_fabsf(axis_events[SDL_PEN_AXIS_PRESSURE].value - 0.5f) < 0.001f);

    vals[0] = SDL_strtod("inf", NULL); /* +Inf without UBSan float-div-by-zero */
    MovePen(0x04, vals);
    CHECK_INT(axis_events[SDL_PEN_AXIS_PRESSURE].count, 1);
    CHECK(!SDL_isnanf(axis_events[SDL_PEN_AXIS_PRESSURE].value) && !SDL_isinff(axis_events[SDL_PEN_AXIS_PRESSURE].value));
    CHECK(axis_events[SDL_PEN_AXIS_PRESSURE].value == 0.0f);

    /* Relative pressure valuator via XI_DeviceChanged must accumulate instead of emitting negative spikes */
    SDL_zero(new_val);
    new_val.type = XIValuatorClass;
    new_val.sourceid = PEN_DEVICE;
    new_val.number = 2;
    new_val.label = ATOM_ABS_PRESSURE;
    new_val.min = 0.0;
    new_val.max = 1000.0;
    new_val.value = 0.0;
    new_val.mode = XIModeRelative;
    new_classes[0] = (XIAnyClassInfo *)&new_val;
    SDL_zero(dc_ev);
    dc_ev.deviceid = MASTER_POINTER;
    dc_ev.sourceid = PEN_DEVICE;
    dc_ev.num_classes = 1;
    dc_ev.classes = new_classes;
    SendXIEvent(XI_DeviceChanged, &dc_ev);

    vals[0] = 500.0;
    MovePen(0x04, vals);
    CHECK(SDL_fabsf(axis_events[SDL_PEN_AXIS_PRESSURE].value - 0.5f) < 0.001f);
    vals[0] = -100.0;
    MovePen(0x04, vals);
    CHECK(SDL_fabsf(axis_events[SDL_PEN_AXIS_PRESSURE].value - 0.4f) < 0.001f);

    /* XI_Leave must emit proximity-out for non-Wacom pens */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_zero(leave_ev);
    leave_ev.deviceid = PEN_DEVICE;
    leave_ev.sourceid = PEN_DEVICE;
    leave_ev.event = KNOWN_WINDOW;
    leave_ev.detail = XINotifyNormal;
    SendXIEvent(XI_Leave, &leave_ev);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_PEN_PROXIMITY_OUT) {
            ++prox_out;
        }
    }
    CHECK_INT(prox_out, 1);
    CHECK(!pen->in_proximity);

    QuitXInput2();
    pen_properties[0] = saved_serial;
}

static void touch_selection_not_stolen_by_all_devices(void)
{
    const RecordedXISelection *sel;
    XIDeviceEvent xev;
    SDL_Event event;
    int down_count = 0, motion_count = 0, up_count = 0;

    StartXInput2();
    recorded_xi_selection_count = 0;
    SDL_zeroa(recorded_xi_selections);
    query_all_devices_mode = true;
    X11_XISelectEvents = FakeXISelectEvents;
#ifdef SDL_VIDEO_DRIVER_X11_XINPUT2_SUPPORTS_MULTITOUCH
    xinput2_multitouch_supported = true;
#endif
#ifdef SDL_VIDEO_DRIVER_X11_XINPUT2_SUPPORTS_SCROLLINFO
    xinput2_scrolling_supported = true;
#endif

    /* Simulate X11 SetupWindowInput calling X11_Xinput2Select then X11_Xinput2SelectMouseAndKeyboard */
    X11_Xinput2Select(&x11_device, window);
    CHECK(X11_Xinput2SelectMouseAndKeyboard(&x11_device, window));

    /* Master mask must preserve touch + pointer bits together */
    sel = FindSelection(XIAllMasterDevices);
    REQUIRE(sel != NULL);
    CHECK(XIMaskIsSet(sel->mask, XI_ButtonPress));
    CHECK(XIMaskIsSet(sel->mask, XI_ButtonRelease));
    CHECK(XIMaskIsSet(sel->mask, XI_Motion));
#ifdef SDL_VIDEO_DRIVER_X11_XINPUT2_SUPPORTS_MULTITOUCH
    CHECK(XIMaskIsSet(sel->mask, XI_TouchBegin));
    CHECK(XIMaskIsSet(sel->mask, XI_TouchUpdate));
    CHECK(XIMaskIsSet(sel->mask, XI_TouchEnd));
#endif

    /* XIAllDevices must NOT select XI_ButtonPress/XI_ButtonRelease/XI_Motion (which steals pointer-emulating touch) */
    sel = FindSelection(XIAllDevices);
    REQUIRE(sel != NULL);
    CHECK(!XIMaskIsSet(sel->mask, XI_ButtonPress));
    CHECK(!XIMaskIsSet(sel->mask, XI_ButtonRelease));
    CHECK(!XIMaskIsSet(sel->mask, XI_Motion));
    CHECK(XIMaskIsSet(sel->mask, XI_HierarchyChanged));

    /* Non-touch mouse and pen slave devices must still receive slave button/motion events */
    sel = FindSelection(MOUSE_DEVICE);
    REQUIRE(sel != NULL);
    CHECK(XIMaskIsSet(sel->mask, XI_ButtonPress));
    CHECK(XIMaskIsSet(sel->mask, XI_Motion));

    sel = FindSelection(PEN_DEVICE);
    REQUIRE(sel != NULL);
    CHECK(XIMaskIsSet(sel->mask, XI_ButtonPress));
    CHECK(XIMaskIsSet(sel->mask, XI_Motion));

    /* Direct touchscreen must NOT have a slave button mask */
    CHECK(FindSelection(TOUCH_DEVICE) == NULL);

    /* Scrollable touchpad must have XI_Motion for smooth scroll, but NO slave XI_ButtonPress */
    sel = FindSelection(TOUCHPAD_DEVICE);
    REQUIRE(sel != NULL);
    CHECK(!XIMaskIsSet(sel->mask, XI_ButtonPress));
    CHECK(!XIMaskIsSet(sel->mask, XI_ButtonRelease));
    CHECK(XIMaskIsSet(sel->mask, XI_Motion));

#ifdef SDL_VIDEO_DRIVER_X11_XINPUT2_SUPPORTS_MULTITOUCH
    /* Register touch devices via X11_Xinput2UpdateDevices and verify full touch lifecycle */
    X11_Xinput2UpdateDevices(&x11_device);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    SDL_zero(xev);
    xev.type = GenericEvent;
    xev.extension = xinput2_opcode;
    xev.deviceid = MASTER_POINTER;
    xev.sourceid = TOUCH_DEVICE;
    xev.detail = 366;
    xev.event = KNOWN_WINDOW;
    xev.event_x = 160.0;
    xev.event_y = 120.0;
    xev.evtype = XI_TouchBegin;
    SendXIEvent(XI_TouchBegin, &xev);
    xev.event_x = 200.0;
    xev.evtype = XI_TouchUpdate;
    SendXIEvent(XI_TouchUpdate, &xev);
    xev.evtype = XI_TouchEnd;
    SendXIEvent(XI_TouchEnd, &xev);

    /* Extra unmatched XI_TouchEnd must never underflow xinput2_active_touch_count */
    SendXIEvent(XI_TouchEnd, &xev);
    CHECK_INT(xinput2_active_touch_count, 0);

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_FINGER_DOWN) {
            ++down_count;
        } else if (event.type == SDL_EVENT_FINGER_MOTION) {
            ++motion_count;
        } else if (event.type == SDL_EVENT_FINGER_UP) {
            ++up_count;
        }
    }
    CHECK_INT(down_count, 1);
    CHECK_INT(motion_count, 1);
    CHECK_INT(up_count, 1);
#endif

    query_all_devices_mode = false;
    QuitXInput2();
}

static const RegressionCase cases[] = {
    { "click_in_forgotten_window", click_in_forgotten_window },
    { "pen_tilt_in_degrees", pen_tilt_in_degrees },
    { "pen_motion_with_missing_axes", pen_motion_with_missing_axes },
    { "pen_proximity_window", pen_proximity_window },
    { "pen_eraser_tool_type", pen_eraser_tool_type },
    { "pen_properties_are_freed", pen_properties_are_freed },
    { "pen_evdev_pressure_and_proximity", pen_evdev_pressure_and_proximity },
    { "touch_selection_not_stolen_by_all_devices", touch_selection_not_stolen_by_all_devices },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
