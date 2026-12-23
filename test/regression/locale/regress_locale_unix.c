/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL_GetPreferredLocales() with the code for Unix, which reads LANG and LANGUAGE. It only
   needs SDL's own functions, so this runs on all platforms. */

#include "SDL_internal.h"

#undef SDL_SYS_GetPreferredLocales
#define SDL_SYS_GetPreferredLocales UnixGetPreferredLocales
#include "../../../src/locale/unix/SDL_syslocale.c"
#include "../../../src/locale/SDL_locale.c"

#include "regression.h"

#define GUARD_SIZE 16

static void SetVariable(const char *name, const char *value)
{
    if (value) {
        REQUIRE(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value, true));
    } else {
        REQUIRE(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name));
    }
}

/* Calls the function for Unix and checks that it doesn't write behind the buffer */
static void GetLocaleList(char *buf, size_t buflen)
{
    int i;

    SDL_memset(buf, 0, buflen);
    SDL_memset(buf + buflen, 0x5A, GUARD_SIZE);
    CHECK(UnixGetPreferredLocales(buf, buflen));
    REQUIRE(SDL_strnlen(buf, buflen) < buflen);
    for (i = 0; i < GUARD_SIZE; ++i) {
        CHECK_INT(buf[buflen + i], 0x5A);
    }
}

static void check_locales(int line, const char *lang, const char *language, const char *expected)
{
    char text[512] = "";
    SDL_Locale **locales;
    int count = 0;
    int i;

    SetVariable("LANG", lang);
    SetVariable("LANGUAGE", language);
    locales = SDL_GetPreferredLocales(&count);
    for (i = 0; i < count; ++i) {
        SDL_snprintf(text + SDL_strlen(text), sizeof(text) - SDL_strlen(text), "%s%s%s%s", i ? "|" : "",
                     locales[i]->language, locales[i]->country ? "_" : "", locales[i]->country ? locales[i]->country : "");
    }
    SDL_free(locales);
    if (SDL_strcmp(text, expected) != 0) {
        printf("line %d: the locales are '%s', expected '%s'\n", line, text, expected);
    }
    CHECK(SDL_strcmp(text, expected) == 0);
}

#define CHECK_LOCALES(lang, language, expected) check_locales(__LINE__, lang, language, expected)

static void long_list(void)
{
    static const char languages[] = "de_DE:fr_FR.UTF-8:es_ES:it_IT:pt_BR:nl_NL:sv_SE:da_DK:nb_NO:fi_FI:pl_PL:"
                                    "cs_CZ:hu_HU:ro_RO:el_GR:tr_TR:ru_RU:uk_UA:bg_BG:ast_ES:ja_JP:ko_KR";
    static const char all[] = "en_GB,de_DE,fr_FR,es_ES,it_IT,pt_BR,nl_NL,sv_SE,da_DK,nb_NO,fi_FI,pl_PL,"
                              "cs_CZ,hu_HU,ro_RO,el_GR,tr_TR,ru_RU,uk_UA,bg_BG,ast_ES,ja_JP,ko_KR";
    char garbage[300];
    char buf[sizeof(all) + 10 + GUARD_SIZE];
    size_t buflen;

    CHECK_LOCALES("en_GB.UTF-8", "de_DE:fr_FR@euro", "en_GB|de_DE|fr_FR");
    CHECK_LOCALES(NULL, "ast_ES", "ast_ES");
    CHECK_LOCALES("C", NULL, "");
    CHECK_LOCALES(NULL, NULL, "");

    /* SDL_GetPreferredLocales() has room for 127 characters. A locale that only fits partly is left out. */
    CHECK_LOCALES("en_GB.UTF-8", languages, "en_GB|de_DE|fr_FR|es_ES|it_IT|pt_BR|nl_NL|sv_SE|da_DK|nb_NO|fi_FI|pl_PL|"
                                            "cs_CZ|hu_HU|ro_RO|el_GR|tr_TR|ru_RU|uk_UA|bg_BG|ast_ES");

    SDL_memset(garbage, 'x', sizeof(garbage) - 1);
    garbage[sizeof(garbage) - 1] = '\0';
    CHECK_LOCALES(garbage, "de_DE", "de_DE");
    CHECK_LOCALES("de_DE", garbage, "de_DE");

    SetVariable("LANG", "en_GB.UTF-8");
    SetVariable("LANGUAGE", languages);
    for (buflen = 1; buflen <= sizeof(all) + 10; ++buflen) {
        char *saveptr = NULL;
        char *entry;

        GetLocaleList(buf, buflen);
        if (buflen >= sizeof(all)) {
            CHECK(SDL_strcmp(buf, all) == 0);
        }
        CHECK((*buf != '\0') == (buflen > SDL_strlen("en_GB")));
        for (entry = SDL_strtok_r(buf, ",", &saveptr); entry; entry = SDL_strtok_r(NULL, ",", &saveptr)) {
            const char *found = SDL_strstr(all, entry);
            const size_t len = SDL_strlen(entry);
            const bool complete = found && (found == all || found[-1] == ',') && (found[len] == ',' || found[len] == '\0');
            if (!complete) {
                printf("buffer of %d bytes: there is no locale '%s'\n", (int)buflen, entry);
            }
            CHECK(complete);
        }
    }
}

static const RegressionCase cases[] = {
    { "long_list", long_list },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    /* The hint would be used instead of the variables */
    SDL_unsetenv_unsafe(SDL_HINT_PREFERRED_LOCALES);
    return RunRegressionCases(argc, argv, cases);
}
