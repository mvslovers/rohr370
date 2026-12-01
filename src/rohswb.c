#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

/* The cost of the switch alone, for the context switch measurement: two
** coroutines hand control to each other N times (PARM 'N', 2 switches per
** round trip).  PARM 'N,C' makes 2*N calls of roh_stack_ok() instead, a
** plain call into another module as a reference.  The CPU time of the step
** comes from the job log; run it with N and with 1 to get the start-up. */

static ROHSW swm, swx, swy;
static long  rounds, count;
static const unsigned gw[2] = { ROH_GUARD1, ROH_GUARD2 };

static void xfn(void *arg)
{
    long i;

    (void)arg;
    for (i = 0; i < rounds; i++) {
        count++;
        roh_swap(&swx, &swy);
    }
    roh_swap(&swx, &swm);
}

static void yfn(void *arg)
{
    (void)arg;
    for (;;) {
        count++;
        roh_swap(&swy, &swx);
    }
}

int main(int argc, char **argv)
{
    char     *sx, *sy;
    unsigned *gx, *gy;
    long      i;

    rounds = argc > 1 ? atol(argv[1]) : 1000000L;
    if (argc > 1 && strchr(argv[1], 'C')) {
        for (i = 0; i < 2 * rounds; i++) count += roh_stack_ok(gw);
        printf("ROH094I %ld calls\n", 2 * rounds);
        return 0;
    }
    if (roh_stack_new(&sx, &gx, ROH_STK_FILTER, 0) || roh_stack_new(&sy, &gy, ROH_STK_FILTER, 0))
        return 16;
    roh_swinit(&swx, sx, ROH_STK_FILTER, xfn, NULL, roh_callerframe());
    roh_swinit(&swy, sy, ROH_STK_FILTER, yfn, NULL, roh_callerframe());
    roh_swap(&swm, &swx);
    printf("ROH094I %ld switches\n", 2 * rounds);
    return 0;
}
