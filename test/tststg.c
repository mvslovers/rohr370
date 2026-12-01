#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mbtcheck.h>
#include "../src/rohint.h"

/* The built-in stages, run through the specification form.  A collecting
   stage is appended to the last stage of the parsed pipeline; records are
   joined with "|". */

static char got[512];
static char msgbuf[1024];

static void onmsg(void *u, const char *line)
{
    (void)u;
    if (strlen(msgbuf) + strlen(line) + 2 < sizeof msgbuf) {
        strcat(msgbuf, line);
        strcat(msgbuf, "\n");
    }
}

static int collect(STAGE *s)
{
    const char *rec;
    int         len, rc;

    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) {
        if (got[0]) strcat(got, "|");
        if (strlen(got) + (size_t)len + 2 < sizeof got) strncat(got, rec, (size_t)len);
    }
    return rc == ROH_EOF ? 0 : rc;
}

static int run(ROHCTX *ctx, const char *spec)
{
    PIPELINE *pl = roh_pl_new(ctx);
    STAGE    *c;
    int       rc;

    got[0] = msgbuf[0] = 0;
    rc = roh_parse(pl, spec);
    if (!rc) {
        STAGE *last = pl->last;

        c = roh_pl_stage(pl, "COLLECT", collect, "", 0);
        roh_pl_connect(pl, last, 0, c, 0);
        rc = roh_pl_run(pl);
    }
    roh_pl_free(pl);
    return rc;
}

static void expect(ROHCTX *ctx, const char *spec, const char *want)
{
    int rc = run(ctx, spec);

    CHECK(rc == 0 && strcmp(got, want) == 0, spec);
    if (rc != 0 || strcmp(got, want) != 0)
        printf("    rc %d, got \"%s\", wanted \"%s\"\n%s", rc, got, want, msgbuf);
}

int main(void)
{
    ROHCTX *ctx = roh_open(0);
    int     rc;

    roh_setmsg(ctx, onmsg, NULL);
    printf("=== stages ===\n");

    expect(ctx, "literal hello", "hello");
    expect(ctx, "literal  a b ", "a b");
    expect(ctx, "literal x | literal y", "y|x");
    expect(ctx, "literal x | copy | copy", "x");
    expect(ctx, "literal x | hole", "");
    expect(ctx, "literal x | locate /x/", "x");
    expect(ctx, "literal x | locate /y/", "");
    expect(ctx, "literal x | nlocate /y/", "x");
    expect(ctx, "literal x | nlocate /x/", "");
    expect(ctx, "literal Hello | locate /hello/", "");
    expect(ctx, "literal Hello | locate anycase /hello/", "Hello");
    expect(ctx, "literal Hello | locate anycase /ELL/", "Hello");
    {
        char spec[64];

        sprintf(spec, "literal abc | locate x'%02X%02X'", 'b', 'c');
        expect(ctx, spec, "abc");
    }
    expect(ctx, "literal x | count", "1");
    expect(ctx, "literal x | count lines", "1");
    expect(ctx, "literal x | count chars", "1");
    expect(ctx, "literal hello | count chars", "5");
    expect(ctx, "rohloop 7 | count", "7");
    expect(ctx, "rohloop 0 | count", "0");
    expect(ctx, "rohloop 5 rec | count chars", "15");
    expect(ctx, "rohloop 100 | take 3 | count", "3");
    expect(ctx, "rohloop 100 | take first 2", "x|x");
    expect(ctx, "literal a | take", "a");
    expect(ctx, "rohloop 3 | take 0 | count", "0");
    expect(ctx, "literal x | locate /x/ | count", "1");
    expect(ctx, "rohloop 1000 | locate /x/ | nlocate /y/ | copy | count", "1000");
    expect(ctx, "(sep !) literal a b ! count", "1");

    printf("--- the console stage ---\n");
    printf("(prints one line below)\n");
    rc = run(ctx, "literal x | locate /x/ | count | console");
    CHECK(rc == 0, "literal x | locate /x/ | count | console");

    printf("--- stall in specification form ---\n");
    rc = run(ctx, "rohcommit 1 | copy | hole");
    CHECK(rc == ROH_E_STALL, "a stage that waits for the others to commit, and one that waits for input");
    CHECK(strstr(msgbuf, "ROH002E pipeline stalled: 4 stage(s) alive") != NULL, "the stall message");
    CHECK(strstr(msgbuf, "ROH004E cycle: ") != NULL, "the cycle message");
    CHECK(strstr(msgbuf, "stage 1 (ROHCOMMIT)") != NULL && strstr(msgbuf, "stage 2 (COPY)") != NULL,
          "the stage states are listed");
    expect(ctx, "rohcommit 0 | copy | hole", "");

    printf("--- return code ---\n");
    CHECK(run(ctx, "literal x | frobnicate") == ROH_E_STAGE, "an unknown stage is ROH_E_STAGE");

    CHECK(ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0 && ctx->plpool.inuse == 0
          && ctx->nplive == 0, "pools clean");
    roh_close(ctx);
    return mbt_test_summary("TSTSTG");
}
