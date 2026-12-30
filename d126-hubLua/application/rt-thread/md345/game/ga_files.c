#ifdef GA_SD_PACKAGE
#include "ga_sd.h"
#include "ga_assets.h"
#include "cart_io.h"
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#ifndef O_BINARY
#define O_BINARY 0
#endif

/* Read-only package I/O at startup or a requested stage change. */
static int open_asset(const char *root,const char *name)
{
    char path[260];
    int count=snprintf(path,sizeof path,"%s/%s",root,name);
    if(count<0 || count>=(int)sizeof path)return -1;
    int fd=open(path,O_RDONLY|O_BINARY);
    if(fd<0)GA_LOG("[gale] open failed errno=%d\n",errno);
    return fd;
}
static unsigned read_bytes(int fd,unsigned char *p,unsigned n,const char *name)
{
    unsigned done=0;
    while(done<n){
        unsigned ask=n-done;
        int got=read(fd,p+done,ask>32768?32768:ask);
        if(got<=0)break;
        done+=got;
        if(name && cart_progress && !cart_progress(name,done,n))return cart_error("已取消加载");
    }
    return done;
}
static int at_end(int fd)
{
    unsigned char ch;
    return read(fd,&ch,1)==0;
}
static uint32_t table[256];
uint32_t md_crc(uint32_t crc,const void *data,size_t n)
{
    const uint8_t *p=data;
    if(!table[255]) {
        for(unsigned i=0;i<256;i++) {
            uint32_t v=i;
            for(int j=0;j<8;j++) v=(v>>1)^((v&1)?0xedb88320u:0);
            table[i]=v;
        }
    }
    crc=~crc;
    while(n--) crc=table[(crc^*p++)&255]^(crc>>8);
    return ~crc;
}
int ga_read_exact(const char *root,const char *name,void *dest,unsigned size,unsigned expected)
{
    int fd=open_asset(root,name);
    if(fd<0)return 0;
    int ok=(expected || read_bytes(fd,(unsigned char *)&expected,4,NULL)==4) &&
           read_bytes(fd,dest,size,name)==size && at_end(fd);
    close(fd);
    if(!ok || md_crc(0,dest,size)!=expected){
        GA_LOG("[gale] asset %s failed bytes=%u\n",ok?"crc":"read",size);
        return 0;
    }
    return 1;
}
unsigned ga_script_read(const char *root,char *dest,unsigned cap)
{
    int fd=open_asset(root,"MAIN.LUA");
    if(fd<0)return 0;
    off_t len=lseek(fd,0,SEEK_END);
    unsigned n=len>0 && (uint64_t)len<=cap?(unsigned)len:0;
    int ok=n && !lseek(fd,0,SEEK_SET) &&
           read_bytes(fd,(unsigned char *)dest,n,"MAIN.LUA")==n && at_end(fd);
    close(fd);
    if(!ok)GA_LOG("[gale] script read failed bytes=%u\n",n);
    return ok?n:0;
}
#endif
