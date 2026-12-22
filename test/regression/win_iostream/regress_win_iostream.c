/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"

#include <winioctl.h>

/* The most that WriteFile() accepts in one call. A volume that is almost full can do this. */
static DWORD write_limit = 0xFFFFFFFF;

static BOOL WINAPI WriteFileWithLimit(HANDLE file, LPCVOID buffer, DWORD size, LPDWORD written, LPOVERLAPPED overlapped)
{
    return WriteFile(file, buffer, SDL_min(size, write_limit), written, overlapped);
}

#define WriteFile WriteFileWithLimit
#include "io/SDL_iostream.c"
#undef WriteFile

#include "regression.h"

/* Every case has its own file, because ctest can run them at the same time */
static char test_file[64];
#define TEST_FILE test_file

static void FillPattern(Uint8 *data, size_t size)
{
    size_t i;

    for (i = 0; i < size; ++i) {
        data[i] = (Uint8)(i * 7 + i / 256);
    }
}

/* Creates a pipe with one end that doesn't block, like SDL_CreateProcess() does. That end belongs to the returned stream. */
static SDL_IOStream *OpenPipe(const char *mode, HANDLE *other_end)
{
    const bool writing = (*mode == 'w');
    DWORD pipe_mode = PIPE_NOWAIT;
    HANDLE read_end, write_end;
    SDL_IOStream *io;

    REQUIRE(CreatePipe(&read_end, &write_end, NULL, 4096));
    REQUIRE(SetNamedPipeHandleState(writing ? write_end : read_end, &pipe_mode, NULL, NULL));
    io = SDL_IOFromHandle(writing ? write_end : read_end, mode, true);
    REQUIRE(io != NULL);
    *other_end = writing ? read_end : write_end;
    return io;
}

/* Takes everything out of a pipe that is in it now. */
static size_t DrainPipe(HANDLE read_end, Uint8 *buffer, size_t size)
{
    DWORD available = 0;
    DWORD amount = 0;

    if (PeekNamedPipe(read_end, NULL, 0, NULL, &available, NULL) && available > 0) {
        REQUIRE(available <= size);
        REQUIRE(ReadFile(read_end, buffer, available, &amount, NULL));
    }
    return amount;
}

static void pipe_small_writes(void)
{
    static const size_t sizes[] = { 1, 16, 100, 1023, 1024, 3000 };
    static Uint8 data[20000];
    static Uint8 received[sizeof(data)];
    int i;

    FillPattern(data, sizeof(data));
    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        HANDLE read_end;
        SDL_IOStream *io = OpenPipe("wb", &read_end);
        size_t written = 0;
        size_t length = 0;
        int times_full = 0;

        printf("writing %d bytes at a time\n", (int)sizes[i]);
        while (written < sizeof(data)) {
            const size_t size = SDL_min(sizes[i], sizeof(data) - written);
            const size_t amount = SDL_WriteIO(io, data + written, size);

            written += amount;
            if (amount < size) {
                const size_t drained = DrainPipe(read_end, received + length, sizeof(received) - length);

                CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_NOT_READY);
                REQUIRE(drained > 0); /* it was full */
                length += drained;
                ++times_full;
            }
        }
        CHECK(times_full > 0);
        CHECK(SDL_CloseIO(io));

        length += DrainPipe(read_end, received + length, sizeof(received) - length);
        CHECK_INT(length, sizeof(data));
        CHECK(SDL_memcmp(received, data, length) == 0);
        CloseHandle(read_end);
    }
}

static void pipe_record_reads(void)
{
    static const size_t last_sizes[] = { 16, 2000 };
    Uint8 data[100];
    Uint8 buffer[2100];
    int i;

    FillPattern(data, sizeof(data));
    for (i = 0; i < SDL_arraysize(last_sizes); ++i) {
        HANDLE write_end;
        SDL_IOStream *io = OpenPipe("rb", &write_end);
        DWORD written = 0;

        printf("the last read asks for %d bytes\n", (int)last_sizes[i]);
        REQUIRE(WriteFile(write_end, data, 5, &written, NULL) && written == 5);
        CHECK_INT(SDL_ReadIO(io, buffer, last_sizes[i]), 5);
        CHECK(SDL_GetIOStatus(io) != SDL_IO_STATUS_EOF); /* the other end is still open */

        REQUIRE(WriteFile(write_end, data, 40, &written, NULL) && written == 40);
        CHECK_INT(SDL_ReadIO(io, buffer, 16), 16);
        CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_READY);
        CHECK_INT(SDL_ReadIO(io, buffer + 16, 16), 16);
        CHECK_INT(SDL_ReadIO(io, buffer + 32, last_sizes[i]), 8);
        CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_NOT_READY);
        CHECK(SDL_memcmp(buffer, data, 40) == 0);
        CHECK_INT(SDL_ReadIO(io, buffer, 16), 0);
        CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_NOT_READY);

        /* The rest comes in later, and then the other end closes the pipe */
        REQUIRE(WriteFile(write_end, data + 40, 60, &written, NULL) && written == 60);
        CloseHandle(write_end);
        CHECK_INT(SDL_ReadIO(io, buffer + 40, 50), 50);
        CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_READY);
        CHECK_INT(SDL_ReadIO(io, buffer + 90, last_sizes[i]), 10);
        CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_EOF);
        CHECK(SDL_memcmp(buffer + 40, data + 40, 60) == 0);
        CHECK_INT(SDL_ReadIO(io, buffer, 16), 0);
        CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_EOF);
        CHECK(SDL_CloseIO(io));
    }
}

