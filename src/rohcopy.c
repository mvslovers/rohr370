#include <stdio.h>
#include <string.h>
#include <mvs/rfile.h>

/* Baseline for the throughput measurement: the same record-by-record copy
** as "< a | > b", without a pipeline.  DD IN to DD OUT, FB records of up
** to 256 bytes.  PARM 'STDIO' (default) uses fread/fwrite in record mode,
** PARM 'RFILE' the rread/rwrite interface of libc370. */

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

int main(int argc, char **argv)
{
    int n = (argc > 1 && argv[1][0] == 'R') ? copy_rfile() : copy_stdio();

    if (n < 0) {
        printf("ROH020E the copy failed\n");
        return 16;
    }
    printf("%d\n", n);
    return 0;
}
