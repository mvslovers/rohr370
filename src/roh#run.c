#include "rohint.h"

int roh_pipe(ROHCTX *ctx, const char *spec)
{
    PIPELINE *pl = roh_pl_new(ctx);
    int       rc;

    if (!pl) return ROH_E_NOMEM;
    rc = roh_parse(pl, spec);
    if (!rc) rc = roh_pl_run(pl);
    roh_pl_free(pl);
    return rc;
}
