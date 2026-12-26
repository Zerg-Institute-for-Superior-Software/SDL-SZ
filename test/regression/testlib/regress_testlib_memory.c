/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDLTest_TrackAllocations() on top of an allocator that can fail or move a block at the worst moment */

#include "SDL_internal.h"

#include "test/SDL_test_memory.c"

#include "regression.h"

/* Different sizes, so that the blocks can be told apart in the report */
#define FIRST_SIZE   4444
#define SECOND_SIZE  5555
#define THREAD_SIZE  3333
#define OTHER_SIZE   2222

static SDL_AtomicInt num_blocks;
static int successful_reallocs = -1;    /* realloc() fails after this number of calls, unless it is negative */

static int failed_assertions;
static const char *wanted;
static int found;

static void *failing_block;     /* realloc() fails for this block */
static void *moving_block;      /* realloc() moves this block, and another thread gets its old address */
static void *released_block;
static void *thread_block;
static SDL_Semaphore *block_released;
static SDL_Semaphore *block_reused;

static void *SDLCALL TestMalloc(size_t size)
{
    if (size == THREAD_SIZE && released_block) {
        void *mem = released_block;
        released_block = NULL;
        return mem;
    }
    SDL_AddAtomicInt(&num_blocks, 1);
    return malloc(size);
}

static void *SDLCALL TestCalloc(size_t nmemb, size_t size)
{
    SDL_AddAtomicInt(&num_blocks, 1);
    return calloc(nmemb, size);
}

static void *SDLCALL TestRealloc(void *mem, size_t size)
{
    if (mem && mem == failing_block) {
        return NULL;
    }
    if (successful_reallocs >= 0 && successful_reallocs-- == 0) {
        return NULL;
    }
    if (mem && mem == moving_block) {
        void *new_mem = malloc(size);
        REQUIRE(new_mem != NULL);
        SDL_AddAtomicInt(&num_blocks, 1);
        memcpy(new_mem, mem, SDL_min(size, FIRST_SIZE));
        moving_block = NULL;
        released_block = mem;
        SDL_SignalSemaphore(block_released);
        SDL_WaitSemaphoreTimeout(block_reused, 5000);
        return new_mem;
    }
    if (!mem) {
        SDL_AddAtomicInt(&num_blocks, 1);
    }
    return realloc(mem, size);
}

static void SDLCALL TestFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_blocks, -1);
    }
    free(mem);
}

static SDL_AssertState SDLCALL CountAssertion(const SDL_AssertData *data, void *userdata)
{
    ++failed_assertions;
    return SDL_ASSERTION_IGNORE;
}

static void SDLCALL FindInMessage(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    const char *position = message;

    while ((position = strstr(position, wanted)) != NULL) {
        ++found;
        ++position;
    }
}

/* Returns how often the text is in the report about allocations */
static int CountInReport(const char *text)
{
    SDL_LogOutputFunction function;
    void *userdata;

    wanted = text;
    found = 0;
    SDL_GetLogOutputFunction(&function, &userdata);
    SDL_SetLogOutputFunction(FindInMessage, NULL);
    SDLTest_LogAllocations();
    SDL_SetLogOutputFunction(function, userdata);
    return found;
}

static int CountBlocks(size_t size)
{
    char text[32];

    SDL_snprintf(text, sizeof(text), ": %d bytes\n", (int)size);
    return CountInReport(text);
}

/* This only works in a process that hasn't called SDLTest_TrackAllocations() yet */
static void realloc_of_earlier_block(void)
{
    char *earlier, *resized;

    earlier = (char *)SDL_malloc(FIRST_SIZE);
    resized = (char *)SDL_malloc(FIRST_SIZE);
    REQUIRE(earlier != NULL && resized != NULL);
    memset(resized, 'x', FIRST_SIZE);

    SDLTest_TrackAllocations();
    CHECK_INT(CountBlocks(FIRST_SIZE), 0);

    SDL_free(earlier);
    CHECK_INT(failed_assertions, 0);

    resized = (char *)SDL_realloc(resized, SECOND_SIZE);
    REQUIRE(resized != NULL);
    CHECK_INT(failed_assertions, 0);
    CHECK(resized[0] == 'x' && resized[FIRST_SIZE - 1] == 'x');
    CHECK_INT(CountBlocks(SECOND_SIZE), 1);

    SDL_free(resized);
    CHECK_INT(CountBlocks(SECOND_SIZE), 0);
    CHECK_INT(failed_assertions, 0);
}

