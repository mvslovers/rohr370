#ifndef ROHINT_H
#define ROHINT_H

/* ROHR/370 internal control blocks and functions.  Not installed. */

#include <stddef.h>
#include <stdarg.h>
#include "rohr.h"

#ifdef __MVS__
/* machine context of a coroutine: the stack pointer (R13); the other
** registers live in the save area of the frame it points to */
typedef struct rohsw { void *sp; } ROHSW;
#else
#include <ucontext.h>
typedef struct rohsw {
    ucontext_t  uc;
    void      (*fn)(void *);
    void       *arg;
} ROHSW;
#endif

#define ROH_NSTR        4       /* streams per stage and side */
#define ROH_MAXDEPTH    32      /* nesting limit (later: callpipe) */
#define ROH_GUARD1      0xA5C3E1F7u
#define ROH_GUARD2      0x5A3C1E8Fu
#define ROH_PAINT       0xDEADBEEFu

/* stage states */
#define ROH_ST_NEW      0
#define ROH_ST_READY    1
#define ROH_ST_RUN      2
#define ROH_ST_BLKIN    3       /* waits for a record on an input stream */
#define ROH_ST_BLKOUT   4       /* waits until its record was consumed */
#define ROH_ST_BLKCOM   5       /* waits at a commit level */
#define ROH_ST_ENDED    6

/* stream state bits */
#define ROH_SM_OFFER    0x01    /* a record is offered, not yet consumed */
#define ROH_SM_SEVPROD  0x02    /* severed by the producer */
#define ROH_SM_SEVCONS  0x04    /* severed by the consumer */

/* pipeline states */
#define ROH_PL_BUILD    0
#define ROH_PL_RUN      1
#define ROH_PL_DONE     2

/* ---- pool ------------------------------------------------------------- */
typedef struct rohpool {
    void           *freelist;
    void           *chunks;
    unsigned        blksz;          /* multiple of 8 */
    unsigned        perchunk;
    unsigned        inuse;
    unsigned        hiwater;
    unsigned        nchunks;
} ROHPOOL;

void  roh_pool_init(ROHPOOL *p, unsigned blksz, unsigned perchunk)  asm("ROHPOOLI");
void *roh_pool_alloc(ROHPOOL *p)                                    asm("ROHPOOLA");
void  roh_pool_free(ROHPOOL *p, void *blk)                          asm("ROHPOOLF");
void  roh_pool_term(ROHPOOL *p)                                     asm("ROHPOOLT");

/* ---- control blocks ----------------------------------------------------- */
typedef struct stream {
    struct stream  *next;           /* all streams of the pipeline */
    STAGE          *prod;
    STAGE          *cons;
    const char     *rec;            /* offered record: owned by the producer */
    int             len;
    short           prodno;         /* index in prod->out[] */
    short           consno;         /* index in cons->in[] */
    unsigned char   state;          /* ROH_SM_* */
} STREAM;

struct stage {
    STAGE          *next;           /* stage list of the pipeline, in order */
    STAGE          *rnext;          /* ready list */
    PIPELINE       *pl;
    ROHSTGFN        fn;
    const char     *arg;            /* argument string, NUL-terminated */
    void           *priv;           /* stage private data */
    void          (*cleanup)(STAGE *);
    char           *stk;            /* the GETMAINed block */
    unsigned       *guard;          /* guard words at the top of the stack */
    STREAM         *in[ROH_NSTR];
    STREAM         *out[ROH_NSTR];
    ROHSW           sw;
    unsigned        stklen;
    unsigned        hw;             /* painted-stack high water, bytes */
    int             no;             /* 1-based position */
    int             state;
    int             level;          /* commit level, -1 at the start */
    int             target;         /* level waited for in BLKCOM */
    int             waitno;         /* stream waited on in BLKIN/BLKOUT */
    int             rc;
    char            name[10];
};

struct pipeline {
    ROHCTX         *ctx;
    STAGE          *first, *last;
    STAGE          *rhead, *rtail;  /* ready list */
    STAGE          *cur;            /* stage that runs now */
    STAGE          *yield;          /* stage that last switched to the dispatcher */
    STREAM         *streams;
    char           *spec;           /* private copy of the specification */
    char           *dstk;           /* dispatcher stack */
    unsigned       *dguard;
    ROHSW           dsw;            /* dispatcher context */
    ROHSW           msw;            /* the caller's context */
    void           *dframe;         /* frame of the dispatcher loop */
    int             nstages;
    int             nlive;
    int             state;
    int             err;            /* first pipeline error, 0 or ROH_E_* */
    int             aborting;
    int             rc;
    int             depth;
    char            infmt[8];       /* RECFM of the first file read, "" if none */
    int             inlrecl;        /* its LRECL */
    int             inblk;          /* its BLKSIZE */
};

