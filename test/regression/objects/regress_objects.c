/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests what happens when there is no memory left to register a new object as valid. All functions reject an
   object that isn't registered, also those that destroy it, so it must not be given to the app. Objects that
   need a fake device are tested where that device is. */

#include "SDL_internal.h"

#include "joystick/SDL_joystick_c.h"
#include "render/SDL_sysrender.h"
#include "sensor/SDL_syssensor.h"
#include "video/SDL_sysvideo.h"

#include "../../testautomation_memory.h"
#include "objecttable.h"

static void StartVideo(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("the dummy video driver is not available");
    }
}

/* The table itself is created for the first object. */
static void first_object(void)
{
    int index = 0;
    bool failed;

    do {
        SDL_Window *window;

        StartVideo();
        FailAllocation(index++);
        window = SDL_CreateWindow("test", 200, 100, 0);
        failed = RestoreAllocations();
        if (window) {
            REQUIRE(SDL_ObjectValid(window, SDL_OBJECT_TYPE_WINDOW));
        } else {
            CHECK(failed);
            CHECK(SDL_GetVideoDevice()->windows == NULL);
        }
        SDL_Quit();
    } while (failed);
    CHECK(index > 10);
}

/* The number of times that the driver has loaded a library, minus the number of times that it unloaded one */
static int loaded_libraries;

static bool TEST_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    ++loaded_libraries;
    return true;
}

static void TEST_UnloadLibrary(SDL_VideoDevice *_this)
{
    --loaded_libraries;
}

static SDL_GLContext TEST_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    return NULL;
}

static SDL_WindowFlags window_flags;

static void *CreateTestWindow(void)
{
    return SDL_CreateWindow("test", 200, 100, window_flags);
}

static void create_window(void)
{
    SDL_VideoDevice *device;
    SDL_Window *first;
    SDL_Window *second;

    StartVideo();
    device = SDL_GetVideoDevice();
    device->GL_LoadLibrary = TEST_LoadLibrary;
    device->GL_UnloadLibrary = TEST_UnloadLibrary;
    device->GL_CreateContext = TEST_CreateContext;
    first = CreateTestWindow();
    REQUIRE(first != NULL);

    FillObjectTable(0);
    CheckCreateFails(CreateTestWindow);
    window_flags = SDL_WINDOW_OPENGL;
    CheckCreateFails(CreateTestWindow);
    CHECK_INT(loaded_libraries, 0);
    CHECK(device->windows == first && first->next == NULL && first->prev == NULL);
    EmptyObjectTable();

    second = CreateTestWindow();
    CHECK(second != NULL);
    CHECK_INT(loaded_libraries, 1);
    SDL_DestroyWindow(second);
    CHECK_INT(loaded_libraries, 0);
    SDL_Quit();
}

static SDL_Window *renderer_window;
static SDL_Surface *renderer_surface;

static void *CreateWindowRenderer(void)
{
    return SDL_CreateRenderer(renderer_window, SDL_SOFTWARE_RENDERER);
}

static void *CreateSurfaceRenderer(void)
{
    return SDL_CreateSoftwareRenderer(renderer_surface);
}

static void create_renderer(void)
{
    SDL_Renderer *result;

    StartVideo();
    renderer_window = SDL_CreateWindow("test", 200, 100, 0);
    REQUIRE(renderer_window != NULL);
    renderer_surface = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_XRGB8888);
    REQUIRE(renderer_surface != NULL);

    FillObjectTable(0);
    CheckCreateFails(CreateWindowRenderer);
    CheckCreateFails(CreateSurfaceRenderer);
    CHECK(SDL_GetRenderer(renderer_window) == NULL);
    EmptyObjectTable();

    result = CreateSurfaceRenderer();
    CHECK(result != NULL);
    SDL_DestroyRenderer(result);
    result = CreateWindowRenderer();
    CHECK(result != NULL);
    CHECK(SDL_GetRenderer(renderer_window) == result);
    SDL_DestroySurface(renderer_surface);
    SDL_Quit();
}

static SDL_Renderer *texture_renderer;
static SDL_PixelFormat texture_format;

static void *CreateTestTexture(void)
{
    return SDL_CreateTexture(texture_renderer, texture_format, SDL_TEXTUREACCESS_STREAMING, 16, 16);
}

static void create_texture(void)
{
    SDL_Surface *surface;
    SDL_Texture *first;
    SDL_Texture *second;

    StartVideo();
    surface = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_XRGB8888);
    REQUIRE(surface != NULL);
    texture_renderer = SDL_CreateSoftwareRenderer(surface);
    REQUIRE(texture_renderer != NULL);
    texture_format = texture_renderer->texture_formats[0];
    first = CreateTestTexture();
    REQUIRE(first != NULL);

    FillObjectTable(0);
    CheckCreateFails(CreateTestTexture);
    CHECK(texture_renderer->textures == first && first->next == NULL && first->prev == NULL);
    EmptyObjectTable();

    /* The renderer doesn't support this format, so the texture has another one inside */
    texture_format = SDL_PIXELFORMAT_IYUV;
    FillObjectTable(1);
    CheckCreateFails(CreateTestTexture);
    CHECK(texture_renderer->textures == first && first->next == NULL && first->prev == NULL);
    EmptyObjectTable();

    second = CreateTestTexture();
    REQUIRE(second != NULL);
    CHECK(second->native != NULL);
    SDL_DestroyTexture(second);
    CHECK(texture_renderer->textures == first);
    SDL_DestroyRenderer(texture_renderer);
    SDL_DestroySurface(surface);
    SDL_Quit();
}

