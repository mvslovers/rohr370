#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

/* The file stages "<" and ">": one record of a data set per pipeline record,
** libc370 stdio in record mode.  Data sets are named as fopen() takes them:
** DD:name, DD:name(member), a data set name, a data set name with a member.
** On RECFM=V data sets the RDW is not part of the pipeline record.  The
** output inherits RECFM, LRECL and BLKSIZE from the first file read in the
** same pipeline, which only matters when it creates the data set; a new data
** set gets a default space of 5 cylinders with 20 for extents. */

#define NAMEMAX 56

int roh_check_file(const char *arg, char *err, size_t cap)
{
    size_t n = 0;

    if (!*arg) {
        snprintf(err, cap, "a data set name or DD:name is needed");
        return 1;
    }
    while (arg[n] && arg[n] != ' ') n++;
    if (arg[n]) {
        snprintf(err, cap, "only one file name is allowed");
        return 1;
    }
    if (n > NAMEMAX) {
        snprintf(err, cap, "the file name is too long");
        return 1;
    }
    return 0;
}

#ifdef __MVS__
typedef struct filepriv {
    FILE   *fp;
    char   *buf;
    int     isv;
    int     lrecl;
} FILEPRIV;

static void fclean(STAGE *s)
{
    FILEPRIV *f = pipe_priv(s);

    if (!f) return;
    if (f->fp) fclose(f->fp);
    free(f->buf);
    free(f);
    pipe_setpriv(s, NULL, NULL);
}

static FILEPRIV *fopened(STAGE *s, FILE *fp)
{
    FILEPRIV *f = calloc(1, sizeof *f);

    if (f) {
        f->fp = fp;
        f->lrecl = fp->lrecl;
        f->isv = (fp->recfm & _FILE_RECFM_TYPE) == _FILE_RECFM_V;
        f->buf = malloc((size_t)f->lrecl + 8);
    }
    if (!f || !f->buf) {
        if (f) f->fp = NULL;
        free(f);
        fclose(fp);
        return NULL;
    }
    pipe_setpriv(s, f, fclean);
    return f;
}

static void recfmtext(const FILE *fp, char *out)
{
    unsigned char r = fp->recfm;
    char         *p = out;

    switch (r & _FILE_RECFM_TYPE) {
    case _FILE_RECFM_F: *p++ = 'F'; break;
    case _FILE_RECFM_V: *p++ = 'V'; break;
    default:            *p++ = 'U'; break;
    }
    if (r & _FILE_RECFM_B) *p++ = 'B';
    if (r & _FILE_RECFM_S) *p++ = 'S';
    if (r & _FILE_RECFM_A) *p++ = 'A';
    if (r & _FILE_RECFM_M) *p++ = 'M';
    *p = 0;
}

int roh_stage_filein(STAGE *s)
{
    const char *name = pipe_arg(s);
    PIPELINE   *pl = s->pl;
    FILEPRIV   *f;
    FILE       *fp;
    size_t      n;
    int         rc;

    fp = fopen(name, "rb,record");
    if (!fp) {
        pipe_msg(s, 30, 'E', "stage %d: cannot open \"%s\" for input", s->no, name);
        return ROH_E_IO;
    }
    if (!(f = fopened(s, fp))) {
        pipe_msg(s, 6, 'E', "no storage for the file buffer");
        return ROH_E_NOMEM;
    }
    if (!pl->infmt[0]) {
        recfmtext(fp, pl->infmt);
        pl->inlrecl = fp->lrecl;
        pl->inblk = fp->blksize;
    }
    if ((rc = pipe_commit(s, 0)) != 0) return rc;

    rc = 0;
    for (;;) {
        const char *data = f->buf;
        int         len;

        n = fread(f->buf, 1, (size_t)f->lrecl, f->fp);
        if (n == 0) {
            if (ferror(f->fp)) {
                pipe_msg(s, 31, 'E', "stage %d: read error on \"%s\"", s->no, name);
                rc = ROH_E_IO;
            }
            break;
        }
        len = (int)n;
        if (f->isv) {
            if (n < 4) {
                pipe_msg(s, 31, 'E', "stage %d: bad record on \"%s\"", s->no, name);
                rc = ROH_E_IO;
                break;
            }
            data += 4;
            len -= 4;
        }
        if ((rc = pipe_output(s, 0, data, len)) != 0) break;
    }
    fclean(s);
    return rc == ROH_EOF ? 0 : rc;
}

int roh_stage_fileout(STAGE *s)
{
    const char *name = pipe_arg(s);
    PIPELINE   *pl = s->pl;
    FILEPRIV   *f;
    FILE       *fp;
    char        mode[96];
    const char *rec;
    int         len, rc;

    /* the input stage has opened its file when this stage starts to run:
       stages are started in order and the first one commits before any other
       has passed level 0 */
    strcpy(mode, "wb,record");
    if (strncmp(name, "DD:", 3) != 0 && strncmp(name, "dd:", 3) != 0)
        strcat(mode, ",space=cyl(5,20)");
    if (pl->infmt[0]) {
        char one[8];
        int  i;

        for (i = 0; pl->infmt[i]; i++) one[i] = (char)tolower((unsigned char)pl->infmt[i]);
        one[i] = 0;
        sprintf(mode + strlen(mode), ",recfm=%s,lrecl=%d,blksize=%d",
                one, pl->inlrecl, pl->inblk);
    }
    fp = fopen(name, mode);
    if (!fp) {
        pipe_msg(s, 30, 'E', "stage %d: cannot open \"%s\" for output", s->no, name);
        return ROH_E_IO;
    }
    if (!(f = fopened(s, fp))) {
        pipe_msg(s, 6, 'E', "no storage for the file buffer");
        return ROH_E_NOMEM;
    }
    if ((rc = pipe_commit(s, 0)) != 0) return rc;

    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) {
        size_t out = 0;

        if (f->isv) {
            if (len + 4 > f->lrecl) rc = ROH_E_IO;
            else {
                f->buf[0] = (char)((len + 4) >> 8);
                f->buf[1] = (char)(len + 4);
                f->buf[2] = f->buf[3] = 0;
                memcpy(f->buf + 4, rec, (size_t)len);
                out = (size_t)len + 4;
            }
        } else if (len > f->lrecl) rc = ROH_E_IO;
        else {
            memcpy(f->buf, rec, (size_t)len);
            memset(f->buf + len, ' ', (size_t)(f->lrecl - len));
            out = (size_t)f->lrecl;
        }
        if (rc == ROH_E_IO) {
            pipe_msg(s, 32, 'E', "stage %d: record of %d bytes does not fit LRECL %d of \"%s\"",
                     s->no, len, f->lrecl, name);
            break;
        }
        if (fwrite(f->buf, out, 1, f->fp) != 1) {
            pipe_msg(s, 33, 'E', "stage %d: write error on \"%s\"", s->no, name);
            rc = ROH_E_IO;
            break;
        }
    }
    if (fclose(f->fp) != 0 && rc == ROH_EOF) {
        pipe_msg(s, 33, 'E', "stage %d: close error on \"%s\"", s->no, name);
        rc = ROH_E_IO;
    }
    f->fp = NULL;
    fclean(s);
    return rc == ROH_EOF ? 0 : rc;
}
#else
/* the host build has no record I/O: the stages exist for the parser only */
static int nofile(STAGE *s)
{
    pipe_msg(s, 34, 'E', "stage %d: file stages need MVS", s->no);
    return ROH_E_IO;
}

int roh_stage_filein(STAGE *s)  { return nofile(s); }
int roh_stage_fileout(STAGE *s) { return nofile(s); }
#endif
