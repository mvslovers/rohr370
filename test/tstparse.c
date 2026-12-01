#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mbtcheck.h>
#include "../src/rohint.h"

/* The specification parser: stage names and abbreviations, options,
   delimited strings, and the exact text of every error message. */

static char msgbuf[1024];

static void onmsg(void *u, const char *line)
{
    (void)u;
    if (strlen(msgbuf) + strlen(line) + 2 < sizeof msgbuf) {
        strcat(msgbuf, line);
        strcat(msgbuf, "\n");
    }
}

/* parse only; returns the parse rc, leaves messages in msgbuf */
static int parse(ROHCTX *ctx, const char *spec, int *nstages)
{
    PIPELINE *pl = roh_pl_new(ctx);
    int       rc;

    msgbuf[0] = 0;
    rc = roh_parse(pl, spec);
    if (nstages) *nstages = pl->nstages;
    roh_pl_free(pl);
    return rc;
}

static void bad(ROHCTX *ctx, const char *spec, int rc, const char *msg)
{
    int got = parse(ctx, spec, NULL);

    CHECK(got == rc && strcmp(msgbuf, msg) == 0, spec);
    if (got != rc || strcmp(msgbuf, msg) != 0)
        printf("    rc %d, message: %s", got, msgbuf);
}

int main(void)
{
    ROHCTX     *ctx = roh_open(0);
    int         n, rc, len;
    char        out[32];
    const char *end;

    roh_setmsg(ctx, onmsg, NULL);
    printf("=== parser ===\n");

    printf("--- good specifications ---\n");
    rc = parse(ctx, "literal x | locate /x/ | count | console", &n);
    CHECK(rc == 0 && n == 4, "four stages");
    rc = parse(ctx, "LITERAL x|hole", &n);
    CHECK(rc == 0 && n == 2, "no blanks around the separator, upper case");
    rc = parse(ctx, "  lit abc  |  loc /b/  |  coun  ", &n);
    CHECK(rc == 0 && n == 3, "abbreviations and blanks");
    rc = parse(ctx, "< dd:in | > dd:out", &n);
    CHECK(rc == 0 && n == 2, "file stages");
    rc = parse(ctx, "(sep ! end ?) literal a | b ! hole", &n);
    CHECK(rc == 0 && n == 2, "separator option");
    rc = parse(ctx, "(separator /) literal a/hole", &n);
    CHECK(rc == 0 && n == 2, "long option name");

    printf("--- errors ---\n");
    bad(ctx, "", ROH_E_PARSE, "ROH010E the pipeline is empty\n");
    bad(ctx, "   ", ROH_E_PARSE, "ROH010E the pipeline is empty\n");
    bad(ctx, "literal x |", ROH_E_PARSE, "ROH011E stage 2 is empty\n");
    bad(ctx, "| hole", ROH_E_PARSE, "ROH011E stage 1 is empty\n");
    bad(ctx, "literal x | | hole", ROH_E_PARSE, "ROH011E stage 2 is empty\n");
    bad(ctx, "literal x | frobnicate", ROH_E_STAGE,
        "ROH012E stage 2: \"frobnicate\" is not a stage\n");
    bad(ctx, "li", ROH_E_STAGE, "ROH012E stage 1: \"li\" is not a stage\n");
    bad(ctx, "literal a|b | hole", ROH_E_STAGE,
        "ROH012E stage 2: \"b\" is not a stage\n");
    bad(ctx, "locate /x", ROH_E_ARG,
        "ROH020E stage 1 (LOCATE): the delimited string is not closed\n");
    bad(ctx, "literal x | locate x'4G'", ROH_E_ARG,
        "ROH020E stage 2 (LOCATE): bad digit in the hex or binary string\n");
    bad(ctx, "locate", ROH_E_ARG,
        "ROH020E stage 1 (LOCATE): a delimited string is required\n");
    bad(ctx, "count words", ROH_E_ARG,
        "ROH020E stage 1 (COUNT): count takes LINES or CHARS, not \"words\"\n");
    bad(ctx, "take x", ROH_E_ARG, "ROH020E stage 1 (TAKE): take needs a number, not \"x\"\n");
    bad(ctx, "hole now", ROH_E_ARG, "ROH020E stage 1 (HOLE): unexpected argument \"now\"\n");
    bad(ctx, "<", ROH_E_ARG, "ROH020E stage 1 (<): a data set name or DD:name is needed\n");
    bad(ctx, "< a b", ROH_E_ARG, "ROH020E stage 1 (<): only one file name is allowed\n");
    bad(ctx, "(sep !", ROH_E_PARSE, "ROH013E option list is not closed, \")\" is missing\n");
    bad(ctx, "(frob 1) hole", ROH_E_PARSE, "ROH014E unknown option \"frob\"\n");
    bad(ctx, "(sep ab) hole", ROH_E_PARSE, "ROH015E option SEPARATOR needs exactly one character\n");

    printf("--- delimited strings ---\n");
    len = roh_delimstr("/abc/ rest", out, sizeof out, &end);
    CHECK(len == 3 && memcmp(out, "abc", 3) == 0 && strcmp(end, " rest") == 0, "/abc/");
    len = roh_delimstr("x'414243'", out, sizeof out, &end);
    CHECK(len == 3 && (unsigned char)out[0] == 0x41 && (unsigned char)out[2] == 0x43 && *end == 0, "hex, three bytes");
    len = roh_delimstr("b'11110000 00001111'", out, sizeof out, &end);
    CHECK(len == 2 && (unsigned char)out[0] == 0xF0 && out[1] == 0x0F, "binary");
    len = roh_delimstr("x'123'", out, sizeof out, &end);
    CHECK(len == -3, "odd number of hex digits");
    len = roh_delimstr("b'101'", out, sizeof out, &end);
    CHECK(len == -3, "incomplete binary byte");
    len = roh_delimstr("abc", out, sizeof out, &end);
    CHECK(len == -5, "no delimiter");
    len = roh_delimstr("/abc", out, sizeof out, &end);
    CHECK(len == -1, "not closed");
    len = roh_delimstr("/abcdef/", out, 3, &end);
    CHECK(len == -4, "too long");

    CHECK(ctx->stpool.inuse == 0 && ctx->smpool.inuse == 0 && ctx->plpool.inuse == 0,
          "pools clean after the failed parses");
    roh_close(ctx);
    return mbt_test_summary("TSTPARSE");
}
