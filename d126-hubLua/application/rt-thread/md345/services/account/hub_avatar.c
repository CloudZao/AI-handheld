/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/account/hub_avatar.h"
#include "services/storage/md_library.h"
#include "services/network/hub_http.h"
#include "ui/md_pixels.h"

static int decode(struct avatar_stream *s,uint16_t *dst)
{
    unsigned char *p=s->head;
    bool ok,legacy=false;
    if(p[0]==0xff && p[1]==0xd8){
        ok=avatar_jpeg(s,dst,&legacy);
    }else{
        if(memcmp(p,"\x89PNG\r\n\x1a\n\0\0\0\rIHDR",16) ||
           md_crc(0,p+12,17)!=avatar_be32(p+29))return FETCH_BAD_IMAGE;
        unsigned w=avatar_be32(p+16),h=avatar_be32(p+20);
        if(!avatar_size(w,h) || p[26] || p[27])return FETCH_BAD_IMAGE;
        legacy=p[24]!=8 || (p[25]!=2 && p[25]!=6) || p[28];
        s->pos=33;
        ok=!legacy && avatar_png(s,dst,w,h,p[25]==2?3:4);
    }
    if(s->no_memory)return FETCH_NO_MEMORY;
    if(legacy)ok=avatar_legacy(s,dst);
    /* Finish the HTTP frame before publishing a decoded picture. */
    unsigned char tail[512];
    while(ok && avatar_read(s,tail,sizeof tail)>0){}
    return s->failed?-1:ok?0:FETCH_BAD_IMAGE;
}

int avatar_decode(struct reader *r,uint16_t *dst,avatar_body_fn read)
{
    enum { PREFIX=64*1024 };
    struct avatar_stream s={.http=r,.read=read};
    s.head=pix_alloc(PREFIX);
    if(!s.head)return FETCH_NO_MEMORY;
    s.have=read(r,s.head,PREFIX);
    int rc=s.have<0?-1:s.have<33?FETCH_BAD_IMAGE:decode(&s,dst);
    pix_free(s.head);
    return rc;
}
