/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A message bus that belongs to the test, so that it neither needs nor disturbs the session of the user */
#ifndef testbus_h_
#define testbus_h_

#include "SDL_internal.h"

#include <dbus/dbus.h>

/* Starts the bus and makes it the session bus of this process. It ends together with the process.
 * Call this before SDL uses D-Bus. Returns false if there is no dbus-daemon. */
extern bool StartTestBus(void);

/* Returns a new connection to the bus, for the program that SDL talks to. */
extern DBusConnection *ConnectToTestBus(void);

/* Handles a method call and sends the reply. Returns false if the method is unknown. */
typedef bool (*TestServiceHandler)(DBusConnection *service, DBusMessage *call);

/* Runs a service with this bus name in a thread of its own, because SDL waits for the replies to most of its calls.
 * There can be one service at a time. */
extern bool StartTestService(const char *name, TestServiceHandler handler);
extern void StopTestService(void);

/* Lets the service send a signal. This takes over the reference to the message. */
extern void SendTestServiceSignal(DBusMessage *signal);

#endif /* testbus_h_ */
