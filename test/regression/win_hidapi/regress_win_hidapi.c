/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Windows backend of HIDAPI. It's compiled into this file, so that a pipe can take the place of the device. */
#include "hidapi/SDL_hidapi.c"

#include "regression.h"

#define REPORT_SIZE 8

/* The other end of the pipe, which plays the device */
static HANDLE device_end;

/* An unbuffered pipe, so each write waits until the other end reads it, like for a device that is busy */
static PLATFORM_hid_device *OpenPipeDevice(void)
{
    char name[64];
    PLATFORM_hid_device *device = PLATFORM_new_hid_device();

    REQUIRE(device != NULL);
    SDL_snprintf(name, sizeof(name), "\\\\.\\pipe\\SDL_regress_win_hidapi_%lu", (unsigned long)GetCurrentProcessId());
    device_end = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                  PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1, 0, 0, 0, NULL);
    REQUIRE(device_end != INVALID_HANDLE_VALUE);
    device->device_handle = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    REQUIRE(device->device_handle != INVALID_HANDLE_VALUE);
    device->output_report_length = REPORT_SIZE;
    device->input_report_length = REPORT_SIZE;
    device->read_buf = (char *)SDL_calloc(1, REPORT_SIZE);
    REQUIRE(device->read_buf != NULL);
    return device;
}

static void ClosePipeDevice(PLATFORM_hid_device *device)
{
    PLATFORM_hid_close(device);
    CloseHandle(device_end);
}

/* A read or write of the device, which is done as soon as the other side is ready for it */
typedef struct DeviceTransfer
{
    OVERLAPPED overlapped;
    unsigned char report[REPORT_SIZE];
} DeviceTransfer;

static void StartTransfer(DeviceTransfer *transfer, const unsigned char *report)
{
    BOOL result;

    SDL_zerop(transfer);
    transfer->overlapped.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    REQUIRE(transfer->overlapped.hEvent != NULL);
    if (report) {
        SDL_memcpy(transfer->report, report, REPORT_SIZE);
        result = WriteFile(device_end, transfer->report, REPORT_SIZE, NULL, &transfer->overlapped);
    } else {
        result = ReadFile(device_end, transfer->report, REPORT_SIZE, NULL, &transfer->overlapped);
    }
    REQUIRE(result || GetLastError() == ERROR_IO_PENDING);
}

/* Returns how many bytes were transferred, or -1 if the other side didn't do anything */
static int FinishTransfer(DeviceTransfer *transfer)
{
    DWORD size = 0;
    BOOL result;

    if (WaitForSingleObject(transfer->overlapped.hEvent, 0) != WAIT_OBJECT_0) {
        CancelIoEx(device_end, &transfer->overlapped);
    }
    result = GetOverlappedResult(device_end, &transfer->overlapped, &size, TRUE);
    CloseHandle(transfer->overlapped.hEvent);
    return result ? (int)size : -1;
}

/* The device waits for a report, and the app writes one */
static void CheckWrite(PLATFORM_hid_device *device, const unsigned char *report, size_t size)
{
    unsigned char expected[REPORT_SIZE] = { 0 };
    DeviceTransfer transfer;

    SDL_memcpy(expected, report, size);
    StartTransfer(&transfer, NULL);
    CHECK_INT(PLATFORM_hid_write(device, report, size), REPORT_SIZE);
    CHECK_INT(FinishTransfer(&transfer), REPORT_SIZE);
    CHECK(SDL_memcmp(transfer.report, expected, REPORT_SIZE) == 0);
}

static void write_after_timeout(void)
{
    static const unsigned char lost_report[REPORT_SIZE] = { 1, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA };
    static const unsigned char report[REPORT_SIZE] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    static const unsigned char other_report[REPORT_SIZE] = { 2, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB };
    static const unsigned char input_report[REPORT_SIZE] = { 3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC };
    unsigned char input[REPORT_SIZE];
    DeviceTransfer transfer;
    PLATFORM_hid_device *device = OpenPipeDevice();

    CheckWrite(device, report, REPORT_SIZE);
    CheckWrite(device, report, 3);

    /* SDL usually waits for input at the same time */
    CHECK_INT(PLATFORM_hid_read_timeout(device, input, sizeof(input), 0), 0);

    /* The device doesn't take this one, so it never gets it. The short report goes through a buffer of SDL. */
    CHECK_INT(PLATFORM_hid_write(device, lost_report, REPORT_SIZE), -1);
    CheckWrite(device, report, REPORT_SIZE);
    CHECK_INT(PLATFORM_hid_write(device, lost_report, 2), -1);
    CheckWrite(device, other_report, 3);
    CheckWrite(device, report, REPORT_SIZE);

    /* The input has to be unaffected by that */
    StartTransfer(&transfer, input_report);
    SDL_zeroa(input);
    CHECK_INT(PLATFORM_hid_read_timeout(device, input, sizeof(input), 1000), REPORT_SIZE);
    CHECK_INT(FinishTransfer(&transfer), REPORT_SIZE);
    CHECK(SDL_memcmp(input, input_report, REPORT_SIZE) == 0);

    ClosePipeDevice(device);
}

static const RegressionCase cases[] = {
    { "write_after_timeout", write_after_timeout },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
