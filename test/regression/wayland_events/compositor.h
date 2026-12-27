/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A small Wayland compositor that runs in a thread of the test program.
 *
 * It handles the requests that keep a client going (surface configuration, frame
 * callbacks, buffer releases) and accepts all others. Input comes from the test,
 * which sends the events by name:
 *
 *     LockCompositor();
 *     SendEvent(FindObject("wl_pointer", 0), "motion", CompositorTime(), 10.0, 10.0);
 *     UnlockCompositor();
 *
 * Everything below the lock functions must be called with the lock held. SDL waits
 * for the compositor in many functions, so don't call it with the lock held.
 */
#ifndef compositor_h_
#define compositor_h_

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

typedef struct CompositorGlobal CompositorGlobal;

/* The size of the first output, "TEST-1" */
#define OUTPUT_WIDTH  1920
#define OUTPUT_HEIGHT 1080

/* Values of the "capabilities" event of wl_seat */
#define SEAT_POINTER  1u
#define SEAT_KEYBOARD 2u
#define SEAT_TOUCH    4u

/* Creates a compositor with an output, a shell and shared memory buffers. */
void StartCompositor(void);

/* Connects the next wl_display_connect() of this process to the compositor. */
void ConnectToCompositor(void);

/* Disconnects the client, if it's still there, and ends the thread. */
void StopCompositor(void);

/* Ends the connection the way a crash does. The client gets the events that were sent before. */
void DisconnectClient(void);

/* The lock is recursive. Unlocking sends the queued events. */
void LockCompositor(void);
void UnlockCompositor(void);

/* Adds an optional protocol. */
CompositorGlobal *AddGlobal(const struct wl_interface *interface, int version);
CompositorGlobal *AddSeat(const char *name, uint32_t capabilities, int version);
void RemoveGlobal(CompositorGlobal *global);

/* Adds another output. The width and height are those of the mode. */
CompositorGlobal *AddOutput(const char *name, int x, int y, int width, int height, int scale);

/* The client's objects of an interface, the oldest one is number 0. FindObject() ends the test if there is none. */
struct wl_resource *FindObject(const char *interface, int index);
int CountObjects(const char *interface);

/* The compositor's side of a client object. */
struct wl_resource *FindObjectByID(uint32_t id);

/* Creates an object for an event that introduces one. */
struct wl_resource *CreateServerObject(const struct wl_interface *interface, int version);

/* The ICC profile of all image descriptions, or -1 and 0 for none. The file still belongs to the caller. */
void SetICCProfile(int fd, uint32_t size);

/* Sends an event, with int32_t, uint32_t, double (for wl_fixed_t), const char *, struct wl_resource *,
 * struct wl_array * and int (for file descriptors) arguments. Does nothing if the object is too old for the event. */
void SendEvent(struct wl_resource *resource, const char *event, ...);

/* Lets the clients wait for their frame callbacks, or sends all those that are due. */
void HoldFrames(bool hold);

/* Model a compositor which coalesces fullscreen requests or suppresses redundant configures. */
void SkipNextFullscreenConfigure(void);

/* Calls a function for every request, before the compositor handles it. */
typedef void (*RequestHook)(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args);
void SetRequestHook(RequestHook hook);

/* The compositor confines or locks the pointer as soon as the client requests it, unless this is turned off. */
void SetPointerConstraints(bool enabled);

uint32_t NextSerial(void);

/* The time for events, in milliseconds */
uint32_t CompositorTime(void);

#endif /* compositor_h_ */
