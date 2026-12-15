#include <stdarg.h>
#include "rohint.h"

/* The stage API.  pipe_output is the one place where a producer blocks
** until the consumer has consumed; peekto and readto block until a record
** is offered.  A record address stays valid until the next pipe_* call of
** the stage that received it, because the producer only runs again when the
** consumer blocks. */

/* macros, not functions: on this machine a call costs as much as a switch */
#define WAKE_PROD(st) do {                                              \
        STAGE *p_ = (st)->prod;                                         \
        if (p_->state == ROH_ST_BLKOUT && p_->waitno == (st)->prodno)   \
            ROH_READY(p_->pl, p_);                                      \
    } while (0)

#define WAKE_CONS(st) do {                                              \
        STAGE *c_ = (st)->cons;                                         \
        if (c_->state == ROH_ST_BLKIN && c_->waitno == (st)->consno)    \
            ROH_READY(c_->pl, c_);                                      \
    } while (0)

/* side ROH_INPUT: the consumer severs; ROH_OUTPUT: the producer severs */
void roh_sever_stream(STREAM *st, int side)
{
    if (side == ROH_INPUT) {
        st->state |= ROH_SM_SEVCONS;
        WAKE_PROD(st);
    } else {
        st->state |= ROH_SM_SEVPROD;
        WAKE_CONS(st);
    }
}

int pipe_commit(STAGE *s, int level)
{
    PIPELINE *pl = s->pl;
    STAGE    *t;
    int       rc;

    if (pl->aborting) return ROH_E_ABORT;
    if (level > s->level) s->level = level;
    s->target = level;
    roh_commit_check(pl);
    for (;;) {
        int satisfied = 1;

        for (t = pl->first; t; t = t->next)
            if (t->state != ROH_ST_ENDED && t->level < level) satisfied = 0;
        if (satisfied) return 0;
        if ((rc = roh_block(s, ROH_ST_BLKCOM)) != 0) return rc;
    }
}

int pipe_peekto(STAGE *s, int stream, const char **rec, int *len)
{
    STREAM *st;
    int     rc;

    if (s->level < 0 && (rc = pipe_commit(s, 0)) != 0) return rc;
    if (s->pl->aborting) return ROH_E_ABORT;
    st = (stream >= 0 && stream < ROH_NSTR) ? s->in[stream] : NULL;
    if (!st || (st->state & ROH_SM_SEVCONS)) return ROH_EOF;
    for (;;) {
        if (st->state & ROH_SM_OFFER) {
            *rec = st->rec;
            *len = st->len;
            return 0;
        }
        if (st->state & ROH_SM_SEVPROD) return ROH_EOF;
        s->waitno = stream;
        if ((rc = roh_block_inl(s, ROH_ST_BLKIN)) != 0) return rc;
    }
}

int pipe_readto(STAGE *s, int stream, const char **rec, int *len)
{
    STREAM *st;
    int     rc;

    if (s->level < 0 && (rc = pipe_commit(s, 0)) != 0) return rc;
    if (s->pl->aborting) return ROH_E_ABORT;
    st = (stream >= 0 && stream < ROH_NSTR) ? s->in[stream] : NULL;
    if (!st || (st->state & ROH_SM_SEVCONS)) return ROH_EOF;
    /* a readto that waits blocks here, not through peekto: one call less
       on the path a sink takes for every record */
    for (;;) {
        if (st->state & ROH_SM_OFFER) {
            *rec = st->rec;
            *len = st->len;
            st->state &= (unsigned char)~ROH_SM_OFFER;
            WAKE_PROD(st);
            return 0;
        }
        if (st->state & ROH_SM_SEVPROD) return ROH_EOF;
        s->waitno = stream;
        if ((rc = roh_block_inl(s, ROH_ST_BLKIN)) != 0) return rc;
    }
}

int pipe_output(STAGE *s, int stream, const char *rec, int len)
{
    STREAM *st;
    int     rc;

    if (s->level < 0 && (rc = pipe_commit(s, 0)) != 0) return rc;
    if (s->pl->aborting) return ROH_E_ABORT;
    if (len < 0 || len > 32767) return ROH_E_ARG;
    st = (stream >= 0 && stream < ROH_NSTR) ? s->out[stream] : NULL;
    if (!st || (st->state & (ROH_SM_SEVCONS | ROH_SM_SEVPROD))) return ROH_EOF;
    st->rec = rec;
    st->len = len;
    st->state |= ROH_SM_OFFER;
    WAKE_CONS(st);
    s->waitno = stream;
    while (st->state & ROH_SM_OFFER) {
        if (st->state & ROH_SM_SEVCONS) {
            st->state &= (unsigned char)~ROH_SM_OFFER;
            return ROH_EOF;
        }
        if ((rc = roh_block_inl(s, ROH_ST_BLKOUT)) != 0) {
            st->state &= (unsigned char)~ROH_SM_OFFER;
            return rc;
        }
    }
    return 0;
}

void pipe_sever(STAGE *s, int side, int stream)
{
    STREAM *st;

    if (stream < 0 || stream >= ROH_NSTR) return;
    st = (side == ROH_INPUT) ? s->in[stream] : s->out[stream];
    if (st) roh_sever_stream(st, side);
}

const char *pipe_arg(STAGE *s)      { return s->arg; }
int         pipe_stageno(STAGE *s)  { return s->no; }
ROHCTX     *pipe_ctx(STAGE *s)      { return s->pl->ctx; }
void       *pipe_priv(STAGE *s)     { return s->priv; }

void pipe_setpriv(STAGE *s, void *priv, void (*cleanup)(STAGE *))
{
    s->priv = priv;
    s->cleanup = cleanup;
}

void pipe_msg(STAGE *s, int num, char sev, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    roh_vmsg(s->pl->ctx, num, sev, fmt, ap);
    va_end(ap);
}
