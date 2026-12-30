/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <rtthread.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#ifdef RT_USING_HEAP
#include <aic_core.h>
#include <aic_osal.h>
#endif

/* Keep cover and font allocations off the 2 MiB system heap. */
struct pix_hdr { size_t n, pad[3]; };

static inline void *pix_alloc(size_t n)
{
    if(n>SIZE_MAX-sizeof(struct pix_hdr))return NULL;
#ifdef RT_USING_HEAP
    struct pix_hdr *h=aicos_malloc_align(MEM_CMA,sizeof *h+n,16);
#else
    struct pix_hdr *h=malloc(sizeof *h+n);
#endif
    if(!h)return NULL;
    h->n=n;
    return h+1;
}

static inline size_t pix_size(void *p)
{
    return p?((struct pix_hdr *)p-1)->n:0;
}

static inline void pix_free(void *p)
{
    if(!p)return;
#ifdef RT_USING_HEAP
    aicos_free_align(MEM_CMA,(struct pix_hdr *)p-1);
#else
    free((struct pix_hdr *)p-1);
#endif
}

static inline void *pix_realloc(void *p,size_t n)
{
    if(!p)return pix_alloc(n);
    void *q=pix_alloc(n);
    if(!q)return NULL;
    size_t old=pix_size(p);
    memcpy(q,p,old<n?old:n);
    pix_free(p);
    return q;
}
