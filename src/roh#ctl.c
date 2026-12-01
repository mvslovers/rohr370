#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

ROHCTX *roh_open(unsigned flags)
{
    ROHCTX *ctx = calloc(1, sizeof *ctx);

    if (!ctx) return NULL;
    roh_pool_init(&ctx->plpool, sizeof(PIPELINE), 8);
    roh_pool_init(&ctx->stpool, sizeof(STAGE), 16);
    roh_pool_init(&ctx->smpool, sizeof(STREAM), 32);
    ctx->flags = flags;
    return ctx;
}

void roh_close(ROHCTX *ctx)
{
    if (!ctx) return;
    roh_pool_term(&ctx->plpool);
    roh_pool_term(&ctx->stpool);
    roh_pool_term(&ctx->smpool);
    free(ctx);
}

void roh_setmsg(ROHCTX *ctx, ROHMSGFN fn, void *user)
{
    ctx->msgfn = fn;
    ctx->msgu  = user;
}

void roh_vmsg(ROHCTX *ctx, int num, char sev, const char *fmt, va_list ap)
{
    char line[200];
    int  n = sprintf(line, "ROH%03d%c ", num, sev);

    vsnprintf(line + n, sizeof line - n, fmt, ap);
    if (ctx && ctx->msgfn) {
        ctx->msgfn(ctx->msgu, line);
    } else {
        fputs(line, stdout);
        fputc('\n', stdout);
    }
}

void roh_msg(ROHCTX *ctx, int num, char sev, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    roh_vmsg(ctx, num, sev, fmt, ap);
    va_end(ap);
}

PIPELINE *roh_pl_new(ROHCTX *ctx)
{
    PIPELINE *pl = roh_pool_alloc(&ctx->plpool);

    if (!pl) return NULL;
    memset(pl, 0, sizeof *pl);
    pl->ctx = ctx;
    pl->state = ROH_PL_BUILD;
    ctx->nplive++;
    return pl;
}

STAGE *roh_pl_stage(PIPELINE *pl, const char *name, ROHSTGFN fn,
                    const char *arg, unsigned stklen)
{
    STAGE *s;

    if (pl->state != ROH_PL_BUILD || !fn) return NULL;
    s = roh_pool_alloc(&pl->ctx->stpool);
    if (!s) return NULL;
    memset(s, 0, sizeof *s);
    s->pl = pl;
    s->fn = fn;
    s->arg = arg ? arg : "";
    s->stklen = stklen ? stklen : ROH_STK_FILTER;
    s->level = -1;
    s->no = ++pl->nstages;
    strncpy(s->name, name ? name : "?", sizeof s->name - 1);
    if (pl->last) pl->last->next = s; else pl->first = s;
    pl->last = s;
    return s;
}

int roh_pl_connect(PIPELINE *pl, STAGE *prod, int outno, STAGE *cons, int inno)
{
    STREAM *st;

    if (pl->state != ROH_PL_BUILD || !prod || !cons) return ROH_E_ARG;
    if (prod->pl != pl || cons->pl != pl) return ROH_E_ARG;
    if (outno < 0 || outno >= ROH_NSTR || inno < 0 || inno >= ROH_NSTR)
        return ROH_E_ARG;
    if (prod->out[outno] || cons->in[inno]) return ROH_E_ARG;
    st = roh_pool_alloc(&pl->ctx->smpool);
    if (!st) return ROH_E_NOMEM;
    memset(st, 0, sizeof *st);
    st->prod = prod;  st->prodno = (short)outno;
    st->cons = cons;  st->consno = (short)inno;
    st->next = pl->streams;
    pl->streams = st;
    prod->out[outno] = st;
    cons->in[inno]   = st;
    return 0;
}

void roh_pl_free(PIPELINE *pl)
{
    ROHCTX *ctx;
    STAGE  *s, *sn;
    STREAM *st, *tn;

    if (!pl) return;
    ctx = pl->ctx;
    for (s = pl->first; s; s = sn) {
        sn = s->next;
        if (s->cleanup) {
            void (*c)(STAGE *) = s->cleanup;
            s->cleanup = NULL;
            c(s);
        }
        free(s->stk);
        roh_pool_free(&ctx->stpool, s);
    }
    for (st = pl->streams; st; st = tn) {
        tn = st->next;
        roh_pool_free(&ctx->smpool, st);
    }
    free(pl->spec);
    free(pl->dstk);
    roh_pool_free(&ctx->plpool, pl);
    ctx->nplive--;
}
