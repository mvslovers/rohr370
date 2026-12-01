#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rohint.h"

#define SPECMAX 4096

/* The PIPE command: the pipeline specification comes from the parameter
** string, or, without one, from the lines of SYSIN (blank-joined).  The
** return code is the return code of the pipeline, 16 for a pipeline error. */
int roh_command(int argc, char **argv, unsigned flags)
{
    char   *spec = malloc(SPECMAX);
    ROHCTX *ctx;
    int     rc, i;

    if (!spec) return 20;
    spec[0] = 0;
    for (i = 1; i < argc; i++) {
        if (strlen(spec) + strlen(argv[i]) + 2 >= SPECMAX) break;
        if (i > 1) strcat(spec, " ");
        strcat(spec, argv[i]);
    }
    if (!spec[0]) {
        char line[256];

        while (fgets(line, sizeof line, stdin) != NULL) {
            size_t n = strlen(line);

            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == ' ')) line[--n] = 0;
            if (strlen(spec) + n + 2 >= SPECMAX) break;
            if (spec[0]) strcat(spec, " ");
            strcat(spec, line);
        }
    }
    if (!spec[0]) {
        printf("ROH010E the pipeline is empty\n");
        free(spec);
        return 16;
    }
    ctx = roh_open(flags);
    if (!ctx) {
        free(spec);
        return 20;
    }
    ctx->lc0 = roh_lcfree();
    rc = roh_pipe(ctx, spec);
    printf("ROH091I pipeline ended, return code %d, %lu switches\n", rc, ctx->nswitch);
    roh_close(ctx);
    free(spec);
    return rc < 0 ? 16 : rc;
}
