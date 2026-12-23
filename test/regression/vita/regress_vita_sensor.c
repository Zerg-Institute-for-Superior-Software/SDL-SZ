/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The sensors of the Vita. The driver takes the place of the dummy driver. */

#include "SDL_internal.h"

#include "fakevita.h"

#include "../regression.h"

/* Every read has one new sample, in which all values are the number of the sample */

static unsigned int samples_read;

int sceMotionReset(void)
{
    return 0;
}

int sceMotionStartSampling(void)
{
    return 0;
}

int sceMotionStopSampling(void)
{
    return 0;
}

int sceMotionSetAngleThreshold(SceFloat threshold)
{
    return 0;
}

int sceMotionSetDeadband(SceBool enabled)
{
    return 0;
}

int sceMotionSetTiltCorrection(SceBool enabled)
{
    return 0;
}

int sceMotionGetSensorState(SceMotionSensorState *states, int num_states)
{
    const float value = (float)++samples_read;

    states[0].counter = samples_read;
    states[0].timestamp = samples_read * 1000;
    states[0].accelerometer.x = value;
    states[0].accelerometer.y = value;
    states[0].accelerometer.z = value;
    states[0].gyro.x = value;
    states[0].gyro.y = value;
    states[0].gyro.z = value;
    return 0;
}

/* The memory in use */

static int num_blocks;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = malloc(size);
    num_blocks += (memory != NULL);
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory = calloc(count, size);
    num_blocks += (memory != NULL);
    return memory;
}

static void *SDLCALL counting_realloc(void *memory, size_t size)
{
    void *result = realloc(memory, size);
    num_blocks += (!memory && result);
    return result;
}

static void SDLCALL counting_free(void *memory)
{
    num_blocks -= (memory != NULL);
    free(memory);
}

static void use_sensor(SDL_SensorID id)
{
    SDL_Sensor *sensor = SDL_OpenSensor(id);
    float data[3] = { 0.0f, 0.0f, 0.0f };
    float expected;

    REQUIRE(sensor != NULL);
    SDL_UpdateSensors();
    CHECK(SDL_GetSensorData(sensor, data, SDL_arraysize(data)));
    expected = (float)samples_read * ((SDL_GetSensorType(sensor) == SDL_SENSOR_ACCEL) ? SDL_STANDARD_GRAVITY : 1.0f);
    CHECK(data[0] == expected);
    CHECK(data[1] == expected);
    CHECK(data[2] == expected);
    SDL_CloseSensor(sensor);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void leaks(void)
{
    int blocks_after_quit = 0;
    int i, j;

    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    for (i = 0; i < 3; ++i) {
        SDL_SensorID *sensors;
        int blocks_after_close;
        int count = 0;

        REQUIRE(SDL_Init(SDL_INIT_SENSOR));
        sensors = SDL_GetSensors(&count);
        REQUIRE(sensors != NULL);
        REQUIRE(count == 2);

        use_sensor(sensors[0]);
        use_sensor(sensors[1]);
        blocks_after_close = num_blocks;
        for (j = 0; j < 10; ++j) {
            use_sensor(sensors[0]);
            use_sensor(sensors[1]);
        }
        CHECK_INT(num_blocks, blocks_after_close);

        SDL_free(sensors);
        SDL_Quit();
        if (i == 0) {
            blocks_after_quit = num_blocks;
        }
        CHECK_INT(num_blocks, blocks_after_quit);
    }
}

static const RegressionCase cases[] = {
    { "leaks", leaks },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
