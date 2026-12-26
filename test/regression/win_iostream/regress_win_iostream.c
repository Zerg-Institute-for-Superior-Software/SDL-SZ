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

/* A file that is too large for a test. Nothing accesses the memory, so an address range without memory is enough. */
static struct
{
    HANDLE handle;
    const Uint8 *memory;
    Uint64 position;
    Uint64 size;
    DWORD error; /* what happens at the end, or 0 */
    bool wrong_address;
} huge_file;

static BOOL AccessHugeFile(const void *buffer, DWORD size, LPDWORD amount)
{
    if (buffer != huge_file.memory + huge_file.position) {
        huge_file.wrong_address = true;
    }
    *amount = (DWORD)SDL_min(size, huge_file.size - huge_file.position);
    huge_file.position += *amount;
    if (size > 0 && *amount == 0 && huge_file.error) {
        SetLastError(huge_file.error);
        return FALSE;
    }
    return TRUE;
}

static BOOL WINAPI WriteFileWithLimit(HANDLE file, LPCVOID buffer, DWORD size, LPDWORD written, LPOVERLAPPED overlapped)
{
    if (huge_file.handle && file == huge_file.handle) {
        return AccessHugeFile(buffer, size, written);
    }
    return WriteFile(file, buffer, SDL_min(size, write_limit), written, overlapped);
}

static BOOL WINAPI ReadFileOrHugeFile(HANDLE file, LPVOID buffer, DWORD size, LPDWORD amount, LPOVERLAPPED overlapped)
{
    if (huge_file.handle && file == huge_file.handle) {
        return AccessHugeFile(buffer, size, amount);
    }
    return ReadFile(file, buffer, size, amount, overlapped);
}

static bool lost_volume;

static BOOL WINAPI GetFileSizeOrFail(HANDLE file, PLARGE_INTEGER size)
{
    if (lost_volume) {
        SetLastError(ERROR_FILE_INVALID);
        return FALSE;
    }
    return GetFileSizeEx(file, size);
}

static int num_flushes;
static DWORD flush_error;

static BOOL WINAPI FlushFileBuffersOrFail(HANDLE file)
{
    ++num_flushes;
    if (flush_error) {
        SetLastError(flush_error);
        return FALSE;
    }
    return FlushFileBuffers(file);
}

#define ReadFile         ReadFileOrHugeFile
#define WriteFile        WriteFileWithLimit
#define GetFileSizeEx    GetFileSizeOrFail
#define FlushFileBuffers FlushFileBuffersOrFail
#include "io/SDL_iostream.c"
#undef ReadFile
#undef WriteFile
#undef GetFileSizeEx
#undef FlushFileBuffers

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

static void CheckHugeTransfer(SDL_IOStream *io, bool writing, Uint64 request, Uint64 file_size, DWORD error, SDL_IOStatus expected_status)
{
    size_t result;

    huge_file.position = 0;
    huge_file.size = file_size;
    huge_file.error = error;
    huge_file.wrong_address = false;
    printf("%s 0x%llx bytes, 0x%llx possible\n", writing ? "writing" : "reading", (unsigned long long)request, (unsigned long long)file_size);
    if (writing) {
        result = SDL_WriteIO(io, huge_file.memory, (size_t)request);
    } else {
        result = SDL_ReadIO(io, (void *)huge_file.memory, (size_t)request);
    }
    CHECK_INT(result, SDL_min(request, file_size));
    CHECK_INT(huge_file.position, result);
    CHECK_INT(SDL_GetIOStatus(io), expected_status);
    CHECK(!huge_file.wrong_address);
}

