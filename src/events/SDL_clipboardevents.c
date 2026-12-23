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

// Clipboard event handling code for SDL

#include "SDL_events_c.h"
#include "SDL_clipboardevents_c.h"
#include "../video/SDL_clipboard_c.h"

void SDL_SendClipboardUpdate(bool owner, char **mime_types, size_t num_mime_types)
{
    SDL_ClipboardCleanupCallback cleanup = NULL;
    void *userdata = NULL;
    char **old_mime_types = NULL;
    size_t num_old_mime_types = 0;

    if (!owner) {
        SDL_VideoDevice *_this = SDL_GetVideoDevice();
        if (_this) {
            cleanup = _this->clipboard_cleanup;
            userdata = _this->clipboard_userdata;
            old_mime_types = _this->clipboard_mime_types;
            num_old_mime_types = _this->num_clipboard_mime_types;
            _this->clipboard_cleanup = NULL;
            _this->clipboard_mime_types = NULL;
            _this->num_clipboard_mime_types = 0;
        }

        SDL_CancelClipboardData(0);
        SDL_SaveClipboardMimeTypes((const char **)mime_types, num_mime_types);
    }

    if (SDL_EventEnabled(SDL_EVENT_CLIPBOARD_UPDATE)) {
        SDL_Event event;
        event.type = SDL_EVENT_CLIPBOARD_UPDATE;

        SDL_ClipboardEvent *cevent = &event.clipboard;
        cevent->timestamp = 0;
        cevent->owner = owner;
        cevent->mime_types = (const char **)mime_types;
        cevent->num_mime_types = (Uint32)num_mime_types;
        SDL_PushEvent(&event);
    }

    // The application may pump events here, which frees the mime types if they're temporary memory, or set the clipboard again
    if (cleanup) {
        cleanup(userdata);
    }

    // The driver may use the old list while the application pumps events
    for (size_t i = 0; i < num_old_mime_types; ++i) {
        SDL_free(old_mime_types[i]);
    }
    SDL_free(old_mime_types);
}
