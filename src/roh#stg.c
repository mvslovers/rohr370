#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

/* The stages of the prototype that need no file: literal, locate, nlocate,
** count, console, hole, copy, take, and rohloop (a test source of our own).
** Each stage argument is checked at parse time and read again by the stage;
** the stages hold no state outside their stack, so the module is reentrant. */

#define STRMAX 256

static const char *skipb(const char *p)
{
    while (*p == ' ') p++;
    return p;
}

static int is_word(const char *arg, const char *name, size_t min, const char **rest)
{
    size_t len = 0, i;

    while (arg[len] && arg[len] != ' ') len++;
    if (len < min || len > strlen(name)) return 0;
    for (i = 0; i < len; i++)
        if (toupper((unsigned char)arg[i]) != name[i]) return 0;
    *rest = skipb(arg + len);
    return 1;
}

/* a non-negative decimal number; returns -1 if arg is not one */
static long number(const char *arg, const char **rest)
{
    long v = 0;
    int  digits = 0;

    for (; *arg >= '0' && *arg <= '9'; arg++, digits++) {
        v = v * 10 + (*arg - '0');
        if (v > 2000000000L) return -1;
    }
    if (!digits) return -1;
    *rest = skipb(arg);
    return v;
}

static void quote(char *dst, size_t cap, const char *s)
{
    size_t n = strlen(s);

    if (n > cap - 1) n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = 0;
}

/* ---- arguments --------------------------------------------------------- */
static int chk_none(const char *arg, char *err, size_t cap)
{
    char q[40];

    if (!*arg) return 0;
    quote(q, sizeof q, arg);
    snprintf(err, cap, "unexpected argument \"%s\"", q);
    return 1;
}

static int chk_literal(const char *arg, char *err, size_t cap)
{
    (void)arg; (void)err; (void)cap;
    return 0;
}

static int chk_locate(const char *arg, char *err, size_t cap)
{
    char        buf[STRMAX];
    const char *end, *rest;
    int         n;

    is_word(arg, "ANYCASE", 3, &arg);
    if (!*arg) {
        snprintf(err, cap, "a delimited string is required");
        return 1;
    }
    n = roh_delimstr(arg, buf, sizeof buf, &end);
    if (n < 0) {
        static const char *why[] = { "", "the delimited string is not closed",
            "bad digit in the hex or binary string",
            "incomplete byte in the hex or binary string",
            "the string is longer than 256 bytes",
            "a delimited string must start with a delimiter that is not blank, letter or digit" };
        snprintf(err, cap, "%s", why[-n]);
        return 1;
    }
    rest = skipb(end);
    if (*rest) {
        char q[40];

        quote(q, sizeof q, rest);
        snprintf(err, cap, "unexpected argument \"%s\" behind the string", q);
        return 1;
    }
    return 0;
}

static int chk_count(const char *arg, char *err, size_t cap)
{
    const char *rest;

    if (!*arg) return 0;
    if ((is_word(arg, "LINES", 4, &rest) || is_word(arg, "CHARS", 4, &rest)) && !*rest)
        return 0;
    {
        char q[40];

        quote(q, sizeof q, arg);
        snprintf(err, cap, "count takes LINES or CHARS, not \"%s\"", q);
    }
    return 1;
}

static int chk_take(const char *arg, char *err, size_t cap)
{
    const char *rest;
    char        q[40];

    if (!*arg) return 0;
    is_word(arg, "FIRST", 5, &arg);
    if (!*arg) return 0;
    if (number(arg, &rest) >= 0 && !*rest) return 0;
    quote(q, sizeof q, arg);
    snprintf(err, cap, "take needs a number, not \"%s\"", q);
    return 1;
}

static int chk_rohcommit(const char *arg, char *err, size_t cap)
{
    const char *rest;

    if (number(arg, &rest) >= 0 && !*rest) return 0;
    snprintf(err, cap, "rohcommit needs a level");
    return 1;
}

