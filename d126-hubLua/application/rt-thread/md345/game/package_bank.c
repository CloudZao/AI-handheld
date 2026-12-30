#if defined(GA_SD_PACKAGE) && defined(G2_LIBRARY_BANK)
#include "package_bank.h"
#include <aic_core.h>
#include <aic_osal.h>

#include "library.h"

struct gale_bank *ga_bank;
static int active;

int g2_bank_hold(int engine)
{
    if(active)return 0;
    if(engine==G2_GALE)
        ga_bank=aicos_malloc_align(MEM_CMA,sizeof *ga_bank,32);
    active=engine==G2_CART || ga_bank;
    return active;
}

void g2_bank_drop(void)
{
    if(ga_bank)aicos_free_align(MEM_CMA,ga_bank);
    active=0;
    ga_bank=0;
}
#endif
