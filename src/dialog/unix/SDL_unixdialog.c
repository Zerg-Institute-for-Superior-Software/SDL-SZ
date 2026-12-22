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
#include "SDL_internal.h"

#include "../SDL_dialog.h"
#include "./SDL_portaldialog.h"
#include "./SDL_zenitydialog.h"

void SDL_SYS_ShowFileDialogWithProperties(SDL_FileDialogType type, SDL_DialogFileCallback callback, void *userdata, SDL_PropertiesID props)
{
    static bool zenity_present = false;

    // The hint can be set at any time, so check it for each dialog
    const char *driver = SDL_GetHint(SDL_HINT_FILE_DIALOG_DRIVER);

    if (driver == NULL || SDL_strcmp(driver, "portal") == 0) {
        if (SDL_Portal_detect()) {
            SDL_Portal_ShowFileDialogWithProperties(type, callback, userdata, props);
            return;
        }
    }

    if (driver == NULL || SDL_strcmp(driver, "zenity") == 0) {
        // This starts a process, so don't do it again after it was found
        if (!zenity_present) {
            zenity_present = SDL_Zenity_detect();
        }
        if (zenity_present) {
            SDL_Zenity_ShowFileDialogWithProperties(type, callback, userdata, props);
            return;
        }
    }

    SDL_SetError("File dialog driver unsupported (supported values for SDL_HINT_FILE_DIALOG_DRIVER are 'zenity' and 'portal')");
    callback(userdata, NULL, -1);
}
