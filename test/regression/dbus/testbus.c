/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "testbus.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

bool StartTestBus(void)
{
    char address_option[64], fd_option[32];
    char address[256];
    size_t length = 0;
    ssize_t bytes;
    int fds[2];
    pid_t pid;

    /* An abstract socket leaves no file behind */
    snprintf(address_option, sizeof(address_option), "--address=unix:abstract=sdl-regression-%d", (int)getpid());
    if (pipe(fds) != 0) {
        return false;
    }
    snprintf(fd_option, sizeof(fd_option), "--print-address=%d", fds[1]);

    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        close(fds[0]);
        execlp("dbus-daemon", "dbus-daemon", "--config-file=" TEST_DIR "/testbus.conf", "--nofork", "--nopidfile", address_option, fd_option, (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    if (pid < 0) {
        close(fds[0]);
        return false;
    }

    /* The daemon prints the address when it is ready */
    while (length < sizeof(address) - 1 && (bytes = read(fds[0], &address[length], sizeof(address) - 1 - length)) > 0) {
        length += (size_t)bytes;
        if (memchr(address, '\n', length)) {
            break;
        }
    }
    close(fds[0]);
    address[length] = '\0';
    address[strcspn(address, "\n")] = '\0';
    if (!address[0]) {
        waitpid(pid, NULL, 0);
        return false;
    }

    setenv("DBUS_SESSION_BUS_ADDRESS", address, 1);
    setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=" TEST_DIR "/none", 1);
    return dbus_threads_init_default();
}

DBusConnection *ConnectToTestBus(void)
{
    DBusConnection *connection = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);

    if (connection) {
        dbus_connection_set_exit_on_disconnect(connection, FALSE);
    }
    return connection;
}

static DBusConnection *service;
static TestServiceHandler service_handler;
static pthread_t service_thread;
static SDL_AtomicInt service_quit;
static void *service_signal;

static void *ServiceThread(void *data)
{
    (void)data;
    while (!SDL_GetAtomicInt(&service_quit)) {
        DBusMessage *msg = (DBusMessage *)SDL_SetAtomicPointer(&service_signal, NULL);

        if (msg) {
            dbus_connection_send(service, msg, NULL);
            dbus_message_unref(msg);
        }
        dbus_connection_read_write(service, 5);
        while ((msg = dbus_connection_pop_message(service)) != NULL) {
            if (dbus_message_get_type(msg) == DBUS_MESSAGE_TYPE_METHOD_CALL && !service_handler(service, msg)) {
                DBusMessage *error = dbus_message_new_error(msg, DBUS_ERROR_UNKNOWN_METHOD, "Unknown method");
                dbus_connection_send(service, error, NULL);
                dbus_message_unref(error);
            }
            dbus_message_unref(msg);
        }
    }
    return NULL;
}

bool StartTestService(const char *name, TestServiceHandler handler)
{
    service = ConnectToTestBus();
    if (!service || dbus_bus_request_name(service, name, 0, NULL) != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
        return false;
    }
    service_handler = handler;
    SDL_SetAtomicInt(&service_quit, 0);
    return pthread_create(&service_thread, NULL, ServiceThread, NULL) == 0;
}

void StopTestService(void)
{
    SDL_SetAtomicInt(&service_quit, 1);
    pthread_join(service_thread, NULL);
    dbus_connection_close(service);
    dbus_connection_unref(service);
    service = NULL;
}

void SendTestServiceSignal(DBusMessage *signal)
{
    while (!SDL_CompareAndSwapAtomicPointer(&service_signal, NULL, signal)) {
        SDL_Delay(1);
    }
}
