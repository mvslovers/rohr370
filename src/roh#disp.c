#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "rohint.h"

/* The dispatcher: one ready list, cooperative, on its own stack.  A stage
** runs until it blocks (pipe_peekto/readto/output/commit) or returns. */

const char *roh_statename(STAGE *s)
{
    switch (s->state) {
    case ROH_ST_NEW:    return "new";
    case ROH_ST_READY:  return "ready";
    case ROH_ST_RUN:    return "running";
    case ROH_ST_BLKIN:  return "waiting for input";
    case ROH_ST_BLKOUT: return "waiting for output to be consumed";
    case ROH_ST_BLKCOM: return "waiting at commit";
    case ROH_ST_ENDED:  return "ended";
    }
    return "?";
}

void roh_ready(PIPELINE *pl, STAGE *s)
{
    ROH_READY(pl, s);
}

static STAGE *ready_pop(PIPELINE *pl)
{
    STAGE *s = pl->rhead;

    if (s) {
        pl->rhead = s->rnext;
        if (!pl->rhead) pl->rtail = NULL;
        s->rnext = NULL;
    }
    return s;
}

static int blocked(const STAGE *s)
{
    return s->state == ROH_ST_BLKIN || s->state == ROH_ST_BLKOUT ||
           s->state == ROH_ST_BLKCOM;
}

/* From here on every blocked stage is resumed with ROH_E_ABORT from its
** API call and unwinds; nothing new starts. */
void roh_abort(PIPELINE *pl, int err)
{
    STAGE *s;

    if (err && !pl->err) pl->err = err;
    pl->aborting = 1;
    for (s = pl->first; s; s = s->next)
        if (blocked(s)) roh_ready(pl, s);
}

void roh_commit_check(PIPELINE *pl)
{
    STAGE *s;
    int    min = 0x7FFFFFFF;

    for (s = pl->first; s; s = s->next)
        if (s->state != ROH_ST_ENDED && s->level < min) min = s->level;
    for (s = pl->first; s; s = s->next)
        if (s->state == ROH_ST_BLKCOM && s->target <= min) roh_ready(pl, s);
}

/* A stage that cannot go on hands control straight to the next ready stage;
** the dispatcher only runs when nothing is ready or a stage has ended.  The
** guard words of the stage are checked on the way out. */
int roh_block(STAGE *s, int state)
{
    PIPELINE *pl = s->pl;
    STAGE    *n;

    s->state = state;
    if (s->guard[0] != ROH_GUARD1 || s->guard[1] != ROH_GUARD2) {
        s->rc = ROH_E_OVERFLOW;
        s->state = ROH_ST_ENDED;
        n = NULL;
    } else if ((n = pl->rhead) != NULL) {
        pl->rhead = n->rnext;
        if (!pl->rhead) pl->rtail = NULL;
        n->rnext = NULL;
    }
    pl->ctx->nswitch++;
    if (n) {
        n->state = ROH_ST_RUN;
        pl->cur = n;
        roh_swap(&s->sw, &n->sw);
    } else {
        pl->yield = s;
        pl->cur = NULL;
        roh_swap(&s->sw, &pl->dsw);
    }
    return pl->aborting ? ROH_E_ABORT : 0;
}

/* A stage that returned: its streams are severed on both sides, so that
** the end propagates in both directions, and an error before the commit or
** a negative code takes the rest of the pipeline down. */
void roh_stage_ended(PIPELINE *pl, STAGE *s)
{
    int i;
    int early = 0;
    STAGE *t;

    s->state = ROH_ST_ENDED;
    pl->nlive--;
    for (i = 0; i < ROH_NSTR; i++) {
        if (s->in[i])  roh_sever_stream(s->in[i], ROH_INPUT);
        if (s->out[i]) roh_sever_stream(s->out[i], ROH_OUTPUT);
    }
    for (t = pl->first; t; t = t->next)
        if (t->state != ROH_ST_ENDED && t->level < 0) early = 1;
    if (!pl->aborting && s->rc != 0 && (s->rc < 0 || early))
        roh_abort(pl, s->rc < 0 ? s->rc : 0);
    roh_commit_check(pl);
}

