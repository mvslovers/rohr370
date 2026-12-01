#include "rohr.h"

const char *roh_version(void) asm("ROHVER");

const char *roh_version(void)
{
    return ROHR_VERSION;
}
