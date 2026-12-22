/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The sensors of the 3DS. The driver takes the place of the dummy driver. */

#include "SDL_internal.h"

#include "../../../src/sensor/SDL_syssensor.h"

#include "../regression.h"

static int values_sent;

static void SendSensorUpdateHook(Uint64 timestamp, SDL_Sensor *sensor, Uint64 sensor_timestamp, float *data, int num_values)
{
    values_sent = num_values;
    SDL_SendSensorUpdate(timestamp, sensor, sensor_timestamp, data, SDL_min(num_values, 3));
}

#define SDL_SendSensorUpdate SendSensorUpdateHook
#include "../../../src/sensor/n3ds/SDL_n3dssensor.c"
#undef SDL_SendSensorUpdate

accelVector fake_acceleration;
angularRate fake_rotation;

static SDL_Sensor *open_sensor(SDL_SensorType type)
{
    int count = 0;
    SDL_SensorID *sensors = SDL_GetSensors(&count);
    SDL_Sensor *sensor = NULL;
    int i;

    REQUIRE(sensors != NULL);
    CHECK_INT(count, 2);
    for (i = 0; i < count; ++i) {
        if (SDL_GetSensorTypeForID(sensors[i]) == type) {
            sensor = SDL_OpenSensor(sensors[i]);
        }
    }
    REQUIRE(sensor != NULL);
    SDL_free(sensors);
    return sensor;
}

static void check_data(SDL_Sensor *sensor, float x, float y, float z)
{
    float data[6];

    SDL_UpdateSensors();
    CHECK_INT(values_sent, 3);
    CHECK(SDL_GetSensorData(sensor, data, SDL_arraysize(data)));
    CHECK(data[0] == x);
    CHECK(data[1] == y);
    CHECK(data[2] == z);
}

/* The accelerometer and the gyroscope have three values each */
static void data(void)
{
    SDL_Sensor *sensor;

    REQUIRE(SDL_Init(SDL_INIT_SENSOR));

    printf("accelerometer\n");
    sensor = open_sensor(SDL_SENSOR_ACCEL);
    fake_acceleration.x = 1;
    fake_acceleration.y = -2;
    fake_acceleration.z = 3;
    check_data(sensor, SDL_STANDARD_GRAVITY, -2 * SDL_STANDARD_GRAVITY, 3 * SDL_STANDARD_GRAVITY);
    SDL_CloseSensor(sensor);

    printf("gyroscope\n");
    values_sent = 0;
    sensor = open_sensor(SDL_SENSOR_GYRO);
    fake_rotation.x = 40;
    fake_rotation.y = 50;
    fake_rotation.z = -60;
    check_data(sensor, 40.0f, 50.0f, -60.0f);
    SDL_CloseSensor(sensor);

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "data", data },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
