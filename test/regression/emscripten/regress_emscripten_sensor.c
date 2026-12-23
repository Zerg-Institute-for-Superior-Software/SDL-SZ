/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The sensors of a web browser. The driver takes the place of the dummy driver. */

#include "SDL_internal.h"

#include "sensor/emscripten/SDL_emscriptensensor.c"

#include "../regression.h"

static em_devicemotion_callback_func motion_callback;

EMSCRIPTEN_RESULT emscripten_set_devicemotion_callback(void *userData, bool useCapture, em_devicemotion_callback_func callback)
{
    motion_callback = callback;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

static SDL_Sensor *open_accelerometer(void)
{
    SDL_Sensor *sensor = NULL;
    SDL_SensorID *sensors;
    int i;

    REQUIRE(SDL_Init(SDL_INIT_SENSOR));
    REQUIRE(motion_callback != NULL);
    sensors = SDL_GetSensors(NULL);
    REQUIRE(sensors != NULL);
    for (i = 0; sensors[i]; ++i) {
        if (SDL_GetSensorTypeForID(sensors[i]) == SDL_SENSOR_ACCEL) {
            sensor = SDL_OpenSensor(sensors[i]);
        }
    }
    SDL_free(sensors);
    REQUIRE(sensor != NULL);
    return sensor;
}

/* Sends an event with the acceleration of the device and the gravity that the browser adds to it, and gets SDL's values */
static void send_motion(SDL_Sensor *sensor, const double acceleration[3], const double gravity[3], float data[3])
{
    EmscriptenDeviceMotionEvent event;

    SDL_zero(event);
    event.accelerationX = acceleration[0];
    event.accelerationY = acceleration[1];
    event.accelerationZ = acceleration[2];
    event.accelerationIncludingGravityX = acceleration[0] + gravity[0];
    event.accelerationIncludingGravityY = acceleration[1] + gravity[1];
    event.accelerationIncludingGravityZ = acceleration[2] + gravity[2];
    motion_callback(EMSCRIPTEN_EVENT_DEVICEMOTION, &event, NULL);

    data[0] = data[1] = data[2] = -1000.0f;
    SDL_UpdateSensors();
    CHECK(SDL_GetSensorData(sensor, data, 3));
}

static void check_data(const float data[3], double x, double y, double z)
{
    printf("got %f %f %f, expected %f %f %f\n", data[0], data[1], data[2], x, y, z);
    CHECK(SDL_fabs(data[0] - x) < 0.001);
    CHECK(SDL_fabs(data[1] - y) < 0.001);
    CHECK(SDL_fabs(data[2] - z) < 0.001);
}

/* The gravity has the same strength in all orientations of the device */
static void tilted_device(void)
{
    const double at_rest[3] = { 0.0, 0.0, 0.0 };
    const double moving[3] = { 1.0, -2.0, 0.5 };
    const double upright[3] = { 0.0, 9.81, 0.0 };
    const double tilted[3] = { 0.0, 6.0, -8.0 };         /* length 10 */
    const double on_corner[3] = { -6.0, 2.0, 3.0 };      /* length 7 */
    SDL_Sensor *sensor = open_accelerometer();
    float data[3];

    send_motion(sensor, at_rest, upright, data);
    check_data(data, 0.0, SDL_STANDARD_GRAVITY, 0.0);

    send_motion(sensor, at_rest, tilted, data);
    check_data(data, 0.0, 0.6 * SDL_STANDARD_GRAVITY, -0.8 * SDL_STANDARD_GRAVITY);

    send_motion(sensor, at_rest, on_corner, data);
    check_data(data, -6.0 / 7.0 * SDL_STANDARD_GRAVITY, 2.0 / 7.0 * SDL_STANDARD_GRAVITY, 3.0 / 7.0 * SDL_STANDARD_GRAVITY);

    send_motion(sensor, moving, tilted, data);
    check_data(data, 1.0, -2.0 + 0.6 * SDL_STANDARD_GRAVITY, 0.5 - 0.8 * SDL_STANDARD_GRAVITY);

    SDL_CloseSensor(sensor);
    SDL_Quit();
}

/* The gravity of an event can be zero, for example if there is no real sensor */
static void no_gravity(void)
{
    const double nothing[3] = { 0.0, 0.0, 0.0 };
    const double moving[3] = { 1.0, -2.0, 0.5 };
    SDL_Sensor *sensor = open_accelerometer();
    float data[3];

    send_motion(sensor, nothing, nothing, data);
    check_data(data, 0.0, 0.0, 0.0);

    send_motion(sensor, moving, nothing, data);
    check_data(data, 1.0, -2.0, 0.5);

    SDL_CloseSensor(sensor);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "tilted_device", tilted_device },
    { "no_gravity", no_gravity },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
