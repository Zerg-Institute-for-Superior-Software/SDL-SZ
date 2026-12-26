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

#ifndef SDL_xray_c_h_
#define SDL_xray_c_h_

#include "SDL_internal.h"

extern void SDL_InitXRayFromHints(void);
extern void SDL_QuitXRay(void);

#ifdef SDL_SZ_XRAY_DISABLED

#define SDL_XRAY_IS_ENABLED()              (false)
#define SDL_XRAY_ALLOC_TRACKING_ACTIVE()   (false)
#define SDL_XRAY_TRACE_ACTIVE()            (false)
#define SDL_XRAY_OVERLAY_AUTO_ACTIVE()     (false)
#define SDL_XRAY_ON_ALLOC(bytes)           ((void)0)
#define SDL_XRAY_ON_FREE()                 ((void)0)
#define SDL_XRAY_ON_KEY_EVENT(scancode, mod, down) ((void)0)
#define SDL_XRAY_ON_RENDER_PRESENT(renderer) ((void)0)
#define SDL_XRAY_TRACE_BEGIN_INTERNAL(cat, name) (0ULL)
#define SDL_XRAY_TRACE_END_INTERNAL(tok, cat, name) ((void)0)

#else

extern SDL_AtomicU32 SDL_sz_xray_active_flags;
extern SDL_AtomicInt SDL_sz_xray_overlay_visible;

extern void SDL_XRayOnAllocInternal(size_t bytes);
extern void SDL_XRayOnFreeInternal(void);
extern void SDL_XRayOnKeyEventInternal(SDL_Scancode scancode, SDL_Keymod mod, bool down);
extern void SDL_XRayOnRenderPresentInternal(SDL_Renderer *renderer);

#define SDL_XRAY_IS_ENABLED()              (SDL_AtomicLoadU32Relaxed(&SDL_sz_xray_active_flags) != 0u)
#define SDL_XRAY_ALLOC_TRACKING_ACTIVE()   ((SDL_AtomicLoadU32Relaxed(&SDL_sz_xray_active_flags) & SDL_XRAY_FLAG_ALLOC_TRACKING) != 0u)
#define SDL_XRAY_TRACE_ACTIVE()            ((SDL_AtomicLoadU32Relaxed(&SDL_sz_xray_active_flags) & SDL_XRAY_FLAG_TRACE) != 0u)
#define SDL_XRAY_OVERLAY_AUTO_ACTIVE()     (((SDL_AtomicLoadU32Relaxed(&SDL_sz_xray_active_flags) & SDL_XRAY_FLAG_OVERLAY) != 0u) && (SDL_AtomicLoadIntRelaxed(&SDL_sz_xray_overlay_visible) != 0))

#define SDL_XRAY_ON_ALLOC(bytes) \
    do { if (SDL_XRAY_ALLOC_TRACKING_ACTIVE()) { SDL_XRayOnAllocInternal(bytes); } } while (0)

#define SDL_XRAY_ON_FREE() \
    do { if (SDL_XRAY_ALLOC_TRACKING_ACTIVE()) { SDL_XRayOnFreeInternal(); } } while (0)

#define SDL_XRAY_ON_KEY_EVENT(scancode, mod, down) \
    do { if (SDL_XRAY_IS_ENABLED()) { SDL_XRayOnKeyEventInternal((scancode), (mod), (down)); } } while (0)

#define SDL_XRAY_ON_RENDER_PRESENT(renderer) \
    do { if (SDL_XRAY_IS_ENABLED()) { SDL_XRayOnRenderPresentInternal((renderer)); } } while (0)

#define SDL_XRAY_TRACE_BEGIN_INTERNAL(cat, name) \
    (SDL_XRAY_TRACE_ACTIVE() ? SDL_TraceZoneBegin((cat), (name)) : 0ULL)

#define SDL_XRAY_TRACE_END_INTERNAL(tok, cat, name) \
    do { if ((tok) != 0ULL) { SDL_TraceZoneEnd((tok), (cat), (name)); } } while (0)

#endif /* SDL_SZ_XRAY_DISABLED */

#endif /* SDL_xray_c_h_ */
