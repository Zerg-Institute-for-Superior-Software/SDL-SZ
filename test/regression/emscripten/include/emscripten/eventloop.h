/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Emscripten's header that the tests need */

#ifndef fake_emscripten_eventloop_h_
#define fake_emscripten_eventloop_h_

/* These are setTimeout() and clearTimeout() */
int emscripten_set_timeout(void (*cb)(void *user_data), double msecs, void *user_data);
void emscripten_clear_timeout(int id);

#endif /* fake_emscripten_eventloop_h_ */