static SDL_JoystickID joystick_id;

static void AttachJoystick(void)
{
#ifdef SDL_JOYSTICK_VIRTUAL
    SDL_VirtualJoystickDesc desc;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    joystick_id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(joystick_id != 0);
#else
    SKIP("there are no virtual joysticks");
#endif
}

static void *OpenTestJoystick(void)
{
    return SDL_OpenJoystick(joystick_id);
}

static void *OpenTestGamepad(void)
{
    return SDL_OpenGamepad(joystick_id);
}

static void open_joystick(void)
{
    SDL_Joystick *result;

    REQUIRE(SDL_Init(SDL_INIT_JOYSTICK));
    AttachJoystick();

    FillObjectTable(0);
    CheckCreateFails(OpenTestJoystick);
    CHECK(!SDL_JoysticksLocked());
    CHECK(SDL_GetJoystickFromID(joystick_id) == NULL);
    EmptyObjectTable();

    result = OpenTestJoystick();
    CHECK(result != NULL);
    CHECK_INT(SDL_GetJoystickID(result), joystick_id);
    CHECK_INT(SDL_GetNumJoystickAxes(result), SDL_GAMEPAD_AXIS_COUNT);
    SDL_Quit();
}

static void open_gamepad(void)
{
    SDL_Gamepad *result;

    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));
    AttachJoystick();

    /* First there is no memory for the gamepad, and then none for its joystick */
    FillObjectTable(0);
    CheckCreateFails(OpenTestGamepad);
    EmptyObjectTable();
    FillObjectTable(1);
    CheckCreateFails(OpenTestGamepad);
    EmptyObjectTable();
    CHECK(!SDL_JoysticksLocked());
    CHECK(SDL_GetGamepadFromID(joystick_id) == NULL);
    CHECK(SDL_GetJoystickFromID(joystick_id) == NULL);

    result = OpenTestGamepad();
    CHECK(result != NULL);
    CHECK(SDL_GamepadConnected(result));
    SDL_Quit();
}

#ifdef SDL_SENSOR_DUMMY
/* The dummy driver has no sensors, so this one takes its place */

static int num_open_sensors;

static bool TEST_SensorInit(void)
{
    return true;
}

static int TEST_SensorGetCount(void)
{
    return 1;
}

static void TEST_SensorDetect(void)
{
}

static const char *TEST_SensorGetDeviceName(int device_index)
{
    return "test";
}

static SDL_SensorType TEST_SensorGetDeviceType(int device_index)
{
    return SDL_SENSOR_ACCEL;
}

static int TEST_SensorGetDeviceNonPortableType(int device_index)
{
    return 1;
}

static SDL_SensorID TEST_SensorGetDeviceInstanceID(int device_index)
{
    return 1;
}

static bool TEST_SensorOpen(SDL_Sensor *sensor, int device_index)
{
    ++num_open_sensors;
    return true;
}

static void TEST_SensorUpdate(SDL_Sensor *sensor)
{
}

static void TEST_SensorClose(SDL_Sensor *sensor)
{
    --num_open_sensors;
}

static void TEST_SensorQuit(void)
{
}

SDL_SensorDriver SDL_DUMMY_SensorDriver = {
    TEST_SensorInit,
    TEST_SensorGetCount,
    TEST_SensorDetect,
    TEST_SensorGetDeviceName,
    TEST_SensorGetDeviceType,
    TEST_SensorGetDeviceNonPortableType,
    TEST_SensorGetDeviceInstanceID,
    TEST_SensorOpen,
    TEST_SensorUpdate,
    TEST_SensorClose,
    TEST_SensorQuit
};

static void *OpenTestSensor(void)
{
    return SDL_OpenSensor(1);
}

static void open_sensor(void)
{
    SDL_Sensor *result;

    REQUIRE(SDL_Init(SDL_INIT_SENSOR));

    FillObjectTable(0);
    CheckCreateFails(OpenTestSensor);
    CHECK(!SDL_SensorsLocked());
    CHECK_INT(num_open_sensors, 0);
    CHECK(SDL_GetSensorFromID(1) == NULL);
    EmptyObjectTable();

    result = OpenTestSensor();
    CHECK(result != NULL);
    CHECK_INT(SDL_GetSensorType(result), SDL_SENSOR_ACCEL);
    CHECK_INT(num_open_sensors, 1);
    SDL_Quit();
    CHECK_INT(num_open_sensors, 0);
}
#else
static void open_sensor(void)
{
    SKIP("this needs the dummy sensor driver");
}
#endif

static SDL_AtomicInt num_thread_runs;

static int SDLCALL TestThread(void *userdata)
{
    SDL_AddAtomicInt(&num_thread_runs, 1);
    return 5;
}

static void *CreateTestThread(void)
{
    return SDL_CreateThread(TestThread, "test", NULL);
}

static void create_thread(void)
{
    SDL_Thread *result;
    int status = 0;

    REQUIRE(SDL_Init(0));

    FillObjectTable(0);
    CheckCreateFails(CreateTestThread);
    EmptyObjectTable();

    result = CreateTestThread();
    CHECK(result != NULL);
    SDL_WaitThread(result, &status);
    CHECK_INT(status, 5);
    CHECK_INT(SDL_GetAtomicInt(&num_thread_runs), 1);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "first_object", first_object },
    { "create_window", create_window },
    { "create_renderer", create_renderer },
    { "create_texture", create_texture },
    { "open_joystick", open_joystick },
    { "open_gamepad", open_gamepad },
    { "open_sensor", open_sensor },
    { "create_thread", create_thread },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
