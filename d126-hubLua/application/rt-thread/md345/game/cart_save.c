/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifdef GA_SD_PACKAGE
#include "cart_save.h"
#include "ga_sd.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __riscv
#include "../services/storage/md_library.h"
#endif
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define save_mkdir(path) _mkdir(path)
#define save_sync(fd) _commit(fd)
#else
#define save_mkdir(path) mkdir(path,0777)
#define save_sync(fd) fsync(fd)
#endif
#ifndef O_BINARY
#define O_BINARY 0
#endif
#ifndef CART_SAVE_ROOT
#define CART_SAVE_ROOT "/sdcard/Saves"
#endif

/* CS01: little-endian slot, schema version, generation, length, 64-byte
 * zero-padded ID, CRC32 of all preceding bytes followed by the payload. */
enum { ID_BYTES=64, ID_OFFSET=20, CRC_OFFSET=ID_OFFSET+ID_BYTES,
       HEADER_BYTES=CRC_OFFSET+4, PATH_BYTES=sizeof(CART_SAVE_ROOT)+ID_BYTES+8 };
struct save_bank {
    char path[PATH_BYTES];
    uint32_t generation,version,size,crc;
    int status;
};
struct save_pair {
    char id[ID_BYTES];
    unsigned slot,active;
    struct save_bank bank[2];
};

static void put32(uint8_t *p,uint32_t n)
{
    for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));
}

static uint32_t get32(const uint8_t *p)
{
    return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}

static int path_status(const char *path,struct stat *st)
{
    if(!stat(path,st))return SAVE_OK;
#ifdef __riscv
    int err=rt_get_errno();
#else
    int err=errno;
#endif
    return err==ENOENT || err==-ENOENT?SAVE_EMPTY:SAVE_IO;
}

static int directory(const char *path,int create)
{
    struct stat st;
    int rc=path_status(path,&st);
    if(rc==SAVE_EMPTY && create)return save_mkdir(path)?SAVE_IO:SAVE_OK;
    if(rc==SAVE_OK && !S_ISDIR(st.st_mode))return SAVE_IO;
    return rc;
}

static int check_file(int fd,const struct save_pair *pair,struct save_bank *bank,
                      unsigned bytes,uint8_t *dest)
{
    uint8_t header[HEADER_BYTES],scratch[512];
    if(read(fd,header,sizeof header)!=(int)sizeof header)return SAVE_IO;
    if(memcmp(header,"CS01",4) || get32(header+4)!=pair->slot ||
       memcmp(header+ID_OFFSET,pair->id,ID_BYTES))return SAVE_INVALID;
    bank->version=get32(header+8);
    bank->generation=get32(header+12);
    bank->size=get32(header+16);
    bank->crc=get32(header+CRC_OFFSET);
    if(!bank->version || !bank->generation || bank->size!=bytes-HEADER_BYTES)
        return SAVE_INVALID;
    uint32_t crc=md_crc(0,header,CRC_OFFSET);
    for(unsigned at=0;at<bank->size;){
        unsigned n=bank->size-at;
        if(!dest && n>sizeof scratch)n=sizeof scratch;
        uint8_t *p=dest?dest+at:scratch;
        if(read(fd,p,n)!=(int)n)return SAVE_IO;
        crc=md_crc(crc,p,n);
        at+=n;
    }
    return crc==bank->crc?SAVE_OK:SAVE_INVALID;
}

static int read_bank(const struct save_pair *pair,struct save_bank *bank,void *dest)
{
    struct stat st;
    int rc=path_status(bank->path,&st);
    if(rc!=SAVE_OK)return rc;
    if(!S_ISREG(st.st_mode))return SAVE_IO;
    if(st.st_size<=HEADER_BYTES || st.st_size>HEADER_BYTES+CART_SAVE_MAX)
        return SAVE_INVALID;
    int fd=open(bank->path,O_RDONLY|O_BINARY);
    if(fd<0)return SAVE_IO;
    rc=check_file(fd,pair,bank,(unsigned)st.st_size,dest);
    return close(fd)?SAVE_IO:rc;
}

/* Always inspect both banks before touching either. On a media error do not
 * mistake an unreadable bank for a vacant one. A torn write fails its CRC. */
