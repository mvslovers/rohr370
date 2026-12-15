#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"
#ifdef __MVS__
#include <mvs/rfile.h>
#endif

/* The file stages "<" and ">": one record of a data set per pipeline record,
** libc370 RFILE and stdio in record mode.  Data sets are named as fopen() takes them:
** DD:name, DD:name(member), a data set name, a data set name with a member.
** On RECFM=V data sets the RDW is not part of the pipeline record; a
** RECFM=U data set is read and written as blocks of their own length, a
** record is the block.  The output inherits RECFM, LRECL and BLKSIZE from the first file read in the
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
/* RFILE (ropen/rread/rwrite) costs about 4 microseconds per record here,
   stdio in record mode about 9: reading always uses RFILE.  Writing tries
   RFILE too; it needs the attributes in the DD, so a data set that does not
   exist yet, or a DD without DCB, is created through stdio, which takes
   RECFM and LRECL from the first file read in the pipeline.  RFILE does not
   report BLKSIZE and the blocking: the new data set is blocked (FB, VB) with
   a block of at most 27 998 bytes.  Both interfaces take an F or U record
   where it is: rwrite and fwrite pad F to LRECL and write a U record as a
   block of its own length, so the stage copies only V records (the RDW)
   and the F record of 0 bytes that neither interface writes as such. */
typedef struct filepriv {
    RFILE  *rf;
    FILE   *fp;
    char   *buf;
    int     isv;
    int     isu;
    int     lrecl;
} FILEPRIV;

static void fclean(STAGE *s)
{
    FILEPRIV *f = pipe_priv(s);

    if (!f) return;
    if (f->rf) rclose(f->rf);
    if (f->fp) fclose(f->fp);
    free(f->buf);
    free(f);
    pipe_setpriv(s, NULL, NULL);
}

/* takes over rf or fp (one of them); on failure closes it */
static FILEPRIV *fopened(STAGE *s, RFILE *rf, FILE *fp)
{
    FILEPRIV *f = calloc(1, sizeof *f);

    if (f) {
        f->rf = rf;
        f->fp = fp;
        f->lrecl = rf ? rf->lrecl : fp->lrecl;
        f->isv = rf ? rf->recfm == RFILE_RECFM_V
                    : (fp->recfm & _FILE_RECFM_TYPE) == _FILE_RECFM_V;
        f->isu = rf ? rf->recfm == RFILE_RECFM_U
                    : (fp->recfm & _FILE_RECFM_TYPE) == _FILE_RECFM_U;
        f->buf = malloc((size_t)f->lrecl + 8);
    }
    if (!f || !f->buf) {
        free(f);
        if (rf) rclose(rf);
        if (fp) fclose(fp);
        return NULL;
    }
    pipe_setpriv(s, f, fclean);
    return f;
}

int roh_stage_filein(STAGE *s)
{
    const char *name = pipe_arg(s);
    PIPELINE   *pl = s->pl;
    FILEPRIV   *f;
    RFILE      *rf;
    size_t      n;
    int         rc;

    if (ropen(name, 0, &rf) != 0) {
        pipe_msg(s, 30, 'E', "stage %d: cannot open \"%s\" for input", s->no, name);
        return ROH_E_IO;
    }
    if (!(f = fopened(s, rf, NULL))) {
        pipe_msg(s, 6, 'E', "no storage for the file buffer");
        return ROH_E_NOMEM;
    }
    if (!pl->infmt[0]) {
        strcpy(pl->infmt, rf->recfm == RFILE_RECFM_F ? "FB" :
                          rf->recfm == RFILE_RECFM_V ? "VB" : "U");
        pl->inlrecl = rf->lrecl;
        if (rf->recfm == RFILE_RECFM_F)
            pl->inblk = rf->lrecl > 0 ? (27920 / rf->lrecl) * rf->lrecl : 0;
        else
            pl->inblk = rf->recfm == RFILE_RECFM_V ? 27998 : rf->lrecl;
        if (pl->inblk < rf->lrecl) pl->inblk = rf->lrecl;
    }
    if ((rc = pipe_commit(s, 0)) != 0) return rc;

    rc = 0;
    for (;;) {
        const char *data = f->buf;
        int         len;

        if (rread(rf, f->buf, &n) != 0) break;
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

static FILEPRIV *open_out(STAGE *s, const char *name)
{
    PIPELINE *pl = s->pl;
    RFILE    *rf = NULL;
    FILE     *fp;
    char      mode[96];

    if ((name[0] == 'D' || name[0] == 'd') && (name[1] == 'D' || name[1] == 'd')
        && name[2] == ':' && ropen(name, 1, &rf) == 0)
        return fopened(s, rf, NULL);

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
        return NULL;
    }
    return fopened(s, NULL, fp);
}

int roh_stage_fileout(STAGE *s)
{
    const char *name = pipe_arg(s);
    FILEPRIV   *f;
    const char *rec;
    int         len, rc, bad;

    /* the input stage has opened its file when this stage starts to run:
       stages are started in order and the first one commits before any other
       has passed level 0 */
    if (!(f = open_out(s, name))) return ROH_E_IO;
    if ((rc = pipe_commit(s, 0)) != 0) return rc;

    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) {
        const char *data = f->buf;
        size_t      out = 0;

        bad = 0;
        if (f->isv) {
            if (len + 4 > f->lrecl) bad = 1;
            else {
                f->buf[0] = (char)((len + 4) >> 8);
                f->buf[1] = (char)(len + 4);
                f->buf[2] = f->buf[3] = 0;
                memcpy(f->buf + 4, rec, (size_t)len);
                out = (size_t)len + 4;
            }
        } else if (len > f->lrecl) bad = 1;
        else if (f->isu && len == 0) {
            /* a block of 0 bytes cannot be written; rwrite would take the
               size as LRECL and write the buffer, fwrite writes nothing */
            pipe_msg(s, 35, 'E', "stage %d: a record of 0 bytes cannot be written to \"%s\" (RECFM=U)",
                     s->no, name);
            rc = ROH_E_IO;
            break;
        } else if (len > 0) {
            /* F and U go where they are, through RFILE and stdio alike */
            data = rec;
            out = (size_t)len;
        } else {
            /* a blank F record of LRECL bytes: rwrite reads a size of 0 as
               LRECL, fwrite writes nothing, so the stage builds it */
            memset(f->buf, ' ', (size_t)f->lrecl);
            out = (size_t)f->lrecl;
        }
        if (bad) {
            pipe_msg(s, 32, 'E', "stage %d: record of %d bytes does not fit LRECL %d of \"%s\"",
                     s->no, len, f->lrecl, name);
            rc = ROH_E_IO;
            break;
        }
        if (f->rf ? rwrite(f->rf, data, out) != 0 : fwrite(data, out, 1, f->fp) != 1) {
            pipe_msg(s, 33, 'E', "stage %d: write error on \"%s\"", s->no, name);
            rc = ROH_E_IO;
            break;
        }
    }
    if (f->rf ? rclose(f->rf) != 0 : fclose(f->fp) != 0) {
        if (rc == ROH_EOF) {
            pipe_msg(s, 33, 'E', "stage %d: close error on \"%s\"", s->no, name);
            rc = ROH_E_IO;
        }
    }
    f->rf = NULL;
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
