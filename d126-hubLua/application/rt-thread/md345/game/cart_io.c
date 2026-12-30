/* Small files stay resident. Larger files share the same checked, paged reader. */
#ifdef GA_SD_PACKAGE
#include "cart_io.h"
#include "ga_sd.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#ifdef __riscv
#include <aic_core.h>
#include <aic_osal.h>
#include <aic_time.h>
#define page_alloc(n) aicos_malloc_align(MEM_CMA,n,32)
#define page_free(p) aicos_free_align(MEM_CMA,p)
#else
#define page_alloc(n) malloc(n)
#define page_free(p) free(p)
#endif

#if !defined(__riscv)
#include <time.h>
unsigned cart_us(void){return (unsigned)((uint64_t)clock()*1000000/CLOCKS_PER_SEC);}
unsigned cart_ms(void){return (unsigned)((uint64_t)clock()*1000/CLOCKS_PER_SEC);}
#else
unsigned cart_us(void){return (unsigned)aic_get_time_us();}
unsigned cart_ms(void){return rt_tick_get_millisecond();}
#endif

enum { PAGE_BYTES=8192 };
struct cache_tag { unsigned page,stamp; };
static char problem[64];

const char *cart_problem(void){return problem;}
void cart_clear(void){problem[0]=0;}

int cart_error(const char *reason)
{
    if(!problem[0])snprintf(problem,sizeof problem,"%s",reason);
    return 0;
}

static int failed(size_t n)
{
    char msg[64];
    snprintf(msg,sizeof msg,"申请 %u KB 内存失败",(unsigned)(n/1024+!!(n%1024)));
    return cart_error(msg);
}

void *cart_resize(void *p,size_t old,size_t bytes)
{
    if(!bytes){free(p);return NULL;}
#ifdef __riscv
    if(bytes>old){
        rt_size_t total,used,peak;
        rt_memory_info(&total,&used,&peak);
        if((uint64_t)used+bytes-old+128*1024>total){failed(bytes);return NULL;}
    }
#else
    (void)old;
#endif
    void *q=realloc(p,bytes);
    if(!q)failed(bytes);
    return q;
}

void cart_release(struct cart_file *f)
{
    if(f->fp)fclose(f->fp);
    if(f->data)page_free(f->data);
    free(f->tags);
    memset(f,0,sizeof *f);
}

int (*cart_progress)(const char *file,unsigned at,unsigned size);
static int read_progress(const char *file,unsigned at,unsigned size)
{
    if(cart_progress && !cart_progress(file,at,size))return cart_error("已取消加载");
    return 1;
}

int cart_size(FILE *fp,unsigned *size)
{
    long n;
    if(fseek(fp,0,SEEK_END) || (n=ftell(fp))<0 || fseek(fp,0,SEEK_SET))
        return cart_error("读卡失败");
    if(!n || n>INT_MAX)return cart_error("格式不支持");
    *size=(unsigned)n;
    return 1;
}
int cart_open(struct cart_file *f,const char *root,const char *file,unsigned budget)
{
    char path[260];
    if(!root || snprintf(path,sizeof path,"%s/%s",root,file)>=(int)sizeof path)
        return cart_error("路径错误");
    f->fp=fopen(path,"rb");
    if(!f->fp)return cart_error(errno==ENOENT || errno==-ENOENT?"文件缺失":"读卡失败");
    if(!cart_size(f->fp,&f->size))return 0;
    if(f->size<12)return cart_error("格式不支持");
    unsigned bytes=f->size<budget?f->size:budget;
    while(!(f->data=page_alloc(bytes))){
        if(bytes<=PAGE_BYTES)return failed(bytes);
        bytes=(bytes/2/PAGE_BYTES)*PAGE_BYTES;
        if(!bytes)bytes=PAGE_BYTES;
    }
    uint32_t expected=0,crc=0;
    for(unsigned at=0;at<f->size;){
        unsigned len=f->size-at,skip=at?0:4;
        if(len>bytes)len=bytes;
        if(len>32768)len=32768;
        uint8_t *buf=f->data+(bytes==f->size?at:0);
        if(fread(buf,1,len,f->fp)!=len)return cart_error("读卡失败");
        if(!at)memcpy(&expected,buf,4);
        crc=md_crc(crc,buf+skip,len-skip);
        at+=len;
        if(!read_progress(file,at,f->size))return 0;
    }
    if(expected!=crc)return cart_error("CRC 校验失败");
    if(bytes==f->size){
        fclose(f->fp);
        f->fp=NULL;
    }else{
        f->slots=bytes/PAGE_BYTES;
        bytes=f->slots*sizeof *f->tags;
        f->tags=cart_resize(NULL,0,bytes);
        if(!f->tags)return 0;
        memset(f->tags,0,bytes);
        f->loading=file; /* Index validation rereads pages after the CRC pass. */
    }
    return 1;
}

const void *cart_bytes(struct cart_file *f,unsigned offset,unsigned *available)
{
    if(offset>=f->size){cart_error("资源越界");return NULL;}
    *available=f->size-offset;
    if(!f->fp)return f->data+offset;
    unsigned page=offset/PAGE_BYTES,start=page*PAGE_BYTES,slot=0;
    unsigned len=f->size-start;
    if(len>PAGE_BYTES)len=PAGE_BYTES;
    *available=len-(offset-start);
    for(unsigned i=0;i<f->slots;i++){
        struct cache_tag *t=&f->tags[i];
        if(t->stamp && t->page==page){slot=i;break;}
        if(t->stamp<f->tags[slot].stamp)slot=i;
    }
    struct cache_tag *t=&f->tags[slot];
    uint8_t *buf=f->data+slot*PAGE_BYTES;
    if(!t->stamp || t->page!=page){
        if(f->loading && !read_progress(f->loading,f->size,f->size))return NULL;
        unsigned mark=cart_us();
        if(fseek(f->fp,start,SEEK_SET) || fread(buf,1,len,f->fp)!=len){
            t->stamp=0;
            cart_error("读卡失败");
            return NULL;
        }
        f->read_us+=cart_us()-mark;
        ++f->reads;
        t->page=page;
    }
    t->stamp=++f->clock;
    return buf+(offset-start);
}

int cart_copy(struct cart_file *f,unsigned offset,void *dst,unsigned size)
{
    if(offset>f->size || size>f->size-offset)return cart_error("资源越界");
    uint8_t *out=dst;
    while(size){
        unsigned len;
        const void *p=cart_bytes(f,offset,&len);
        if(!p)return 0;
        if(len>size)len=size;
        memcpy(out,p,len);
        offset+=len;
        out+=len;
        size-=len;
    }
    return 1;
}
#endif
