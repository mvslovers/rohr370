#include <stdlib.h>
#include "rohint.h"

/* Fixed-size block pool for control blocks.  Chunks come from malloc (one
** GETMAIN each) and hold perchunk blocks; a freed block goes on the free
** list, so a pipeline run costs no GETMAIN once the pool is warm. */

void roh_pool_init(ROHPOOL *p, unsigned blksz, unsigned perchunk)
{
    p->freelist = NULL;
    p->chunks   = NULL;
    p->blksz    = (blksz + 7u) & ~7u;
    p->perchunk = perchunk;
    p->inuse    = 0;
    p->hiwater  = 0;
    p->nchunks  = 0;
}

static int refill(ROHPOOL *p)
{
    char     *chunk = malloc(8u + (size_t)p->blksz * p->perchunk);
    char     *b;
    unsigned  i;

    if (!chunk) return -1;
    *(void **)chunk = p->chunks;
    p->chunks = chunk;
    p->nchunks++;
    b = chunk + 8;
    for (i = 0; i < p->perchunk; i++, b += p->blksz) {
        *(void **)b = p->freelist;
        p->freelist = b;
    }
    return 0;
}

void *roh_pool_alloc(ROHPOOL *p)
{
    void *b;

    if (!p->freelist && refill(p)) return NULL;
    b = p->freelist;
    p->freelist = *(void **)b;
    if (++p->inuse > p->hiwater) p->hiwater = p->inuse;
    return b;
}

void roh_pool_free(ROHPOOL *p, void *blk)
{
    if (!blk) return;
    *(void **)blk = p->freelist;
    p->freelist = blk;
    p->inuse--;
}

void roh_pool_term(ROHPOOL *p)
{
    void *c = p->chunks;

    while (c) {
        void *n = *(void **)c;
        free(c);
        c = n;
    }
    p->chunks = NULL;
    p->freelist = NULL;
    p->nchunks = 0;
    p->inuse = 0;
}
