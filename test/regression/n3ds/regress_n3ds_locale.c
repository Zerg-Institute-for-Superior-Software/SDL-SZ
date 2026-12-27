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
#include "locale/SDL_syslocale.h"

#include <3ds.h>

#include "regression.h"

static struct
{
    Result init_result;
    Result lang_result;
    u8 language;
    Result country_info_result;
    u8 country;
    Result country_str_result;
    u8 country_str[2];
    int init_calls;
    int exit_calls;
} fake_cfgu;

Result cfguInit(void)
{
    ++fake_cfgu.init_calls;
    return fake_cfgu.init_result;
}

void cfguExit(void)
{
    ++fake_cfgu.exit_calls;
}

Result CFGU_GetSystemLanguage(u8 *language)
{
    if (R_SUCCEEDED(fake_cfgu.lang_result)) {
        *language = fake_cfgu.language;
    }
    return fake_cfgu.lang_result;
}

Result CFGU_GetConfigInfoBlk2(u32 size, u32 id, void *data)
{
    CHECK_INT(size, 4);
    CHECK_INT(id, 0xB0000);
    if (size == 4 && R_SUCCEEDED(fake_cfgu.country_info_result)) {
        const u8 block[4] = { 0, 0, 1, fake_cfgu.country };
        SDL_memcpy(data, block, sizeof(block));
    }
    return fake_cfgu.country_info_result;
}

Result CFGU_GetCountryCodeString(u16 code, u16 *string)
{
    CHECK_INT(code, fake_cfgu.country);
    if (R_SUCCEEDED(fake_cfgu.country_str_result)) {
        *string = (u16)(fake_cfgu.country_str[0] | (fake_cfgu.country_str[1] << 8));
    }
    return fake_cfgu.country_str_result;
}

static void ResetFakeCFGU(void)
{
    SDL_zero(fake_cfgu);
    fake_cfgu.language = CFG_LANGUAGE_EN;
    fake_cfgu.country = 110;
    fake_cfgu.country_str[0] = 'G';
    fake_cfgu.country_str[1] = 'B';
}

static void country_override_and_bounds(void)
{
    char buf[16];
    char *small_buf;

    /* Detailed country code overrides default en_US -> en_GB */
    ResetFakeCFGU();
    SDL_zeroa(buf);
    CHECK(SDL_SYS_GetPreferredLocales(buf, sizeof(buf)));
    CHECK(SDL_strcmp(buf, "en_GB") == 0);
    CHECK_INT(fake_cfgu.init_calls, 1);
    CHECK_INT(fake_cfgu.exit_calls, 1);

    /* Fallback to default language locale if country info fails */
    ResetFakeCFGU();
    fake_cfgu.country_info_result = -1;
    SDL_zeroa(buf);
    CHECK(SDL_SYS_GetPreferredLocales(buf, sizeof(buf)));
    CHECK(SDL_strcmp(buf, "en_US") == 0);
    CHECK_INT(fake_cfgu.exit_calls, 1);

    ResetFakeCFGU();
    fake_cfgu.country_str_result = -1;
    CHECK(SDL_SYS_GetPreferredLocales(buf, sizeof(buf)));
    CHECK(SDL_strcmp(buf, "en_US") == 0);
    CHECK_INT(fake_cfgu.exit_calls, 1);

    /* A one-byte result must not replace half of the default country. */
    ResetFakeCFGU();
    fake_cfgu.country_str[1] = '\0';
    CHECK(SDL_SYS_GetPreferredLocales(buf, sizeof(buf)));
    CHECK(SDL_strcmp(buf, "en_US") == 0);

    /* Empty country code */
    ResetFakeCFGU();
    fake_cfgu.country_str[0] = '\0';
    fake_cfgu.country_str[1] = '\0';
    SDL_zeroa(buf);
    CHECK(SDL_SYS_GetPreferredLocales(buf, sizeof(buf)));
    CHECK(SDL_strcmp(buf, "en_US") == 0);
    CHECK_INT(fake_cfgu.exit_calls, 1);

    /* Out-of-range language index must fail cleanly and balance cfguExit */
    ResetFakeCFGU();
    fake_cfgu.language = 12;
    SDL_zeroa(buf);
    CHECK(!SDL_SYS_GetPreferredLocales(buf, sizeof(buf)));
    CHECK_INT(fake_cfgu.exit_calls, 1);

    /* cfguInit failure must fail cleanly without calling cfguExit */
    ResetFakeCFGU();
    fake_cfgu.init_result = -1;
    SDL_zeroa(buf);
    CHECK(!SDL_SYS_GetPreferredLocales(buf, sizeof(buf)));
    CHECK_INT(fake_cfgu.exit_calls, 0);

    /* Exact-sized small buffers (buflen <= 5) must never overflow under ASan */
    for (size_t sz = 1; sz <= 6; ++sz) {
        ResetFakeCFGU();
        small_buf = (char *)SDL_malloc(sz);
        REQUIRE(small_buf != NULL);
        CHECK(SDL_SYS_GetPreferredLocales(small_buf, sz));
        CHECK_INT((int)SDL_strlen(small_buf), (int)(sz < 6 ? sz - 1 : 5));
        if (sz == 6) {
            CHECK(SDL_strcmp(small_buf, "en_GB") == 0);
        }
        SDL_free(small_buf);
    }
}

static const RegressionCase cases[] = {
    { "country_override_and_bounds", country_override_and_bounds },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
