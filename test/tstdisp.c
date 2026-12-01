#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mbtcheck.h>
#include "../src/rohint.h"

/* Dispatcher, stage API, commit, end propagation, stall, guard word. */

static char evlog[512];
static char msgbuf[2048];
static char got[16][16];
static int  ngot;
static int  sent;

static void ev(const char *s)
{
    if (strlen(evlog) + strlen(s) + 2 < sizeof evlog) {
        strcat(evlog, s);
        strcat(evlog, " ");
    }
}

static void onmsg(void *u, const char *line)
{
    (void)u;
    if (strlen(msgbuf) + strlen(line) + 2 < sizeof msgbuf) {
        strcat(msgbuf, line);
        strcat(msgbuf, "\n");
    }
}

static void reset(void)
{
    evlog[0] = msgbuf[0] = 0;
    ngot = sent = 0;
}

/* writes arg-many records "r1".."rN" */
static int src(STAGE *s)
{
    int  n = atoi(pipe_arg(s)), i, rc = 0;
    char buf[16];
    char tag[16];

    for (i = 1; i <= n; i++) {
        sprintf(buf, "r%d", i);
        sprintf(tag, "o%d", i);
        ev(tag);
        if ((rc = pipe_output(s, 0, buf, (int)strlen(buf))) != 0) break;
        sent++;
    }
    return rc == ROH_EOF ? 0 : rc;
}

/* zero record delay: peekto, output, readto */
static int filt(STAGE *s)
{
    const char *rec;
    int         len, rc;

    while ((rc = pipe_peekto(s, 0, &rec, &len)) == 0) {
        if ((rc = pipe_output(s, 0, rec, len)) != 0) break;
        if ((rc = pipe_readto(s, 0, &rec, &len)) != 0) break;
    }
    return rc == ROH_EOF ? 0 : rc;
}

/* reads arg-many records (0 = all) */
static int sink(STAGE *s)
{
    const char *rec;
    int         len, rc, max = atoi(pipe_arg(s)), n = 0;
    char        tag[16];

    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) {
        if (ngot < 16) {
            memcpy(got[ngot], rec, (size_t)len);
            got[ngot][len] = 0;
        }
        sprintf(tag, "g%d", ++ngot);
        ev(tag);
        if (max && ++n >= max) return 0;
    }
    return rc == ROH_EOF ? 0 : rc;
}

static PIPELINE *line(ROHCTX *ctx, int n, ROHSTGFN *fn, const char **name, const char **arg)
{
    PIPELINE *pl = roh_pl_new(ctx);
    STAGE    *prev = NULL, *s;
    int       i;

    for (i = 0; i < n; i++) {
        s = roh_pl_stage(pl, name[i], fn[i], arg[i], 0);
        if (prev) roh_pl_connect(pl, prev, 0, s, 0);
        prev = s;
    }
    return pl;
}

static int clean(ROHCTX *ctx)
{
    return ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0 && ctx->plpool.inuse == 0
        && ctx->nplive == 0;
}

/* ---- commit ---------------------------------------------------------- */
static int cA(STAGE *s)
{
    int rc;
    ev("A-pre");
    if ((rc = pipe_commit(s, 0)) != 0) return rc;
    ev("A-0");
    return 0;
}
static int cB(STAGE *s)
{
    int rc;
    ev("B-pre");
    if ((rc = pipe_commit(s, 0)) != 0) return rc;
    ev("B-0");
    return 0;
}
static int failfirst(STAGE *s) { (void)s; ev("F"); return 8; }
static int tryout(STAGE *s)
{
    int rc = pipe_commit(s, 0);

    if (rc == 0) rc = pipe_output(s, 0, "x", 1);
    ev(rc == 0 ? "T-out" : "T-abort");
    return rc;
}

/* ---- stalls ---------------------------------------------------------- */
static int readfirst(STAGE *s)
{
    const char *rec; int len;
    int rc = pipe_peekto(s, atoi(pipe_arg(s)), &rec, &len);
    return rc == ROH_EOF ? 0 : rc;
}

