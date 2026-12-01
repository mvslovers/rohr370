#include <stdio.h>
#include <string.h>
#include <mbtcheck.h>
#include "../src/rohint.h"
#ifdef __MVS__
#include <mvs/crt.h>
#include <mvs/wto.h>
#endif

#define ROUNDS 1000

static ROHSW swm, swx, swy;
static int   swaps;
static int   xlocal, ylocal;
static int   chain_ok = -1;

/* a nested call, so that the switch happens below the entry frame */
static void bounce(ROHSW *from, ROHSW *to, int *mine)
{
    int guard = 0x1234 + *mine;

    swaps++;
    roh_swap(from, to);
    if (guard != 0x1234 + *mine) *mine = -1;    /* frame destroyed */
}

#ifdef __MVS__
/* walk the back chain from this frame to the save area the runtime
   anchored for the main program: the walk libc370's traceback does */
static int walk_to_crt(void)
{
    char **f = (char **)roh_callerframe();
    CLIBCRT *crt = __crtget();
    int hops = 0;

    while (f && (void *)f != (void *)crt->crtsave && hops < 64) {
        f = (char **)f[1];
        hops++;
    }
    return (void *)f == (void *)crt->crtsave ? hops : -1;
}
#endif

static void xfn(void *arg)
{
    int i;

    (void)arg;
#ifdef __MVS__
    chain_ok = walk_to_crt();
    wto_traceback(NULL);
#endif
    for (i = 0; i < ROUNDS; i++) {
        xlocal++;
        bounce(&swx, &swy, &xlocal);
    }
    roh_swap(&swx, &swm);
}

static void yfn(void *arg)
{
    int i;

    (void)arg;
    for (i = 0; i < ROUNDS; i++) {
        ylocal++;
        bounce(&swy, &swx, &ylocal);
    }
    roh_swap(&swy, &swm);
}

int main(void)
{
    char     *sx, *sy;
    unsigned *gx, *gy;

    (void)chain_ok;
    printf("=== PIPSWAP: two coroutines, %d round trips ===\n", ROUNDS);
    CHECK(roh_stack_new(&sx, &gx, ROH_STK_FILTER, 1) == 0, "stack x");
    CHECK(roh_stack_new(&sy, &gy, ROH_STK_FILTER, 1) == 0, "stack y");
    roh_swinit(&swx, sx, ROH_STK_FILTER, xfn, NULL, roh_callerframe());
    roh_swinit(&swy, sy, ROH_STK_FILTER, yfn, NULL, roh_callerframe());

    roh_swap(&swm, &swx);

    CHECK(xlocal == ROUNDS, "x ran its loop to the end");
    CHECK(ylocal == ROUNDS - 1 || ylocal == ROUNDS, "y ran its loop");
    CHECK(swaps >= 2 * ROUNDS - 2, "about 2000 switches between the coroutines");
    CHECK(roh_stack_ok(gx) && roh_stack_ok(gy), "guard words intact");
    printf("INFO high water: x %u, y %u of %u bytes; %d switches\n",
           roh_stack_hw(sx, ROH_STK_FILTER, gx), roh_stack_hw(sy, ROH_STK_FILTER, gy),
           ROH_STK_FILTER, swaps);
#ifdef __MVS__
    CHECK(chain_ok >= 0, "the back chain from a coroutine reaches the main program");
    printf("INFO hops to the main program frame: %d\n", chain_ok);
#endif
    return mbt_test_summary("TSTSWAP");
}
