#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

/* Leak measurement: runs the same pipeline N times in one session and
** reports the region state after runs 1, 10, 100, ... and the last.
** PARM: count, then the pipeline specification (the words after the count
** are joined: a TSO command line arrives split at the blanks). */

static void quiet(void *u, const char *line)
{
    (void)u;
    (void)line;
}

int main(int argc, char **argv)
{
    ROHCTX  *ctx;
    char     spec[1024];
    unsigned lc0, lc;
    int      n, i, rc = 0, next = 1;

    if (argc < 3) {
        printf("ROH010E usage: PIPELEAK count specification\n");
        return 16;
    }
    n = atoi(argv[1]);
    spec[0] = '\0';
    for (i = 2; i < argc; i++) {
        if (strlen(spec) + strlen(argv[i]) + 2 > sizeof spec) {
            printf("ROH010E specification too long\n");
            return 16;
        }
        if (i > 2) strcat(spec, " ");
        strcat(spec, argv[i]);
    }
    ctx = roh_open(0);
    if (!ctx) return 20;
    roh_setmsg(ctx, quiet, NULL);
    lc0 = roh_lcfree();
    printf("ROH093I leak run: %d pipelines of \"%s\"\n", n, spec);
    printf("ROH093I free before the first run: %u bytes\n", lc0);
    for (i = 1; i <= n; i++) {
        rc = roh_pipe(ctx, spec);
        if (rc != 0) {
            printf("ROH093E run %d ended with return code %d\n", i, rc);
            break;
        }
        if (i == next || i == n) {
            lc = roh_lcfree();
            printf("ROH093I after run %d: free %u bytes, taken %u bytes, "
                   "pool blocks in use %u/%u/%u\n", i, lc, lc0 - lc,
                   ctx->plpool.inuse, ctx->stpool.inuse, ctx->smpool.inuse);
            next = (i < 10) ? 10 : next * 10;
        }
    }
    printf("ROH093I %lu switches in %lu pipelines, pools: %u/%u/%u chunks\n",
           ctx->nswitch, ctx->nrun, ctx->plpool.nchunks, ctx->stpool.nchunks,
           ctx->smpool.nchunks);
    roh_close(ctx);
    return rc ? 16 : 0;
}