/* ---- guard word ------------------------------------------------------ */
static int smash(STAGE *s)
{
    const char *rec; int len, rc;

    rc = pipe_readto(s, 0, &rec, &len);
    if (rc) return rc;
    *s->guard = 0;                      /* what an overflow does */
    rc = pipe_readto(s, 0, &rec, &len);
    return rc == ROH_EOF ? 0 : rc;
}

int main(void)
{
    ROHCTX   *ctx = roh_open(0);
    PIPELINE *pl;
    STAGE    *a, *b, *c;
    int       rc, i;
    ROHSTGFN  f3[3];
    const char *n3[3], *a3[3];
    unsigned long sw0;

    roh_setmsg(ctx, onmsg, NULL);
    printf("=== dispatcher and stage API ===\n");

    printf("--- src | filt | sink: records and zero delay ---\n");
    reset();
    f3[0] = src; f3[1] = filt; f3[2] = sink;
    n3[0] = "SRC"; n3[1] = "FILT"; n3[2] = "SINK";
    a3[0] = "5"; a3[1] = ""; a3[2] = "0";
    pl = line(ctx, 3, f3, n3, a3);
    sw0 = ctx->nswitch;
    rc = roh_pl_run(pl);
    CHECK(rc == 0, "return code 0");
    CHECK(ngot == 5 && strcmp(got[0], "r1") == 0 && strcmp(got[4], "r5") == 0,
          "five records in order");
    CHECK(strcmp(evlog, "o1 g1 o2 g2 o3 g3 o4 g4 o5 g5 ") == 0,
          "zero record delay: each record is consumed before the next is offered");
    CHECK(pl->nlive == 0 && pl->first->state == ROH_ST_ENDED && pl->last->state == ROH_ST_ENDED,
          "all stages ended");
    CHECK(ctx->nswitch > sw0, "switches counted");
    roh_pl_free(pl);
    CHECK(clean(ctx), "nothing left in the pools");

    printf("--- the consumer ends early ---\n");
    reset();
    a3[0] = "100"; a3[2] = "3";
    pl = line(ctx, 3, f3, n3, a3);
    rc = roh_pl_run(pl);
    CHECK(rc == 0, "return code 0");
    CHECK(ngot == 3 && sent == 3, "three records taken, the producer was told");
    roh_pl_free(pl);

    printf("--- the producer ends first ---\n");
    reset();
    a3[0] = "2"; a3[2] = "0";
    pl = line(ctx, 3, f3, n3, a3);
    rc = roh_pl_run(pl);
    CHECK(rc == 0 && ngot == 2, "end of stream reaches the consumer");
    roh_pl_free(pl);

    printf("--- return codes of readto/peekto/output ---\n");
    reset();
    {
        ROHSTGFN f1[1];
        const char *n1[1], *a1[1];

        f1[0] = sink; n1[0] = "SINK"; a1[0] = "0";
        pl = line(ctx, 1, f1, n1, a1);
        rc = roh_pl_run(pl);
        CHECK(rc == 0 && ngot == 0, "a stage without input sees end of stream at once");
        roh_pl_free(pl);
        f1[0] = src; n1[0] = "SRC"; a1[0] = "3";
        pl = line(ctx, 1, f1, n1, a1);
        rc = roh_pl_run(pl);
        CHECK(rc == 0 && sent == 0, "output without a consumer returns 12");
        roh_pl_free(pl);
    }

    printf("--- commit ---\n");
    reset();
    pl = roh_pl_new(ctx);
    a = roh_pl_stage(pl, "A", cA, "", 0);
    b = roh_pl_stage(pl, "B", cB, "", 0);
    roh_pl_connect(pl, a, 0, b, 0);
    rc = roh_pl_run(pl);
    CHECK(rc == 0, "return code 0");
    CHECK(strcmp(evlog, "A-pre B-pre A-0 B-0 ") == 0 ||
          strcmp(evlog, "A-pre B-pre B-0 A-0 ") == 0,
          "no stage passes level 0 before all stages reached it");
    roh_pl_free(pl);

    reset();
    pl = roh_pl_new(ctx);
    a = roh_pl_stage(pl, "FAIL", failfirst, "", 0);
    b = roh_pl_stage(pl, "TRY", tryout, "", 0);
    roh_pl_connect(pl, a, 0, b, 0);
    rc = roh_pl_run(pl);
    CHECK(rc == 8, "an error before the commit is the return code");
    CHECK(strcmp(evlog, "F T-abort ") == 0, "nothing started: the other stage was aborted at its commit");
    roh_pl_free(pl);
    CHECK(clean(ctx), "pools clean");

    printf("--- stall: a constructed cycle ---\n");
    reset();
    pl = roh_pl_new(ctx);
    a = roh_pl_stage(pl, "READ1", readfirst, "0", 0);
    b = roh_pl_stage(pl, "READ2", readfirst, "0", 0);
    roh_pl_connect(pl, a, 0, b, 0);
    roh_pl_connect(pl, b, 0, a, 0);
    rc = roh_pl_run(pl);
    CHECK(rc == ROH_E_STALL, "negative return code, no hang");
    CHECK(strstr(msgbuf, "ROH002E pipeline stalled") != NULL, "stall message");
    CHECK(strstr(msgbuf, "stage 1 (READ1): waiting for input") != NULL &&
          strstr(msgbuf, "stage 2 (READ2): waiting for input") != NULL,
          "states of both stages");
    CHECK(strstr(msgbuf, "cycle: stage 1 -> stage 2 -> stage 1") != NULL, "the cycle is named");
    roh_pl_free(pl);

    printf("--- stall: a producer whose consumer waits for something else ---\n");
    reset();
    pl = roh_pl_new(ctx);
    a = roh_pl_stage(pl, "SRC", src, "3", 0);
    b = roh_pl_stage(pl, "WAIT", readfirst, "1", 0);
    c = roh_pl_stage(pl, "LOOP", readfirst, "0", 0);
    roh_pl_connect(pl, a, 0, b, 0);
    roh_pl_connect(pl, c, 0, b, 1);
    roh_pl_connect(pl, b, 0, c, 0);
    rc = roh_pl_run(pl);
    CHECK(rc == ROH_E_STALL, "negative return code");
    CHECK(strstr(msgbuf, "stage 1 (SRC): waiting for output to be consumed, output stream 0 to stage 2 (WAIT)") != NULL,
          "the blocked producer and its consumer are named");
    CHECK(sent == 0, "no record was taken");
    roh_pl_free(pl);
    CHECK(clean(ctx), "pools clean");

    printf("--- guard word ---\n");
    reset();
    a3[0] = "5"; a3[1] = ""; a3[2] = "0";
    f3[1] = smash; n3[1] = "SMASH";
    pl = line(ctx, 3, f3, n3, a3);
    rc = roh_pl_run(pl);
    CHECK(rc == ROH_E_OVERFLOW, "a destroyed guard word is a pipeline error");
    CHECK(strstr(msgbuf, "ROH001E stack overflow in stage 2 (SMASH)") != NULL,
          "the message names the stage");
    CHECK(pl->nlive == 0, "the other stages were unwound");
    roh_pl_free(pl);
    CHECK(clean(ctx), "pools clean");

    printf("--- 1000 runs ---\n");
    f3[1] = filt; n3[1] = "FILT";
    a3[0] = "3";
    rc = 0;
    for (i = 0; i < 1000 && rc == 0; i++) {
        reset();
        pl = line(ctx, 3, f3, n3, a3);
        rc = roh_pl_run(pl);
        if (ngot != 3) rc = 99;
        roh_pl_free(pl);
    }
    CHECK(rc == 0 && i == 1000, "1000 pipelines in a row");
    CHECK(clean(ctx), "pools clean");

    roh_close(ctx);
    return mbt_test_summary("TSTDISP");
}
