#include <stdio.h>
#include <string.h>
#include <mbtcheck.h>
#include "rohr.h"

const char *roh_version(void) asm("ROHVER");

int main(void)
{
    printf("=== ROHR/370 skeleton ===\n");
    CHECK(strcmp(roh_version(), ROHR_VERSION) == 0, "version string");
    return mbt_test_summary("TSTVER");
}
