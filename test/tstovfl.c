#include <stdio.h>
#include <string.h>
#include <mbtcheck.h>
#include "../src/rohint.h"

/* A genuine overflow on MVS: a stage calls a function whose frame is larger
** than its stack and stores into the part that covers the guard word.  The
** prologue checks no limit, so the store happens; the dispatcher finds the
** destroyed guard word at the next switch. */

static char msgbuf[1024];

static void onmsg(void *u, const char *line)
{
    (void)u;
    if (strlen(msgbuf) + strlen(line) + 2 < sizeof msgbuf) {
        strcat(msgbuf, line);
        strcat(msgbuf, "\n");
    }
}

static int big(STAGE *s)
{
    volatile char pad[ROH_STK_FILTER];
    long          off = (const char *)s->guard - (const char *)pad;

    if (off > 0 && off < (long)sizeof pad) pad[off] = 0x55;
    return pipe_commit(s, 1);          /* blocks: back to the dispatcher */
}

static int idle(STAGE *s)
{
    const char *rec; int len;
    int rc = pipe_readto(s, 0, &rec, &len);
    return rc == ROH_EOF ? 0 : rc;
}

int main(void)
{
    ROHCTX   *ctx = roh_open(0);
    PIPELINE *pl = roh_pl_new(ctx);
    STAGE    *a, *b, *c;
    int       rc;

    printf("=== stack overflow on the MVS stack model ===\n");
    roh_setmsg(ctx, onmsg, NULL);
    a = roh_pl_stage(pl, "IDLE", idle, "", 0);
    b = roh_pl_stage(pl, "BIG", big, "", 0);
    c = roh_pl_stage(pl, "IDLE", idle, "", 0);
    roh_pl_connect(pl, a, 0, b, 0);
    roh_pl_connect(pl, b, 0, c, 0);
    rc = roh_pl_run(pl);
    CHECK(rc == ROH_E_OVERFLOW, "the overflow is a pipeline error");
    CHECK(strstr(msgbuf, "stack overflow in stage 2 (BIG)") != NULL, "the message names the stage");
    CHECK(pl->nlive == 0, "the other stages ended");
    roh_pl_free(pl);
    CHECK(ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0, "pools clean");
    roh_close(ctx);
    return mbt_test_summary("TSTOVFL");
}