static void huge_transfers(void)
{
    static const Uint64 sizes[] = {
        SDL_UINT64_C(0x10000),
        SDL_UINT64_C(0xFFFFFFFF),
        SDL_UINT64_C(0x100000000),
        SDL_UINT64_C(0x100001388),
        SDL_UINT64_C(0x200000000)
    };
    SDL_IOStream *io;
    void *memory;
    int i;

    if (sizeof(size_t) < 8) {
        SKIP("needs a 64-bit address space");
    }

    memory = VirtualAlloc(NULL, (size_t)sizes[SDL_arraysize(sizes) - 1], MEM_RESERVE, PAGE_NOACCESS);
    io = SDL_IOFromFile(TEST_FILE, "w+b");
    REQUIRE(memory && io);
    huge_file.memory = (const Uint8 *)memory;
    huge_file.handle = (HANDLE)SDL_GetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, NULL);
    REQUIRE(huge_file.handle != NULL);

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        CheckHugeTransfer(io, true, sizes[i], sizes[i], 0, SDL_IO_STATUS_READY);
        CheckHugeTransfer(io, true, sizes[i], sizes[i] - 5000, 0, SDL_IO_STATUS_NOT_READY);
        CheckHugeTransfer(io, false, sizes[i], sizes[i], 0, SDL_IO_STATUS_READY);
        CheckHugeTransfer(io, false, sizes[i], sizes[i] - 5000, 0, SDL_IO_STATUS_EOF);
    }
    CheckHugeTransfer(io, true, SDL_UINT64_C(0x100001388), SDL_UINT64_C(0x80000000), ERROR_DISK_FULL, SDL_IO_STATUS_ERROR);
    CheckHugeTransfer(io, false, SDL_UINT64_C(0x100001388), SDL_UINT64_C(0x80000000), ERROR_CRC, SDL_IO_STATUS_ERROR);

    huge_file.handle = NULL;
    CHECK(SDL_CloseIO(io));
    VirtualFree(memory, 0, MEM_RELEASE);
    CHECK(SDL_RemovePath(TEST_FILE));
}

static void unknown_size(void)
{
    SDL_IOStream *io;

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    io = SDL_IOFromFile(TEST_FILE, "rb");
    REQUIRE(io != NULL);
    CHECK_INT(SDL_GetIOSize(io), 10);

    lost_volume = true;
    SDL_ClearError();
    CHECK_INT(SDL_GetIOSize(io), -1);
    CHECK(*SDL_GetError() != '\0');
    lost_volume = false;

    CHECK(SDL_CloseIO(io));
    CHECK(SDL_RemovePath(TEST_FILE));
}

static void flush_nothing(void)
{
    SDL_IOStream *io;
    char buffer[4];

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    io = SDL_IOFromFile(TEST_FILE, "rb");
    REQUIRE(io != NULL);
    CHECK(SDL_FlushIO(io));
    CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_READY);
    CHECK_INT(SDL_ReadIO(io, buffer, 4), 4);
    CHECK(SDL_FlushIO(io));
    CHECK_INT(SDL_ReadIO(io, buffer, 4), 4);
    CHECK(SDL_memcmp(buffer, "4567", 4) == 0);
    CHECK(SDL_CloseIO(io));

    io = SDL_IOFromFile("NUL", "wb");
    REQUIRE(io != NULL);
    CHECK_INT(SDL_WriteIO(io, "0123456789", 10), 10);
    CHECK(SDL_FlushIO(io));
    CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_READY);
    flush_error = ERROR_INVALID_HANDLE; /* what a console returns */
    CHECK(SDL_FlushIO(io));
    flush_error = ERROR_IO_DEVICE;
    CHECK(!SDL_FlushIO(io));
    CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_ERROR);
    flush_error = 0;
    CHECK(SDL_CloseIO(io));

    /* Written data is still synced, and errors are reported */
    io = SDL_IOFromFile(TEST_FILE, "r+b");
    REQUIRE(io != NULL);
    CHECK_INT(SDL_WriteIO(io, "ABCD", 4), 4);
    num_flushes = 0;
    CHECK(SDL_FlushIO(io));
    CHECK_INT(num_flushes, 1);
    flush_error = ERROR_INVALID_FUNCTION;
    CHECK(!SDL_FlushIO(io));
    CHECK_INT(SDL_GetIOStatus(io), SDL_IO_STATUS_ERROR);
    flush_error = 0;
    CHECK(SDL_CloseIO(io));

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

static SDL_malloc_func orig_malloc;
static SDL_calloc_func orig_calloc;
static SDL_realloc_func orig_realloc;
static SDL_free_func orig_free;
static bool clobber_last_error_in_alloc;
static bool fail_next_alloc;

static void *SDLCALL ClobberMalloc(size_t size)
{
    if (clobber_last_error_in_alloc) {
        SetLastError(ERROR_SUCCESS);
    }
    if (fail_next_alloc) {
        fail_next_alloc = false;
        return NULL;
    }
    return orig_malloc(size);
}

