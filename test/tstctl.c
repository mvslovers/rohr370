#include <stdio.h>
#include <string.h>
#include <mbtcheck.h>
#include "../src/rohint.h"

static int nop(STAGE *s) { (void)s; return 0; }

/* a chain of n stages joined by n-1 streams */
static PIPELINE *chain(ROHCTX *ctx, int n)
{
    PIPELINE *pl = roh_pl_new(ctx);
    STAGE    *prev = NULL, *s;
    int       i;

    if (!pl) return NULL;
    for (i = 0; i < n; i++) {
        s = roh_pl_stage(pl, "NOP", nop, "", 0);
        if (!s) return NULL;
        if (prev && roh_pl_connect(pl, prev, 0, s, 0)) return NULL;
        prev = s;
    }
    return pl;
}

int main(void)
{
    ROHCTX   *ctx;
    PIPELINE *pl;
    STAGE    *a, *b;
    unsigned  chunks;
    int       i;

    printf("=== ROHR/370 control blocks and pool ===\n");

    printf("--- pool ---\n");
    {
        ROHPOOL p;
        void   *b1, *b2, *b3;

        roh_pool_init(&p, 20, 4);
        CHECK(p.blksz == 24, "block size rounds up to 8");
        b1 = roh_pool_alloc(&p);
        b2 = roh_pool_alloc(&p);
        b3 = roh_pool_alloc(&p);
        CHECK(b1 && b2 && b3 && b1 != b2 && b2 != b3, "three distinct blocks");
        CHECK(p.inuse == 3 && p.nchunks == 1, "one chunk serves three");
        roh_pool_free(&p, b2);
        CHECK(roh_pool_alloc(&p) == b2, "a freed block is reused first");
        roh_pool_free(&p, b1); roh_pool_free(&p, b2); roh_pool_free(&p, b3);
        CHECK(p.inuse == 0 && p.hiwater == 3, "in use 0, high water 3");
        roh_pool_term(&p);
        CHECK(p.nchunks == 0, "term frees the chunks");
    }

    printf("--- create, link, release ---\n");
    ctx = roh_open(0);
    CHECK(ctx != NULL, "open");
    pl = chain(ctx, 5);
    CHECK(pl != NULL, "chain of 5 stages");
    CHECK(pl->nstages == 5, "5 stages counted");
    CHECK(ctx->stpool.inuse == 5 && ctx->smpool.inuse == 4 && ctx->plpool.inuse == 1,
          "pool use: 5 stages, 4 streams, 1 pipeline");
    CHECK(pl->first->out[0] && pl->first->out[0]->cons == pl->first->next,
          "stream links producer to consumer");
    CHECK(pl->first->next->in[0] == pl->first->out[0], "input of 2 is output of 1");
    CHECK(pl->last->no == 5 && pl->last->out[0] == NULL, "last stage has no output");
    roh_pl_free(pl);
    CHECK(ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0 && ctx->plpool.inuse == 0,
          "released: no block in use");
    CHECK(ctx->nplive == 0, "no pipeline alive");

    printf("--- connect errors ---\n");
    pl = roh_pl_new(ctx);
    a = roh_pl_stage(pl, "A", nop, NULL, 0);
    b = roh_pl_stage(pl, "B", nop, NULL, 0);
    CHECK(roh_pl_connect(pl, a, 0, b, 0) == 0, "connect");
    CHECK(roh_pl_connect(pl, a, 0, b, 1) == ROH_E_ARG, "output already used");
    CHECK(roh_pl_connect(pl, a, 1, b, 0) == ROH_E_ARG, "input already used");
    CHECK(roh_pl_connect(pl, a, ROH_NSTR, b, 1) == ROH_E_ARG, "stream number out of range");
    CHECK(roh_pl_stage(pl, "C", NULL, NULL, 0) == NULL, "stage without function refused");
    roh_pl_free(pl);

    printf("--- 1000 build/release cycles, sizes 1..20 ---\n");
    pl = chain(ctx, 20);
    chunks = ctx->stpool.nchunks + ctx->smpool.nchunks + ctx->plpool.nchunks;
    roh_pl_free(pl);
    for (i = 0; i < 1000; i++) {
        pl = chain(ctx, 1 + i % 20);
        if (!pl) break;
        roh_pl_free(pl);
    }
    CHECK(i == 1000, "1000 cycles built");
    CHECK(ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0 && ctx->plpool.inuse == 0,
          "no pool leak after 1000 cycles");
    CHECK(ctx->stpool.nchunks + ctx->smpool.nchunks + ctx->plpool.nchunks == chunks,
          "pool did not grow after the first cycle");
    printf("INFO sizeof: pipeline %u, stage %u, stream %u\n",
           (unsigned)sizeof(PIPELINE), (unsigned)sizeof(STAGE), (unsigned)sizeof(STREAM));
    roh_close(ctx);
    return mbt_test_summary("TSTCTL");
}
