#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <mbtcheck.h>
#include <mvs/dynalloc.h>
#include "../src/rohint.h"

/* File stages on MVS: copy a FB 80 data set of 100000 records and a
   variable-length one, byte for byte, through "< a | > b"; then the
   records ">" does not get in LRECL size: a short and an empty record into
   FB (padded to LRECL), RECFM=U blocks of their own length, and the empty
   record into U, which cannot be written.  Each case runs twice: with a
   data set name, which ">" opens through stdio, and with a DD, which it
   opens through RFILE. */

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

/* an empty data set with the attributes in mode */
static int makeds(const char *name, const char *mode)
{
    FILE *fp = fopen(name, mode);

    if (!fp) return -1;
    return fclose(fp);
}

#define UBLK 6144

static int ulen(int i) { return 1 + (i * 977) % 6000; }

/* a RECFM=U data set of n blocks of 1 to 6000 bytes */
static int makeu(const char *name, int n)
{
    FILE *fp = fopen(name, "wb,record,recfm=u,blksize=6144,space=cyl(1,1)");
    char *buf = malloc(UBLK);
    int   i, rc;

    if (!fp || !buf) {
        if (fp) fclose(fp);
        free(buf);
        return -1;
    }
    rc = 0;
    for (i = 0; i < n && rc == 0; i++) {
        memset(buf, (char)('A' + i % 26), (size_t)ulen(i));
        if (fwrite(buf, (size_t)ulen(i), 1, fp) != 1) rc = -2;
    }
    free(buf);
    if (fclose(fp) != 0 && rc == 0) rc = -3;
    return rc;
}

/* the first record of a data set into buf (at most 32768 bytes), its length
   in *len; returns the number of records, or -1 */
static int firstrec(const char *name, char *buf, int *len)
{
    FILE  *fp = fopen(name, "rb,record");
    size_t l;
    int    n = 0;

    if (!fp) return -1;
    *len = 0;
    while ((l = fread(buf + (n ? 32768 : 0), 1, 32768, fp)) > 0) {
        if (n == 0) *len = (int)l;
        n++;
    }
    fclose(fp);
    return n;
}

static int blanks(const char *p, int n)
{
    while (n-- > 0)
        if (*p++ != ' ') return 0;
    return 1;
}

/* allocates the data set to a system DD (DISP=SHR, FREE=CLOSE) and puts
   "DD:name" into dd, which holds 12 bytes */
static int alloc_dd(const char *name, char *dd)
{
    char ddn[9];
    int  rc, i;

    memset(ddn, ' ', 8);
    ddn[8] = 0;
    rc = __dynal(8, ddn, strlen(name), (char *)name);
    if (rc) return rc;
    strcpy(dd, "DD:");
    for (i = 0; i < 8 && ddn[i] != ' '; i++) dd[3 + i] = ddn[i];
    dd[3 + i] = 0;
    return 0;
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

/* the name ">" gets for a data set: the name itself (stdio), or a fresh DD
   allocated to it (RFILE; FREE=CLOSE, so one allocation per pipeline) */
static const char *target(const char *name, int usedd, char *dd)
{
    int rc;

    if (!usedd) return name;
    rc = alloc_dd(name, dd);
    CHECK(rc == 0, "the data set is allocated to a DD");
    if (rc) {
        printf("    __dynal(%s) rc %08X\n", name, rc);
        return name;
    }
    return dd;
}

/* the ">" cases that do not copy a record as it is; "how" names the path */
static void short_records(ROHCTX *ctx, int usedd, const char *how)
{
    char *buf = malloc(2 * 32768);
    char  spec[96], dd[12];
    int   rc, n, len;

    if (!buf) {
        CHECK(0, "no storage for the read-back buffer");
        return;
    }
    sprintf(spec, "literal abc | > %s", target("ROHR370.TSTFILE.S", usedd, dd));
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, spec);
    CHECK(rc == 0, "a short record into FB 80");
    if (rc) printf("%s", msgbuf);
    n = firstrec("ROHR370.TSTFILE.S", buf, &len);
    CHECK(n == 1 && len == 80 && memcmp(buf, "abc", 3) == 0 && blanks(buf + 3, 77),
          "one record of 80 bytes, the text and then blanks");
    if (n != 1 || len != 80) printf("    %s: %d records, first of %d bytes\n", how, n, len);

    sprintf(spec, "literal | > %s", target("ROHR370.TSTFILE.S", usedd, dd));
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, spec);
    CHECK(rc == 0, "an empty record into FB 80");
    if (rc) printf("%s", msgbuf);
    n = firstrec("ROHR370.TSTFILE.S", buf, &len);
    CHECK(n == 1 && len == 80 && blanks(buf, 80), "one record of 80 blanks");
    if (n != 1 || len != 80) printf("    %s: %d records, first of %d bytes\n", how, n, len);

    sprintf(spec, "< ROHR370.TSTFILE.U1 | > %s", target("ROHR370.TSTFILE.U2", usedd, dd));
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, spec);
    CHECK(rc == 0, "RECFM=U to RECFM=U");
    if (rc) printf("%s", msgbuf);
    n = samefile("ROHR370.TSTFILE.U1", "ROHR370.TSTFILE.U2");
    CHECK(n == 60, "60 blocks of their own length, byte-identical");
    if (n != 60) printf("    %s: samefile %d\n", how, n);

    sprintf(spec, "literal | > %s", target("ROHR370.TSTFILE.U2", usedd, dd));
    msgbuf[0] = 0;
    rc = roh_pipe(ctx, spec);
    CHECK(rc == ROH_E_IO, "an empty record into RECFM=U is ROH_E_IO");
    CHECK(strstr(msgbuf, "ROH035E stage 2: a record of 0 bytes cannot be written to") != NULL,
          "message names the stage and the data set");
    if (rc != ROH_E_IO || !strstr(msgbuf, "ROH035E")) printf("    %s: rc %d\n%s", how, rc, msgbuf);
    free(buf);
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
    remove("ROHR370.TSTFILE.S");
    remove("ROHR370.TSTFILE.U1");
    remove("ROHR370.TSTFILE.U2");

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

    printf("--- short and empty records, RECFM=U ---\n");
    CHECK(makeds("ROHR370.TSTFILE.S", "wb,record,recfm=fb,lrecl=80,blksize=6160,space=trk(1,1)") == 0,
          "created the empty FB 80 data set");
    rc = makeu("ROHR370.TSTFILE.U1", 60);
    CHECK(rc == 0, "created the RECFM=U data set");
    if (rc) printf("    makeu rc %d errno %d\n", rc, errno);
    /* by data set name ">" opens through stdio and creates U2 with the
       attributes of U1; by DD it opens through RFILE */
    short_records(ctx, 0, "stdio");
    short_records(ctx, 1, "RFILE");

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
    remove("ROHR370.TSTFILE.S");
    remove("ROHR370.TSTFILE.U1");
    remove("ROHR370.TSTFILE.U2");
    roh_close(ctx);
    return mbt_test_summary("TSTFILE");
}