static void *SDLCALL ClobberCalloc(size_t nmemb, size_t size)
{
    if (clobber_last_error_in_alloc) {
        SetLastError(ERROR_SUCCESS);
    }
    return orig_calloc(nmemb, size);
}

static void *SDLCALL ClobberRealloc(void *mem, size_t size)
{
    if (clobber_last_error_in_alloc) {
        SetLastError(ERROR_SUCCESS);
    }
    return orig_realloc(mem, size);
}

static void SDLCALL ClobberFree(void *mem)
{
    if (clobber_last_error_in_alloc) {
        SetLastError(ERROR_SUCCESS);
    }
    orig_free(mem);
}

/* windows_file_open() must preserve CreateFileW()'s GetLastError() across SDL_free/SetErrorMode/SDL_asprintf,
   and return cleanly on WIN_UTF8ToStringW() allocation failure. */
static void open_preserves_last_error(void)
{
    const char *missing_path = "regress_win_iostream_definitely_missing_file_98234.tmp";
    char expected_msg[512];
    char actual_msg[512];
    SDL_IOStream *io;

    SDL_RemovePath(missing_path);

    /* Capture expected formatted Win32 ERROR_FILE_NOT_FOUND message */
    SDL_ClearError();
    WIN_SetErrorFromHRESULT("Couldn't open regress_win_iostream_definitely_missing_file_98234.tmp", ERROR_FILE_NOT_FOUND);
    SDL_strlcpy(expected_msg, SDL_GetError(), sizeof(expected_msg));

    SDL_GetMemoryFunctions(&orig_malloc, &orig_calloc, &orig_realloc, &orig_free);
    REQUIRE(SDL_SetMemoryFunctions(ClobberMalloc, ClobberCalloc, ClobberRealloc, ClobberFree));

    /* 1. Clobber GetLastError() inside allocator hooks during SDL_free/SDL_asprintf */
    clobber_last_error_in_alloc = true;
    SDL_ClearError();
    io = SDL_IOFromFile(missing_path, "rb");
    clobber_last_error_in_alloc = false;
    CHECK(io == NULL);
    SDL_strlcpy(actual_msg, SDL_GetError(), sizeof(actual_msg));
    CHECK(SDL_strcmp(actual_msg, expected_msg) == 0);

    /* 2. OOM inside WIN_UTF8ToStringW() must not call CreateFileW(NULL, ...) or clobber Out of memory */
    SDL_ClearError();
    fail_next_alloc = true;
    io = SDL_IOFromFile(missing_path, "rb");
    fail_next_alloc = false;
    CHECK(io == NULL);
    CHECK(SDL_strstr(SDL_GetError(), "Out of memory") != NULL);

    REQUIRE(SDL_SetMemoryFunctions(orig_malloc, orig_calloc, orig_realloc, orig_free));
}

static void dynamic_mem_invalid_chunksize(void)
{
    SDL_IOStream *io = SDL_IOFromDynamicMem();
    REQUIRE(io != NULL);
    SDL_PropertiesID props = SDL_GetIOProperties(io);
    REQUIRE(props != 0);

    /* Negative or absurdly huge chunksize must fall back safely instead of overflowing */
    CHECK(SDL_SetNumberProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_CHUNKSIZE_NUMBER, -4096));
    CHECK_INT(SDL_WriteIO(io, "hello", 5), 5);
    CHECK(SDL_SetNumberProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_CHUNKSIZE_NUMBER, SDL_MAX_SINT64));
    CHECK_INT(SDL_WriteIO(io, " world", 6), 6);
    CHECK_INT(SDL_GetIOSize(io), 11);

    char buf[16];
    SDL_zeroa(buf);
    CHECK_INT(SDL_SeekIO(io, 0, SDL_IO_SEEK_SET), 0);
    CHECK_INT(SDL_ReadIO(io, buf, 11), 11);
    CHECK(SDL_memcmp(buf, "hello world", 11) == 0);
    CHECK(SDL_CloseIO(io));
}

static Sint64 SDLCALL HugeSizeIO(void *userdata)
{
    (void)userdata;
    return SDL_MAX_SINT64;
}

