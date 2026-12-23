/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The JavaScript code isn't run, the test gets it as a string and has to know what it's for */
#ifndef fake_emscripten_h_
#define fake_emscripten_h_

static int RunJavaScript(const char *code, ...);

#define EMSCRIPTEN_KEEPALIVE

#define MAIN_THREAD_EM_ASM(code, ...)     (void)RunJavaScript(#code, ##__VA_ARGS__)
#define MAIN_THREAD_EM_ASM_INT(code, ...) RunJavaScript(#code, ##__VA_ARGS__)

#endif /* fake_emscripten_h_ */
