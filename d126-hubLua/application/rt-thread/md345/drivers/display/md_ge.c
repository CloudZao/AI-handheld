/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <rtconfig.h>
#ifdef AIC_GE_NORMAL
#include <rtthread.h>
#include <aic_core.h>
#include <aic_osal.h>
#include <aic_drv_ge.h>
#include "drivers/display/md_ge.h"

enum { WIDTH=640, HEIGHT=480, PITCH=WIDTH*2 };
static struct aic_ge_client *ge;

static struct mpp_buf surface(const uint16_t *p,int height)
{
    return (struct mpp_buf){
        .buf_type=MPP_PHY_ADDR,.phy_addr={(uintptr_t)p},.stride={PITCH},
        .size={.width=WIDTH,.height=height},.format=MPP_FMT_RGB_565
    };
}

static void fallback(const char *reason)
{
    if(ge)aic_ge_close(ge);
    ge=NULL;
    rt_kprintf("[hw] ge=%s fallback\n",reason);
}

/* Normal mode waits for completion. Preserve pixels outside the crop on
 * shared cache lines before the GE takes ownership of these rows. */
static bool run(int op,void *job,uint16_t *dst,int height)
{
    unsigned size=height*PITCH;
    aicos_dcache_clean_invalid_range(dst,size);
    int rc=aic_ge_ioctl(ge,op,job);
    aicos_dcache_invalid_range(dst,size);
    if(rc)fallback(op==IOC_GE_FILLRECT?"fill":"copy");
    return !rc;
}

bool md_ge_fill(uint16_t *dst,int x,int w,int h,uint16_t color)
{
    if(!ge || ((uintptr_t)dst&(CACHE_LINE_SIZE-1)))return false;
    struct ge_fillrect fill={0};
    fill.dst_buf=surface(dst,h);
    fill.dst_buf.crop_en=1;
    fill.dst_buf.crop.width=w;
    fill.dst_buf.crop.height=h;
    fill.dst_buf.crop.x=x;
    fill.start_color=0xff000000u | ((color&0xf800u)<<8) |
                     ((color&0x07e0u)<<5) | ((color&0x001fu)<<3);
    return run(IOC_GE_FILLRECT,&fill,dst,h);
}

static bool copy_rows(uint16_t *dst,const uint16_t *src,int h)
{
    struct ge_bitblt blt={0};
    blt.src_buf=surface(src,h);
    blt.dst_buf=surface(dst,h);
    aicos_dcache_clean_range((void *)src,h*PITCH);
    return run(IOC_GE_BITBLT,&blt,dst,h);
}

bool md_ge_copy(uint16_t *dst,const uint16_t *src)
{
    if(!ge || (((uintptr_t)dst|(uintptr_t)src)&(CACHE_LINE_SIZE-1)))return false;
    return copy_rows(dst,src,HEIGHT);
}

/* Check RGB565, clipping and copy in the unused game canvas before play. */
void md_ge_init(uint16_t *frame)
{
    static bool tried;
    if(tried)return;
    tried=true;
    ge=aic_ge_open();
    if(!ge){fallback("open");return;}
    enum { N=WIDTH*4 };
    for(int i=0;i<2*N;i++)frame[i]=i+1;
    if(!md_ge_fill(frame,3,WIDTH-6,4,0x4d17) || !copy_rows(frame+N,frame,4))return;
    for(int i=0;i<N;i++){
        int x=i%WIDTH;
        if(frame[N+i]!=(x>=3 && x<WIDTH-3?0x4d17:i+1)){
            fallback("verify");
            return;
        }
    }
    rt_kprintf("[hw] ge=ready\n");
}
#endif
