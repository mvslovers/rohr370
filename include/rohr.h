#ifndef ROHR_H
#define ROHR_H

/* ROHR/370 public interface: building and running a pipeline, and the
** stage API (architecture.md Appendix A).  All types are opaque; the
** control blocks live in src/rohint.h.  Every external function has an
** asm() label of at most eight characters, because cc370 truncates long
** external names and two of them would collide. */

#define ROHR_VERSION "0.1.0-dev"

typedef struct rohctx   ROHCTX;
typedef struct pipeline PIPELINE;
typedef struct stage    STAGE;

/* Return codes of the stage API and of a stage function. */
#define ROH_OK          0
#define ROH_EOF         12      /* end of stream, or not connected */

/* Pipeline errors, negative.  A stage returns them unchanged. */
#define ROH_E_ABORT     (-1)    /* the pipeline is being torn down */
#define ROH_E_OVERFLOW  (-2)    /* stage stack guard word destroyed */
#define ROH_E_STALL     (-3)    /* nothing can run, not all stages ended */
#define ROH_E_ABEND     (-4)    /* a stage abended */
#define ROH_E_PARSE     (-5)    /* the specification does not parse */
#define ROH_E_NOMEM     (-6)
#define ROH_E_STAGE     (-7)    /* unknown stage */
#define ROH_E_IO        (-8)    /* a file stage could not do its I/O */
#define ROH_E_ARG       (-9)    /* bad argument of a stage or of the API */
#define ROH_E_DEPTH     (-10)

/* sever() sides */
#define ROH_INPUT       0
#define ROH_OUTPUT      1

/* Stack class of a stage: libc370 stdio frames need more than a filter. */
#define ROH_STK_FILTER  8192u
#define ROH_STK_FILE    16384u
#define ROH_STK_DISP    16384u

/* Context flags */
#define ROH_F_PAINT     0x0001u /* debug build: paint stacks, report high water */

typedef int (*ROHSTGFN)(STAGE *s);
typedef void (*ROHMSGFN)(void *user, const char *line);

/* ---- session ---------------------------------------------------------- */
ROHCTX *roh_open(unsigned flags)                            asm("ROHOPEN");
void    roh_close(ROHCTX *ctx)                              asm("ROHCLOSE");
void    roh_setmsg(ROHCTX *ctx, ROHMSGFN fn, void *user)    asm("ROHSETM");
const char *roh_version(void)                               asm("ROHVER");

/* ---- control blocks and run (programmatic form) ----------------------- */
PIPELINE *roh_pl_new(ROHCTX *ctx)                           asm("ROHPLNEW");
void      roh_pl_free(PIPELINE *pl)                         asm("ROHPLFRE");
STAGE    *roh_pl_stage(PIPELINE *pl, const char *name, ROHSTGFN fn,
                       const char *arg, unsigned stklen)    asm("ROHPLSTG");
int       roh_pl_connect(PIPELINE *pl, STAGE *prod, int outno,
                         STAGE *cons, int inno)             asm("ROHPLCON");
int       roh_pl_run(PIPELINE *pl)                          asm("ROHPLRUN");

/* ---- specification form ------------------------------------------------ */
int roh_pipe(ROHCTX *ctx, const char *spec)                 asm("ROHPIPE");

/* ---- stage API (Appendix A) --------------------------------------------- */
int  pipe_peekto(STAGE *s, int stream, const char **rec, int *len) asm("PIPPEEK");
int  pipe_readto(STAGE *s, int stream, const char **rec, int *len) asm("PIPREAD");
int  pipe_output(STAGE *s, int stream, const char *rec, int len)   asm("PIPOUT");
int  pipe_commit(STAGE *s, int level)                              asm("PIPCOMM");
void pipe_sever(STAGE *s, int side, int stream)                    asm("PIPSEVR");

/* ---- what a stage may ask about itself --------------------------------- */
const char *pipe_arg(STAGE *s)                              asm("PIPARG");
int         pipe_stageno(STAGE *s)                          asm("PIPNO");
ROHCTX     *pipe_ctx(STAGE *s)                              asm("PIPCTX");
void        pipe_msg(STAGE *s, int num, char sev, const char *fmt, ...)
                                                            asm("PIPMSG");
void        pipe_setpriv(STAGE *s, void *priv, void (*cleanup)(STAGE *))
                                                            asm("PIPSETP");
void       *pipe_priv(STAGE *s)                             asm("PIPPRIV");

#endif
