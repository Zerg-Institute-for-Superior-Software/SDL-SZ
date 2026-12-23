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

/* A device with 8 bit axes. Windows only tells which collection each of them is in, and where it is in the report. */
typedef struct FakeCollection
{
    USAGE usage;
    UCHAR type;
    USHORT parent;
    USHORT num_children;
    USHORT first_child;  /* This is the last one in the descriptor */
    USHORT next_sibling;
} FakeCollection;

typedef struct FakeAxis
{
    USAGE usage;
    USHORT collection;
} FakeAxis;

#define USAGE_JOYSTICK  0x04
#define USAGE_POINTER   0x01
#define USAGE_COUNTED   0x3A
#define USAGE_X         0x30
#define USAGE_Y         0x31
#define USAGE_Z         0x32
#define USAGE_RX        0x33

#define PHYSICAL        0x00
#define APPLICATION     0x01
#define LOGICAL         0x02

/* The items of a report descriptor */
#define ITEM_APPLICATION    0x05, 0x01, 0x09, USAGE_JOYSTICK, 0xA1, APPLICATION
#define ITEM_REPORT_ID(id)  0x85, id
#define ITEM_LOGICAL        0x09, USAGE_COUNTED, 0xA1, LOGICAL
#define ITEM_PHYSICAL       0x09, USAGE_POINTER, 0xA1, PHYSICAL
#define ITEM_AXIS(usage)    0x09, usage, 0x15, 0x00, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02
#define ITEM_END            0xC0

static void CheckDescriptor(const FakeCollection *collections, int num_collections, const FakeAxis *axes, int num_axes, UCHAR report_id,
                            const unsigned char *expected, int expected_size)
{
    const size_t caps_size = num_axes * sizeof(hid_pp_cap);
    hidp_preparsed_data *data;
    hid_pp_link_collection_node *nodes;
    unsigned char descriptor[256];
    int i, size;

    data = (hidp_preparsed_data *)SDL_calloc(1, offsetof(hidp_preparsed_data, caps) + caps_size + num_collections * sizeof(*nodes));
    REQUIRE(data != NULL);
    SDL_memcpy(data->MagicKey, "HidP KDR", sizeof(data->MagicKey));
    data->UsagePage = 1;
    data->Usage = collections[0].usage;
    data->caps_info[HidP_Input].LastCap = data->caps_info[HidP_Input].NumberOfCaps = (USHORT)num_axes;
    data->caps_info[HidP_Input].ReportByteLength = (USHORT)(1 + num_axes);
    data->caps_info[HidP_Output].FirstCap = data->caps_info[HidP_Output].LastCap = (USHORT)num_axes;
    data->caps_info[HidP_Feature].FirstCap = data->caps_info[HidP_Feature].LastCap = (USHORT)num_axes;
    data->FirstByteOfLinkCollectionArray = (USHORT)caps_size;
    data->NumberLinkCollectionNodes = (USHORT)num_collections;

    for (i = 0; i < num_axes; ++i) {
        const FakeCollection *collection = &collections[axes[i].collection];
        hid_pp_cap *cap = &data->caps[i];

        cap->UsagePage = 1;
        cap->ReportID = report_id;
        cap->ReportSize = 8;
        cap->ReportCount = 1;
        cap->BytePosition = (USHORT)(1 + i);
        cap->BitCount = 8;
        cap->BitField = 2;
        cap->NextBytePosition = (USHORT)(2 + i);
        cap->LinkCollection = axes[i].collection;
        cap->LinkUsagePage = 1;
        cap->LinkUsage = collection->usage;
        cap->IsAbsolute = 1;
        cap->NotRange.Usage = cap->NotRange.Reserved1 = axes[i].usage;
        cap->NotRange.DataIndex = cap->NotRange.Reserved4 = (USHORT)i;
        cap->NotButton.LogicalMax = 127;
    }

    nodes = (hid_pp_link_collection_node *)((unsigned char *)data->caps + caps_size);
    for (i = 0; i < num_collections; ++i) {
        nodes[i].LinkUsagePage = 1;
        nodes[i].LinkUsage = collections[i].usage;
        nodes[i].CollectionType = collections[i].type;
        nodes[i].Parent = collections[i].parent;
        nodes[i].NumberOfChildren = collections[i].num_children;
        nodes[i].FirstChild = collections[i].first_child;
        nodes[i].NextSibling = collections[i].next_sibling;
    }

    size = hid_winapi_descriptor_reconstruct_pp_data(data, descriptor, sizeof(descriptor));
    CHECK_INT(size, expected_size);
    if (size != expected_size || SDL_memcmp(descriptor, expected, expected_size) != 0) {
        CHECK(!"the descriptor is right");
        for (i = 0; i < size; ++i) {
            printf(" %02X", descriptor[i]);
        }
        printf("\n");
    }
    SDL_free(data);
}