static int chk_rohloop(const char *arg, char *err, size_t cap)
{
    const char *rest;

    if (number(arg, &rest) >= 0) return 0;
    snprintf(err, cap, "rohloop needs a record count");
    return 1;
}

/* ---- stages ------------------------------------------------------------ */

/* copy records unchanged until either side ends: the filter skeleton of
   architecture.md Appendix A, with zero record delay */
static int pass(STAGE *s)
{
    const char *rec;
    int         len, rc;

    while ((rc = pipe_peekto(s, 0, &rec, &len)) == 0) {
        if ((rc = pipe_output(s, 0, rec, len)) != 0) break;
        if ((rc = pipe_readto(s, 0, &rec, &len)) != 0) break;
    }
    return rc == ROH_EOF ? 0 : rc;
}

static int st_copy(STAGE *s)
{
    int rc = pipe_commit(s, 0);

    return rc ? rc : pass(s);
}

static int st_literal(STAGE *s)
{
    const char *p = pipe_arg(s);
    int         rc = pipe_commit(s, 0);

    if (rc) return rc;
    rc = pipe_output(s, 0, p, (int)strlen(p));
    if (rc) return rc == ROH_EOF ? 0 : rc;
    return pass(s);
}

static int st_locate_impl(STAGE *s, int invert)
{
    char        pat[STRMAX];
    const char *arg = pipe_arg(s), *end, *rec;
    int         anycase, plen, len, rc;

    rc = pipe_commit(s, 0);
    if (rc) return rc;
    anycase = is_word(arg, "ANYCASE", 3, &arg);
    plen = roh_delimstr(arg, pat, sizeof pat, &end);
    if (plen < 0) return ROH_E_ARG;
    if (anycase) {
        int i;

        for (i = 0; i < plen; i++) pat[i] = (char)toupper((unsigned char)pat[i]);
    }
    while ((rc = pipe_peekto(s, 0, &rec, &len)) == 0) {
        int hit = 0;

        if (plen == 0) {
            hit = 1;
        } else if (len >= plen) {
            int i, j;

            for (i = 0; i + plen <= len && !hit; i++) {
                for (j = 0; j < plen; j++) {
                    unsigned char c = (unsigned char)rec[i + j];

                    if (anycase) c = (unsigned char)toupper(c);
                    if (c != (unsigned char)pat[j]) break;
                }
                if (j == plen) hit = 1;
            }
        }
        if (hit != invert && (rc = pipe_output(s, 0, rec, len)) != 0) break;
        if ((rc = pipe_readto(s, 0, &rec, &len)) != 0) break;
    }
    return rc == ROH_EOF ? 0 : rc;
}

static int st_locate(STAGE *s)  { return st_locate_impl(s, 0); }
static int st_nlocate(STAGE *s) { return st_locate_impl(s, 1); }

static int st_count(STAGE *s)
{
    const char *rec, *rest;
    char        buf[16];
    unsigned long n = 0;
    int         len, rc, chars;

    rc = pipe_commit(s, 0);
    if (rc) return rc;
    chars = is_word(pipe_arg(s), "CHARS", 4, &rest);
    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) n += chars ? (unsigned long)len : 1u;
    if (rc != ROH_EOF) return rc;
    sprintf(buf, "%lu", n);
    rc = pipe_output(s, 0, buf, (int)strlen(buf));
    return rc == ROH_EOF ? 0 : rc;
}

static int st_console(STAGE *s)
{
    const char *rec;
    int         len, rc = pipe_commit(s, 0);

    if (rc) return rc;
    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) {
        fwrite(rec, 1, (size_t)len, stdout);
        fputc('\n', stdout);
    }
    return rc == ROH_EOF ? 0 : rc;
}

static int st_hole(STAGE *s)
{
    const char *rec;
    int         len, rc = pipe_commit(s, 0);

    if (rc) return rc;
    while ((rc = pipe_readto(s, 0, &rec, &len)) == 0) ;
    return rc == ROH_EOF ? 0 : rc;
}