static void describe(PIPELINE *pl, STAGE *s)
{
    ROHCTX *ctx = pl->ctx;
    STREAM *st;

    switch (s->state) {
    case ROH_ST_BLKIN:
        st = (s->waitno >= 0 && s->waitno < ROH_NSTR) ? s->in[s->waitno] : NULL;
        if (st)
            roh_msg(ctx, 3, 'I', "stage %d (%s): %s, input stream %d from stage %d (%s)",
                    s->no, s->name, roh_statename(s), s->waitno,
                    st->prod->no, st->prod->name);
        else
            roh_msg(ctx, 3, 'I', "stage %d (%s): %s, input stream %d",
                    s->no, s->name, roh_statename(s), s->waitno);
        break;
    case ROH_ST_BLKOUT:
        st = (s->waitno >= 0 && s->waitno < ROH_NSTR) ? s->out[s->waitno] : NULL;
        if (st)
            roh_msg(ctx, 3, 'I', "stage %d (%s): %s, output stream %d to stage %d (%s)",
                    s->no, s->name, roh_statename(s), s->waitno,
                    st->cons->no, st->cons->name);
        else
            roh_msg(ctx, 3, 'I', "stage %d (%s): %s, output stream %d",
                    s->no, s->name, roh_statename(s), s->waitno);
        break;
    case ROH_ST_BLKCOM:
        roh_msg(ctx, 3, 'I', "stage %d (%s): %s, commit level %d, the others are not there yet",
                s->no, s->name, roh_statename(s), s->target);
        break;
    default:
        roh_msg(ctx, 3, 'I', "stage %d (%s): %s", s->no, s->name, roh_statename(s));
    }
}

/* the stage a blocked stage waits for, or NULL */
static STAGE *waits_for(PIPELINE *pl, STAGE *s)
{
    STAGE  *t;
    STREAM *st;

    switch (s->state) {
    case ROH_ST_BLKIN:
        st = (s->waitno >= 0 && s->waitno < ROH_NSTR) ? s->in[s->waitno] : NULL;
        return st ? st->prod : NULL;
    case ROH_ST_BLKOUT:
        st = (s->waitno >= 0 && s->waitno < ROH_NSTR) ? s->out[s->waitno] : NULL;
        return st ? st->cons : NULL;
    case ROH_ST_BLKCOM:
        for (t = pl->first; t; t = t->next)
            if (t->state != ROH_ST_ENDED && t->level < s->target) return t;
    }
    return NULL;
}

/* Nothing is ready and stages are alive: report their states, name a cycle
** of waiting stages if there is one, and take the pipeline down. */
static void stall(PIPELINE *pl)
{
    ROHCTX *ctx = pl->ctx;
    STAGE  *s, *t;
    int     i, n, found = 0;
    char    path[160];

    roh_msg(ctx, 2, 'E', "pipeline stalled: %d stage(s) alive, none can run", pl->nlive);
    for (s = pl->first; s; s = s->next)
        if (s->state != ROH_ST_ENDED) describe(pl, s);

    for (s = pl->first; s && !found; s = s->next) {
        if (s->state == ROH_ST_ENDED) continue;
        t = s;
        for (n = 0; n <= pl->nstages && t; n++) {
            t = waits_for(pl, t);
            if (t == s) {
                int len = 0;

                len += sprintf(path + len, "stage %d", s->no);
                t = s;
                for (i = 0; i < n + 1 && len < (int)sizeof path - 24; i++) {
                    t = waits_for(pl, t);
                    len += sprintf(path + len, " -> stage %d", t->no);
                }
                roh_msg(ctx, 4, 'E', "cycle: %s", path);
                found = 1;
                break;
            }
        }
    }
    roh_abort(pl, ROH_E_STALL);
}

static void stage_main(void *arg)
{
    STAGE *s = arg;

    s->rc = s->fn(s);
    s->state = ROH_ST_ENDED;
    s->pl->yield = s;
    s->pl->ctx->nswitch++;
    roh_swap(&s->sw, &s->pl->dsw);
}

