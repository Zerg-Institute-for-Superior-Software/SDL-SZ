/* DJGPP's <setjmp.h> documents the registers in a jmp_buf, and SDL patches three of them to start a
 * thread on its own stack. This does the same with the ucontext functions.
 */
#ifndef fake_setjmp_h_
#define fake_setjmp_h_

#include <stdlib.h>
#include <ucontext.h>

typedef struct
{
    unsigned long __ebp, __esp, __eip;
    volatile int value;
    ucontext_t context;
} fake_jmp_buf[1];

static __inline__ void __attribute__((noreturn)) fake_longjmp(fake_jmp_buf env, int value)
{
    if (env[0].__eip) {
        /* The stack grows down from the end of this block, makecontext() doesn't use the size for anything else */
        const size_t size = 4096;
        void (*function)(void) = (void (*)(void))env[0].__eip;

        env[0].__eip = 0;
        env[0].context.uc_stack.ss_sp = (char *)env[0].__esp - size;
        env[0].context.uc_stack.ss_size = size;
        env[0].context.uc_link = NULL;
        makecontext(&env[0].context, function, 0);
    }
    env[0].value = value;
    setcontext(&env[0].context);
    abort();
}

#define jmp_buf             fake_jmp_buf
#define setjmp(env)         ((env)[0].value = 0, (env)[0].__eip = 0, (void)getcontext(&(env)[0].context), (env)[0].value)
#define longjmp(env, value) fake_longjmp(env, value)

#endif /* fake_setjmp_h_ */