static int st_take(STAGE *s)
{
    const char *rec, *arg = pipe_arg(s);
    long        n = 1, i;
    int         len, rc = pipe_commit(s, 0);

    if (rc) return rc;
    is_word(arg, "FIRST", 5, &arg);
    if (*arg) n = number(arg, &arg);
    for (i = 0; i < n; i++) {
        if ((rc = pipe_peekto(s, 0, &rec, &len)) != 0) break;
        if ((rc = pipe_output(s, 0, rec, len)) != 0) break;
        if ((rc = pipe_readto(s, 0, &rec, &len)) != 0) break;
    }
    return rc == ROH_EOF ? 0 : rc;
}

/* rohloop n [text]: n records of text (default "x"), a source for tests and
   measurements */
static int st_rohloop(STAGE *s)
{
    const char *arg = pipe_arg(s), *text = arg;
    long        n = number(arg, &text), i;
    int         len, rc = pipe_commit(s, 0);

    if (rc) return rc;
    if (!*text) text = "x";
    len = (int)strlen(text);
    for (i = 0; i < n; i++)
        if ((rc = pipe_output(s, 0, text, len)) != 0) break;
    return rc == ROH_EOF ? 0 : rc;
}

/* rohcommit n: commits to level n, then passes the records through.  With a
   following copy this is the classic deadlock of a stage that waits for the
   others before it writes, and of a stage that waits for input first. */
static int st_rohcommit(STAGE *s)
{
    const char *rest;
    long        n = number(pipe_arg(s), &rest);
    int         rc = pipe_commit(s, 0);

    if (rc == 0) rc = pipe_commit(s, (int)n);
    return rc ? rc : pass(s);
}

/* rohprobe: reports the storage taken since the command started, and
   passes the records through.  Measurement only. */
static int st_rohprobe(STAGE *s)
{
    int rc = pipe_commit(s, 0);

    if (rc) return rc;
    {
        ROHCTX  *ctx = pipe_ctx(s);
        unsigned now = roh_lcfree();

        pipe_msg(s, 92, 'I', "region: largest free block %u bytes at the start, %u now, "
                 "%u taken", ctx->lc0, now, ctx->lc0 > now ? ctx->lc0 - now : 0);
    }
    return pass(s);
}

/* ---- table ------------------------------------------------------------- */
static const ROHSTGDEF defs[] = {
    { "LITERAL", 3, ROH_STK_FILTER, st_literal, chk_literal },
    { "LOCATE",  3, ROH_STK_FILTER, st_locate,  chk_locate  },
    { "NLOCATE", 4, ROH_STK_FILTER, st_nlocate, chk_locate  },
    { "COUNT",   3, ROH_STK_FILTER, st_count,   chk_count   },
    { "CONSOLE", 4, ROH_STK_FILE,   st_console, chk_none    },
    { "HOLE",    4, ROH_STK_FILTER, st_hole,    chk_none    },
    { "COPY",    4, ROH_STK_FILTER, st_copy,    chk_none    },
    { "TAKE",    4, ROH_STK_FILTER, st_take,    chk_take    },
    { "ROHLOOP", 7, ROH_STK_FILTER, st_rohloop, chk_rohloop },
    { "ROHCOMMIT", 9, ROH_STK_FILTER, st_rohcommit, chk_rohcommit },
    { "ROHPROBE", 8, ROH_STK_FILTER, st_rohprobe, chk_none },
    { "<",       1, ROH_STK_FILE,   roh_stage_filein,  roh_check_file },
    { ">",       1, ROH_STK_FILE,   roh_stage_fileout, roh_check_file },
    { NULL, 0, 0, NULL, NULL }
};

const ROHSTGDEF *roh_stagedef(const char *name, size_t len)
{
    const ROHSTGDEF *d;
    size_t           i;

    for (d = defs; d->name; d++) {
        if (len < d->minlen || len > strlen(d->name)) continue;
        for (i = 0; i < len; i++)
            if (toupper((unsigned char)name[i]) != d->name[i]) break;
        if (i == len) return d;
    }
    return NULL;
}
