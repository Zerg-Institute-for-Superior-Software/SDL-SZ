/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#ifndef fake_NdkCameraManager_h_
#define fake_NdkCameraManager_h_

#include "NdkCameraDevice.h"

typedef struct ACameraManager ACameraManager;

typedef struct ACameraIdList
{
    int numCameras;
    const char **cameraIds;
} ACameraIdList;

typedef void (*ACameraManager_AvailabilityCallback)(void *context, const char *cameraId);

typedef struct ACameraManager_AvailabilityListener
{
    void *context;
    ACameraManager_AvailabilityCallback onCameraAvailable;
    ACameraManager_AvailabilityCallback onCameraUnavailable;
} ACameraManager_AvailabilityCallbacks;

#endif /* fake_NdkCameraManager_h_ */
