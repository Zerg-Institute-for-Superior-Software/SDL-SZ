
/**
 * Automated SDL_IOStream test.
 *
 * Original code written by Edgar Simo "bobbens"
 * Ported by Markus Kauppila (markus.kauppila@gmail.com)
 * Updated and extended for SDL_test by aschiffler at ferzkopp dot net
 *
 * Released under Public Domain.
 */

/* quiet windows compiler warnings */
#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <stdio.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"

/* ================= Test Case Implementation ================== */

static const char *IOStreamReadTestFilename = "iostrm_read";
static const char *IOStreamWriteTestFilename = "iostrm_write";
static const char *IOStreamAlphabetFilename = "iostrm_alphabet";

static const char IOStreamHelloWorldTestString[] = "Hello World!";
static const char IOStreamHelloWorldCompString[] = "Hello World!";
static const char IOStreamAlphabetString[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

/* Fixture */

static void SDLCALL IOStreamSetUp(void **arg)
{
    size_t fileLen;
    SDL_IOStream *handle;
    size_t writtenLen;
    bool result;

    /* Clean up from previous runs (if any); ignore errors */
    SDL_RemovePath(IOStreamReadTestFilename);
    SDL_RemovePath(IOStreamWriteTestFilename);
    SDL_RemovePath(IOStreamAlphabetFilename);

    /* Create a test file */
    handle = SDL_IOFromFile(IOStreamReadTestFilename, "w");
    SDLTest_AssertCheck(handle != NULL, "Verify creation of file '%s' returned non NULL handle", IOStreamReadTestFilename);
    if (handle == NULL) {
        return;
    }

    /* Write some known text into it */
    fileLen = SDL_strlen(IOStreamHelloWorldTestString);
    writtenLen = SDL_WriteIO(handle, IOStreamHelloWorldTestString, fileLen);
    SDLTest_AssertCheck(fileLen == writtenLen, "Verify number of written bytes, expected %i, got %i", (int)fileLen, (int)writtenLen);
    result = SDL_CloseIO(handle);
    SDLTest_AssertCheck(result == true, "Verify result from SDL_CloseIO, expected true, got %s", result ? "true" : "false");

    /* Create a second test file */
    handle = SDL_IOFromFile(IOStreamAlphabetFilename, "w");
    SDLTest_AssertCheck(handle != NULL, "Verify creation of file '%s' returned non NULL handle", IOStreamAlphabetFilename);
    if (handle == NULL) {
        return;
    }

    /* Write alphabet text into it */
    fileLen = SDL_strlen(IOStreamAlphabetString);
    writtenLen = SDL_WriteIO(handle, IOStreamAlphabetString, fileLen);
    SDLTest_AssertCheck(fileLen == writtenLen, "Verify number of written bytes, expected %i, got %i", (int)fileLen, (int)writtenLen);
    result = SDL_CloseIO(handle);
    SDLTest_AssertCheck(result == true, "Verify result from SDL_CloseIO, expected true, got %s", result ? "true" : "false");

    SDLTest_AssertPass("Creation of test file completed");
}

static void SDLCALL IOStreamTearDown(void *arg)
{
    int result;

    /* Remove the created files to clean up; ignore errors for write filename */
    result = remove(IOStreamReadTestFilename);
    SDLTest_AssertCheck(result == 0, "Verify result from remove(%s), expected 0, got %i", IOStreamReadTestFilename, result);
    (void)remove(IOStreamWriteTestFilename);
    result = remove(IOStreamAlphabetFilename);
    SDLTest_AssertCheck(result == 0, "Verify result from remove(%s), expected 0, got %i", IOStreamAlphabetFilename, result);

    SDLTest_AssertPass("Cleanup of test files completed");
}

/**
 * Makes sure parameters work properly. Local helper function.
 *
 * \sa SDL_SeekIO
 * \sa SDL_ReadIO
 */
static void testGenericIOStreamValidations(SDL_IOStream *rw, bool write)
{
    char buf[sizeof(IOStreamHelloWorldTestString)];
    Sint64 i;
    size_t s;
    int seekPos = SDLTest_RandomIntegerInRange(4, 8);

    /* Clear buffer */
    SDL_zeroa(buf);

    /* Set to start. */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test write */
    s = SDL_WriteIO(rw, IOStreamHelloWorldTestString, sizeof(IOStreamHelloWorldTestString) - 1);
    SDLTest_AssertPass("Call to SDL_WriteIO succeeded");
    if (write) {
        SDLTest_AssertCheck(s == sizeof(IOStreamHelloWorldTestString) - 1, "Verify result of writing with SDL_WriteIO, expected %i, got %i", (int)sizeof(IOStreamHelloWorldTestString) - 1, (int)s);
    } else {
        SDLTest_AssertCheck(s == 0, "Verify result of writing with SDL_WriteIO, expected: 0, got %i", (int)s);
    }

    /* Test seek to random position */
    i = SDL_SeekIO(rw, seekPos, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)seekPos, "Verify seek to %i with SDL_SeekIO (SDL_IO_SEEK_SET), expected %i, got %" SDL_PRIs64, seekPos, seekPos, i);

    /* Test seek back to start */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test read */
    s = SDL_ReadIO(rw, buf, sizeof(IOStreamHelloWorldTestString) - 1);
    SDLTest_AssertPass("Call to SDL_ReadIO succeeded");
    SDLTest_AssertCheck(
        s == (sizeof(IOStreamHelloWorldTestString) - 1),
        "Verify result from SDL_ReadIO, expected %i, got %i",
        (int)(sizeof(IOStreamHelloWorldTestString) - 1),
        (int)s);
    SDLTest_AssertCheck(
        SDL_memcmp(buf, IOStreamHelloWorldTestString, sizeof(IOStreamHelloWorldTestString) - 1) == 0,
        "Verify read bytes match expected string, expected '%s', got '%s'", IOStreamHelloWorldTestString, buf);

    /* Test seek back to start */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test printf */
    s = SDL_IOprintf(rw, "%s", IOStreamHelloWorldTestString);
    SDLTest_AssertPass("Call to SDL_IOprintf succeeded");
    if (write) {
        SDLTest_AssertCheck(s == sizeof(IOStreamHelloWorldTestString) - 1, "Verify result of writing with SDL_IOprintf, expected %i, got %i", (int)sizeof(IOStreamHelloWorldTestString) - 1, (int)s);
    } else {
        SDLTest_AssertCheck(s == 0, "Verify result of writing with SDL_WriteIO, expected: 0, got %i", (int)s);
    }

    /* Test seek back to start */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test read */
    s = SDL_ReadIO(rw, buf, sizeof(IOStreamHelloWorldTestString) - 1);
    SDLTest_AssertPass("Call to SDL_ReadIO succeeded");
    SDLTest_AssertCheck(
        s == (sizeof(IOStreamHelloWorldTestString) - 1),
        "Verify result from SDL_ReadIO, expected %i, got %i",
        (int)(sizeof(IOStreamHelloWorldTestString) - 1),
        (int)s);
    SDLTest_AssertCheck(
        SDL_memcmp(buf, IOStreamHelloWorldTestString, sizeof(IOStreamHelloWorldTestString) - 1) == 0,
        "Verify read bytes match expected string, expected '%s', got '%s'", IOStreamHelloWorldTestString, buf);

    /* More seek tests. */
    i = SDL_SeekIO(rw, -4, SDL_IO_SEEK_CUR);
    SDLTest_AssertPass("Call to SDL_SeekIO(...,-4,SDL_IO_SEEK_CUR) succeeded");
    SDLTest_AssertCheck(
        i == (Sint64)(sizeof(IOStreamHelloWorldTestString) - 5),
        "Verify seek to -4 with SDL_SeekIO (SDL_IO_SEEK_CUR), expected %i, got %i",
        (int)(sizeof(IOStreamHelloWorldTestString) - 5),
        (int)i);

    i = SDL_SeekIO(rw, -1, SDL_IO_SEEK_END);
    SDLTest_AssertPass("Call to SDL_SeekIO(...,-1,SDL_IO_SEEK_END) succeeded");
    SDLTest_AssertCheck(
        i == (Sint64)(sizeof(IOStreamHelloWorldTestString) - 2),
        "Verify seek to -1 with SDL_SeekIO (SDL_IO_SEEK_END), expected %i, got %i",
        (int)(sizeof(IOStreamHelloWorldTestString) - 2),
        (int)i);

    /* Invalid whence seek */
    i = SDL_SeekIO(rw, 0, (SDL_IOWhence)999);
    SDLTest_AssertPass("Call to SDL_SeekIO(...,0,invalid_whence) succeeded");
    SDLTest_AssertCheck(
        i == (Sint64)(-1),
        "Verify seek with SDL_SeekIO (invalid_whence); expected: -1, got %i",
        (int)i);
}

/**
 * Makes sure parameters work properly. Local helper function.
 *
 * \sa SDL_SeekIO
 * \sa SDL_ReadIO
 */
