/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/account/hub_avatar.h"
#include "services/storage/md_library.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui/md_pixels.h"

/* Store and account workers share the decoder and its allocation budget. */
#ifdef RT_USING_MUTEX
static struct rt_mutex cover_lock;
static int cover_init(void)
{
    return rt_mutex_init(&cover_lock,"cover",RT_IPC_FLAG_PRIO);
}
INIT_APP_EXPORT(cover_init);
#endif
static size_t budget;
static void *reserve_pixels(size_t n)
{
    if(n>budget)return NULL;
    budget-=n;
    return pix_alloc(n);
}
static void *grow_pixels(void *p,size_t n)
{
    if(n>budget)return NULL;
    budget-=n;
    return pix_realloc(p,n);
}
#define STBI_MALLOC reserve_pixels
#define STBI_REALLOC grow_pixels
#define STBI_FREE pix_free
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 2048
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/stb_image.h"

int avatar_read(struct avatar_stream *s,unsigned char *buf,int n)
{
    if(s->failed)return -1;
    int take=s->have-s->pos;
    if(take>n)take=n;
    if(take){
        memcpy(buf,s->head+s->pos,take);
        s->pos+=take;
        if(take==n)return n;
    }
    int got=s->read(s->http,buf+take,n-take);
    if(got<0){s->failed=true;return -1;}
    if(got)s->have=s->pos=0;
    s->eof=take+got<n;
    return take+got;
}

/* Use the original decoder for progressive JPEG and uncommon PNG layouts.
 * Its callbacks replay the header and then read forward without a file buffer. */
static int stream_read(void *ctx,char *buf,int n)
{
    int got=avatar_read(ctx,(unsigned char *)buf,n);
    return got<0?0:got;
}

static int stream_end(void *ctx)
{
    struct avatar_stream *s=ctx;
    return s->failed || s->eof;
}

static void stream_skip(void *ctx,int n)
{
    unsigned char discard[512];
    while(n>0){
        int take=n>(int)sizeof discard?(int)sizeof discard:n;
        if(avatar_read(ctx,discard,take)!=take)break;
        n-=take;
    }
}

static bool decode_cover(uint16_t *dst,int dw,int dh,const unsigned char *data,int len,struct avatar_stream *s)
{
    static const stbi_io_callbacks callbacks={stream_read,stream_skip,stream_end};
    int w,h,channels;
    budget=5*1024*1024;
    if(len<=0 || dw<=0 || dh<=0 || !stbi_info_from_memory(data,len,&w,&h,&channels) ||
       w*h>1024*1024)return false;
    int stride=channels==3?3:4;
    unsigned char *pic=s?stbi_load_from_callbacks(&callbacks,s,&w,&h,&channels,stride):
                         stbi_load_from_memory(data,len,&w,&h,&channels,stride);
    if(!pic)return false;
    int cw=w*dh>h*dw?h*dw/dh:w;
    int ch=w*dh>h*dw?h:w*dh/dw;
    for(int y=0;y<dh;y++)for(int x=0;x<dw;x++){
        unsigned char *p=pic+stride*(((h-ch)/2+y*ch/dh)*w+(w-cw)/2+x*cw/dw);
        dst[y*dw+x]=avatar_rgb(p,stride==4?p[3]:255);
    }
    pix_free(pic);
    return true;
}

static bool cover(uint16_t *dst,int dw,int dh,const unsigned char *data,int len,struct avatar_stream *s)
{
#ifdef RT_USING_MUTEX
    if(rt_mutex_take(&cover_lock,RT_WAITING_FOREVER)!=RT_EOK)return false;
#endif
    bool ok=decode_cover(dst,dw,dh,data,len,s);
#ifdef RT_USING_MUTEX
    rt_mutex_release(&cover_lock);
#endif
    return ok;
}


bool game_cover(uint16_t *dst,int dw,int dh,const unsigned char *data,int len)
{
    return cover(dst,dw,dh,data,len,NULL);
}

bool avatar_legacy(struct avatar_stream *s,uint16_t *dst)
{
    if(!s->have || s->failed)return false;
    s->pos=0;
    s->eof=false;
    return cover(dst,AVATAR,AVATAR,s->head,s->have,s);
}
