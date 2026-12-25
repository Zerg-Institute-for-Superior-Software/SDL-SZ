/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/
/* Tests of the parser for HID report descriptors, which come from the device */

/* The tests count failed assertions */
#undef SDL_ASSERT_LEVEL
#define SDL_ASSERT_LEVEL 2

#include "SDL_internal.h"

#include "joystick/hidapi/SDL_report_descriptor.c"

#include "regression.h"

#define MAX_ALLOCATION (256 * 1024)

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static bool allocated_too_much;

static void *SDLCALL LimitedRealloc(void *mem, size_t size)
{
    if (size > MAX_ALLOCATION) {
        allocated_too_much = true;
        return NULL;
    }
    return original_realloc(mem, size);
}

/* Parses the descriptor without letting it use up the memory of the machine */
static SDL_ReportDescriptor *ParseWithLimit(const Uint8 *descriptor, size_t size)
{
    SDL_ReportDescriptor *result;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(original_malloc, original_calloc, LimitedRealloc, original_free);
    allocated_too_much = false;
    result = SDL_ParseReportDescriptor(descriptor, size);
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    return result;
}

static void CheckField(const SDL_ReportDescriptor *descriptor, int index, Uint32 usage, int bit_offset, int bit_size)
{
    REQUIRE(index < descriptor->field_count);
    CHECK_INT(descriptor->fields[index].usage, usage);
    CHECK_INT(descriptor->fields[index].bit_offset, bit_offset);
    CHECK_INT(descriptor->fields[index].bit_size, bit_size);
}

static void huge_usage_range(void)
{
    static const Uint8 huge[] = {
        0x05, 0x09,                   /* Usage Page (Button) */
        0x19, 0x01,                   /* Usage Minimum (1) */
        0x2b, 0xff, 0xff, 0xff, 0xff, /* Usage Maximum (0xffffffff) */
        0x75, 0x01,                   /* Report Size (1) */
        0x95, 0x03,                   /* Report Count (3) */
        0x81, 0x02                    /* Input (Variable) */
    };
    static const Uint8 gamepad[] = {
        0x05, 0x01, /* Usage Page (Generic Desktop) */
        0x09, 0x05, /* Usage (Game Pad) */
        0xa1, 0x01, /* Collection (Application) */
        0x85, 0x01, /*   Report ID (1) */
        0x05, 0x09, /*   Usage Page (Button) */
        0x19, 0x01, /*   Usage Minimum (1) */
        0x29, 0x0a, /*   Usage Maximum (10) */
        0x75, 0x01, /*   Report Size (1) */
        0x95, 0x0a, /*   Report Count (10) */
        0x81, 0x02, /*   Input (Variable) */
        0x95, 0x06, /*   Report Count (6) */
        0x81, 0x03, /*   Input (Constant) */
        0x05, 0x01, /*   Usage Page (Generic Desktop) */
        0x09, 0x30, /*   Usage (X) */
        0x09, 0x31, /*   Usage (Y) */
        0x75, 0x10, /*   Report Size (16) */
        0x95, 0x02, /*   Report Count (2) */
        0x81, 0x02, /*   Input (Variable) */
        0x05, 0x09, /*   Usage Page (Button) */
        0x19, 0x11, /*   Usage Minimum (17) */
        0x29, 0x12, /*   Usage Maximum (18) */
        0x75, 0x04, /*   Report Size (4) */
        0x95, 0x04, /*   Report Count (4) */
        0x81, 0x02, /*   Input (Variable) */
        0xc0        /* End Collection */
    };
    SDL_ReportDescriptor *descriptor;
    int i;

    descriptor = ParseWithLimit(huge, sizeof(huge));
    CHECK(!allocated_too_much);
    REQUIRE(descriptor != NULL);
    CHECK_INT(descriptor->field_count, 3);
    for (i = 0; i < 3; ++i) {
        CheckField(descriptor, i, 0x00090001 + i, i, 1);
    }
    SDL_DestroyDescriptor(descriptor);

    /* The last usage is for all the fields that are left */
    descriptor = ParseWithLimit(gamepad, sizeof(gamepad));
    CHECK(!allocated_too_much);
    REQUIRE(descriptor != NULL);
    CHECK_INT(descriptor->field_count, 16);
    for (i = 0; i < 10; ++i) {
        CheckField(descriptor, i, 0x00090001 + i, i, 1);
    }
    CheckField(descriptor, 10, 0x00010030, 16, 16);
    CheckField(descriptor, 11, 0x00010031, 32, 16);
    CheckField(descriptor, 12, 0x00090011, 48, 4);
    CheckField(descriptor, 13, 0x00090012, 52, 4);
    CheckField(descriptor, 14, 0x00090012, 56, 4);
    CheckField(descriptor, 15, 0x00090012, 60, 4);
    SDL_DestroyDescriptor(descriptor);
}

