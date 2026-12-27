/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "../SDL_syslocale.h"
#include "SDL_internal.h"

#include <3ds.h>

bool SDL_SYS_GetPreferredLocales(char *buf, size_t buflen)
{
    // The 3DS only supports these 12 languages, only one can be active at a time
    static const char AVAILABLE_LOCALES[][6] = { "ja_JP", "en_US", "fr_FR", "de_DE",
                                                 "it_IT", "es_ES", "zh_CN", "ko_KR",
                                                 "nl_NL", "pt_PT", "ru_RU", "zh_TW" };
    u8 country_info[4];
    char locale[6];
    u16 country_code = 0;
    u8 language = 0;

    if (R_FAILED(cfguInit())) {
        return SDL_SetError("Could not obtain system locale");
    }
    if (R_FAILED(CFGU_GetSystemLanguage(&language)) || (language >= SDL_arraysize(AVAILABLE_LOCALES))) {
        cfguExit();
        return SDL_SetError("Could not obtain system locale");
    }

    SDL_strlcpy(locale, AVAILABLE_LOCALES[language], sizeof(locale));

    // CFG block 0xB0000 holds two reserved bytes, the state and the country ID.
    if (R_SUCCEEDED(CFGU_GetConfigInfoBlk2(sizeof(country_info), 0xB0000, country_info)) &&
        R_SUCCEEDED(CFGU_GetCountryCodeString(country_info[3], &country_code))) {
        // libctru returns the two ASCII characters packed into a little-endian u16.
        const char first = (char)(country_code & 0xff);
        const char second = (char)(country_code >> 8);
        if (first && second) {
            locale[3] = first;
            locale[4] = second;
        }
    }

    cfguExit();
    SDL_strlcpy(buf, locale, buflen);
    return true;
}