static void realloc_fails(void)
{
    static void *others[10000];
    int num_others = 0;
    void *mem;

    SDLTest_TrackAllocations();

    mem = SDL_malloc(FIRST_SIZE);
    REQUIRE(mem != NULL);
    CHECK_INT(CountBlocks(FIRST_SIZE), 1);

    /* The last one of the other blocks is in the same list as the first block */
    do {
        REQUIRE(num_others < SDL_arraysize(others));
        others[num_others] = SDL_malloc(OTHER_SIZE);
        REQUIRE(others[num_others] != NULL);
    } while (get_allocation_bucket(others[num_others++]) != get_allocation_bucket(mem));

    /* The block remains valid if it can't be resized */
    failing_block = mem;
    CHECK(SDL_realloc(mem, SECOND_SIZE) == NULL);
    failing_block = NULL;
    CHECK_INT(CountBlocks(FIRST_SIZE), 1);
    CHECK_INT(CountBlocks(SECOND_SIZE), 0);
    CHECK_INT(CountBlocks(OTHER_SIZE), num_others);
    CHECK_INT(CountInReport("unknown frees"), 0);

    mem = SDL_realloc(mem, SECOND_SIZE);
    REQUIRE(mem != NULL);
    CHECK_INT(CountBlocks(FIRST_SIZE), 0);
    CHECK_INT(CountBlocks(SECOND_SIZE), 1);

    SDL_free(mem);
    while (num_others > 0) {
        SDL_free(others[--num_others]);
    }
    CHECK_INT(CountBlocks(SECOND_SIZE), 0);
    CHECK_INT(CountBlocks(OTHER_SIZE), 0);
    CHECK_INT(CountInReport("unknown frees"), 0);
    CHECK_INT(failed_assertions, 0);
}

static int SDLCALL ReuseReleasedBlock(void *data)
{
    SDL_WaitSemaphore(block_released);
    thread_block = SDL_malloc(THREAD_SIZE);
    SDL_SignalSemaphore(block_reused);
    return 0;
}

static void realloc_address_reused_by_thread(void)
{
    SDL_Thread *thread;
    void *mem, *new_mem;

    SDLTest_TrackAllocations();

    block_released = SDL_CreateSemaphore(0);
    block_reused = SDL_CreateSemaphore(0);
    REQUIRE(block_released != NULL && block_reused != NULL);
    thread = SDL_CreateThread(ReuseReleasedBlock, "reuse", NULL);
    REQUIRE(thread != NULL);

    mem = SDL_malloc(FIRST_SIZE);
    REQUIRE(mem != NULL);
    moving_block = mem;
    new_mem = SDL_realloc(mem, SECOND_SIZE);
    SDL_WaitThread(thread, NULL);
    REQUIRE(new_mem != NULL);
    REQUIRE(thread_block == mem);

    CHECK_INT(CountBlocks(FIRST_SIZE), 0);
    CHECK_INT(CountBlocks(SECOND_SIZE), 1);
    CHECK_INT(CountBlocks(THREAD_SIZE), 1);

    SDL_free(new_mem);
    SDL_free(thread_block);
    CHECK_INT(CountBlocks(SECOND_SIZE), 0);
    CHECK_INT(CountBlocks(THREAD_SIZE), 0);
    CHECK_INT(CountInReport("unknown frees"), 0);
    CHECK_INT(failed_assertions, 0);

    SDL_DestroySemaphore(block_released);
    SDL_DestroySemaphore(block_reused);
}

/* There is no report if it can't be allocated, and nothing is left of it */
static void report_out_of_memory(void)
{
    bool failed = true;
    void *mem;
    void *extra[10];
    int i;

    /* Initialize the process environment before tracking allocations so SDL_Log()
     * does not add hundreds of Windows environment entries to the tracked report
     * and turn this OOM stress loop into O(N^2) DbgHelp symbol lookups. */
    (void)SDL_GetEnvironment();

    SDLTest_TrackAllocations();
    mem = SDL_malloc(FIRST_SIZE);
    REQUIRE(mem != NULL);
    /* Allocate enough extra blocks so the formatted report exceeds the initial
     * 256-byte capacity even without stack symbol frames, exercising both the
     * initial allocation failure and growth realloc() OOM cleanup paths. */
    for (i = 0; i < (int)SDL_arraysize(extra); ++i) {
        extra[i] = SDL_malloc(OTHER_SIZE);
        REQUIRE(extra[i] != NULL);
    }

    /* The first call may also initialize something that is kept */
    CHECK_INT(CountBlocks(FIRST_SIZE), 1);

    for (i = 0; failed; ++i) {
        const int before = SDL_GetAtomicInt(&num_blocks);
        int reports;

        successful_reallocs = i;
        reports = CountBlocks(FIRST_SIZE);
        failed = (successful_reallocs < 0);
        successful_reallocs = -1;

        printf("realloc() call %d %s\n", i, failed ? "failed" : "was not made");
        CHECK_INT(reports, failed ? 0 : 1);
        CHECK_INT(SDL_GetAtomicInt(&num_blocks), before);
    }

    /* At least the initial allocation and one capacity-doubling growth realloc */
    CHECK(i >= 2);
    for (i = 0; i < (int)SDL_arraysize(extra); ++i) {
        SDL_free(extra[i]);
    }
    SDL_free(mem);
}

static const RegressionCase cases[] = {
    { "realloc_of_earlier_block", realloc_of_earlier_block },
    { "realloc_fails", realloc_fails },
    { "realloc_address_reused_by_thread", realloc_address_reused_by_thread },
    { "report_out_of_memory", report_out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    /* This must be done before SDL allocates anything */
    SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree);
    SDL_SetAssertionHandler(CountAssertion, NULL);

    return RunRegressionCases(argc, argv, cases);
}