static void dispatch(void *arg)
{
    PIPELINE *pl = arg;
    ROHCTX   *ctx = pl->ctx;
    STAGE    *s;

    pl->dframe = roh_callerframe();
    for (s = pl->first; s; s = s->next)
        roh_swinit(&s->sw, s->stk, s->stklen, stage_main, s, pl->dframe);

    for (;;) {
        s = ready_pop(pl);
        if (!s) {
            if (pl->nlive == 0) break;
            if (pl->aborting) {
                /* stages that neither return nor block: give them up */
                for (s = pl->first; s; s = s->next)
                    if (s->state != ROH_ST_ENDED) {
                        if (!s->rc) s->rc = ROH_E_ABORT;
                        s->state = ROH_ST_ENDED;
                        pl->nlive--;
                    }
                break;
            }
            stall(pl);
            continue;
        }
        s->state = ROH_ST_RUN;
        pl->cur = s;
        ctx->nswitch++;
        roh_swap(&pl->dsw, &s->sw);
        /* whichever stage ran last gave control back */
        s = pl->yield;
        pl->cur = NULL;
        if (s->state == ROH_ST_ENDED) {
            if (!roh_stack_ok(s->guard)) {
                roh_msg(ctx, 1, 'E', "stack overflow in stage %d (%s), stack of %u bytes",
                        s->no, s->name, s->stklen);
                s->rc = ROH_E_OVERFLOW;
            }
            roh_stage_ended(pl, s);
        }
    }
    roh_swap(&pl->dsw, &pl->msw);
}

static void run_body(void *arg)
{
    PIPELINE *pl = arg;

    roh_swinit(&pl->dsw, pl->dstk, ROH_STK_DISP, dispatch, pl, roh_callerframe());
    roh_swap(&pl->msw, &pl->dsw);
}

static void abend_text(char *buf, int abcode)
{
    if (abcode > 0xFFF) sprintf(buf, "S%03X", (abcode >> 12) & 0xFFF);
    else                sprintf(buf, "U%04d", abcode);
}

int roh_pl_run(PIPELINE *pl)
{
    ROHCTX   *ctx = pl->ctx;
    STAGE    *s;
    int       paint = (ctx->flags & ROH_F_PAINT) != 0;
    int       ab = 0;

    if (pl->state != ROH_PL_BUILD) return ROH_E_ARG;
    pl->state = ROH_PL_RUN;
    ctx->nrun++;

    if (roh_stack_new(&pl->dstk, &pl->dguard, ROH_STK_DISP, paint)) {
        pl->err = ROH_E_NOMEM;
    } else {
        for (s = pl->first; s && !pl->err; s = s->next)
            if (roh_stack_new(&s->stk, &s->guard, s->stklen, paint))
                pl->err = ROH_E_NOMEM;
    }
    if (pl->err) {
        roh_msg(ctx, 6, 'E', "no storage for the stacks");
    } else {
        pl->nlive = pl->nstages;
        for (s = pl->first; s; s = s->next) roh_ready(pl, s);
        if (pl->nlive) ab = roh_guard(run_body, pl);
    }

    if (ab) {
        char text[16];

        abend_text(text, ab);
        s = pl->cur;
        if (s) roh_msg(ctx, 5, 'E', "abend %s in stage %d (%s)", text, s->no, s->name);
        else   roh_msg(ctx, 5, 'E', "abend %s in the dispatcher", text);
        if (!pl->err) pl->err = ROH_E_ABEND;
        if (s) s->rc = ROH_E_ABEND;
        for (s = pl->first; s; s = s->next) s->state = ROH_ST_ENDED;
        pl->nlive = 0;
    }

    for (s = pl->first; s; s = s->next) {
        if (s->cleanup) {
            void (*c)(STAGE *) = s->cleanup;

            s->cleanup = NULL;
            c(s);
        }
        if (paint && s->stk) {
            s->hw = roh_stack_hw(s->stk, s->stklen, s->guard);
            roh_msg(ctx, 90, 'I', "stage %d (%s) stack high water %u of %u bytes",
                    s->no, s->name, s->hw, s->stklen);
        }
    }
    if (paint && pl->dstk)
        roh_msg(ctx, 90, 'I', "dispatcher stack high water %u of %u bytes",
                roh_stack_hw(pl->dstk, ROH_STK_DISP, pl->dguard), ROH_STK_DISP);

    pl->rc = pl->err;
    if (!pl->rc)
        for (s = pl->first; s; s = s->next)
            if (s->rc > pl->rc) pl->rc = s->rc;
    pl->state = ROH_PL_DONE;
    return pl->rc;
}
