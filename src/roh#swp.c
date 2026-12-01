#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

#ifdef __MVS__
#include <mvs/recovery.h>
#include <mvs/storage.h>
#endif

int roh_stack_new(char **stk, unsigned **guard, unsigned len, int paint)
{
    char     *blk = malloc(len);
    uintptr_t top;
    unsigned *g;
    unsigned *w;

    if (!blk) return -1;
    top = ((uintptr_t)blk + len) & ~(uintptr_t)7;
    g = (unsigned *)(top - 8);
    g[0] = ROH_GUARD1;
    g[1] = ROH_GUARD2;
    if (paint)
        for (w = (unsigned *)(((uintptr_t)blk + 7u) & ~(uintptr_t)7); w < g; w++)
            *w = ROH_PAINT;
    *stk = blk;
    *guard = g;
    return 0;
}

int roh_stack_ok(const unsigned *guard)
{
    return guard[0] == ROH_GUARD1 && guard[1] == ROH_GUARD2;
}

unsigned roh_stack_hw(const char *stk, unsigned len, const unsigned *guard)
{
    const unsigned *base = (const unsigned *)(((uintptr_t)stk + 7u) & ~(uintptr_t)7);
    const unsigned *w = guard;

    (void)len;
    if (!roh_stack_ok(guard)) return (unsigned)((const char *)guard - (const char *)base) + 8u;
    while (w > base && w[-1] == ROH_PAINT) w--;
    return (unsigned)((const char *)w - (const char *)base);
}

#ifdef __MVS__

unsigned roh_lcfree(void)
{
    unsigned lo = 0, hi = 0x00FFFFC0u, mid;
    void    *p;

    while (hi - lo > 256u) {
        mid = lo + (hi - lo) / 2;
        if ((p = getmain(mid, 0)) != NULL) {
            freemain(p);
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

extern void PIPSTART(void);

void roh_swinit(ROHSW *sw, void *stk, unsigned len, void (*fn)(void *),
                void *arg, void *prev)
{
    unsigned *f = (unsigned *)(((unsigned)stk + 7u) & ~7u);

    (void)len;
    memset(f, 0, 96);
    f[1]  = (unsigned)prev;         /*  +4 back chain into the dispatcher */
    f[3]  = (unsigned)PIPSTART;     /* +12 R14: where the first switch goes */
    f[7]  = (unsigned)fn;           /* +28 R2 */
    f[8]  = (unsigned)arg;          /* +32 R3 */
    f[19] = (unsigned)f + 96u;      /* +76 next available byte */
    sw->sp = f;
}

void *roh_callerframe(void)
{
    void *p;

    __asm__("L\t%0,4(,13)" : "=r" (p));
    return p;
}

int roh_guard(void (*fn)(void *), void *arg)
{
    return try(fn, arg);
}

#else

unsigned roh_lcfree(void) { return 0; }

#endif