struct rohctx {
    ROHPOOL         plpool;         /* pipeline blocks */
    ROHPOOL         stpool;         /* stage blocks */
    ROHPOOL         smpool;         /* stream blocks */
    ROHMSGFN        msgfn;
    void           *msgu;
    unsigned        flags;
    unsigned long   nswitch;        /* switches into stages, all runs */
    unsigned long   nrun;           /* pipelines run */
    unsigned        nplive;         /* pipelines not yet freed */
    unsigned        lc0;            /* largest free block at the start (rohprobe) */
};

/* ---- internal functions -------------------------------------------------- */
void roh_msg(ROHCTX *ctx, int num, char sev, const char *fmt, ...)  asm("ROHMSG");
void roh_vmsg(ROHCTX *ctx, int num, char sev, const char *fmt, va_list ap)
                                                                    asm("ROHVMSG");

/* machine context switch (asm/pipswap.asm; host/pipswap.c on the host) */
void roh_swap(ROHSW *from, ROHSW *to)                               asm("PIPSWAP");
/* prepare sw so that the first switch to it calls fn(arg) on stk, with the
** back chain of its bottom frame pointing at prev */
void roh_swinit(ROHSW *sw, void *stk, unsigned len, void (*fn)(void *),
                void *arg, void *prev)                              asm("ROHSWINI");
/* frame address of the caller of the function that calls this */
void *roh_callerframe(void)                                         asm("ROHFRAME");

/* ready list and wake-up (roh#disp.c) */
void roh_ready(PIPELINE *pl, STAGE *s)                              asm("ROHREADY");
/* the same as a macro for the hot path: a call costs as much as a switch */
#define ROH_READY(pl, st) do {                                          \
        STAGE *r_ = (st);                                               \
        r_->state = ROH_ST_READY;                                       \
        r_->rnext = NULL;                                               \
        if ((pl)->rtail) (pl)->rtail->rnext = r_; else (pl)->rhead = r_; \
        (pl)->rtail = r_;                                               \
    } while (0)
void roh_stage_ended(PIPELINE *pl, STAGE *s)                        asm("ROHENDED");
void roh_abort(PIPELINE *pl, int err)                               asm("ROHABORT");
int  roh_block(STAGE *s, int state)                                 asm("ROHBLOCK");

/* The same as roh_block, inlined into the stage API: a stage that cannot go
** on hands control straight to the next ready stage; the dispatcher only
** runs when nothing is ready or a stage has ended.  The guard words of the
** stage are checked on the way out.  On this target a call costs about as
** much as the machine switch itself (two of them were a quarter of the
** switch path), so the hot path has no call but the switch. */
static inline int roh_block_inl(STAGE *s, int state)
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
void roh_commit_check(PIPELINE *pl)                                 asm("ROHCOMCK");
void roh_sever_stream(struct stream *st, int side)                  asm("ROHSEVER");
const char *roh_statename(STAGE *s)                                 asm("ROHSTNAM");

/* stack (roh#swp.c): a block of len bytes with guard words at its top.
** paint != 0 fills it with a pattern so that hw() can report the use. */
int      roh_stack_new(char **stk, unsigned **guard, unsigned len, int paint)
                                                                    asm("ROHSTKNW");
int      roh_stack_ok(const unsigned *guard)                        asm("ROHSTKOK");
unsigned roh_stack_hw(const char *stk, unsigned len, const unsigned *guard)
                                                                    asm("ROHSTKHW");

/* the largest free block of the region in bytes (to 256 bytes), 0 on the host */
unsigned roh_lcfree(void)                                           asm("ROHLCFRE");

/* guarded call: fn(arg) under an ESTAE on MVS, plain on the host.
** Returns 0, or the abend code (nonzero) after a retry */
int roh_guard(void (*fn)(void *), void *arg)                        asm("ROHGUARD");

/* ---- stage definitions and parser (roh#parse.c, roh#stg.c) --------------- */
typedef struct rohstgdef {
    const char *name;               /* upper case */
    unsigned char minlen;           /* shortest accepted abbreviation */
    unsigned    stklen;
    ROHSTGFN    fn;
    /* validates the argument at parse time; returns 0 or writes a message
       text into err and returns nonzero */
    int       (*check)(const char *arg, char *err, size_t errlen);
} ROHSTGDEF;

const ROHSTGDEF *roh_stagedef(const char *name, size_t len)         asm("ROHFNDST");

/* parse spec and build the stages and streams of pl */
int roh_parse(PIPELINE *pl, const char *spec)                       asm("ROHPARSE");

/* delimited string at p ("/text/", "x'..'"...): decodes into out (cap
** bytes), returns the length, sets *endp behind it; negative on error */
int roh_delimstr(const char *p, char *out, size_t cap, const char **endp)
                                                                    asm("ROHDELIM");

/* the command behind the PIPE and PIPEDBG programs (roh#cmd.c) */
int roh_command(int argc, char **argv, unsigned flags)              asm("ROHCMD");

/* ---- file stage support (roh#file.c) ------------------------------------- */
int roh_stage_filein(STAGE *s)                                      asm("ROHFIN");
int roh_stage_fileout(STAGE *s)                                     asm("ROHFOUT");
int roh_check_file(const char *arg, char *err, size_t cap)          asm("ROHCHKF");

#endif
