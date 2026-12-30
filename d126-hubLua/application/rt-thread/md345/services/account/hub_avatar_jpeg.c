/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/account/hub_avatar.h"
#include "ui/md_pixels.h"
#include "tjpgd.h"

#if JD_FORMAT != 0 || !JD_USE_SCALE || JD_FASTDECODE
#error "Avatar JPEG requires the LVGL v8 RGB888 scaled TJpgDec configuration"
#endif

struct jpeg_avatar {
    struct avatar_stream *stream;
    uint16_t *dst;
    uint16_t x[AVATAR],y[AVATAR];
    int col,row,written;
    bool failed;
};

/* A NULL buffer skips a segment (e.g. Exif) on the same forward-only stream. */
static size_t jpeg_input(JDEC *jd,uint8_t *buf,size_t len)
{
    struct jpeg_avatar *a=jd->device;
    size_t pos=0;
    while(pos<len && !a->failed){
        int n=len-pos>JD_SZBUF?JD_SZBUF:len-pos;
        int got=avatar_read(a->stream,buf?buf+pos:jd->inbuf,n);
        if(got<0){a->failed=true;break;}
        pos+=got;
        if(got<n)break;
    }
    return pos;
}

/* MCU rectangles arrive in raster order. Visit only the sampled columns
 * and rows, including repeats when the image is smaller than the avatar. */
static int jpeg_block(JDEC *jd,void *data,JRECT *r)
{
    struct jpeg_avatar *a=jd->device;
    if(!r->left){
        a->col=0;
        while(a->row<AVATAR && a->y[a->row]<r->top)a->row++;
    }
    if(a->row==AVATAR || a->y[a->row]>r->bottom)return 1;
    int first=a->col;
    while(a->col<AVATAR && a->x[a->col]<=r->right)a->col++;
    if(first==a->col)return 1;
    int stride=3*(r->right-r->left+1);
    for(int y=a->row;y<AVATAR && a->y[y]<=r->bottom;y++){
        uint8_t *line=(uint8_t *)data+(a->y[y]-r->top)*stride;
        for(int x=first;x<a->col;x++)
            a->dst[y*AVATAR+x]=avatar_rgb(line+3*(a->x[x]-r->left),255);
        a->written+=a->col-first;
    }
    return 1;
}

/* TJpgDec stops at the last MCU without checking the end-of-image marker.
 * With JD_FASTDECODE=0, dptr points to the last byte consumed. */
static int jpeg_next(JDEC *jd)
{
    if(jd->dctr){
        jd->dctr--;
        return *++jd->dptr;
    }
    uint8_t b;
    return jpeg_input(jd,&b,1)==1?b:-1;
}

bool avatar_jpeg(struct avatar_stream *s,uint16_t *dst,bool *legacy)
{
    enum { WORK_SIZE=4096 };
    struct jpeg_avatar a={.stream=s,.dst=dst};
    JDEC jd;
    void *work=pix_alloc(WORK_SIZE);
    if(!work){s->no_memory=true;return false;}
    bool ok=false;
    JRESULT rc=jd_prepare(&jd,jpeg_input,work,WORK_SIZE,&a);
    *legacy=rc==JDR_FMT3 || rc==JDR_MEM2;
    if(rc!=JDR_OK || !avatar_size(jd.width,jd.height))goto done;
    int side=jd.width<jd.height?jd.width:jd.height;
    int scale=0;
    while(scale<3 && side>=2*AVATAR){side>>=1;scale++;}
    for(int i=0;i<AVATAR;i++){
        a.x[i]=avatar_sample(i,side,jd.width>>scale);
        a.y[i]=avatar_sample(i,side,jd.height>>scale);
    }
    if(jd_decomp(&jd,jpeg_block,scale)==JDR_OK && a.written==AVATAR*AVATAR &&
       jpeg_next(&jd)==0xff){
        int marker;
        do marker=jpeg_next(&jd);while(marker==0xff);
        ok=marker==0xd9 && !a.failed;
    }
done:
    pix_free(work);
    return ok;
}