static void testEmptyIOStreamValidations(SDL_IOStream *rw, bool write)
{
    char con[sizeof(IOStreamHelloWorldTestString)];
    char buf[sizeof(IOStreamHelloWorldTestString)];
    Sint64 i;
    size_t s;
    int seekPos = SDLTest_RandomIntegerInRange(4, 8);

    /* Clear control & buffer */
    SDL_zeroa(con);
    SDL_zeroa(buf);

    /* Set to start. */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test write */
    s = SDL_WriteIO(rw, IOStreamHelloWorldTestString, sizeof(IOStreamHelloWorldTestString) - 1);
    SDLTest_AssertPass("Call to SDL_WriteIO succeeded");
    if (write) {
        SDLTest_AssertCheck(s == 0, "Verify result of writing with SDL_WriteIO, expected 0, got %i", (int)s);
    } else {
        SDLTest_AssertCheck(s == 0, "Verify result of writing with SDL_WriteIO, expected 0, got %i", (int)s);
    }

    /* Test seek to random position */
    i = SDL_SeekIO(rw, seekPos, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == 0, "Verify seek to %i with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, seekPos, i);

    /* Test seek back to start */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test read */
    s = SDL_ReadIO(rw, buf, sizeof(IOStreamHelloWorldTestString) - 1);
    SDLTest_AssertPass("Call to SDL_ReadIO succeeded");
    SDLTest_AssertCheck(s == 0, "Verify result from SDL_ReadIO, expected 0, got %i", (int)s);
    SDLTest_AssertCheck(
        SDL_memcmp(buf, con, sizeof(IOStreamHelloWorldTestString) - 1) == 0,
        "Verify that buffer remains unchanged, expected '%s', got '%s'", con, buf);

    /* Test seek back to start */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test printf */
    s = SDL_IOprintf(rw, "%s", IOStreamHelloWorldTestString);
    SDLTest_AssertPass("Call to SDL_IOprintf succeeded");
    if (write) {
        SDLTest_AssertCheck(s == 0, "Verify result of writing with SDL_IOprintf, expected 0, got %i", (int)s);
    } else {
        SDLTest_AssertCheck(s == 0, "Verify result of writing with SDL_WriteIO, expected 0, got %i", (int)s);
    }

    /* Test seek back to start */
    i = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
    SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
    SDLTest_AssertCheck(i == (Sint64)0, "Verify seek to 0 with SDL_SeekIO (SDL_IO_SEEK_SET), expected 0, got %" SDL_PRIs64, i);

    /* Test read */
    s = SDL_ReadIO(rw, buf, sizeof(IOStreamHelloWorldTestString) - 1);
    SDLTest_AssertPass("Call to SDL_ReadIO succeeded");
    SDLTest_AssertCheck(
        s == 0,
        "Verify result from SDL_ReadIO, expected 0, got %i",
        (int)s);
    SDLTest_AssertCheck(
        SDL_memcmp(buf, con, sizeof(IOStreamHelloWorldTestString) - 1) == 0,
        "Verify that buffer remains unchanged, expected '%s', got '%s'", con, buf);

    /* More seek tests. */
    i = SDL_SeekIO(rw, -4, SDL_IO_SEEK_CUR);
    SDLTest_AssertPass("Call to SDL_SeekIO(...,-4,SDL_IO_SEEK_CUR) succeeded");
    SDLTest_AssertCheck(
        i == 0,
        "Verify seek to -4 with SDL_SeekIO (SDL_IO_SEEK_CUR), expected 0, got %i",
        (int)i);

    i = SDL_SeekIO(rw, -1, SDL_IO_SEEK_END);
    SDLTest_AssertPass("Call to SDL_SeekIO(...,-1,SDL_IO_SEEK_END) succeeded");
    SDLTest_AssertCheck(
        i == 0,
        "Verify seek to -1 with SDL_SeekIO (SDL_IO_SEEK_END), expected 0, got %i",
        (int)i);

    /* Invalid whence seek */
    i = SDL_SeekIO(rw, 0, (SDL_IOWhence)999);
    SDLTest_AssertPass("Call to SDL_SeekIO(...,0,invalid_whence) succeeded");
    SDLTest_AssertCheck(
        i == (Sint64)(-1),
        "Verify seek with SDL_SeekIO (invalid_whence); expected: -1, got %i",
        (int)i);
}

/**
 * Negative test for SDL_IOFromFile parameters
 *
 * \sa SDL_IOFromFile
 *
 */
static int SDLCALL iostrm_testParamNegative(void *arg)
{
    SDL_IOStream *iostrm;

    /* These should all fail. */
    iostrm = SDL_IOFromFile(NULL, NULL);
    SDLTest_AssertPass("Call to SDL_IOFromFile(NULL, NULL) succeeded");
    SDLTest_AssertCheck(iostrm == NULL, "Verify SDL_IOFromFile(NULL, NULL) returns NULL");

    iostrm = SDL_IOFromFile(NULL, "ab+");
    SDLTest_AssertPass("Call to SDL_IOFromFile(NULL, \"ab+\") succeeded");
    SDLTest_AssertCheck(iostrm == NULL, "Verify SDL_IOFromFile(NULL, \"ab+\") returns NULL");

    iostrm = SDL_IOFromFile(NULL, "sldfkjsldkfj");
    SDLTest_AssertPass("Call to SDL_IOFromFile(NULL, \"sldfkjsldkfj\") succeeded");
    SDLTest_AssertCheck(iostrm == NULL, "Verify SDL_IOFromFile(NULL, \"sldfkjsldkfj\") returns NULL");

    iostrm = SDL_IOFromFile("something", "");
    SDLTest_AssertPass("Call to SDL_IOFromFile(\"something\", \"\") succeeded");
    SDLTest_AssertCheck(iostrm == NULL, "Verify SDL_IOFromFile(\"something\", \"\") returns NULL");

    iostrm = SDL_IOFromFile("something", NULL);
    SDLTest_AssertPass("Call to SDL_IOFromFile(\"something\", NULL) succeeded");
    SDLTest_AssertCheck(iostrm == NULL, "Verify SDL_IOFromFile(\"something\", NULL) returns NULL");

    iostrm = SDL_IOFromMem(NULL, 10);
    SDLTest_AssertPass("Call to SDL_IOFromMem(NULL, 10) succeeded");
    SDLTest_AssertCheck(iostrm == NULL, "Verify SDL_IOFromMem(NULL, 10) returns NULL");

    return TEST_COMPLETED;
}

/**
 * Tests opening from memory.
 *
 * \sa SDL_IOFromMem
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testMem(void *arg)
{
    char mem[sizeof(IOStreamHelloWorldTestString)];
    SDL_IOStream *rw;
    int result;

    /* Clear buffer */
    SDL_zeroa(mem);

    /* Open */
    rw = SDL_IOFromMem(mem, sizeof(IOStreamHelloWorldTestString) - 1);
    SDLTest_AssertPass("Call to SDL_IOFromMem() succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening memory with SDL_IOFromMem does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Run generic tests */
    testGenericIOStreamValidations(rw, true);

    /* Close */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

    return TEST_COMPLETED;
}

/**
 * Tests opening from memory.
 *
 * \sa SDL_IOFromConstMem
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testConstMem(void *arg)
{
    SDL_IOStream *rw;
    SDL_PropertiesID props;
    int result;

    /* Open handle */
    rw = SDL_IOFromConstMem(IOStreamHelloWorldCompString, sizeof(IOStreamHelloWorldCompString) - 1);
    SDLTest_AssertPass("Call to SDL_IOFromConstMem() succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening memory with SDL_IOFromConstMem does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Run generic tests */
    testGenericIOStreamValidations(rw, false);

    /* Verify properties preserve the supplied buffer size. */
    props = SDL_GetIOProperties(rw);
    SDLTest_AssertCheck(props != 0, "Get constant memory stream properties");
    SDLTest_AssertCheck(SDL_GetNumberProperty(props, SDL_PROP_IOSTREAM_MEMORY_SIZE_NUMBER, -1) == (Sint64)(sizeof(IOStreamHelloWorldCompString) - 1), "Verify memory size property matches the supplied buffer size");

    /* Close handle */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

    return TEST_COMPLETED;
}

/**
 * Tests opening nothing.
 * 
 * \sa SDL_IOFromMem
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testMemEmpty(void *arg)
{
    char mem[sizeof(IOStreamHelloWorldTestString)];
    SDL_IOStream *rw;
    int result;

    /* Clear buffer */
    SDL_zeroa(mem);

    /* Open empty */
    rw = SDL_IOFromMem(mem, 0);
    SDLTest_AssertPass("Call to SDL_IOFromMem() succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening memory with SDL_IOFromMem does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Run generic tests */
    testEmptyIOStreamValidations(rw, true);

    /* Close */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

    return TEST_COMPLETED;
}

/**
 * Tests opening nothing.
 * 
 * \sa SDL_IOFromMem
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testConstMemEmpty(void *arg)
{
    SDL_IOStream *rw;
    int result;

    /* Open handle */
    rw = SDL_IOFromConstMem(IOStreamHelloWorldCompString, 0);
    SDLTest_AssertPass("Call to SDL_IOFromConstMem() succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening memory with SDL_IOFromConstMem does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Run generic tests */
    testEmptyIOStreamValidations(rw, false);

    /* Close handle */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

    return TEST_COMPLETED;
}

static int free_call_count;
void SDLCALL test_free(void* mem) {
    free_call_count++;
    SDL_free(mem);
}

static int SDLCALL iostrm_testMemWithFree(void *arg)
{
    void *mem;
    SDL_IOStream *rw;
    int result;

    /* Allocate some memory */
    mem = SDL_malloc(sizeof(IOStreamHelloWorldCompString) - 1);
    if (mem == NULL) {
        return TEST_ABORTED;
    }

    /* Open handle */
    rw = SDL_IOFromMem(mem, sizeof(IOStreamHelloWorldCompString) - 1);
    SDLTest_AssertPass("Call to SDL_IOFromMem() succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening memory with SDL_IOFromMem does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Set the free function */
    free_call_count = 0;
    result = SDL_SetPointerProperty(SDL_GetIOProperties(rw), SDL_PROP_IOSTREAM_MEMORY_FREE_FUNC_POINTER, test_free);
    SDLTest_AssertPass("Call to SDL_SetPointerProperty() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got %d", result);

    /* Run generic tests */
    testGenericIOStreamValidations(rw, true);

    /* Close handle */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);
    SDLTest_AssertCheck(free_call_count == 1, "Verify the custom free function was called once; call count: %d", free_call_count);

    return TEST_COMPLETED;
}

/**
 * Tests dynamic memory
 *
 * \sa SDL_IOFromDynamicMem
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testDynamicMem(void *arg)
{
    SDL_IOStream *rw;
    SDL_PropertiesID props;
    char *mem;
    int result;

    /* Open */
    rw = SDL_IOFromDynamicMem();
    SDLTest_AssertPass("Call to SDL_IOFromDynamicMem() succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening memory with SDL_IOFromDynamicMem does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Set the chunk size to 1 byte */
    props = SDL_GetIOProperties(rw);
    SDL_SetNumberProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_CHUNKSIZE_NUMBER, 1);

    /* Run generic tests */
    testGenericIOStreamValidations(rw, true);

    /* Get the dynamic memory and verify it */
    mem = (char *)SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
    SDLTest_AssertPass("Call to SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL) succeeded");
    SDLTest_AssertCheck(mem != NULL, "Verify memory value is not NULL");
    mem[SDL_GetIOSize(rw)] = '\0';
    SDLTest_AssertCheck(SDL_strcmp(mem, IOStreamHelloWorldTestString) == 0, "Verify memory value is correct");

    /* Take the memory and free it ourselves */
    SDL_SetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
    SDL_free(mem);

    /* Close */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

    return TEST_COMPLETED;
}

