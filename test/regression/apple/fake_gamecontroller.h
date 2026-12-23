/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Controllers that the test can connect and disconnect, and their motors */
#ifndef fake_gamecontroller_h_
#define fake_gamecontroller_h_

#include <CoreHaptics/CoreHaptics.h>
#include <GameController/GameController.h>

typedef enum
{
    FAKE_MOTOR_LEFT_HANDLE,
    FAKE_MOTOR_RIGHT_HANDLE,
    FAKE_MOTOR_LEFT_TRIGGER,
    FAKE_MOTOR_RIGHT_TRIGGER,
    NUM_FAKE_MOTORS
} FakeMotor;

/* What the motors of the last controller do now, 0 to 1 */
extern float fake_motors[NUM_FAKE_MOTORS];

/* The number of haptic engines that were started and not stopped */
extern int fake_running_engines;

/* These send the notification of the system */
extern GCController *FakeGC_ConnectGamepad(BOOL has_trigger_motors);
extern GCController *FakeGC_ConnectSiriRemote(void);
extern void FakeGC_Disconnect(GCController *controller);

#endif /* fake_gamecontroller_h_ */
