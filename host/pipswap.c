#include <stdint.h>
#include <string.h>
#include "../src/rohint.h"

/* Host fake of asm/pipswap.asm: the same switch on ucontext.  Documented
** deviation from "setjmp/longjmp" of architecture.md Appendix A: setjmp
** cannot start a coroutine on a new stack in portable C, ucontext can. */

void roh_swap(ROHSW *from, ROHSW *to)
{
    swapcontext(&from->uc, &to->uc);
}

static void tramp(unsigned lo, unsigned hi)
{
    ROHSW *sw = (ROHSW *)(((uintptr_t)hi << 32) | (uintptr_t)lo);

    sw->fn(sw->arg);
    for (;;) ;                      /* a stage entry never returns */
}

void roh_swinit(ROHSW *sw, void *stk, unsigned len, void (*fn)(void *),
                void *arg, void *prev)
{
    uintptr_t base = ((uintptr_t)stk + 15u) & ~(uintptr_t)15u;
    uintptr_t top  = ((uintptr_t)stk + len) & ~(uintptr_t)15u;
    uintptr_t p    = (uintptr_t)sw;

    (void)prev;
    sw->fn = fn;
    sw->arg = arg;
    getcontext(&sw->uc);
    sw->uc.uc_stack.ss_sp = (void *)base;
    sw->uc.uc_stack.ss_size = (size_t)(top - base) - 16u;
    sw->uc.uc_link = NULL;
    makecontext(&sw->uc, (void (*)(void))tramp, 2,
                (unsigned)(p & 0xFFFFFFFFu), (unsigned)(p >> 32));
}

void *roh_callerframe(void)
{
    return NULL;
}

int roh_guard(void (*fn)(void *), void *arg)
{
    fn(arg);
    return 0;
}