/**
 * Tests reading from file.
 *
 * \sa SDL_IOFromFile
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testFileRead(void *arg)
{
    SDL_IOStream *rw;
    int result;

    /* Read test. */
    rw = SDL_IOFromFile(IOStreamReadTestFilename, "r");
    SDLTest_AssertPass("Call to SDL_IOFromFile(..,\"r\") succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile in read mode does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Run generic tests */
    testGenericIOStreamValidations(rw, false);

    /* Close handle */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

    return TEST_COMPLETED;
}

/**
 * Tests writing from file.
 *
 * \sa SDL_IOFromFile
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testFileWrite(void *arg)
{
    SDL_IOStream *rw;
    int result;

    /* Write test. */
    rw = SDL_IOFromFile(IOStreamWriteTestFilename, "w+x");
    SDLTest_AssertPass("Call to SDL_IOFromFile(..,\"w+x\") succeeded");
    SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile in exclusive write mode does not return NULL");

    /* Bail out if NULL */
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Run generic tests */
    testGenericIOStreamValidations(rw, true);

    /* Close handle */
    result = SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
    SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

    /* Exclusively opening an existing file should fail. */
    rw = SDL_IOFromFile(IOStreamWriteTestFilename, "wx");
    SDLTest_AssertPass("Call to SDL_IOFromFile(..,\"wx\") succeeded");
    SDLTest_AssertCheck(rw == NULL, "Verify opening existing file with SDL_IOFromFile in exclusive write mode returns NULL");

    return TEST_COMPLETED;
}

/**
 * Tests alloc and free RW context.
 *
 * \sa SDL_OpenIO
 * \sa SDL_CloseIO
 */
static int SDLCALL iostrm_testAllocFree(void *arg)
{
    /* Allocate context */
    SDL_IOStreamInterface iface;
    SDL_IOStream *rw;

    SDL_INIT_INTERFACE(&iface);
    rw = SDL_OpenIO(&iface, NULL);
    SDLTest_AssertPass("Call to SDL_OpenIO() succeeded");
    SDLTest_AssertCheck(rw != NULL, "Validate result from SDL_OpenIO() is not NULL");
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    /* Zero-byte requests must leave the status alone even without callbacks. */
    SDLTest_AssertCheck(SDL_ReadIO(rw, NULL, 0) == 0 && SDL_GetIOStatus(rw) == SDL_IO_STATUS_READY,
                        "An empty read leaves a stream without a read callback ready");
    SDLTest_AssertCheck(SDL_WriteIO(rw, NULL, 0) == 0 && SDL_GetIOStatus(rw) == SDL_IO_STATUS_READY,
                        "An empty write leaves a stream without a write callback ready");

    /* Free context again */
    SDL_CloseIO(rw);
    SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");

    return TEST_COMPLETED;
}

/**
 * Compare memory and file reads
 *
 * \sa SDL_IOFromMem
 * \sa SDL_IOFromFile
 */
static int SDLCALL iostrm_testCompareRWFromMemWithRWFromFile(void *arg)
{
    int slen = 26;
    char buffer_file[27];
    char buffer_mem[27];
    size_t rv_file;
    size_t rv_mem;
    Uint64 sv_file;
    Uint64 sv_mem;
    SDL_IOStream *iostrm_file;
    SDL_IOStream *iostrm_mem;
    int size;
    int result;

    for (size = 5; size < 10; size++) {
        /* Terminate buffer */
        buffer_file[slen] = 0;
        buffer_mem[slen] = 0;

        /* Read/seek from memory */
        iostrm_mem = SDL_IOFromMem((void *)IOStreamAlphabetString, slen);
        SDLTest_AssertPass("Call to SDL_IOFromMem()");
        rv_mem = SDL_ReadIO(iostrm_mem, buffer_mem, size * 6);
        SDLTest_AssertPass("Call to SDL_ReadIO(mem, size=%d)", size * 6);
        sv_mem = SDL_SeekIO(iostrm_mem, 0, SEEK_END);
        SDLTest_AssertPass("Call to SDL_SeekIO(mem,SEEK_END)");
        result = SDL_CloseIO(iostrm_mem);
        SDLTest_AssertPass("Call to SDL_CloseIO(mem)");
        SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

        /* Read/see from file */
        iostrm_file = SDL_IOFromFile(IOStreamAlphabetFilename, "r");
        SDLTest_AssertPass("Call to SDL_IOFromFile()");
        rv_file = SDL_ReadIO(iostrm_file, buffer_file, size * 6);
        SDLTest_AssertPass("Call to SDL_ReadIO(file, size=%d)", size * 6);
        sv_file = SDL_SeekIO(iostrm_file, 0, SEEK_END);
        SDLTest_AssertPass("Call to SDL_SeekIO(file,SEEK_END)");
        result = SDL_CloseIO(iostrm_file);
        SDLTest_AssertPass("Call to SDL_CloseIO(file)");
        SDLTest_AssertCheck(result == true, "Verify result value is true; got: %d", result);

        /* Compare */
        SDLTest_AssertCheck(rv_mem == rv_file, "Verify returned read blocks matches for mem and file reads; got: rv_mem=%d rv_file=%d", (int)rv_mem, (int)rv_file);
        SDLTest_AssertCheck(sv_mem == sv_file, "Verify SEEK_END position matches for mem and file seeks; got: sv_mem=%d sv_file=%d", (int)sv_mem, (int)sv_file);
        SDLTest_AssertCheck(buffer_mem[slen] == 0, "Verify mem buffer termination; expected: 0, got: %d", buffer_mem[slen]);
        SDLTest_AssertCheck(buffer_file[slen] == 0, "Verify file buffer termination; expected: 0, got: %d", buffer_file[slen]);
        SDLTest_AssertCheck(
            SDL_strncmp(buffer_mem, IOStreamAlphabetString, slen) == 0,
            "Verify mem buffer contain alphabet string; expected: %s, got: %s", IOStreamAlphabetString, buffer_mem);
        SDLTest_AssertCheck(
            SDL_strncmp(buffer_file, IOStreamAlphabetString, slen) == 0,
            "Verify file buffer contain alphabet string; expected: %s, got: %s", IOStreamAlphabetString, buffer_file);
    }

    return TEST_COMPLETED;
}

/**
 * Tests writing and reading from file using endian aware functions.
 *
 * \sa SDL_IOFromFile
 * \sa SDL_CloseIO
 * \sa SDL_ReadU16BE
 * \sa SDL_WriteU16BE
 */