static int inspect(struct save_pair *pair,const char *id,unsigned version,unsigned slot,int create)
{
    if(slot>3 || !id || !*id)return SAVE_FORMAT;
    memset(pair,0,sizeof *pair);
    pair->slot=slot;
    for(unsigned i=0;id[i];i++){
        unsigned char c=(unsigned char)id[i];
        if(c>='a' && c<='z')c-='a'-'A';
        if(i>=ID_BYTES-1 || !((c>='A' && c<='Z') || (c>='0' && c<='9') ||
                              c=='-' || c=='_'))return SAVE_FORMAT;
        pair->id[i]=(char)c;
    }
#ifdef __riscv
    if(!library_ready())return SAVE_UNAVAILABLE;
#endif
    int rc=directory(CART_SAVE_ROOT,create);
    if(rc!=SAVE_OK)return rc;
    char dir[sizeof(CART_SAVE_ROOT)+ID_BYTES];
    snprintf(dir,sizeof dir,"%s/%s",CART_SAVE_ROOT,pair->id);
    rc=directory(dir,create);
    if(rc!=SAVE_OK)return rc;

    for(unsigned i=0;i<2;i++){
        struct save_bank *bank=&pair->bank[i];
        snprintf(bank->path,sizeof bank->path,"%s/%c%c.SAV",dir,'0'+(int)slot,'A'+(int)i);
        bank->status=read_bank(pair,bank,NULL);
        if(bank->status==SAVE_IO)return SAVE_IO;
        if(bank->status==SAVE_OK && version && bank->version!=version)return SAVE_VERSION;
    }
    struct save_bank *a=&pair->bank[0],*b=&pair->bank[1];
    if(a->status!=SAVE_OK && b->status!=SAVE_OK)
        return a->status==SAVE_EMPTY && b->status==SAVE_EMPTY?SAVE_EMPTY:SAVE_INVALID;
    uint32_t age=b->generation-a->generation;
    pair->active=b->status==SAVE_OK && (a->status!=SAVE_OK || (age && age<0x80000000u));
    return SAVE_OK;
}

int save_read(const char *id,unsigned version,unsigned slot,void *data,unsigned *size)
{
    if(size)*size=0;
    if(!version || (!data)!=(!size))return SAVE_FORMAT;
    struct save_pair pair;
    int rc=inspect(&pair,id,version,slot,0);
    if(rc!=SAVE_OK || !data)return rc;
    struct save_bank *bank=&pair.bank[pair.active];
    rc=read_bank(&pair,bank,data);
    if(rc!=SAVE_OK)return rc;
    if(bank->version!=version)return SAVE_VERSION;
    *size=bank->size;
    return SAVE_OK;
}

int save_write(const char *id,unsigned version,unsigned slot,const void *data,unsigned size)
{
    if(!version || !data || !size || size>CART_SAVE_MAX)return SAVE_FORMAT;
    struct save_pair pair;
    int rc=inspect(&pair,id,version,slot,1);
    if(rc!=SAVE_OK && rc!=SAVE_EMPTY && rc!=SAVE_INVALID)return rc;
    /* If the first ever write was interrupted, prefer an unused bank. */
    unsigned target=rc==SAVE_OK?(pair.active^1u):
        (pair.bank[0].status!=SAVE_EMPTY && pair.bank[1].status==SAVE_EMPTY);
    struct save_bank *bank=&pair.bank[target];
    uint32_t next=rc==SAVE_OK?pair.bank[pair.active].generation+1u:1u;
    if(!next)next=1;
    uint8_t header[HEADER_BYTES];
    memcpy(header,"CS01",4);
    put32(header+4,slot);
    put32(header+8,version);
    put32(header+12,next);
    put32(header+16,size);
    memcpy(header+ID_OFFSET,pair.id,ID_BYTES);
    uint32_t crc=md_crc(md_crc(0,header,CRC_OFFSET),data,size);
    put32(header+CRC_OFFSET,crc);

    int fd=open(bank->path,O_CREAT|O_TRUNC|O_WRONLY|O_BINARY,0666);
    if(fd<0)return SAVE_IO;
    int ok=write(fd,header,sizeof header)==(int)sizeof header &&
           write(fd,data,size)==(int)size && !save_sync(fd);
    if(close(fd))ok=0;
    if(ok && read_bank(&pair,bank,NULL)==SAVE_OK && bank->generation==next &&
       bank->version==version && bank->size==size && bank->crc==crc)return SAVE_OK;
    /* The previous generation lives in the other bank. */
    unlink(bank->path);
    return SAVE_IO;
}

int save_delete(const char *id,unsigned slot)
{
    struct save_pair pair;
    int rc=inspect(&pair,id,0,slot,0);
    if(rc!=SAVE_OK && rc!=SAVE_INVALID)return rc;
    /* Delete the active copy last. A partial failure preserves the latest save. */
    for(unsigned i=0;i<2;i++){
        struct save_bank *bank=&pair.bank[pair.active^1u^i];
        if(bank->status!=SAVE_EMPTY && unlink(bank->path))return SAVE_IO;
    }
    return SAVE_OK;
}
#endif