static void huge_reports(void)
{
    static const Uint8 count[] = {
        0x05, 0x01,                   /* Usage Page (Generic Desktop) */
        0x09, 0x30,                   /* Usage (X) */
        0x75, 0x01,                   /* Report Size (1) */
        0x97, 0xff, 0xff, 0xff, 0xff, /* Report Count (0xffffffff) */
        0x81, 0x02                    /* Input (Variable) */
    };
    static const Uint8 padding[] = {
        0x75, 0x08,                   /* Report Size (8) */
        0x97, 0xff, 0xff, 0xff, 0xff, /* Report Count (0xffffffff) */
        0x81, 0x03                    /* Input (Constant) */
    };
    static const Uint8 size[] = {
        0x05, 0x01,                   /* Usage Page (Generic Desktop) */
        0x09, 0x30,                   /* Usage (X) */
        0x77, 0xff, 0xff, 0xff, 0x7f, /* Report Size (0x7fffffff) */
        0x95, 0x02,                   /* Report Count (2) */
        0x81, 0x02                    /* Input (Variable) */
    };
    static const Uint8 bytes[] = {
        0x06, 0x00, 0xff, /* Usage Page (Vendor Defined) */
        0x09, 0x01,       /* Usage (1) */
        0x75, 0x08,       /* Report Size (8) */
        0x96, 0xff, 0x01, /* Report Count (511) */
        0x81, 0x02        /* Input (Variable) */
    };
    Uint8 reports[1024] = {
        0x05, 0x01,       /* Usage Page (Generic Desktop) */
        0x75, 0x01,       /* Report Size (1) */
        0x96, 0x00, 0x10  /* Report Count (4096) */
    };
    SDL_ReportDescriptor *descriptor;
    int i, length = 7;

    CHECK(ParseWithLimit(count, sizeof(count)) == NULL);
    CHECK(!allocated_too_much);
    CHECK(ParseWithLimit(padding, sizeof(padding)) == NULL);
    CHECK(!allocated_too_much);
    CHECK(ParseWithLimit(size, sizeof(size)) == NULL);
    CHECK(!allocated_too_much);

    /* Each report starts at bit 0, but all of them together are too much */
    for (i = 1; i < 128; ++i) {
        reports[length++] = 0x85; /* Report ID (i) */
        reports[length++] = (Uint8)i;
        reports[length++] = 0x09; /* Usage (X) */
        reports[length++] = 0x30;
        reports[length++] = 0x81; /* Input (Variable) */
        reports[length++] = 0x02;
    }
    CHECK(ParseWithLimit(reports, length) == NULL);
    CHECK(!allocated_too_much);

    /* This is big, but there are such devices */
    descriptor = ParseWithLimit(bytes, sizeof(bytes));
    CHECK(!allocated_too_much);
    REQUIRE(descriptor != NULL);
    CHECK_INT(descriptor->field_count, 511);
    CheckField(descriptor, 510, 0xff000001, 510 * 8, 8);
    SDL_DestroyDescriptor(descriptor);
}

static int num_assertions;

static SDL_AssertState SDLCALL CountAssertion(const SDL_AssertData *data, void *userdata)
{
    ++num_assertions;
    return SDL_ASSERTION_IGNORE;
}

static void field_sizes(void)
{
    static const Uint8 ones[4] = { 0xff, 0xff, 0xff, 0xff };
    static const Uint8 sticks[3] = { 0x23, 0xc1, 0xab };
    Uint32 value;
    int bits;

    SDL_SetAssertionHandler(CountAssertion, NULL);

    for (bits = 1; bits <= 32; ++bits) {
        value = 0;
        CHECK(SDL_ReadReportData(ones, sizeof(ones), 0, bits, &value));
        CHECK_INT(value, 0xffffffff >> (32 - bits));
    }

    /* Two axes with 12 bits */
    CHECK(SDL_ReadReportData(sticks, sizeof(sticks), 0, 12, &value));
    CHECK_INT(value, 0x123);
    CHECK(SDL_ReadReportData(sticks, sizeof(sticks), 12, 12, &value));
    CHECK_INT(value, 0xabc);
    CHECK_INT(num_assertions, 0);

    SDL_SetAssertionHandler(NULL, NULL);
}

static void field_bounds(void)
{
    static const Uint8 bytes[5] = { 0x12, 0x34, 0x56, 0x78, 0x9a };
    Uint8 *report = (Uint8 *)SDL_malloc(2);
    Uint32 value;

    REQUIRE(report != NULL);
    report[0] = 0x12;
    report[1] = 0x34;

    /* The controller sent less than its descriptor says */
    value = 1;
    CHECK(!SDL_ReadReportData(report, 2, 8, 16, &value));
    CHECK_INT(value, 0);
    value = 1;
    CHECK(!SDL_ReadReportData(report, 2, 9, 8, &value));
    CHECK_INT(value, 0);
    CHECK(!SDL_ReadReportData(report, 2, 16, 1, &value));
    CHECK(!SDL_ReadReportData(report, 0, 0, 1, &value));
    CHECK(SDL_ReadReportData(report, 2, 0, 16, &value));
    CHECK_INT(value, 0x3412);
    CHECK(SDL_ReadReportData(report, 2, 9, 7, &value));
    CHECK_INT(value, 0x1a);
    SDL_free(report);

    /* A field can be in one byte more than it needs for its size */
    CHECK(SDL_ReadReportData(bytes, sizeof(bytes), 7, 10, &value));
    CHECK_INT(value, 0x068);
    CHECK(SDL_ReadReportData(bytes, sizeof(bytes), 2, 32, &value));
    CHECK_INT(value, 0x9e158d04);
    CHECK(SDL_ReadReportData(bytes, sizeof(bytes), 8, 32, &value));
    CHECK_INT(value, 0x9a785634);

    /* This doesn't fit into the value */
    CHECK(!SDL_ReadReportData(bytes, sizeof(bytes), 0, 33, &value));
    CHECK(!SDL_ReadReportData(bytes, sizeof(bytes), 0, 40, &value));
}

