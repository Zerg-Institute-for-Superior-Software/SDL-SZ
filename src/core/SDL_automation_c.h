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
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#ifndef SDL_automation_c_h_
#define SDL_automation_c_h_

#include "SDL_internal.h"

extern void SDL_InitAutomationFromHints(void);
extern void SDL_QuitAutomation(void);

#ifdef SDL_SZ_AUTOMATION_BRIDGE
extern SDL_AtomicInt SDL_sz_automation_pending_requests;

static SDL_FORCE_INLINE void SDL_AutomationPumpPendingIfNeeded(void)
{
    if (SDL_AtomicLoadIntRelaxed(&SDL_sz_automation_pending_requests) > 0) {
        (void)SDL_PumpAutomationRequests();
    }
}
#else
static SDL_INLINE void SDL_AutomationPumpPendingIfNeeded(void)
{
}
#endif

#endif /* SDL_automation_c_h_ */