static int SDLCALL iostrm_testFileWriteReadEndian(void *arg)
{
    SDL_IOStream *rw;
    Sint64 result;
    int mode;
    Uint16 BE16value;
    Uint32 BE32value;
    Uint64 BE64value;
    Uint16 LE16value;
    Uint32 LE32value;
    Uint64 LE64value;
    Uint16 BE16test;
    Uint32 BE32test;
    Uint64 BE64test;
    Uint16 LE16test;
    Uint32 LE32test;
    Uint64 LE64test;
    bool bresult;
    int cresult;

    for (mode = 0; mode < 3; mode++) {

        /* Create test data */
        switch (mode) {
        default:
        case 0:
            SDLTest_Log("All 0 values");
            BE16value = 0;
            BE32value = 0;
            BE64value = 0;
            LE16value = 0;
            LE32value = 0;
            LE64value = 0;
            break;
        case 1:
            SDLTest_Log("All 1 values");
            BE16value = 1;
            BE32value = 1;
            BE64value = 1;
            LE16value = 1;
            LE32value = 1;
            LE64value = 1;
            break;
        case 2:
            SDLTest_Log("Random values");
            BE16value = SDLTest_RandomUint16();
            BE32value = SDLTest_RandomUint32();
            BE64value = SDLTest_RandomUint64();
            LE16value = SDLTest_RandomUint16();
            LE32value = SDLTest_RandomUint32();
            LE64value = SDLTest_RandomUint64();
            break;
        }

        /* Write test. */
        rw = SDL_IOFromFile(IOStreamWriteTestFilename, "w+");
        SDLTest_AssertPass("Call to SDL_IOFromFile(..,\"w+\")");
        SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile in write mode does not return NULL");

        /* Bail out if NULL */
        if (rw == NULL) {
            return TEST_ABORTED;
        }

        /* Write test data */
        bresult = SDL_WriteU16BE(rw, BE16value);
        SDLTest_AssertPass("Call to SDL_WriteU16BE()");
        SDLTest_AssertCheck(bresult == true, "Validate object written, expected: true, got: false");
        bresult = SDL_WriteU32BE(rw, BE32value);
        SDLTest_AssertPass("Call to SDL_WriteU32BE()");
        SDLTest_AssertCheck(bresult == true, "Validate object written, expected: true, got: false");
        bresult = SDL_WriteU64BE(rw, BE64value);
        SDLTest_AssertPass("Call to SDL_WriteU64BE()");
        SDLTest_AssertCheck(bresult == true, "Validate object written, expected: true, got: false");
        bresult = SDL_WriteU16LE(rw, LE16value);
        SDLTest_AssertPass("Call to SDL_WriteU16LE()");
        SDLTest_AssertCheck(bresult == true, "Validate object written, expected: true, got: false");
        bresult = SDL_WriteU32LE(rw, LE32value);
        SDLTest_AssertPass("Call to SDL_WriteU32LE()");
        SDLTest_AssertCheck(bresult == true, "Validate object written, expected: true, got: false");
        bresult = SDL_WriteU64LE(rw, LE64value);
        SDLTest_AssertPass("Call to SDL_WriteU64LE()");
        SDLTest_AssertCheck(bresult == true, "Validate object written, expected: true, got: false");

        /* Test seek to start */
        result = SDL_SeekIO(rw, 0, SDL_IO_SEEK_SET);
        SDLTest_AssertPass("Call to SDL_SeekIO succeeded");
        SDLTest_AssertCheck(result == 0, "Verify result from position 0 with SDL_SeekIO, expected 0, got %i", (int)result);

        /* Read test data */
        bresult = SDL_ReadU16BE(rw, &BE16test);
        SDLTest_AssertPass("Call to SDL_ReadU16BE()");
        SDLTest_AssertCheck(bresult == true, "Validate object read, expected: true, got: false");
        SDLTest_AssertCheck(BE16test == BE16value, "Validate object read from SDL_ReadU16BE, expected: %hu, got: %hu", BE16value, BE16test);
        bresult = SDL_ReadU32BE(rw, &BE32test);
        SDLTest_AssertPass("Call to SDL_ReadU32BE()");
        SDLTest_AssertCheck(bresult == true, "Validate object read, expected: true, got: false");
        SDLTest_AssertCheck(BE32test == BE32value, "Validate object read from SDL_ReadU32BE, expected: %" SDL_PRIu32 ", got: %" SDL_PRIu32, BE32value, BE32test);
        bresult = SDL_ReadU64BE(rw, &BE64test);
        SDLTest_AssertPass("Call to SDL_ReadU64BE()");
        SDLTest_AssertCheck(bresult == true, "Validate object read, expected: true, got: false");
        SDLTest_AssertCheck(BE64test == BE64value, "Validate object read from SDL_ReadU64BE, expected: %" SDL_PRIu64 ", got: %" SDL_PRIu64, BE64value, BE64test);
        bresult = SDL_ReadU16LE(rw, &LE16test);
        SDLTest_AssertPass("Call to SDL_ReadU16LE()");
        SDLTest_AssertCheck(bresult == true, "Validate object read, expected: true, got: false");
        SDLTest_AssertCheck(LE16test == LE16value, "Validate object read from SDL_ReadU16LE, expected: %hu, got: %hu", LE16value, LE16test);
        bresult = SDL_ReadU32LE(rw, &LE32test);
        SDLTest_AssertPass("Call to SDL_ReadU32LE()");
        SDLTest_AssertCheck(bresult == true, "Validate object read, expected: true, got: false");
        SDLTest_AssertCheck(LE32test == LE32value, "Validate object read from SDL_ReadU32LE, expected: %" SDL_PRIu32 ", got: %" SDL_PRIu32, LE32value, LE32test);
        bresult = SDL_ReadU64LE(rw, &LE64test);
        SDLTest_AssertPass("Call to SDL_ReadU64LE()");
        SDLTest_AssertCheck(bresult == true, "Validate object read, expected: true, got: false");
        SDLTest_AssertCheck(LE64test == LE64value, "Validate object read from SDL_ReadU64LE, expected: %" SDL_PRIu64 ", got: %" SDL_PRIu64, LE64value, LE64test);

        /* Close handle */
        cresult = SDL_CloseIO(rw);
        SDLTest_AssertPass("Call to SDL_CloseIO() succeeded");
        SDLTest_AssertCheck(cresult == true, "Verify result value is true; got: %d", cresult);
    }

    return TEST_COMPLETED;
}

/* A stream that keeps what is written to it and that can be told to take the data in small pieces */
typedef struct
{
    Uint8 data[64];
    size_t size;         /* how much was written, also counts what doesn't fit into data */
    size_t max_write;    /* the most that one write takes, 0 for no limit */
    int not_ready_every; /* every n-th write takes nothing, 0 for never */
    int num_writes;
    int fail_write;      /* the n-th write takes only 5 bytes and then fails, 0 for never */
    bool fail_close;
    int num_closes;
} TestSink;

static size_t SDLCALL TestSinkWrite(void *userdata, const void *ptr, size_t size, SDL_IOStatus *status)
{
    TestSink *sink = (TestSink *)userdata;
    size_t bytes = size;

    ++sink->num_writes;
    if (sink->not_ready_every && (sink->num_writes % sink->not_ready_every) == 0) {
        *status = SDL_IO_STATUS_NOT_READY;
        return 0;
    }
    if (sink->max_write && bytes > sink->max_write) {
        bytes = sink->max_write;
        *status = SDL_IO_STATUS_NOT_READY;
    }
    if (sink->num_writes == sink->fail_write) {
        bytes = SDL_min(size, 5);
        SDL_SetError("Lost some data");
        *status = SDL_IO_STATUS_ERROR;
    }
    if (sink->size < sizeof(sink->data)) {
        SDL_memcpy(sink->data + sink->size, ptr, SDL_min(bytes, sizeof(sink->data) - sink->size));
    }
    sink->size += bytes;
    return bytes;
}

static bool SDLCALL TestSinkClose(void *userdata)
{
    TestSink *sink = (TestSink *)userdata;

    ++sink->num_closes;
    if (sink->fail_close) {
        return SDL_SetError("The sink is full");
    }
    return true;
}

static SDL_IOStream *OpenTestSink(TestSink *sink)
{
    SDL_IOStreamInterface iface;
    SDL_IOStream *stream;

    SDL_INIT_INTERFACE(&iface);
    iface.write = TestSinkWrite;
    iface.close = TestSinkClose;
    stream = SDL_OpenIO(&iface, sink);
    SDLTest_AssertCheck(stream != NULL, "Verify that SDL_OpenIO() does not return NULL");
    return stream;
}

/**
 * Tests saving to a stream that doesn't take all of the data at once.
 *
 * \sa SDL_SaveFile_IO
 */
static int SDLCALL iostrm_testSaveFilePartialWrites(void *arg)
{
    static const struct
    {
        size_t max_write;
        int not_ready_every;
    } tests[] = {
        { 0, 0 }, { 13, 0 }, { 10, 0 }, { 1, 0 }, { 10, 2 }, { 10, 3 }
    };
    const size_t size = SDL_strlen(IOStreamAlphabetString);
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); i++) {
        TestSink sink;
        SDL_IOStream *stream;
        bool result;

        SDL_zero(sink);
        sink.max_write = tests[i].max_write;
        sink.not_ready_every = tests[i].not_ready_every;
        stream = OpenTestSink(&sink);
        if (!stream) {
            return TEST_ABORTED;
        }

        SDLTest_AssertPass("Saving to a stream that takes %d bytes at once and isn't ready every %d writes", (int)tests[i].max_write, tests[i].not_ready_every);
        result = SDL_SaveFile_IO(stream, IOStreamAlphabetString, size, true);
        SDLTest_AssertCheck(result == true, "Verify result from SDL_SaveFile_IO, expected true, got %s", result ? "true" : "false");
        SDLTest_AssertCheck(sink.size == size, "Verify number of saved bytes, expected %d, got %d", (int)size, (int)sink.size);
        SDLTest_AssertCheck(SDL_memcmp(sink.data, IOStreamAlphabetString, size) == 0, "Verify saved data, expected '%s', got '%.*s'", IOStreamAlphabetString, (int)SDL_min(sink.size, sizeof(sink.data)), (const char *)sink.data);
    }

    return TEST_COMPLETED;
}

static bool IsDevice(const char *path)
{
    SDL_PathInfo info;

    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_OTHER;
}

/**
 * Tests saving to a stream that can't write its buffered data when it is closed.
 *
 * \sa SDL_SaveFile
 * \sa SDL_SaveFile_IO
 */