/* A write doesn't change what comes in from the other side */
static void pipe_write_after_read(void)
{
    static const size_t write_sizes[] = { 5, 2000 };
    static Uint8 data[2000];
    static Uint8 buffer[3000];
    char name[64];
    int i;

    FillPattern(data, sizeof(data));
    SDL_snprintf(name, sizeof(name), "\\\\.\\pipe\\regress_win_iostream_%lu", (unsigned long)GetCurrentProcessId());
    for (i = 0; i < SDL_arraysize(write_sizes); ++i) {
        HANDLE server = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, NULL);
        SDL_IOStream *io;
        DWORD amount = 0;

        REQUIRE(server != INVALID_HANDLE_VALUE);
        io = SDL_IOFromFile(name, "r+b");
        REQUIRE(io != NULL);

        printf("writing %d bytes\n", (int)write_sizes[i]);
        REQUIRE(WriteFile(server, data, 100, &amount, NULL) && amount == 100);
        CHECK_INT(SDL_ReadIO(io, buffer, 10), 10);
        REQUIRE(WriteFile(server, data + 100, 100, &amount, NULL) && amount == 100);

        CHECK_INT(SDL_WriteIO(io, data, write_sizes[i]), write_sizes[i]);
        CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_READY);

        CHECK_INT(SDL_ReadIO(io, buffer + 10, 90), 90);
        CHECK(SDL_memcmp(buffer, data, 100) == 0);
        CHECK_INT(SDL_WriteIO(io, data, 1), 1);
        if (regression_failures == 0) { /* or this would block */
            CHECK_INT(SDL_ReadIO(io, buffer + 100, 100), 100);
            CHECK(SDL_memcmp(buffer, data, 200) == 0);
        }

        /* The other side got both writes */
        CHECK_INT(DrainPipe(server, buffer, sizeof(buffer)), write_sizes[i] + 1);
        CHECK(SDL_memcmp(buffer, data, write_sizes[i]) == 0);
        CHECK_INT(buffer[write_sizes[i]], data[0]);
        CHECK(SDL_CloseIO(io));
        CloseHandle(server);
    }
}

static void disk_short_writes(void)
{
    static Uint8 data[5000];
    SDL_IOStream *io;
    Uint8 *contents;
    size_t size = 0;
    size_t i;

    FillPattern(data, sizeof(data));
    io = SDL_IOFromFile(TEST_FILE, "wb");
    REQUIRE(io != NULL);

    write_limit = 300;
    for (i = 0; i < sizeof(data) / 2; i += 10) {
        CHECK_INT(SDL_WriteIO(io, data + i, 10), 10);
    }
    CHECK(SDL_FlushIO(io));

    /* The data that isn't on the disk yet stays in the buffer */
    CHECK_INT(SDL_WriteIO(io, data + i, 1000), 1000);
    i += 1000;
    write_limit = 0;
    CHECK(!SDL_FlushIO(io));
    CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_ERROR);
    write_limit = 0xFFFFFFFF;

    CHECK_INT(SDL_WriteIO(io, data + i, sizeof(data) - i), sizeof(data) - i);
    CHECK(SDL_CloseIO(io));

    contents = (Uint8 *)SDL_LoadFile(TEST_FILE, &size);
    CHECK_INT(size, sizeof(data));
    CHECK(contents && SDL_memcmp(contents, data, SDL_min(size, sizeof(data))) == 0);
    SDL_free(contents);

    /* A full disk */
    io = SDL_IOFromFile(TEST_FILE, "wb");
    REQUIRE(io != NULL);
    CHECK_INT(SDL_WriteIO(io, data, 10), 10);
    write_limit = 0;
    CHECK(!SDL_CloseIO(io));
    write_limit = 0xFFFFFFFF;

    CHECK(SDL_RemovePath(TEST_FILE));
}