/* The order of the axes and collections can only be found with the positions of the axes in the inner collections */
static void descriptor_nested_collections(void)
{
#define CHECK_DESCRIPTOR(collections, axes, report_id, expected) \
    CheckDescriptor(collections, SDL_arraysize(collections), axes, SDL_arraysize(axes), report_id, expected, sizeof(expected))
    {
        static const FakeCollection collections[] = {
            { USAGE_JOYSTICK, APPLICATION, 0, 1, 1, 0 },
            { USAGE_COUNTED, LOGICAL, 0, 0, 0, 0 }
        };
        static const FakeAxis axes[] = { { USAGE_X, 0 }, { USAGE_Y, 1 }, { USAGE_Z, 0 } };
        static const unsigned char expected[] = {
            ITEM_APPLICATION, ITEM_AXIS(USAGE_X), ITEM_LOGICAL, ITEM_AXIS(USAGE_Y), ITEM_END, ITEM_AXIS(USAGE_Z), ITEM_END
        };
        CHECK_DESCRIPTOR(collections, axes, 0, expected);
    }
    {
        static const FakeCollection collections[] = {
            { USAGE_JOYSTICK, APPLICATION, 0, 1, 1, 0 },
            { USAGE_COUNTED, LOGICAL, 0, 1, 2, 0 },
            { USAGE_POINTER, PHYSICAL, 1, 0, 0, 0 }
        };
        static const FakeAxis outer_axis_first[] = { { USAGE_X, 0 }, { USAGE_Y, 2 } };
        static const unsigned char expected_first[] = {
            ITEM_APPLICATION, ITEM_AXIS(USAGE_X), ITEM_LOGICAL, ITEM_PHYSICAL, ITEM_AXIS(USAGE_Y), ITEM_END, ITEM_END, ITEM_END
        };
        static const FakeAxis outer_axis_last[] = { { USAGE_Y, 2 }, { USAGE_X, 0 } };
        static const unsigned char expected_last[] = {
            ITEM_APPLICATION, ITEM_LOGICAL, ITEM_PHYSICAL, ITEM_AXIS(USAGE_Y), ITEM_END, ITEM_END, ITEM_AXIS(USAGE_X), ITEM_END
        };
        static const FakeAxis three_axes[] = { { USAGE_X, 0 }, { USAGE_Z, 1 }, { USAGE_Y, 2 } };
        static const unsigned char expected_three[] = {
            ITEM_APPLICATION, ITEM_REPORT_ID(1), ITEM_AXIS(USAGE_X), ITEM_LOGICAL, ITEM_AXIS(USAGE_Z), ITEM_PHYSICAL, ITEM_AXIS(USAGE_Y),
            ITEM_END, ITEM_END, ITEM_END
        };
        CHECK_DESCRIPTOR(collections, outer_axis_first, 0, expected_first);
        CHECK_DESCRIPTOR(collections, outer_axis_last, 0, expected_last);
        CHECK_DESCRIPTOR(collections, three_axes, 1, expected_three);
    }
    {
        static const FakeCollection collections[] = {
            { USAGE_JOYSTICK, APPLICATION, 0, 2, 3, 0 },
            { USAGE_COUNTED, LOGICAL, 0, 1, 2, 0 },
            { USAGE_POINTER, PHYSICAL, 1, 0, 0, 0 },
            { USAGE_COUNTED, LOGICAL, 0, 1, 4, 1 },
            { USAGE_POINTER, PHYSICAL, 3, 0, 0, 0 }
        };
        static const FakeAxis axes[] = { { USAGE_X, 0 }, { USAGE_Y, 2 }, { USAGE_RX, 0 }, { USAGE_Z, 4 } };
        static const unsigned char expected[] = {
            ITEM_APPLICATION, ITEM_REPORT_ID(5), ITEM_AXIS(USAGE_X),
            ITEM_LOGICAL, ITEM_PHYSICAL, ITEM_AXIS(USAGE_Y), ITEM_END, ITEM_END, ITEM_AXIS(USAGE_RX),
            ITEM_LOGICAL, ITEM_PHYSICAL, ITEM_AXIS(USAGE_Z), ITEM_END, ITEM_END, ITEM_END
        };
        CHECK_DESCRIPTOR(collections, axes, 5, expected);
    }
#undef CHECK_DESCRIPTOR
}

static const RegressionCase cases[] = {
    { "write_after_timeout", write_after_timeout },
    { "descriptor_nested_collections", descriptor_nested_collections },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