static int SDLCALL iostrm_testSaveFileCloseFailure(void *arg)
{
    const size_t size = SDL_strlen(IOStreamAlphabetString);
    int i;

    for (i = 0; i < 4; i++) {
        const bool fail_close = (i & 1) != 0;
        const bool closeio = (i & 2) != 0;
        const bool expected = !(fail_close && closeio);
        TestSink sink;
        SDL_IOStream *stream;
        bool result;

        SDL_zero(sink);
        sink.fail_close = fail_close;
        stream = OpenTestSink(&sink);
        if (!stream) {
            return TEST_ABORTED;
        }

        SDL_ClearError();
        result = SDL_SaveFile_IO(stream, IOStreamAlphabetString, size, closeio);
        SDLTest_AssertCheck(result == expected, "Verify result from SDL_SaveFile_IO with closeio=%d if closing %s, expected %s, got %s", closeio, fail_close ? "fails" : "works", expected ? "true" : "false", result ? "true" : "false");
        SDLTest_AssertCheck((*SDL_GetError() == '\0') == expected, "Verify that an error is set only on failure, got '%s'", SDL_GetError());
        SDLTest_AssertCheck(sink.num_closes == (closeio ? 1 : 0), "Verify number of times that the stream was closed, expected %d, got %d", closeio ? 1 : 0, sink.num_closes);
        if (!closeio) {
            SDL_CloseIO(stream);
        }
    }

    if (IsDevice("/dev/full")) {
        const bool result = SDL_SaveFile("/dev/full", IOStreamAlphabetString, size);
        SDLTest_AssertCheck(result == false, "Verify result from SDL_SaveFile on a full device, expected false, got %s", result ? "true" : "false");
    }

    return TEST_COMPLETED;
}

/**
 * Tests saving without a stream or without data.
 *
 * \sa SDL_SaveFile_IO
 */
static int SDLCALL iostrm_testSaveFileInvalidParam(void *arg)
{
    TestSink sink;
    SDL_IOStream *stream;
    char *contents;
    size_t size;
    bool result;

    SDL_ClearError();
    result = SDL_SaveFile_IO(NULL, IOStreamAlphabetString, 5, false);
    SDLTest_AssertCheck(result == false, "Verify result from SDL_SaveFile_IO(NULL, data, 5, false), expected false, got %s", result ? "true" : "false");
    SDLTest_AssertCheck(*SDL_GetError() != '\0', "Verify that an error is set, got '%s'", SDL_GetError());

    SDL_ClearError();
    result = SDL_SaveFile_IO(NULL, IOStreamAlphabetString, 5, true);
    SDLTest_AssertCheck(result == false, "Verify result from SDL_SaveFile_IO(NULL, data, 5, true), expected false, got %s", result ? "true" : "false");
    SDLTest_AssertCheck(*SDL_GetError() != '\0', "Verify that an error is set, got '%s'", SDL_GetError());

    SDL_zero(sink);
    stream = OpenTestSink(&sink);
    if (!stream) {
        return TEST_ABORTED;
    }

    /* No data is fine if there is nothing to save */
    result = SDL_SaveFile_IO(stream, NULL, 0, false);
    SDLTest_AssertCheck(result == true, "Verify result from SDL_SaveFile_IO(stream, NULL, 0, false), expected true, got %s", result ? "true" : "false");

    SDL_ClearError();
    result = SDL_SaveFile_IO(stream, NULL, 5, false);
    SDLTest_AssertCheck(result == false, "Verify result from SDL_SaveFile_IO(stream, NULL, 5, false), expected false, got %s", result ? "true" : "false");
    SDLTest_AssertCheck(*SDL_GetError() != '\0', "Verify that an error is set, got '%s'", SDL_GetError());
    SDLTest_AssertCheck(sink.num_closes == 0, "Verify that the stream is still open");

    /* The stream is closed even in the case of an error */
    result = SDL_SaveFile_IO(stream, NULL, 5, true);
    SDLTest_AssertCheck(result == false, "Verify result from SDL_SaveFile_IO(stream, NULL, 5, true), expected false, got %s", result ? "true" : "false");
    SDLTest_AssertCheck(sink.num_closes == 1, "Verify number of times that the stream was closed, expected 1, got %d", sink.num_closes);
    SDLTest_AssertCheck(sink.size == 0, "Verify number of saved bytes, expected 0, got %d", (int)sink.size);

    SDLTest_AssertCheck(!SDL_SaveFile(IOStreamReadTestFilename, NULL, 5), "Reject missing data before opening the file for writing");
    contents = (char *)SDL_LoadFile(IOStreamReadTestFilename, &size);
    SDLTest_AssertCheck(contents && size == sizeof(IOStreamHelloWorldTestString) - 1 &&
                            SDL_memcmp(contents, IOStreamHelloWorldTestString, size) == 0,
                        "An invalid save leaves the original file intact");
    SDL_free(contents);

    return TEST_COMPLETED;
}

/**
 * Tests that seeking in memory stops at the start and at the end, no matter how large the offset is.
 *
 * \sa SDL_SeekIO
 * \sa SDL_IOFromConstMem
 * \sa SDL_IOFromDynamicMem
 */
static int SDLCALL iostrm_testMemSeekLargeOffset(void *arg)
{
    static const struct
    {
        Sint64 offset;
        Sint64 expected[3]; /* for SDL_IO_SEEK_SET, SDL_IO_SEEK_CUR from 10, and SDL_IO_SEEK_END */
    } tests[] = {
        { 0, { 0, 10, 26 } },
        { 5, { 5, 15, 26 } },
        { 16, { 16, 26, 26 } },
        { 17, { 17, 26, 26 } },
        { 26, { 26, 26, 26 } },
        { 27, { 26, 26, 26 } },
        { -10, { 0, 0, 16 } },
        { -11, { 0, 0, 15 } },
        { -26, { 0, 0, 0 } },
        { -27, { 0, 0, 0 } },
        { SDL_SINT64_C(0x7FFFFFFF), { 26, 26, 26 } },
        { SDL_SINT64_C(0xFFFFFFF0), { 26, 26, 26 } },
        { SDL_SINT64_C(0x100000008), { 26, 26, 26 } },
        { -SDL_SINT64_C(0x7FFFFFFF), { 0, 0, 0 } },
        { -SDL_SINT64_C(0xFFFFFFF0), { 0, 0, 0 } },
        { -SDL_SINT64_C(0x100000008), { 0, 0, 0 } },
        { SDL_SINT64_C(0x1000000000000000), { 26, 26, 26 } },
        { -SDL_SINT64_C(0x1000000000000000), { 0, 0, 0 } },
        { SDL_MAX_SINT64, { 26, 26, 26 } },
        { SDL_MIN_SINT64 + 1, { 0, 0, 0 } },
        { SDL_MIN_SINT64, { 0, 0, 0 } }
    };
    static const SDL_IOWhence whences[] = { SDL_IO_SEEK_SET, SDL_IO_SEEK_CUR, SDL_IO_SEEK_END };
    const size_t size = SDL_strlen(IOStreamAlphabetString);
    int dynamic, i, j;

    for (dynamic = 0; dynamic < 2; dynamic++) {
        SDL_IOStream *stream = dynamic ? SDL_IOFromDynamicMem() : SDL_IOFromConstMem(IOStreamAlphabetString, size);
        SDLTest_AssertCheck(stream != NULL, "Verify that opening %s memory does not return NULL", dynamic ? "dynamic" : "constant");
        if (!stream) {
            return TEST_ABORTED;
        }
        if (dynamic) {
            SDL_WriteIO(stream, IOStreamAlphabetString, size);
        }

        for (i = 0; i < (int)SDL_arraysize(tests); i++) {
            for (j = 0; j < (int)SDL_arraysize(whences); j++) {
                const Sint64 expected = tests[i].expected[j];
                Sint64 result;
                Uint8 value = 0;

                SDL_SeekIO(stream, 10, SDL_IO_SEEK_SET);
                result = SDL_SeekIO(stream, tests[i].offset, whences[j]);
                SDLTest_AssertCheck(result == expected, "Verify result from SDL_SeekIO with offset %" SDL_PRIs64 " and whence %d, expected %" SDL_PRIs64 ", got %" SDL_PRIs64, tests[i].offset, (int)whences[j], expected, result);
                if (result == expected && expected < (Sint64)size) {
                    SDL_ReadU8(stream, &value);
                    SDLTest_AssertCheck(value == IOStreamAlphabetString[expected], "Verify data at the new position, expected '%c', got '%c'", IOStreamAlphabetString[expected], value);
                }
            }
        }
        SDL_CloseIO(stream);
    }

    return TEST_COMPLETED;
}

/* A stream that delivers 'size' bytes, but reports another size */
typedef struct
{
    Sint64 reported_size;
    size_t size;
    size_t pos;
    size_t max_read;
} TestSource;

static Sint64 SDLCALL TestSourceSize(void *userdata)
{
    return ((TestSource *)userdata)->reported_size;
}

static size_t SDLCALL TestSourceRead(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    TestSource *source = (TestSource *)userdata;
    Uint8 *dst = (Uint8 *)ptr;
    size_t bytes = SDL_min(size, source->size - source->pos);
    size_t i;

    if (source->max_read) {
        bytes = SDL_min(bytes, source->max_read);
    }
    for (i = 0; i < bytes; i++) {
        dst[i] = (Uint8)((source->pos + i) % 251);
    }
    source->pos += bytes;
    if (bytes < size) {
        *status = (source->pos == source->size) ? SDL_IO_STATUS_EOF : SDL_IO_STATUS_NOT_READY;
    }
    return bytes;
}

/**
 * Tests loading from streams that don't know their size.
 *
 * \sa SDL_LoadFile
 * \sa SDL_LoadFile_IO
 */
