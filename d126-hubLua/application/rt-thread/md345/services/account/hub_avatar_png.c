/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/account/hub_avatar.h"
#include "services/storage/md_library.h"
#include "ui/md_pixels.h"
#include <miniz_tinfl.h>

/* All IDAT chunks share one zlib stream. Keep its dictionary separate from
 * the two scanlines, since PNG filtering modifies the decoded bytes. */
struct png {
    tinfl_decompressor z;
    unsigned char dict[TINFL_LZ_DICT_SIZE],input[4096],key[3];
    size_t pos;
    bool done,transparent;
    int w,h,bpp,pitch,used,y,out;
    uint16_t *dst;
    unsigned char rows[];
};

static int paeth(int left,int up,int corner)
{
    int a=abs(up-corner),b=abs(left-corner),c=abs(left+up-2*corner);
    return a<=b && a<=c?left:b<=c?up:corner;
}

static bool scanline(struct png *p,unsigned char *row)
{
    int filter=*row++,bpp=p->bpp;
    if(filter>4)return false;
    unsigned char *prev=p->rows+((p->y+1)&1)*p->pitch+1;
    if(filter)for(int i=0;i<p->pitch-1;i++){
        int left=i<bpp?0:row[i-bpp],up=prev[i];
        row[i]+=filter==1?left:filter==2?up:filter==3?(left+up)/2:
                paeth(left,up,i<bpp?0:prev[i-bpp]);
    }
    int side=p->w<p->h?p->w:p->h;
    while(p->out<AVATAR && avatar_sample(p->out,side,p->h)==p->y){
        for(int x=0;x<AVATAR;x++){
            unsigned char *pixel=row+avatar_sample(x,side,p->w)*bpp;
            int alpha=bpp==4?pixel[3]:p->transparent && !memcmp(pixel,p->key,3)?0:255;
            *p->dst++=avatar_rgb(pixel,alpha);
        }
        p->out++;
    }
    p->y++;
    return true;
}

static bool idat(struct png *p,size_t n)
{
    unsigned char *src=p->input;
    while(n){
        if(p->done)return false;
        size_t in=n,out=sizeof p->dict-p->pos;
        unsigned char *data=p->dict+p->pos;
        tinfl_status status=tinfl_decompress(&p->z,src,&in,p->dict,data,&out,
                                TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_HAS_MORE_INPUT);
        if(status<0 || (!in && !out))return false;
        src+=in;
        n-=in;
        p->done=status==TINFL_STATUS_DONE;
        p->pos=(p->pos+out)%sizeof p->dict;
        while(out){
            if(p->y>=p->h)return false;
            unsigned char *row=p->rows+(p->y&1)*p->pitch;
            size_t take=p->pitch-p->used;
            if(take>out)take=out;
            memcpy(row+p->used,data,take);
            data+=take;
            out-=take;
            p->used+=take;
            if(p->used==p->pitch){
                if(!scanline(p,row))return false;
                p->used=0;
            }
        }
    }
    return true;
}

static bool chunks(struct avatar_stream *s,struct png *p)
{
    bool started=false,palette=false,ended=false;
    unsigned char header[8],*type=header+4;
    while(avatar_read(s,header,8)==8){
        uint32_t len=avatar_be32(header),crc=md_crc(0,type,4);
        if(len>INT32_MAX || (type[2]&32))return false;
        for(int i=0;i<4;i++)if((type[i]|32)<'a' || (type[i]|32)>'z')return false;
        bool data=!memcmp(type,"IDAT",4),end=!memcmp(type,"IEND",4);
        if(data){
            if(ended)return false;
            started=true;
        }else{
            if(started)ended=true;
            if(end){
                if(len || !p->done || p->y!=p->h || p->out!=AVATAR)return false;
            }else if(!memcmp(type,"PLTE",4)){
                if(started || palette || p->transparent || !len || len>768 || len%3)return false;
                palette=true;
            }else if(!memcmp(type,"tRNS",4)){
                if(started || p->transparent || p->bpp!=3 || len!=6)return false;
            }else if(!(type[0]&32))return false;
        }
        while(len){
            int n=len>sizeof p->input?sizeof p->input:len;
            if(avatar_read(s,p->input,n)!=n)return false;
            crc=md_crc(crc,p->input,n);
            if(data && !idat(p,n))return false;
            len-=n;
        }
        if(avatar_read(s,header,4)!=4 || crc!=avatar_be32(header))return false;
        if(end)return true;
        if(!memcmp(type,"tRNS",4)){
            if(p->input[0] || p->input[2] || p->input[4])return false;
            for(int i=0;i<3;i++)p->key[i]=p->input[2*i+1];
            p->transparent=true;
        }
    }
    return false;
}

bool avatar_png(struct avatar_stream *s,uint16_t *dst,int w,int h,int channels)
{
    /* The caller has validated IHDR, including geometry and bit depth. */
    int pitch=1+w*channels;
    size_t bytes=sizeof(struct png)+2*pitch;
    struct png *p=pix_alloc(bytes);
    if(!p){s->no_memory=true;return false;}
    memset(p,0,bytes);
    tinfl_init(&p->z);
    p->w=w;
    p->h=h;
    p->bpp=channels;
    p->pitch=pitch;
    p->dst=dst;
    bool ok=chunks(s,p);
    pix_free(p);
    return ok;
}