static bool AccessFileAt(DWORD access, Sint64 offset, void *buffer, DWORD size)
{
    HANDLE file = CreateFileA(TEST_FILE, access, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER position;
    DWORD amount = 0;

    position.QuadPart = offset;
    REQUIRE(file != INVALID_HANDLE_VALUE);
    REQUIRE(SetFilePointerEx(file, position, NULL, FILE_BEGIN));
    if (access == GENERIC_READ) {
        REQUIRE(ReadFile(file, buffer, size, &amount, NULL));
    } else {
        REQUIRE(WriteFile(file, buffer, size, &amount, NULL));
    }
    CloseHandle(file);
    return amount == size;
}

static void write_after_read_far(void)
{
    static const Sint64 offsets[] = {
        0,
        SDL_SINT64_C(0x7FFFFF00),  /* the read-ahead crosses 2 GiB */
        SDL_SINT64_C(0xFFFFFF00),  /* the read-ahead crosses 4 GiB */
        SDL_SINT64_C(0x100000000),
        SDL_SINT64_C(0x140000000)
    };
    static Uint8 data[3000];
    static Uint8 expected[3000];
    static Uint8 contents[3000];
    LARGE_INTEGER file_size;
    HANDLE file;
    DWORD size;
    bool sparse;
    int i;

    /* A sparse file doesn't need the space */
    file = CreateFileA(TEST_FILE, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    file_size.QuadPart = SDL_SINT64_C(0x140010000);
    sparse = DeviceIoControl(file, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &size, NULL) &&
             SetFilePointerEx(file, file_size, NULL, FILE_BEGIN) &&
             SetEndOfFile(file);
    CloseHandle(file);
    if (!sparse) {
        SDL_RemovePath(TEST_FILE);
        SKIP("the file system doesn't have sparse files");
    }

    FillPattern(data, sizeof(data));
    for (i = 0; i < SDL_arraysize(offsets); ++i) {
        SDL_IOStream *io;

        printf("writing at 0x%llx\n", (unsigned long long)offsets[i]);
        REQUIRE(AccessFileAt(GENERIC_WRITE, offsets[i], data, sizeof(data)));

        io = SDL_IOFromFile(TEST_FILE, "r+b");
        REQUIRE(io != NULL);
        CHECK_INT(SDL_SeekIO(io, offsets[i], SDL_IO_SEEK_SET), offsets[i]);
        CHECK_INT(SDL_ReadIO(io, contents, 4), 4);
        CHECK(SDL_memcmp(contents, data, 4) == 0);
        CHECK_INT(SDL_WriteIO(io, "PATCH", 5), 5);
        CHECK_INT(SDL_TellIO(io), offsets[i] + 9);
        CHECK(SDL_CloseIO(io));

        SDL_memcpy(expected, data, sizeof(data));
        SDL_memcpy(expected + 4, "PATCH", 5);
        REQUIRE(AccessFileAt(GENERIC_READ, offsets[i], contents, sizeof(contents)));
        CHECK(SDL_memcmp(contents, expected, sizeof(expected)) == 0);
    }
    CHECK(SDL_RemovePath(TEST_FILE));
}

static int num_assertions;

static SDL_AssertState SDLCALL CountAssertion(const SDL_AssertData *data, void *userdata)
{
    ++num_assertions;
    return SDL_ASSERTION_IGNORE;
}

/* The generic backend for async I/O uses an SDL_IOStream. */
static void async_read_at_end(void)
{
    static const struct { Uint64 offset, size, expected; } reads[] = {
        { 0, 10, 10 },
        { 0, 11, 10 },
        { 0, 4096, 10 },
        { 5, 100, 5 },
        { 10, 100, 0 }
    };
    static Uint8 buffer[4096];
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    int i;

    SDL_SetAssertionHandler(CountAssertion, NULL);
    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    queue = SDL_CreateAsyncIOQueue();
    file = SDL_AsyncIOFromFile(TEST_FILE, "r");
    REQUIRE(queue && file);

    for (i = 0; i < SDL_arraysize(reads); ++i) {
        printf("reading %d bytes at %d\n", (int)reads[i].size, (int)reads[i].offset);
        REQUIRE(SDL_ReadAsyncIO(file, buffer, reads[i].offset, reads[i].size, queue, NULL));
        while (!SDL_WaitAsyncIOResult(queue, &outcome, -1)) {
        }
        CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
        CHECK_INT(outcome.bytes_transferred, reads[i].expected);
    }
    CHECK_INT(num_assertions, 0);

    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    SDL_DestroyAsyncIOQueue(queue);
    SDL_Quit();
    CHECK(SDL_RemovePath(TEST_FILE));
}

static const RegressionCase cases[] = {
    { "pipe_small_writes", pipe_small_writes },
    { "pipe_record_reads", pipe_record_reads },
    { "pipe_write_after_read", pipe_write_after_read },
    { "disk_short_writes", disk_short_writes },
    { "async_read_at_end", async_read_at_end },
    { "write_after_read_far", write_after_read_far },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_snprintf(test_file, sizeof(test_file), "regress_win_iostream_%s.tmp", (argc > 1) ? argv[1] : "all");
    return RunRegressionCases(argc, argv, cases);
}
