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

#ifndef fake_emscripten_h_
#define fake_emscripten_h_

#define EMSCRIPTEN_KEEPALIVE __attribute__((used))

/* There is no JavaScript here. The test has to define this function, which gets the code and its arguments. */
int fake_em_asm(const char *code, ...);

#define EM_ASM(code, ...)                 ((void)fake_em_asm(#code, ##__VA_ARGS__))
#define EM_ASM_INT(code, ...)             fake_em_asm(#code, ##__VA_ARGS__)
#define MAIN_THREAD_EM_ASM(code, ...)        ((void)fake_em_asm(#code, ##__VA_ARGS__))
#define MAIN_THREAD_EM_ASM_INT(code, ...)    fake_em_asm(#code, ##__VA_ARGS__)
#define MAIN_THREAD_EM_ASM_DOUBLE(code, ...) ((double)fake_em_asm(#code, ##__VA_ARGS__))
#define MAIN_THREAD_EM_ASM_PTR(code, ...)    ((void *)(intptr_t)fake_em_asm(#code, ##__VA_ARGS__))

#define EM_JS_DEPS(tag, deps) struct fake_em_js_deps_##tag

int emscripten_has_asyncify(void);
void emscripten_sleep(unsigned int ms);
void emscripten_set_window_title(const char *title);

#endif /* fake_emscripten_h_ */