static int SDLCALL iostrm_testLoadFileUnknownSize(void *arg)
{
    static const TestSource tests[] = {
        { 3000, 3000, 0, 0 },
        { 3000, 3000, 0, 37 },
        { -1, 3000, 0, 0 },
        { -1, 65537, 0, 37 },
        { -1, 0, 0, 0 },
        { 0, 3000, 0, 0 },
        { 0, 1024, 0, 0 },
        { 0, 1, 0, 0 },
        { 0, 0, 0, 0 }
    };
    FILE *fp;
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); i++) {
        TestSource source = tests[i];
        SDL_IOStreamInterface iface;
        SDL_IOStream *stream;
        size_t size = 12345;
        Uint8 *data;

        SDL_INIT_INTERFACE(&iface);
        iface.size = TestSourceSize;
        iface.read = TestSourceRead;
        stream = SDL_OpenIO(&iface, &source);
        SDLTest_AssertCheck(stream != NULL, "Verify that SDL_OpenIO() does not return NULL");
        if (!stream) {
            return TEST_ABORTED;
        }

        SDLTest_AssertPass("Loading %d bytes from a stream reporting %d bytes, read limit %d", (int)source.size, (int)source.reported_size, (int)source.max_read);
        data = (Uint8 *)SDL_LoadFile_IO(stream, &size, true);
        SDLTest_AssertCheck(data != NULL, "Verify that SDL_LoadFile_IO() does not return NULL");
        SDLTest_AssertCheck(size == source.size, "Verify number of loaded bytes, expected %d, got %d", (int)source.size, (int)size);
        if (data && size == source.size) {
            size_t n = 0;
            while (n < size && data[n] == (Uint8)(n % 251)) {
                ++n;
            }
            SDLTest_AssertCheck(n == size, "Verify loaded data, first difference at %d of %d", (int)n, (int)size);
            SDLTest_AssertCheck(data[size] == 0, "Verify that the data is terminated with a zero byte");
        }
        SDL_free(data);
    }

    /* The files in /proc on Linux are generated when they are read and have a size of 0 */
    fp = fopen("/proc/version", "rb");
    if (fp) {
        char expected[4096];
        const size_t expected_size = fread(expected, 1, sizeof(expected), fp);
        fclose(fp);
        if (expected_size > 0 && expected_size < sizeof(expected)) {
            size_t size = 0;
            void *data = SDL_LoadFile("/proc/version", &size);
            SDLTest_AssertCheck(size == expected_size, "Verify number of bytes loaded from /proc/version, expected %d, got %d", (int)expected_size, (int)size);
            SDLTest_AssertCheck(data && size == expected_size && SDL_memcmp(data, expected, size) == 0, "Verify data loaded from /proc/version");
            SDL_free(data);
        }
    }

    return TEST_COMPLETED;
}

typedef struct
{
    SDL_IOStatus final_status;
    size_t final_bytes;
    int num_reads;
    int num_closes;
} TestReadResult;

static size_t SDLCALL TestResultRead(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    TestReadResult *result = (TestReadResult *)userdata;
    size_t bytes;

    ++result->num_reads;
    if (result->num_reads == 1) {
        *status = SDL_IO_STATUS_NOT_READY;
        return 0;
    } else if (result->num_reads == 2) {
        *status = SDL_IO_STATUS_NOT_READY;
        bytes = SDL_min(size, 3);
        SDL_memcpy(ptr, "abc", bytes);
        return bytes;
    } else if (result->num_reads == 3) {
        *status = result->final_status;
        if (*status == SDL_IO_STATUS_ERROR) {
            SDL_SetError("Read failed midway");
        }
        bytes = SDL_min(size, result->final_bytes);
        SDL_memcpy(ptr, "de", bytes);
        return bytes;
    }
    *status = SDL_IO_STATUS_EOF;
    return 0;
}

static bool SDLCALL TestResultClose(void *userdata)
{
    ++((TestReadResult *)userdata)->num_closes;
    SDL_ClearError();
    return true;
}

/* A partial read can signal EOF or an error before the next read. */
static int SDLCALL iostrm_testLoadFileReadStatus(void *arg)
{
    static const TestReadResult tests[] = {
        { SDL_IO_STATUS_EOF, 2, 0, 0 },
        { SDL_IO_STATUS_ERROR, 0, 0, 0 },
        { SDL_IO_STATUS_ERROR, 2, 0, 0 }
    };
    SDL_IOStreamInterface iface;
    int i;

    SDL_INIT_INTERFACE(&iface);
    iface.read = TestResultRead;
    iface.close = TestResultClose;
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        TestReadResult result = tests[i];
        SDL_IOStream *stream = SDL_OpenIO(&iface, &result);
        const bool closeio = (result.final_bytes != 0);
        char *data;
        size_t size = 12345;
        SDLTest_AssertCheck(stream != NULL, "Open a stream with a scripted read result");
        if (!stream) {
            return TEST_ABORTED;
        }

        data = (char *)SDL_LoadFile_IO(stream, &size, closeio);
        if (result.final_status == SDL_IO_STATUS_ERROR) {
            SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), "Read failed midway") == 0, "Preserve the stream's read error");
            SDLTest_AssertCheck(!data && size == 0, "Discard incomplete data when the final read returns %d bytes and an error", (int)result.final_bytes);
        } else {
            SDLTest_AssertCheck(data && size == 5 && SDL_memcmp(data, "abcde", 6) == 0, "Keep all bytes through EOF and append a terminator");
        }
        SDL_free(data);
        SDLTest_AssertCheck(result.num_reads == 3, "Retry while waiting for data and stop at the first error or EOF");
        SDLTest_AssertCheck(result.num_closes == (closeio ? 1 : 0), "Honor closeio=%d after the last read", closeio);
        if (!closeio) {
            SDLTest_AssertCheck(SDL_GetIOStatus(stream) == result.final_status, "Leave the final read status available");
            SDL_CloseIO(stream);
        }
    }
    return TEST_COMPLETED;
}

/**
 * Tests flushing a device that can't be synced to disk.
 *
 * \sa SDL_FlushIO
 */
static int SDLCALL iostrm_testFlushDevice(void *arg)
{
#ifdef SDL_PLATFORM_LINUX
    const struct
    {
        const char *path;
        bool expected;
    } tests[] = {
        { IOStreamWriteTestFilename, true },
        { "/dev/null", true },
        { "/dev/full", false }
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); i++) {
        const bool expected = tests[i].expected;
        SDL_IOStream *stream;
        SDL_IOStatus status;
        size_t written;
        bool result;

        if (tests[i].path[0] == '/' && !IsDevice(tests[i].path)) {
            SDLTest_Log("There is no %s on this system", tests[i].path);
            continue;
        }

        stream = SDL_IOFromFile(tests[i].path, "wb");
        SDLTest_AssertCheck(stream != NULL, "Verify that opening %s does not return NULL", tests[i].path);
        if (!stream) {
            return TEST_ABORTED;
        }

        written = SDL_WriteIO(stream, IOStreamAlphabetString, 10);
        SDLTest_AssertCheck(written == 10, "Verify result from SDL_WriteIO, expected 10, got %d", (int)written);
        result = SDL_FlushIO(stream);
        SDLTest_AssertCheck(result == expected, "Verify result from SDL_FlushIO for %s, expected %s, got %s (%s)", tests[i].path, expected ? "true" : "false", result ? "true" : "false", SDL_GetError());
        status = SDL_GetIOStatus(stream);
        SDLTest_AssertCheck(status == (expected ? SDL_IO_STATUS_READY : SDL_IO_STATUS_ERROR), "Verify the status of the stream, expected %d, got %d", (int)(expected ? SDL_IO_STATUS_READY : SDL_IO_STATUS_ERROR), (int)status);
        SDL_CloseIO(stream);
    }

    return TEST_COMPLETED;
#else
    SDLTest_Log("This test needs the devices of a Linux system");
    return TEST_SKIPPED;
#endif
}

/**
 * Tests that a write that fails halfway is reported as an error.
 *
 * \sa SDL_WriteIO
 * \sa SDL_GetIOStatus
 */
static int SDLCALL iostrm_testWriteDiskFull(void *arg)
{
    /* The first write fits into the buffer of the C library. The second one fills the rest of the buffer and then fails. */
    static const size_t sizes[] = { 100, 100000, 100 };
    static const Uint8 data[100000];
    SDL_IOStream *stream;
    int num_incomplete = 0;
    int i;

    if (!IsDevice("/dev/full")) {
        SDLTest_Log("There is no /dev/full on this system");
        return TEST_SKIPPED;
    }

    stream = SDL_IOFromFile("/dev/full", "wb");
    SDLTest_AssertCheck(stream != NULL, "Verify that opening /dev/full does not return NULL");
    if (!stream) {
        return TEST_ABORTED;
    }

    for (i = 0; i < (int)SDL_arraysize(sizes); i++) {
        const size_t written = SDL_WriteIO(stream, data, sizes[i]);
        const SDL_IOStatus status = SDL_GetIOStatus(stream);

        SDLTest_Log("Wrote %d of %d bytes", (int)written, (int)sizes[i]);
        if (written < sizes[i]) {
            ++num_incomplete;
            SDLTest_AssertCheck(status == SDL_IO_STATUS_ERROR, "Verify the status after an incomplete write, expected %d, got %d", (int)SDL_IO_STATUS_ERROR, (int)status);
            SDLTest_AssertCheck(*SDL_GetError() != '\0', "Verify that an error is set after an incomplete write, got '%s'", SDL_GetError());
        } else {
            SDLTest_AssertCheck(written == sizes[i], "Verify result from SDL_WriteIO, expected %d, got %d", (int)sizes[i], (int)written);
            SDLTest_AssertCheck(status == SDL_IO_STATUS_READY, "Verify the status after a complete write, expected %d, got %d", (int)SDL_IO_STATUS_READY, (int)status);
        }
    }
    SDLTest_AssertCheck(num_incomplete > 0, "Verify that a write to a full device is incomplete");
    SDL_CloseIO(stream);

    return TEST_COMPLETED;
}

