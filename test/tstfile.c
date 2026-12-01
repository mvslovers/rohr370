#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <mbtcheck.h>
#include "../src/rohint.h"

/* File stages on MVS: copy a FB 80 data set of 100000 records and a
   variable-length one, byte for byte, through "< a | > b". */

#define NREC 100000

static char msgbuf[1024];

static void onmsg(void *u, const char *line)
{
    (void)u;
    if (strlen(msgbuf) + strlen(line) + 2 < sizeof msgbuf) {
        strcat(msgbuf, line);
        strcat(msgbuf, "\n");
    }
}

static void fbrec(char *buf, int i)
{
    int k;

    memset(buf, ' ', 80);
    sprintf(buf, "REC%06d", i);
    buf[9] = ' ';
    for (k = 10; k < 80; k++) buf[k] = (char)('A' + (i * 7 + k) % 26);
    if (i % 5 == 0) memset(buf + 40, ' ', 40);
}

static int makefb(const char *name, int n)
{
    FILE *fp = fopen(name, "wb,record,recfm=fb,lrecl=80,blksize=6160,space=cyl(5,20)");
    char  buf[80];
    int   i;

    if (!fp) return -1;
    for (i = 0; i < n; i++) {
        fbrec(buf, i);
        if (fwrite(buf, 80, 1, fp) != 1) {
            printf("    fwrite at %d: errno %d lrecl %d recfm %02X blksize %d flags %04X\n",
                   i, errno, fp->lrecl, fp->recfm, fp->blksize, fp->flags);
            fclose(fp);
            return -2;
        }
    }
    return fclose(fp);
}

static int vlen(int i) { return 1 + (i * 13) % 60; }

static int makevb(const char *name, int n)
{
    FILE *fp = fopen(name, "wb,record,recfm=vb,lrecl=84,blksize=6233,space=cyl(1,1)");
    char  buf[88];
    int   i, len;

    if (!fp) return -1;
    for (i = 0; i < n; i++) {
        len = vlen(i);
        memset(buf + 4, (char)('a' + i % 26), (size_t)len);
        buf[0] = (char)((len + 4) >> 8);
        buf[1] = (char)(len + 4);
        buf[2] = buf[3] = 0;
        if (fwrite(buf, (size_t)len + 4, 1, fp) != 1) { fclose(fp); return -2; }
    }
    return fclose(fp);
}

/* compares two files record by record; returns the number of records, or -1 */
static int samefile(const char *a, const char *b)
{
    FILE *fa = fopen(a, "rb,record"), *fb = fopen(b, "rb,record");
    char *ba = malloc(32768), *bb = malloc(32768);
    int   n = 0, same = 1;

    if (!fa || !fb || !ba || !bb) same = 0;
    while (same) {
        size_t la = fread(ba, 1, 32768, fa), lb = fread(bb, 1, 32768, fb);

        if (la != lb || memcmp(ba, bb, la) != 0) same = 0;
        else if (la == 0) break;
        else n++;
    }
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    free(ba);
    free(bb);
    return same ? n : -1;
}

int main(void)
{
    ROHCTX *ctx = roh_open(0);
    int     rc, n;

    roh_setmsg(ctx, onmsg, NULL);
    printf("=== file stages ===\n");

    remove("ROHR370.TSTFILE.A");
    remove("ROHR370.TSTFILE.B");
    remove("ROHR370.TSTFILE.V1");
    remove("ROHR370.TSTFILE.V2");

    rc = makefb("ROHR370.TSTFILE.A", NREC);
    CHECK(rc == 0, "created the FB 80 input data set");
    if (rc) printf("    makefb rc %d errno %d\n", rc, errno);
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, "< ROHR370.TSTFILE.A | > ROHR370.TSTFILE.B");
    CHECK(rc == 0, "< a | > b");
    if (rc) printf("%s", msgbuf);
    n = samefile("ROHR370.TSTFILE.A", "ROHR370.TSTFILE.B");
    CHECK(n == NREC, "100000 records, byte-identical");

    CHECK(makevb("ROHR370.TSTFILE.V1", 500) == 0, "created the VB data set");
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, "< ROHR370.TSTFILE.V1 | > ROHR370.TSTFILE.V2");
    CHECK(rc == 0, "variable-length records copy");
    if (rc) printf("%s", msgbuf);
    CHECK(samefile("ROHR370.TSTFILE.V1", "ROHR370.TSTFILE.V2") == 500, "500 records, byte-identical");

    printf("--- count and console ---\n");
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, "< ROHR370.TSTFILE.A | locate /REC09/ | count | console");
    CHECK(rc == 0, "count of the matching records is printed (10000 expected)");

    printf("--- errors ---\n");
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, "< ROHR370.NO.SUCH.DATASET | count");
    CHECK(rc == ROH_E_IO, "a missing input file is ROH_E_IO");
    CHECK(strstr(msgbuf, "ROH030E stage 1: cannot open \"ROHR370.NO.SUCH.DATASET\" for input")
          != NULL, "message names the stage and the file");
    CHECK(ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0 && ctx->plpool.inuse == 0
          && ctx->nplive == 0, "pools clean");

    remove("ROHR370.TSTFILE.A");
    remove("ROHR370.TSTFILE.B");
    remove("ROHR370.TSTFILE.V1");
    remove("ROHR370.TSTFILE.V2");
    roh_close(ctx);
    return mbt_test_summary("TSTFILE");
}
