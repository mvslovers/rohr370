#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

/* Specification syntax:   [ ( option ... ) ] stage | stage | ...
** Options (case-insensitive, abbreviation from three letters):
**   SEParator c    the stage separator, one character, default |
**   ENDchar c      accepted; with one stream it has no use
** A stage is its verb, one or more blanks and its argument; the verb may be
** abbreviated down to the minimum its definition names. */

static int keyword(const char *tok, size_t len, const char *name, size_t min)
{
    size_t i;

    if (len < min || len > strlen(name)) return 0;
    for (i = 0; i < len; i++)
        if (toupper((unsigned char)tok[i]) != name[i]) return 0;
    return 1;
}

static char *skipb(char *p)
{
    while (*p == ' ') p++;
    return p;
}

/* one token at p: sets *len, returns the start */
static char *token(char *p, size_t *len)
{
    char *s = skipb(p);
    char *e = s;

    while (*e && *e != ' ' && *e != ')') e++;
    *len = (size_t)(e - s);
    return s;
}

static int options(PIPELINE *pl, char **pp, char *sep)
{
    ROHCTX *ctx = pl->ctx;
    char   *p = *pp + 1;                    /* behind "(" */
    char   *tok;
    size_t  len;

    for (;;) {
        tok = token(p, &len);
        if (*tok == ')' && len == 0) { p = tok + 1; break; }
        if (!*tok) {
            roh_msg(ctx, 13, 'E', "option list is not closed, \")\" is missing");
            return ROH_E_PARSE;
        }
        if (keyword(tok, len, "SEPARATOR", 3) || keyword(tok, len, "ENDCHAR", 3)) {
            char  *v;
            size_t vl;
            int    issep = toupper((unsigned char)tok[0]) == 'S';

            v = token(tok + len, &vl);
            if (vl != 1 || *v == ')') {
                roh_msg(ctx, 15, 'E', "option %s needs exactly one character",
                        issep ? "SEPARATOR" : "ENDCHAR");
                return ROH_E_PARSE;
            }
            if (issep) *sep = *v;
            p = v + 1;
        } else {
            char t[24];

            if (len > sizeof t - 1) len = sizeof t - 1;
            memcpy(t, tok, len);
            t[len] = 0;
            roh_msg(ctx, 14, 'E', "unknown option \"%s\"", t);
            return ROH_E_PARSE;
        }
    }
    *pp = p;
    return 0;
}

int roh_parse(PIPELINE *pl, const char *spec)
{
    ROHCTX *ctx = pl->ctx;
    char   *p, *t0, *t1, *verb, *arg;
    char    sep = '|';
    STAGE  *prev = NULL;
    int     rc, nst = 0, more;

    pl->spec = malloc(strlen(spec) + 1);
    if (!pl->spec) return ROH_E_NOMEM;
    strcpy(pl->spec, spec);
    p = skipb(pl->spec);
    if (*p == '(' && (rc = options(pl, &p, &sep)) != 0) return rc;

    do {
        const ROHSTGDEF *def;
        STAGE           *s;
        char             err[100];
        size_t           vl;

        nst++;
        t0 = skipb(p);
        for (t1 = t0; *t1 && *t1 != sep; t1++) ;
        more = (*t1 == sep);
        p = t1 + 1;
        while (t1 > t0 && t1[-1] == ' ') t1--;
        if (t1 == t0) {
            if (nst == 1 && !more)
                roh_msg(ctx, 10, 'E', "the pipeline is empty");
            else
                roh_msg(ctx, 11, 'E', "stage %d is empty", nst);
            return ROH_E_PARSE;
        }
        verb = t0;
        if (*verb == '<' || *verb == '>') {
            vl = (verb[0] == '>' && verb[1] == '>') ? 2 : 1;
        } else {
            for (vl = 0; verb + vl < t1 && verb[vl] != ' '; vl++) ;
        }
        arg = skipb(verb + vl);
        if (arg > t1) arg = t1;
        *t1 = 0;                    /* ends the stage text in place */
        {
            char vn[40];
            size_t k = vl < sizeof vn - 1 ? vl : sizeof vn - 1;

            memcpy(vn, verb, k);
            vn[k] = 0;
            def = roh_stagedef(verb, vl);
            if (!def) {
                roh_msg(ctx, 12, 'E', "stage %d: \"%s\" is not a stage", nst, vn);
                return ROH_E_STAGE;
            }
            err[0] = 0;
            if (def->check && def->check(arg, err, sizeof err)) {
                roh_msg(ctx, 20, 'E', "stage %d (%s): %s", nst, def->name, err);
                return ROH_E_ARG;
            }
        }
        s = roh_pl_stage(pl, def->name, def->fn, arg, def->stklen);
        if (!s) return ROH_E_NOMEM;
        if (prev && (rc = roh_pl_connect(pl, prev, 0, s, 0)) != 0) return rc;
        prev = s;
    } while (more);
    return 0;
}

/* ---- delimited strings ------------------------------------------------- */

static int hexval(char c)
{
    const char *digits = "0123456789ABCDEF";
    const char *q = strchr(digits, toupper((unsigned char)c));

    return (q && c) ? (int)(q - digits) : -1;
}

int roh_delimstr(const char *p, char *out, size_t cap, const char **endp)
{
    size_t n = 0;

    if ((*p == 'x' || *p == 'X') && p[1] == '\'') {
        int hi = -1, v;

        for (p += 2; *p != '\''; p++) {
            if (!*p) return -1;
            if (*p == ' ') continue;
            if ((v = hexval(*p)) < 0) return -2;
            if (hi < 0) { hi = v; continue; }
            if (n >= cap) return -4;
            out[n++] = (char)(hi * 16 + v);
            hi = -1;
        }
        if (hi >= 0) return -3;
        *endp = p + 1;
        return (int)n;
    }
    if ((*p == 'b' || *p == 'B') && p[1] == '\'') {
        int bits = 0, acc = 0;

        for (p += 2; *p != '\''; p++) {
            if (!*p) return -1;
            if (*p == ' ') continue;
            if (*p != '0' && *p != '1') return -2;
            acc = acc * 2 + (*p == '1');
            if (++bits == 8) {
                if (n >= cap) return -4;
                out[n++] = (char)acc;
                bits = acc = 0;
            }
        }
        if (bits) return -3;
        *endp = p + 1;
        return (int)n;
    }
    {
        char d = *p;

        if (!d || d == ' ' || isalnum((unsigned char)d)) return -5;
        for (p++; *p != d; p++) {
            if (!*p) return -1;
            if (n >= cap) return -4;
            out[n++] = *p;
        }
        *endp = p + 1;
        return (int)n;
    }
}