/**
 * Tests that saving stops if a write fails after a part of the data.
 *
 * \sa SDL_SaveFile_IO
 */
static int SDLCALL iostrm_testSaveFilePartialWriteError(void *arg)
{
    const size_t size = SDL_strlen(IOStreamAlphabetString);
    int fail_write;

    for (fail_write = 1; fail_write <= 3; fail_write++) {
        TestSink sink;
        SDL_IOStream *stream;
        bool result;

        SDL_zero(sink);
        sink.max_write = 10;
        sink.fail_write = fail_write;
        stream = OpenTestSink(&sink);
        if (!stream) {
            return TEST_ABORTED;
        }

        SDL_ClearError();
        result = SDL_SaveFile_IO(stream, IOStreamAlphabetString, size, false);
        SDLTest_AssertCheck(result == false, "Verify result from SDL_SaveFile_IO if write %d fails, expected false, got %s", fail_write, result ? "true" : "false");
        SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), "Lost some data") == 0, "Verify that the error of the stream is kept, got '%s'", SDL_GetError());
        SDLTest_AssertCheck(sink.num_writes == fail_write, "Verify number of writes, expected %d, got %d", fail_write, sink.num_writes);
        SDL_CloseIO(stream);
    }

    /* The C library drops the contents of its buffer if they can't be written. The rest of the data fits into the buffer again. */
    if (IsDevice("/dev/full")) {
        static const Uint8 data[6000];
        SDL_IOStream *stream = SDL_IOFromFile("/dev/full", "wb");
        SDLTest_AssertCheck(stream != NULL, "Verify that opening /dev/full does not return NULL");
        if (stream) {
            bool result;

            SDL_WriteIO(stream, data, 100);
            result = SDL_SaveFile_IO(stream, data, sizeof(data), false);
            SDLTest_AssertCheck(result == false, "Verify result from SDL_SaveFile_IO on a full device, expected false, got %s", result ? "true" : "false");
            SDL_CloseIO(stream);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests memory streams that have no memory at all.
 *
 * \sa SDL_IOFromMem
 * \sa SDL_IOFromConstMem
 * \sa SDL_IOFromDynamicMem
 */
static int SDLCALL iostrm_testMemNull(void *arg)
{
    static const char *names[] = { "SDL_IOFromMem(NULL, 0)", "SDL_IOFromConstMem(NULL, 0)", "SDL_IOFromDynamicMem()" };
    int i;

    for (i = 0; i < (int)SDL_arraysize(names); i++) {
        SDL_IOStream *stream = (i == 0) ? SDL_IOFromMem(NULL, 0) : (i == 1) ? SDL_IOFromConstMem(NULL, 0) : SDL_IOFromDynamicMem();
        SDL_IOStatus status;
        char buffer[4] = { 'a', 'b', 'c', 'd' };
        size_t size = 12345;
        size_t bytes;
        char *data;

        SDLTest_AssertCheck(stream != NULL, "Verify that %s does not return NULL", names[i]);
        if (!stream) {
            return TEST_ABORTED;
        }

        bytes = SDL_ReadIO(stream, buffer, sizeof(buffer));
        status = SDL_GetIOStatus(stream);
        SDLTest_AssertCheck(bytes == 0, "Verify result from SDL_ReadIO, expected 0, got %d", (int)bytes);
        SDLTest_AssertCheck(status == SDL_IO_STATUS_EOF, "Verify the status after reading, expected %d, got %d", (int)SDL_IO_STATUS_EOF, (int)status);
        SDLTest_AssertCheck(SDL_memcmp(buffer, "abcd", sizeof(buffer)) == 0, "Verify that the buffer is unchanged");

        data = (char *)SDL_LoadFile_IO(stream, &size, false);
        SDLTest_AssertCheck(data && size == 0 && *data == '\0', "Verify that SDL_LoadFile_IO returns an empty string");
        SDL_free(data);

        if (i == 0) {
            bytes = SDL_WriteIO(stream, buffer, sizeof(buffer));
            status = SDL_GetIOStatus(stream);
            SDLTest_AssertCheck(bytes == 0, "Verify result from SDL_WriteIO, expected 0, got %d", (int)bytes);
            SDLTest_AssertCheck(status == SDL_IO_STATUS_ERROR, "Verify the status after writing, expected %d, got %d", (int)SDL_IO_STATUS_ERROR, (int)status);
        }
        SDL_CloseIO(stream);
    }

    return TEST_COMPLETED;
}

/**
 * Tests the status after reading at the end of a file
 *
 * \sa SDL_ReadIO
 * \sa SDL_GetIOStatus
 */
static int SDLCALL iostrm_testFileReadAtEnd(void *arg)
{
    /* The size of the file, and of up to three reads. All but the last one can be done completely. */
    static const int sizes[][4] = {
        { 12, 100, 0, 0 },
        { 12, 5, 100, 0 },
        { 12, 2000, 0, 0 },
        { 1500, 2000, 0, 0 },
        { 1500, 1000, 501, 0 },
        { 1500, 10, 2000, 0 },
        { 1500, 1000, 500, 1 },
        { 4096, 4096, 1, 0 },
        { 4096, 2048, 1024, 1025 }
    };
    static Uint8 data[4096];
    static Uint8 buffer[4096];
    int i, j;

    for (i = 0; i < SDL_arraysize(data); ++i) {
        data[i] = (Uint8)(i % 251);
    }

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        const int file_size = sizes[i][0];
        int position = 0;
        SDL_IOStream *rw;

        SDLTest_AssertCheck(SDL_SaveFile(IOStreamWriteTestFilename, data, file_size), "Create a file with %d bytes", file_size);
        rw = SDL_IOFromFile(IOStreamWriteTestFilename, "rb");
        SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile does not return NULL");
        if (rw == NULL) {
            return TEST_ABORTED;
        }
        for (j = 1; j < SDL_arraysize(sizes[i]) && sizes[i][j]; ++j) {
            const int size = sizes[i][j];
            const int expected = SDL_min(size, file_size - position);
            const SDL_IOStatus expected_status = (expected < size) ? SDL_IO_STATUS_EOF : SDL_IO_STATUS_READY;
            const int result = (int)SDL_ReadIO(rw, buffer, size);
            const SDL_IOStatus status = SDL_GetIOStatus(rw);

            SDLTest_AssertCheck(result == expected, "Verify result of reading %d bytes at %d of %d, expected: %d, got: %d", size, position, file_size, expected, result);
            SDLTest_AssertCheck(status == expected_status, "Verify status, expected: %d, got: %d", (int)expected_status, (int)status);
            SDLTest_AssertCheck(SDL_memcmp(buffer, data + position, expected) == 0, "Verify that the data is correct");
            position += expected;
        }
        SDL_CloseIO(rw);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a failed seek is reported
 *
 * \sa SDL_SeekIO
 */
static int SDLCALL iostrm_testFileSeekFailure(void *arg)
{
    static const struct { Sint64 offset; SDL_IOWhence whence; } seeks[] = {
        { -1, SDL_IO_SEEK_SET },
        { -100, SDL_IO_SEEK_CUR },
        { -100, SDL_IO_SEEK_END }
    };
    SDL_IOStream *rw;
    Sint64 result;
    int i;

    rw = SDL_IOFromFile(IOStreamReadTestFilename, "rb");
    SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile does not return NULL");
    if (rw == NULL) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(seeks); ++i) {
        result = SDL_SeekIO(rw, 4, SDL_IO_SEEK_SET);
        SDLTest_AssertCheck(result == 4, "Verify result of seeking to 4, expected: 4, got: %" SDL_PRIs64, result);

        SDL_ClearError();
        result = SDL_SeekIO(rw, seeks[i].offset, seeks[i].whence);
        SDLTest_AssertCheck(result == -1, "Verify result of seeking to %" SDL_PRIs64 " with whence %d, expected: -1, got: %" SDL_PRIs64, seeks[i].offset, (int)seeks[i].whence, result);
        SDLTest_AssertCheck(*SDL_GetError() != '\0', "Verify that the error is set, got: '%s'", SDL_GetError());
    }

    SDL_CloseIO(rw);
    return TEST_COMPLETED;
}

/**
 * Tests the size of a file that is being written
 *
 * \sa SDL_GetIOSize
 */
static int SDLCALL iostrm_testFileSizeAfterWrite(void *arg)
{
    /* The position for each write, its size, and the size of the file afterwards */
    static const int writes[][3] = {
        { 0, 10, 10 },
        { 10, 5, 15 },
        { 0, 10, 15 },
        { 0, 16, 16 },
        { 16, 1020, 1036 },
        { 1036, 3000, 4036 },
        { 4036, 1, 4037 }
    };
    static Uint8 data[3000];
    SDL_IOStream *rw;
    Sint64 result;
    int i;

    rw = SDL_IOFromFile(IOStreamWriteTestFilename, "w+b");
    SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile does not return NULL");
    if (rw == NULL) {
        return TEST_ABORTED;
    }
    result = SDL_GetIOSize(rw);
    SDLTest_AssertCheck(result == 0, "Verify size of a new file, expected: 0, got: %" SDL_PRIs64, result);

    for (i = 0; i < SDL_arraysize(writes); ++i) {
        const int position = writes[i][0];
        const int size = writes[i][1];
        const int expected = writes[i][2];

        SDL_SeekIO(rw, position, SDL_IO_SEEK_SET);
        result = (Sint64)SDL_WriteIO(rw, data, size);
        SDLTest_AssertCheck(result == size, "Verify result of writing %d bytes at %d, got: %" SDL_PRIs64, size, position, result);
        result = SDL_GetIOSize(rw);
        SDLTest_AssertCheck(result == expected, "Verify size of the file, expected: %d, got: %" SDL_PRIs64, expected, result);
        result = SDL_TellIO(rw);
        SDLTest_AssertCheck(result == position + size, "Verify position in the file, expected: %d, got: %" SDL_PRIs64, position + size, result);
    }
    SDL_CloseIO(rw);

    rw = SDL_IOFromFile(IOStreamWriteTestFilename, "ab");
    SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile does not return NULL");
    if (rw == NULL) {
        return TEST_ABORTED;
    }
    result = (Sint64)SDL_WriteIO(rw, data, 10);
    SDLTest_AssertCheck(result == 10, "Verify result of appending 10 bytes, got: %" SDL_PRIs64, result);
    result = SDL_GetIOSize(rw);
    SDLTest_AssertCheck(result == 4047, "Verify size of the file, expected: 4047, got: %" SDL_PRIs64, result);
    SDL_CloseIO(rw);

    return TEST_COMPLETED;
}

/**
 * Tests that a failed seek doesn't change the position
 *
 * \sa SDL_SeekIO
 * \sa SDL_ReadIO
 */
static int SDLCALL iostrm_testFilePositionAfterSeekFailure(void *arg)
{
    static const struct { Sint64 offset; int whence; } seeks[] = {
        { -1, SDL_IO_SEEK_SET },
        { -100, SDL_IO_SEEK_CUR },
        { -3000, SDL_IO_SEEK_END },
        { 0, 99 }
    };
    static Uint8 data[2000];
    Uint8 buffer[4];
    SDL_IOStream *rw;
    Sint64 result;
    int i;

    for (i = 0; i < SDL_arraysize(data); ++i) {
        data[i] = (Uint8)(i % 251);
    }
    SDLTest_AssertCheck(SDL_SaveFile(IOStreamWriteTestFilename, data, sizeof(data)), "Create a file with %d bytes", (int)sizeof(data));

    for (i = 0; i < SDL_arraysize(seeks); ++i) {
        rw = SDL_IOFromFile(IOStreamWriteTestFilename, "rb");
        SDLTest_AssertCheck(rw != NULL, "Verify opening file with SDL_IOFromFile does not return NULL");
        if (rw == NULL) {
            return TEST_ABORTED;
        }
        result = (Sint64)SDL_ReadIO(rw, buffer, sizeof(buffer));
        SDLTest_AssertCheck(result == 4, "Verify result of reading 4 bytes, got: %" SDL_PRIs64, result);

        result = SDL_SeekIO(rw, seeks[i].offset, (SDL_IOWhence)seeks[i].whence);
        SDLTest_AssertCheck(result == -1, "Verify result of seeking to %" SDL_PRIs64 " with whence %d, expected: -1, got: %" SDL_PRIs64, seeks[i].offset, (int)seeks[i].whence, result);

        result = (Sint64)SDL_ReadIO(rw, buffer, sizeof(buffer));
        SDLTest_AssertCheck(result == 4, "Verify result of reading 4 bytes, got: %" SDL_PRIs64, result);
        SDLTest_AssertCheck(buffer[0] == data[4], "Verify the next byte, expected: %d, got: %d", data[4], buffer[0]);
        result = SDL_TellIO(rw);
        SDLTest_AssertCheck(result == 8, "Verify the position, expected: 8, got: %" SDL_PRIs64, result);

        result = SDL_SeekIO(rw, 100, SDL_IO_SEEK_CUR);
        SDLTest_AssertCheck(result == 108, "Verify result of a good seek, expected: 108, got: %" SDL_PRIs64, result);
        result = (Sint64)SDL_ReadIO(rw, buffer, sizeof(buffer));
        SDLTest_AssertCheck(result == 4 && buffer[0] == data[108], "Verify the next byte, expected: %d, got: %d", data[108], buffer[0]);
        SDL_CloseIO(rw);
    }

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* IOStream test cases */
static const SDLTest_TestCaseReference iostrmTest1 = {
    iostrm_testParamNegative, "iostrm_testParamNegative", "Negative test for SDL_IOFromFile parameters", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest2 = {
    iostrm_testMem, "iostrm_testMem", "Tests opening from memory", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest3 = {
    iostrm_testConstMem, "iostrm_testConstMem", "Tests opening from (const) memory", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest4 = {
    iostrm_testDynamicMem, "iostrm_testDynamicMem", "Tests opening dynamic memory", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest5 = {
    iostrm_testFileRead, "iostrm_testFileRead", "Tests reading from a file", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest6 = {
    iostrm_testFileWrite, "iostrm_testFileWrite", "Test writing to a file", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest7 = {
    iostrm_testAllocFree, "iostrm_testAllocFree", "Test alloc and free of RW context", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest8 = {
    iostrm_testFileWriteReadEndian, "iostrm_testFileWriteReadEndian", "Test writing and reading via the Endian aware functions", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest9 = {
    iostrm_testCompareRWFromMemWithRWFromFile, "iostrm_testCompareRWFromMemWithRWFromFile", "Compare RWFromMem and RWFromFile IOStream for read and seek", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest10 = {
    iostrm_testMemWithFree, "iostrm_testMemWithFree", "Tests opening from memory with free on close", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest11 = {
    iostrm_testMemEmpty, "iostrm_testMemEmpty", "Tests opening empty memory stream", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTest12 = {
    iostrm_testConstMemEmpty, "iostrm_testConstMemEmpty", "Tests opening empty (const) memory stream", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestSaveFilePartialWrites = {
    iostrm_testSaveFilePartialWrites, "iostrm_testSaveFilePartialWrites", "Tests saving to a stream that takes the data in pieces", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestSaveFileCloseFailure = {
    iostrm_testSaveFileCloseFailure, "iostrm_testSaveFileCloseFailure", "Tests saving to a stream that fails when it is closed", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestSaveFileInvalidParam = {
    iostrm_testSaveFileInvalidParam, "iostrm_testSaveFileInvalidParam", "Tests saving without a stream or without data", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestMemSeekLargeOffset = {
    iostrm_testMemSeekLargeOffset, "iostrm_testMemSeekLargeOffset", "Tests seeking far outside of a memory stream", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestLoadFileUnknownSize = {
    iostrm_testLoadFileUnknownSize, "iostrm_testLoadFileUnknownSize", "Tests loading from streams that don't know their size", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestLoadFileReadStatus = {
    iostrm_testLoadFileReadStatus, "iostrm_testLoadFileReadStatus", "Tests loading across short reads, EOF and read errors", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestFlushDevice = {
    iostrm_testFlushDevice, "iostrm_testFlushDevice", "Tests flushing a device that can't be synced", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestWriteDiskFull = {
    iostrm_testWriteDiskFull, "iostrm_testWriteDiskFull", "Tests that a write that fails halfway is reported as an error", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestSaveFilePartialWriteError = {
    iostrm_testSaveFilePartialWriteError, "iostrm_testSaveFilePartialWriteError", "Tests that saving stops if a write fails halfway", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestMemNull = {
    iostrm_testMemNull, "iostrm_testMemNull", "Tests memory streams that have no memory at all", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestFileReadAtEnd = {
    iostrm_testFileReadAtEnd, "iostrm_testFileReadAtEnd", "Tests the status after reading at the end of a file", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestFileSeekFailure = {
    iostrm_testFileSeekFailure, "iostrm_testFileSeekFailure", "Tests that a failed seek is reported", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestFileSizeAfterWrite = {
    iostrm_testFileSizeAfterWrite, "iostrm_testFileSizeAfterWrite", "Tests the size of a file that is being written", TEST_ENABLED
};

static const SDLTest_TestCaseReference iostrmTestFilePositionAfterSeekFailure = {
    iostrm_testFilePositionAfterSeekFailure, "iostrm_testFilePositionAfterSeekFailure", "Tests that a failed seek doesn't change the position", TEST_ENABLED
};

/* Sequence of IOStream test cases */
static const SDLTest_TestCaseReference *iostrmTests[] = {
    &iostrmTest1, &iostrmTest2, &iostrmTest3, &iostrmTest4, &iostrmTest5, &iostrmTest6,
    &iostrmTest7, &iostrmTest8, &iostrmTest9, &iostrmTest10, &iostrmTest11, &iostrmTest12,
    &iostrmTestSaveFilePartialWrites, &iostrmTestSaveFileCloseFailure, &iostrmTestSaveFileInvalidParam,
    &iostrmTestMemSeekLargeOffset, &iostrmTestLoadFileUnknownSize, &iostrmTestLoadFileReadStatus, &iostrmTestFlushDevice,
    &iostrmTestWriteDiskFull, &iostrmTestSaveFilePartialWriteError, &iostrmTestMemNull,
    &iostrmTestFileReadAtEnd, &iostrmTestFileSeekFailure, &iostrmTestFileSizeAfterWrite,
    &iostrmTestFilePositionAfterSeekFailure,
    NULL
};

/* IOStream test suite (global) */
SDLTest_TestSuiteReference iostrmTestSuite = {
    "IOStream",
    IOStreamSetUp,
    iostrmTests,
    IOStreamTearDown
};