typedef struct FixedNotReadyState
{
    int calls;
} FixedNotReadyState;

static Sint64 SDLCALL FixedSixBytesSize(void *userdata)
{
    (void)userdata;
    return 6;
}

static size_t SDLCALL FixedNotReadyRead(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    FixedNotReadyState *st = (FixedNotReadyState *)userdata;
    st->calls++;
    if (st->calls == 1) {
        *status = SDL_IO_STATUS_NOT_READY;
        return 0;
    }
    if (st->calls == 2) {
        const size_t n = SDL_min(size, (size_t)6);
        SDL_memcpy(ptr, "123456", n);
        return n;
    }
    *status = SDL_IO_STATUS_NOT_READY;
    return 0;
}

static void dynamic_mem_chunksize_one_and_loadfile_error(void)
{
    /* 1. Dynamic mem with chunksize == 1 must grow cleanly without wraparound */
    SDL_IOStream *io = SDL_IOFromDynamicMem();
    REQUIRE(io != NULL);
    SDL_PropertiesID props = SDL_GetIOProperties(io);
    REQUIRE(props != 0);
    CHECK(SDL_SetNumberProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_CHUNKSIZE_NUMBER, 1));
    CHECK_INT(SDL_WriteIO(io, "abcdef", 6), 6);
    CHECK_INT(SDL_GetIOSize(io), 6);
    CHECK_INT(SDL_SeekIO(io, 0, SDL_IO_SEEK_SET), 0);
    char out[8];
    SDL_zeroa(out);
    CHECK_INT(SDL_ReadIO(io, out, 6), 6);
    CHECK(SDL_memcmp(out, "abcdef", 6) == 0);
    CHECK(SDL_CloseIO(io));

    /* 2. SDL_LoadFile_IO OOM/huge-size error must zero *datasize rather than leaving stale value */
    SDL_IOStreamInterface huge_iface;
    SDL_INIT_INTERFACE(&huge_iface);
    huge_iface.size = HugeSizeIO;
    SDL_IOStream *bad_io = SDL_OpenIO(&huge_iface, NULL);
    REQUIRE(bad_io != NULL);
    size_t datasize = 9999u;
    void *loaded = SDL_LoadFile_IO(bad_io, &datasize, true);
    CHECK(loaded == NULL);
    CHECK_INT(datasize, 0);

    /* 3. SDL_LoadFile_IO on fixed-size stream must terminate once size_total == size (not loop on NOT_READY) */
    FixedNotReadyState nr_state = { 0 };
    SDL_IOStreamInterface nr_iface;
    SDL_INIT_INTERFACE(&nr_iface);
    nr_iface.size = FixedSixBytesSize;
    nr_iface.read = FixedNotReadyRead;
    SDL_IOStream *nr_io = SDL_OpenIO(&nr_iface, &nr_state);
    REQUIRE(nr_io != NULL);
    datasize = 0;
    char *fixed_buf = (char *)SDL_LoadFile_IO(nr_io, &datasize, true);
    REQUIRE(fixed_buf != NULL);
    CHECK_INT(datasize, 6);
    CHECK(SDL_memcmp(fixed_buf, "123456", 6) == 0);
    CHECK_INT(fixed_buf[6], '\0');
    CHECK_INT(nr_state.calls, 2);
    SDL_free(fixed_buf);
}

static const RegressionCase cases[] = {
    { "pipe_small_writes", pipe_small_writes },
    { "pipe_record_reads", pipe_record_reads },
    { "pipe_write_after_read", pipe_write_after_read },
    { "disk_short_writes", disk_short_writes },
    { "async_read_at_end", async_read_at_end },
    { "write_after_read_far", write_after_read_far },
    { "huge_transfers", huge_transfers },
    { "unknown_size", unknown_size },
    { "flush_nothing", flush_nothing },
    { "open_preserves_last_error", open_preserves_last_error },
    { "dynamic_mem_invalid_chunksize", dynamic_mem_invalid_chunksize },
    { "dynamic_mem_chunksize_one_and_loadfile_error", dynamic_mem_chunksize_one_and_loadfile_error },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_snprintf(test_file, sizeof(test_file), "regress_win_iostream_%s.tmp", (argc > 1) ? argv[1] : "all");
    return RunRegressionCases(argc, argv, cases);
}