static void collection_usages(void)
{
    static const Uint8 gamepad_with_physical[] = {
        0x05, 0x01, /* Usage Page (Generic Desktop) */
        0x09, 0x05, /* Usage (Game Pad) */
        0xa1, 0x01, /* Collection (Application) */
        0x09, 0x01, /*   Usage (Pointer) */
        0xa1, 0x00, /*   Collection (Physical) */
        0x09, 0x30, /*     Usage (X) */
        0x75, 0x08, /*     Report Size (8) */
        0x95, 0x01, /*     Report Count (1) */
        0x81, 0x02, /*     Input (Variable) */
        0xc0,       /*   End Collection */
        0xc0        /* End Collection */
    };
    SDL_ReportDescriptor *descriptor;

    CHECK(!SDL_DescriptorHasCollectionUsage(NULL, 0x01, 0x05, 0x01));

    descriptor = ParseWithLimit(gamepad_with_physical, sizeof(gamepad_with_physical));
    CHECK(!allocated_too_much);
    REQUIRE(descriptor != NULL);
    CHECK_INT(descriptor->collection_count, 2);
    CHECK(SDL_DescriptorHasCollectionUsage(descriptor, 0x01, 0x05, 0x01));
    CHECK(SDL_DescriptorHasCollectionUsage(descriptor, 0x01, 0x01, 0x00));
    CHECK(!SDL_DescriptorHasCollectionUsage(descriptor, 0x01, 0x05, 0x00));
    CHECK(!SDL_DescriptorHasCollectionUsage(descriptor, 0x01, 0x04, 0x01));
    CHECK(!SDL_DescriptorHasCollectionUsage(descriptor, 0x01, 0x02, 0x01));
    SDL_DestroyDescriptor(descriptor);
}

static void truncated_collection_bounds(void)
{
    /* Exact 1-byte heap allocation: MainTagCollection with size == 0 (0xA0).
     * Previously caused a 1-byte heap-buffer-overflow reading *data.
     */
    Uint8 *one_byte = (Uint8 *)SDL_malloc(1);
    SDL_ReportDescriptor *descriptor;
    Uint8 *many_collections;
    size_t many_size = (size_t)(MAX_COLLECTIONS + 8);
    size_t i;

    REQUIRE(one_byte != NULL);
    one_byte[0] = 0xa0;
    descriptor = ParseWithLimit(one_byte, 1);
    CHECK(!allocated_too_much);
    REQUIRE(descriptor != NULL);
    CHECK_INT(descriptor->collection_count, 1);
    CHECK_INT(descriptor->collections[0].usage, 0);
    CHECK_INT(descriptor->collections[0].type, 0);
    SDL_DestroyDescriptor(descriptor);
    SDL_free(one_byte);

    /* Usage preceding a zero-length Collection (implicit Physical type 0) */
    Uint8 *preceded = (Uint8 *)SDL_malloc(5);
    REQUIRE(preceded != NULL);
    preceded[0] = 0x05;
    preceded[1] = 0x01;
    preceded[2] = 0x09;
    preceded[3] = 0x05;
    preceded[4] = 0xa0;
    descriptor = ParseWithLimit(preceded, 5);
    CHECK(!allocated_too_much);
    REQUIRE(descriptor != NULL);
    CHECK(SDL_DescriptorHasCollectionUsage(descriptor, 0x01, 0x05, 0x00));
    SDL_DestroyDescriptor(descriptor);
    SDL_free(preceded);

    /* Excessive collection count must fail cleanly instead of unbounded growth */
    many_collections = (Uint8 *)SDL_malloc(many_size);
    REQUIRE(many_collections != NULL);
    for (i = 0; i < many_size; ++i) {
        many_collections[i] = 0xa0;
    }
    CHECK(ParseWithLimit(many_collections, many_size) == NULL);
    CHECK(!allocated_too_much);
    SDL_free(many_collections);
}

static const RegressionCase cases[] = {
    { "huge_usage_range", huge_usage_range },
    { "huge_reports", huge_reports },
    { "field_sizes", field_sizes },
    { "field_bounds", field_bounds },
    { "collection_usages", collection_usages },
    { "truncated_collection_bounds", truncated_collection_bounds },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);

    SDL_Quit();
    return result;
}
