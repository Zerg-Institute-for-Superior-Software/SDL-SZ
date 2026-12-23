/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the NDK's looper and sensor API that SDL uses. The tests define the functions. */
#ifndef fake_android_sensor_h_
#define fake_android_sensor_h_

#include <stdint.h>

typedef struct ALooper ALooper;
typedef int (*ALooper_callbackFunc)(int fd, int events, void *data);

enum
{
    ALOOPER_PREPARE_ALLOW_NON_CALLBACKS = 1 << 0
};

enum
{
    ALOOPER_POLL_WAKE = -1,
    ALOOPER_POLL_CALLBACK = -2,
    ALOOPER_POLL_TIMEOUT = -3,
    ALOOPER_POLL_ERROR = -4
};

ALooper *ALooper_prepare(int opts);
void ALooper_acquire(ALooper *looper);
void ALooper_release(ALooper *looper);
int ALooper_pollOnce(int timeoutMillis, int *outFd, int *outEvents, void **outData);
void ALooper_wake(ALooper *looper);

typedef struct ASensorManager ASensorManager;
typedef struct ASensorEventQueue ASensorEventQueue;
typedef struct ASensor ASensor;
typedef const ASensor *ASensorRef;
typedef const ASensorRef *ASensorList;

typedef struct ASensorEvent
{
    int32_t version;
    int32_t sensor;
    int32_t type;
    int32_t reserved0;
    int64_t timestamp;
    float data[16];
    uint32_t flags;
    int32_t reserved1[3];
} ASensorEvent;

ASensorManager *ASensorManager_getInstance(void);
int ASensorManager_getSensorList(ASensorManager *manager, ASensorList *list);
ASensorEventQueue *ASensorManager_createEventQueue(ASensorManager *manager, ALooper *looper, int ident, ALooper_callbackFunc callback, void *data);
int ASensorManager_destroyEventQueue(ASensorManager *manager, ASensorEventQueue *queue);
int ASensorEventQueue_enableSensor(ASensorEventQueue *queue, const ASensor *sensor);
int ASensorEventQueue_disableSensor(ASensorEventQueue *queue, const ASensor *sensor);
int ASensorEventQueue_setEventRate(ASensorEventQueue *queue, const ASensor *sensor, int32_t usec);
intptr_t ASensorEventQueue_getEvents(ASensorEventQueue *queue, ASensorEvent *events, size_t count);
const char *ASensor_getName(const ASensor *sensor);
int ASensor_getType(const ASensor *sensor);
int ASensor_getMinDelay(const ASensor *sensor);

#endif /* fake_android_sensor_h_ */
