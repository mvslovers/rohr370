#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/rfile.h>

/* Baseline for the throughput measurement: the same record-by-record copy
** as "< a | > b", without a pipeline.  DD IN to DD OUT, FB records of up
** to 256 bytes.  PARM 'STDIO' (default) uses fread/fwrite in record mode,
** PARM 'RFILE' the rread/rwrite interface of libc370.  PARM 'BLOCK' copies
** through RFILE as well, but expects both DDs opened with RECFM=U (a DCB
** override in the JCL), so that every rread/rwrite moves a whole block:
** the cost of a block copy through libc370, as a ceiling for file stages
** that pass blocks. */

static int copy_stdio(void)
{
    FILE *in = fopen("DD:IN", "rb,record");
    FILE *out = fopen("DD:OUT", "wb,record");
    char  buf[256];
    long  n = 0;
    int   len;

    if (!in || !out) return -1;
    while ((len = (int)fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, (size_t)len, 1, out) != 1) return -1;
        n++;
    }
    fclose(in);
    if (fclose(out) != 0) return -1;
    return (int)n;
}

static int copy_rfile(void)
{
    RFILE *in, *out;
    char   buf[256];
    size_t len;
    long   n = 0;

    if (ropen("DD:IN", 0, &in) != 0 || ropen("DD:OUT", 1, &out) != 0) return -1;
    while (rread(in, buf, &len) == 0) {
        if (rwrite(out, buf, len) != 0) return -1;
        n++;
    }
    rclose(in);
    if (rclose(out) != 0) return -1;
    return (int)n;
}

static int copy_block(void)
{
    RFILE *in = NULL, *out = NULL;
    char  *buf = malloc(32768);
    size_t len;
    long   n = -1;

    if (!buf) return -1;
    if (ropen("DD:IN", 0, &in) != 0 || ropen("DD:OUT", 1, &out) != 0) goto done;
    if (in->recfm != RFILE_RECFM_U || out->recfm != RFILE_RECFM_U
        || in->lrecl > 32768 || out->lrecl < in->lrecl) {
        printf("ROH021E BLOCK needs both DDs as RECFM=U, same BLKSIZE\n");
        goto done;
    }
    n = 0;
    while (rread(in, buf, &len) == 0) {
        if (rwrite(out, buf, len) != 0) {
            n = -1;
            break;
        }
        n++;
    }
done:
    if (in) rclose(in);
    if (out && rclose(out) != 0) n = -1;
    free(buf);
    return (int)n;
}

int main(int argc, char **argv)
{
    int n = (argc > 1 && argv[1][0] == 'R') ? copy_rfile()
          : (argc > 1 && argv[1][0] == 'B') ? copy_block() : copy_stdio();

    if (n < 0) {
        printf("ROH020E the copy failed\n");
        return 16;
    }
    printf("%d\n", n);
    return 0;
}
