/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/network/md_upload.h"
#include "core/hub.h"
#include "services/network/hub_wifi.h"
#include "services/storage/md_library.h"
#include <lwip/sockets.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

static const char page[] =
#include "services/network/upload_html.inc"
;
static char buf[4097];
static bool send_all(int fd,const char *p,size_t len)
{
    while(len){
        int n=lwip_send(fd,p,len,0);
        if(n<=0)return false;
        len-=n;
        p+=n;
    }
    return true;
}

static void reply(int fd,int code,const char *body)
{
    char h[256];
    int len=snprintf(h,sizeof h,"HTTP/1.1 %d %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        code,code==200?"OK":"Error",body==page?"text/html":"text/plain",(unsigned)strlen(body));
    if(len<=0 || (size_t)len>=sizeof h || !send_all(fd,h,len))return;
    /* Equal-length language tags keep the HTML read-only and Content-Length exact. */
    const char *attr=body==page && hub_english()?strstr(page,"lang=\"zh-CN\""):NULL;
    if(attr){
        const char *tag=attr+sizeof("lang=\"")-1;
        if(!send_all(fd,body,tag-body) || !send_all(fd,"en-US",5))return;
        body=tag+5;
    }
    send_all(fd,body,strlen(body));
}
static int handle_request(int fd,const char *pin_code,bool (*stopped)(void),
                          bool (*save)(const char *,const char *))
{
    struct timeval timeout={4,0};
    lwip_setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
    lwip_setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout);
    int used=0;
    char *end=NULL;
    while(used<4096 && !stopped()){
        int n=lwip_recv(fd,buf+used,4096-used,0);
        if(n<=0) return 0;
        used+=n;buf[used]=0;
        end=strstr(buf,"\r\n\r\n");
        if(end)break;
    }
    if(!end) return 0;
    if(!strncmp(buf,"GET / HTTP/1.",13)){reply(fd,200,page);return 0;}
    if(strncmp(buf,"POST /wifi HTTP/1.",18)){reply(fd,404,"Not found");return 0;}
    *end=0;
    char *p=strstr(buf,"\r\n"), *pin=NULL,*crc=NULL,*len=NULL;
    while(p){
        p+=2;
        char *next=strstr(p,"\r\n");
        if(next)*next=0;
        char *v=strchr(p,':');
        if(!v){reply(fd,400,"Header");return 0;}
        *v++=0;
        while(*v==' '||*v=='\t')++v;
        if(!strcasecmp(p,"Content-Length")){
            if(len){reply(fd,400,"Length");return 0;}
            len=v;
        }else if(!strcasecmp(p,"X-Pin"))pin=v;
        else if(!strcasecmp(p,"X-CRC"))crc=v;
        else if(!strcasecmp(p,"Transfer-Encoding")){reply(fd,400,"Length");return 0;}
        p=next;
    }
    if(!pin || strcmp(pin,pin_code)){reply(fd,403,"PIN");return -1;}
    if(!len||!*len||strlen(len)>8||strspn(len,"0123456789")!=strlen(len)||
       !crc||strlen(crc)!=8||strspn(crc,"0123456789abcdefABCDEF")!=8){
        reply(fd,400,"Header");return 0;
    }
    unsigned length=strtoul(len,NULL,10), sum=strtoul(crc,NULL,16);
    unsigned first=used-(end+4-buf);
    if(length<2 || length>96 || first>length){reply(fd,400,"Size");return 0;}
    memmove(buf,end+4,first);
    while(first<length && !stopped()){
        int n=lwip_recv(fd,buf+first,length-first,0);
        if(n<=0)return 0;
        first+=n;
    }
    if(stopped())return 0;
    unsigned split=(unsigned char)buf[0];
    if(!split || split>32 || split>=length || !wifi_key_valid(length-1-split) ||
       memchr(buf+1,0,length-1) || md_crc(0,buf,length)!=sum){
        reply(fd,400,"Invalid");return 0;
    }
    char name[33]={0};
    memcpy(name,buf+1,split);
    buf[length]=0;
    bool ok=!stopped() && save(name,buf+1+split);
    reply(fd,ok?200:507,ok?"OK":"Storage");
    return ok;
}

int provision_request(int fd,const char *pin_code,bool (*stopped)(void),
                      bool (*save)(const char *,const char *))
{
    int rc=handle_request(fd,pin_code,stopped,save);
    /* Partial requests and rejected headers can also contain credentials. */
    memset(buf,0,sizeof buf);
    return rc;
}
