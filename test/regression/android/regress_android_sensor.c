/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Android sensor driver, with a fake sensor manager. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#include <errno.h>

#define SDL_SENSOR_ANDROID 1
#define SDL_ANDROID_SensorDriver SDL_DUMMY_SensorDriver

#include "../../../src/sensor/android/SDL_androidsensor.c"

#include "../regression.h"

#define TIMEOUT_MS 5000

struct ASensor
{
    const char *name;
    int type;
};

struct ASensorEventQueue
{
    int ident;
    const ASensor *enabled;
    int num_events;
};

struct ASensorManager
{
    int unused;
};

struct ALooper
{
    int unused;
};

static const ASensor heart_rate = { "Heart rate", 21 };
static const ASensor accelerometer = { "Accelerometer", 1 };
static const ASensorRef sensor_list[] = { &heart_rate, &accelerometer };

static ASensorManager the_manager;
static ALooper the_looper;
static SDL_Semaphore *looper_signal;
static SDL_AtomicInt num_queues;
static SDL_AtomicInt num_waiting_events;
static ASensorEventQueue *last_queue;
static bool fail_create;
static bool fail_enable;

/* An allocator gives out the same memory again as soon as it is free. This one always does it for sensors. */
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static void *sensor_memory;
static bool sensor_memory_used;

static void *SDLCALL reusing_calloc(size_t nmemb, size_t size)
{
    if (nmemb * size == sizeof(SDL_Sensor) && !sensor_memory_used) {
        if (!sensor_memory) {
            sensor_memory = original_malloc(sizeof(SDL_Sensor));
        }
        sensor_memory_used = true;
        memset(sensor_memory, 0, sizeof(SDL_Sensor));
        return sensor_memory;
    }
    return original_calloc(nmemb, size);
}

static void SDLCALL reusing_free(void *mem)
{
    if (mem && mem == sensor_memory) {
        sensor_memory_used = false;
        return;
    }
    original_free(mem);
}

ALooper *ALooper_prepare(int opts)
{
    return &the_looper;
}

void ALooper_acquire(ALooper *looper)
{
}

void ALooper_release(ALooper *looper)
{
}

int ALooper_pollOnce(int timeoutMillis, int *outFd, int *outEvents, void **outData)
{
    SDL_WaitSemaphore(looper_signal);
    return (SDL_GetAtomicInt(&num_waiting_events) > 0) ? last_queue->ident : ALOOPER_POLL_WAKE;
}

void ALooper_wake(ALooper *looper)
{
    SDL_SignalSemaphore(looper_signal);
}

ASensorManager *ASensorManager_getInstance(void)
{
    return &the_manager;
}

int ASensorManager_getSensorList(ASensorManager *manager, ASensorList *list)
{
    *list = sensor_list;
    return SDL_arraysize(sensor_list);
}

ASensorEventQueue *ASensorManager_createEventQueue(ASensorManager *manager, ALooper *looper, int ident, ALooper_callbackFunc callback, void *data)
{
    if (fail_create) {
        return NULL;
    }
    last_queue = (ASensorEventQueue *)calloc(1, sizeof(*last_queue));
    REQUIRE(last_queue != NULL);
    last_queue->ident = ident;
    SDL_AtomicIncRef(&num_queues);
    return last_queue;
}

int ASensorManager_destroyEventQueue(ASensorManager *manager, ASensorEventQueue *queue)
{
    CHECK(queue != NULL);
    if (!queue) {
        return -EINVAL;
    }
    free(queue);
    (void)SDL_AtomicDecRef(&num_queues);
    return 0;
}

int ASensorEventQueue_enableSensor(ASensorEventQueue *queue, const ASensor *sensor)
{
    if (fail_enable) {
        return -EPERM;
    }
    queue->enabled = sensor;
    return 0;
}

int ASensorEventQueue_disableSensor(ASensorEventQueue *queue, const ASensor *sensor)
{
    CHECK(queue != NULL);
    if (!queue) {
        return -EINVAL;
    }
    CHECK(queue->enabled == sensor);
    queue->enabled = NULL;
    return 0;
}

int ASensorEventQueue_setEventRate(ASensorEventQueue *queue, const ASensor *sensor, int32_t usec)
{
    return 0;
}

intptr_t ASensorEventQueue_getEvents(ASensorEventQueue *queue, ASensorEvent *events, size_t count)
{
    if (queue->num_events == 0 || count == 0) {
        return 0;
    }
    --queue->num_events;
    (void)SDL_AtomicDecRef(&num_waiting_events);
    events[0].data[2] = 9.5f;
    return 1;
}

const char *ASensor_getName(const ASensor *sensor)
{
    return sensor->name;
}

int ASensor_getType(const ASensor *sensor)
{
    return sensor->type;
}

int ASensor_getMinDelay(const ASensor *sensor)
{
    return 0;
}

static bool wait_for_event(SDL_Sensor *sensor)
{
    const Uint64 deadline = SDL_GetTicks() + TIMEOUT_MS;
    float data[3];

    SDL_LockSensors();
    last_queue->num_events = 1;
    SDL_SetAtomicInt(&num_waiting_events, 1);
    SDL_UnlockSensors();
    SDL_SignalSemaphore(looper_signal);

    do {
        SDL_Delay(1);
        if (SDL_GetSensorData(sensor, data, SDL_arraysize(data)) && data[2] == 9.5f) {
            return true;
        }
    } while (SDL_GetTicks() < deadline);
    return false;
}

static void open_sensor_after_failure(bool *fail)
{
    SDL_SensorID *sensors;
    SDL_Sensor *sensor;
    int count = 0;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, reusing_calloc, original_realloc, reusing_free));
    looper_signal = SDL_CreateSemaphore(0);
    REQUIRE(looper_signal != NULL);
    REQUIRE(SDL_Init(SDL_INIT_SENSOR));
    sensors = SDL_GetSensors(&count);
    REQUIRE(sensors != NULL && count == 2);

    /* A sensor for the heart rate can't be enabled if the app doesn't have the permission for it */
    *fail = true;
    CHECK(SDL_OpenSensor(sensors[0]) == NULL);
    *fail = false;
    CHECK_INT(SDL_GetAtomicInt(&num_queues), 0);

    sensor = SDL_OpenSensor(sensors[1]);
    REQUIRE(sensor != NULL);
    REQUIRE((void *)sensor == sensor_memory);
    CHECK_INT(SDL_GetAtomicInt(&num_queues), 1);
    CHECK(wait_for_event(sensor));

    /* A queue that is still there would send its events to the closed sensor */
    SDL_CloseSensor(sensor);
    CHECK_INT(SDL_GetAtomicInt(&num_queues), 0);

    /* The first sensor can still be opened later */
    sensor = SDL_OpenSensor(sensors[0]);
    CHECK(sensor != NULL);
    CHECK_INT(SDL_GetAtomicInt(&num_queues), 1);
    SDL_CloseSensor(sensor);
    CHECK_INT(SDL_GetAtomicInt(&num_queues), 0);

    SDL_free(sensors);
    SDL_Quit();
    SDL_DestroySemaphore(looper_signal);
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    original_free(sensor_memory);
}

static void test_failed_enable(void)
{
    open_sensor_after_failure(&fail_enable);
}

static void test_failed_event_queue(void)
{
    open_sensor_after_failure(&fail_create);
}

static const RegressionCase cases[] = {
    { "failed_enable", test_failed_enable },
    { "failed_event_queue", test_failed_event_queue },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
