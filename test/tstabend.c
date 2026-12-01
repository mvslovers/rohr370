#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mbtcheck.h>
#include "../src/rohint.h"

/* A stage abends while files are open: the pipeline ends in order, all
   files are closed, no follow-on abend, the next pipeline runs. */

static char msgbuf[2048];

static void onmsg(void *u, const char *line)
{
    (void)u;
    if (strlen(msgbuf) + strlen(line) + 2 < sizeof msgbuf) {
        strcat(msgbuf, line);
        strcat(msgbuf, "\n");
    }
}

static int crash(STAGE *s)
{
    const char *rec;
    int         len, rc, n = 0;
    volatile int zero = 0;

    if ((rc = pipe_commit(s, 0)) != 0) return rc;
    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) {
        if (++n == 10) {
            if (atoi(pipe_arg(s)) == 4) *(volatile int *)0 = 1;    /* S0C4 */
            else n = 100 / zero;                                    /* S0C9 */
        }
        if ((rc = pipe_output(s, 0, rec, len)) != 0) break;
    }
    return rc == ROH_EOF ? 0 : rc;
}

static int filecopy(ROHCTX *ctx, const char *in, const char *out, const char *arg)
{
    PIPELINE *pl = roh_pl_new(ctx);
    STAGE    *a, *b, *c;
    int       rc;

    a = roh_pl_stage(pl, "<", roh_stage_filein, in, ROH_STK_FILE);
    b = roh_pl_stage(pl, "CRASH", crash, arg, ROH_STK_FILTER);
    c = roh_pl_stage(pl, ">", roh_stage_fileout, out, ROH_STK_FILE);
    roh_pl_connect(pl, a, 0, b, 0);
    roh_pl_connect(pl, b, 0, c, 0);
    rc = roh_pl_run(pl);
    roh_pl_free(pl);
    return rc;
}

int main(void)
{
    ROHCTX *ctx = roh_open(0);
    FILE   *fp;
    char    buf[100];
    int     rc, i;

    roh_setmsg(ctx, onmsg, NULL);
    printf("=== abend in a stage ===\n");

    remove("ROHR370.TSTABND.A");
    remove("ROHR370.TSTABND.B");
    fp = fopen("ROHR370.TSTABND.A", "wb,record,recfm=fb,lrecl=80,blksize=6160,space=trk(2,2)");
    CHECK(fp != NULL, "input data set created");
    memset(buf, 'x', 80);
    for (i = 0; i < 100; i++) fwrite(buf, 80, 1, fp);
    fclose(fp);

    msgbuf[0] = 0;
    rc = filecopy(ctx, "ROHR370.TSTABND.A", "ROHR370.TSTABND.B", "4");
    CHECK(rc == ROH_E_ABEND, "S0C4: the pipeline returns ROH_E_ABEND");
    CHECK(strstr(msgbuf, "ROH005E abend S0C4 in stage 2 (CRASH)") != NULL, "the message names code and stage");
    if (!strstr(msgbuf, "ROH005E")) printf("%s", msgbuf);
    CHECK(ctx->stpool.inuse == 0 && ctx->nplive == 0, "control blocks freed");

    fp = fopen("ROHR370.TSTABND.B", "rb,record");
    CHECK(fp != NULL, "the output file is closed and can be opened again");
    if (fp) fclose(fp);
    CHECK(remove("ROHR370.TSTABND.B") == 0, "and scratched: no allocation left");
    fp = fopen("ROHR370.TSTABND.A", "wb,record,recfm=fb,lrecl=80,blksize=6160,space=trk(2,2)");
    for (i = 0; i < 100 && fp; i++) fwrite(buf, 80, 1, fp);
    if (fp) fclose(fp);

    msgbuf[0] = 0;
    rc = filecopy(ctx, "ROHR370.TSTABND.A", "ROHR370.TSTABND.B", "9");
    CHECK(rc == ROH_E_ABEND, "S0C9: the pipeline returns ROH_E_ABEND");
    CHECK(strstr(msgbuf, "ROH005E abend S0C9 in stage 2 (CRASH)") != NULL, "the message names the code");
    CHECK(remove("ROHR370.TSTABND.B") == 0, "no allocation left");

    printf("--- after the abends ---\n");
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, "literal x | count | hole");
    CHECK(rc == 0, "the next pipeline runs");
    for (i = 0; i < 20; i++) {
        rc = filecopy(ctx, "ROHR370.TSTABND.A", "ROHR370.TSTABND.B", i % 2 ? "4" : "9");
        if (rc != ROH_E_ABEND) break;
    }
    CHECK(i == 20, "20 abends in a row, each reported");
    CHECK(remove("ROHR370.TSTABND.B") == 0, "no allocation left");
    CHECK(ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0 && ctx->plpool.inuse == 0
          && ctx->nplive == 0, "pools clean");
    remove("ROHR370.TSTABND.A");
    roh_close(ctx);
    return mbt_test_summary("TSTABEND");
}
