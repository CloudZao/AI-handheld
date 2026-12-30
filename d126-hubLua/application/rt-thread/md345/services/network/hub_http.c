/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include "services/network/hub_http.h"
#include "config/api_endpoints.h"
#include "config/hub_product.h"
#include "services/network/hub_wifi.h"
#include "services/clock/hub_clock.h"
#include "services/ai/hub_ai.h"
#include "services/store/store.h"
#include "services/account/hub_avatar.h"
#include <rtthread.h>
#include <errno.h>
#include <mbedtls/ssl.h>
#include <mbedtls/sha1.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/sha256.h>
#include <lwip/dns.h>
#include <lwip/tcpip.h>
#include <lwip/sockets.h>
#include <strings.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
static const unsigned char root_ca[]={
#include STORE_CA
};
static const unsigned char oss_ca[]={
#include STORE_OSS_CA
};

/* Acquire before allocating TLS buffers. Wait in short cancellable slices. */
static struct rt_mutex https_lock;
static bool lock_ready;
void hub_http_init(void)
{
    lock_ready=rt_mutex_init(&https_lock,"https",RT_IPC_FLAG_PRIO)==RT_EOK;
}

static bool acquire(void)
{
    if(!lock_ready)return false;
    /* The assistant already has a cancellable deadline for the whole connection. */
    bool assistant=ai_request();
    for(int i=0;(i<40 || assistant) && !cancelled() && hub_connected();i++)
        if(rt_mutex_take(&https_lock,rt_tick_from_millisecond(100))==RT_EOK)return true;
    return false;
}

static int check_date(void *ctx,mbedtls_x509_crt *crt,int depth,uint32_t *flags)
{
    const mbedtls_x509_time *now=ctx;
    (void)depth;
    const mbedtls_x509_time *bounds[]={&crt->valid_from,&crt->valid_to};
    for(int i=0;i<2;i++){
        const mbedtls_x509_time *b=bounds[i];
        int d=now->year-b->year;
        if(!d)d=now->mon-b->mon;
        if(!d)d=now->day-b->day;
        if(!d)d=now->hour-b->hour;
        if(!d)d=now->min-b->min;
        if(!d)d=now->sec-b->sec;
        if(!i && d<0)*flags|=MBEDTLS_X509_BADCERT_FUTURE;
        if(i && d>0)*flags|=MBEDTLS_X509_BADCERT_EXPIRED;
    }
    return 0;
}

#define HEAD_MAX 4096
struct connection {
    int fd;
    bool plain;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_ctr_drbg_context rng;
    mbedtls_entropy_context entropy;
    mbedtls_x509_crt ca;
    mbedtls_x509_time now;
};

static int sock_wait_done(rt_tick_t start)
{
    unsigned timeout=catalog_running()?6:ai_waiting()?45:15;
    return !hub_connected() || (rt_tick_t)(rt_tick_get()-start)>=timeout*RT_TICK_PER_SECOND;
}

static int sock_send(void *ctx,const unsigned char *buf,size_t len)
{
    rt_tick_t start=rt_tick_get();
    for(;;){
        int n;
        if(cancelled())return -1;
        n=lwip_send(*(int *)ctx,buf,(int)len,0);
        if(n>=0)return n?n:-1;
        if(errno!=EWOULDBLOCK && errno!=EAGAIN)return -1;
        if(sock_wait_done(start))return -1;
    }
}

static int sock_recv(void *ctx,unsigned char *buf,size_t len)
{
    rt_tick_t start=rt_tick_get();
    for(;;){
        int n;
        if(cancelled())return -1;
        n=lwip_recv(*(int *)ctx,buf,(int)len,0);
        if(n>0)return n;
        if(!n)return 0;
        if(errno!=EWOULDBLOCK && errno!=EAGAIN)return -1;
        if(sock_wait_done(start))return MBEDTLS_ERR_SSL_TIMEOUT;
    }
}
struct reader {
    struct connection *c;
    unsigned char buf[1024];
    int have, pos;
    int chunked, chunk_left, eof;
    long long remain;
    unsigned started;
    bool avatar;
};

static void conn_close(struct connection *c)
{
    if(!c)return;
    if(!c->plain && !cancelled())mbedtls_ssl_close_notify(&c->ssl);
    if(c->fd>=0)lwip_close(c->fd);
    mbedtls_ssl_free(&c->ssl);
    mbedtls_ssl_config_free(&c->conf);
    mbedtls_x509_crt_free(&c->ca);
    mbedtls_ctr_drbg_free(&c->rng);
    mbedtls_entropy_free(&c->entropy);
    free(c);
    rt_mutex_release(&https_lock);
}

/* DNS callbacks run on tcpip_thread and may outlive the caller. The last
 * side to finish frees the request, including its private hostname. */
struct host_query {
    volatile bool done,detached;
    uint32_t address;
    char name[];
};

static void dns_done(const char *name,const ip_addr_t *addr,void *arg)
{
    struct host_query *q=arg;
    q->address=addr && IP_IS_V4(addr)?ip4_addr_get_u32(ip_2_ip4(addr)):0;
    rt_enter_critical();
    bool late=q->detached;
    q->done=true;
    rt_exit_critical();
    if(late)free(q);
}

static void dns_start(void *arg)
{
    struct host_query *q=arg;
    if(q->detached){free(q);return;}
    ip_addr_t addr;
    err_t rc=dns_gethostbyname(q->name,&addr,dns_done,q);
    if(rc!=ERR_INPROGRESS)dns_done(q->name,rc==ERR_OK?&addr:NULL,q);
}

static int resolve_host(const char *host,struct sockaddr_in *peer)
{
    ip4_addr_t addr;
    if(ip4addr_aton(host,&addr)){
        peer->sin_addr.s_addr=ip4_addr_get_u32(&addr);
        return ERR_OK;
    }
    size_t len=strlen(host);
    if(!len || len>=DNS_MAX_NAME_LENGTH)return ERR_VAL;
    struct host_query *q=calloc(1,sizeof *q+len+1);
    if(!q)return ERR_MEM;
    memcpy(q->name,host,len+1);
    rt_tick_t start=rt_tick_get();
    err_t rc=tcpip_try_callback(dns_start,q);
    if(rc!=ERR_OK){free(q);return rc;}
    while(!q->done && !cancelled() && hub_connected() &&
          (rt_tick_t)(rt_tick_get()-start)<5u*RT_TICK_PER_SECOND)
        rt_thread_mdelay(50);
    rt_enter_critical();
    bool done=q->done;
    if(!done)q->detached=true;
    rt_exit_critical();
    if(!done)return ERR_TIMEOUT;
    peer->sin_addr.s_addr=q->address;
    free(q);
    return peer->sin_addr.s_addr?ERR_OK:ERR_VAL;
}

/* SO_SNDTIMEO does not bound lwIP's blocking TCP connect. */
static int connect_peer(int fd,const struct sockaddr_in *peer)
{
    /* Some BSP headers replace lwIP's encoded request with a 16-bit ioctl. */
    _Static_assert(FIONBIO>0xffffu,"FIONBIO must match lwIP sockets.c");
    int nonblock=1;
    if(lwip_ioctl(fd,FIONBIO,&nonblock))return -1;
    if(lwip_connect(fd,(const struct sockaddr *)peer,sizeof *peer)){
        if(errno!=EINPROGRESS)return -1;
        rt_tick_t start=rt_tick_get();
        for(;;){
            if(cancelled() || !hub_connected())return -1;
            if(rt_tick_get()-start>=5u*RT_TICK_PER_SECOND)return -ETIMEDOUT;
            fd_set write,errors;
            FD_ZERO(&write);FD_SET(fd,&write);
            FD_ZERO(&errors);FD_SET(fd,&errors);
            struct timeval tv={0,200000};
            int n=lwip_select(fd+1,NULL,&write,&errors,&tv);
            if(n<0)return -1;
            if(!n)continue;
            int error=0;
            socklen_t len=sizeof error;
            if(lwip_getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&len))return -1;
            if(error || !FD_ISSET(fd,&write))return error?-error:-1;
            break;
        }
    }
    nonblock=0;
    return lwip_ioctl(fd,FIONBIO,&nonblock);
}

static int seed_rng(struct connection *c)
{
    return mbedtls_ctr_drbg_seed(&c->rng,mbedtls_entropy_func,&c->entropy,NULL,0);
}

static struct connection *connect_host(const char *host,bool plain,const char *service)
{
    struct sockaddr_in peer={0};
    peer.sin_family=AF_INET;
    peer.sin_len=sizeof peer;
    peer.sin_port=lwip_htons(service?atoi(service):plain?80:443);
    /* Resolve before the shared lock so a slow DNS lookup cannot stall other HTTPS users. */
    if(cancelled() || !hub_connected())return NULL;
    rt_tick_t start=rt_tick_get();
    int rc=resolve_host(host,&peer);
    if(rc){
        if(!cancelled()){
            catalog_error(!hub_connected()?CATALOG_NETWORK:rc==ERR_MEM?CATALOG_MEMORY:CATALOG_DNS,0);
            rt_kprintf("[net] DNS rc=%d ms=%u\n",rc,HUB_ELAPSED_MS(start));
        }
        return NULL;
    }
    if(cancelled() || !acquire())return NULL;
    struct connection *c=calloc(1,sizeof *c);
    if(!c){
        rt_mutex_release(&https_lock);
        catalog_error(CATALOG_MEMORY,0);
        rt_kprintf("[net] connection out of memory\n");
        return NULL;
    }
    enum catalog_error stage=CATALOG_TLS;
    struct timeval timeout={0,300000};
    c->fd=-1;
    c->plain=plain;
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->rng);
    mbedtls_x509_crt_init(&c->ca);
#define CHECK(call) do {rc=(call);if(rc)goto fail;} while(0)
    if(cancelled())goto fail;
    stage=CATALOG_NETWORK;
    c->fd=lwip_socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    CHECK(c->fd<0);
    CHECK(lwip_setsockopt(c->fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout));
    CHECK(lwip_setsockopt(c->fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout));
    CHECK(connect_peer(c->fd,&peer));
    if(cancelled())goto fail;
    if(plain)return c;
    stage=CATALOG_TLS;
    time_t utc=hub_utc();
    struct tm t;
    gmtime_r(&utc,&t);
    c->now=(mbedtls_x509_time){t.tm_year+1900,t.tm_mon+1,t.tm_mday,t.tm_hour,t.tm_min,t.tm_sec};
    CHECK(mbedtls_x509_crt_parse_der(&c->ca,root_ca,sizeof root_ca));
    CHECK(mbedtls_x509_crt_parse_der(&c->ca,oss_ca,sizeof oss_ca));
    CHECK(seed_rng(c));
    CHECK(mbedtls_ssl_config_defaults(&c->conf,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT));
    mbedtls_ssl_conf_min_version(&c->conf,3,3);
    mbedtls_ssl_conf_authmode(&c->conf,MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&c->conf,&c->ca,NULL);
    mbedtls_ssl_conf_verify(&c->conf,check_date,&c->now);
    mbedtls_ssl_conf_rng(&c->conf,mbedtls_ctr_drbg_random,&c->rng);
    mbedtls_ssl_conf_read_timeout(&c->conf,15000);
    CHECK(mbedtls_ssl_setup(&c->ssl,&c->conf));
    CHECK(mbedtls_ssl_set_hostname(&c->ssl,host));
    mbedtls_ssl_set_bio(&c->ssl,&c->fd,sock_send,sock_recv,NULL);
    CHECK(mbedtls_ssl_handshake(&c->ssl));
#undef CHECK
    return c;
fail:
    if(!cancelled()){
        catalog_error(stage,0);
        rt_kprintf("[net] %s rc=%d errno=%d ms=%u\n",stage==CATALOG_TLS?"TLS":"socket",
                   rc,stage==CATALOG_NETWORK?errno:0,HUB_ELAPSED_MS(start));
    }
    conn_close(c);
    return NULL;
}

static int write_all(struct connection *c,const char *s,int n)
{
    for(int sent=0;sent<n;){
        const unsigned char *p=(const unsigned char *)s+sent;
        int rc=c->plain?sock_send(&c->fd,p,n-sent):mbedtls_ssl_write(&c->ssl,p,n-sent);
        if(rc<=0)return -1;
        sent+=rc;
    }
    return 0;
}

static int read_more(struct connection *c,unsigned char *buf,size_t len)
{
    return c->plain?sock_recv(&c->fd,buf,len):mbedtls_ssl_read(&c->ssl,buf,len);
}

static int raw_getc(struct reader *r,unsigned char *out)
{
    if(r->pos>=r->have){
        int rc=read_more(r->c,r->buf,sizeof r->buf);
        if(cancelled())return -1;
        if(!rc || rc==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY){r->eof=1;return 0;}
        if(rc<0)return -1;
        r->have=rc;
        r->pos=0;
    }
    *out=r->buf[r->pos++];
    return 1;
}

/* A chunked response must end in an explicit zero-sized chunk.
 * Copy runs of bytes just as for a fixed Content-Length. */
static int chunk_size(struct reader *r)
{
    char line[16],*end;
    int n=0;
    for(;;){
        unsigned char ch;
        if(raw_getc(r,&ch)<=0)return -1;
        if(ch=='\n')break;
        if(ch!='\r' && n<(int)sizeof line-1)line[n++]=ch;
    }
    line[n]=0;
    int size=(int)strtol(line,&end,16);
    return end==line || (*end && *end!=';')?-1:size;
}

static int body_read(struct reader *r,unsigned char *out,int cap)
{
    int n=0;
    while(n<cap && !r->eof){
        if(r->avatar && (hub_account_paused() || rt_tick_get()-r->started>=90u*RT_TICK_PER_SECOND))return -1;
        if(r->chunked && !r->chunk_left){
            r->chunk_left=chunk_size(r);
            if(r->chunk_left<0)return -1;
            if(!r->chunk_left){r->eof=1;break;}
        }
        if(r->remain==0){r->eof=1;break;}
        if(r->pos>=r->have){
            int rc=read_more(r->c,r->buf,sizeof r->buf);
            if(cancelled())return -1;
            if(!rc || rc==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY){
                if(r->chunked || r->remain>0)return -1;
                r->eof=1;break;
            }
            if(rc<0)return -1;
            r->have=rc;
            r->pos=0;
        }
        int want=cap-n,avail=r->have-r->pos;
        if(r->remain>0 && r->remain<want)want=(int)r->remain;
        if(r->chunked && r->chunk_left<want)want=r->chunk_left;
        if(avail<want)want=avail;
        memcpy(out+n,r->buf+r->pos,want);
        r->pos+=want;
        n+=want;
        if(r->remain>0)r->remain-=want;
        if(r->chunked && !(r->chunk_left-=want)){
            unsigned char cr,lf;
            if(raw_getc(r,&cr)<=0 || cr!='\r' || raw_getc(r,&lf)<=0 || lf!='\n')return -1;
        }
    }
    return n;
}

static int read_headers(struct reader *r,char *head,int cap,int *status,char *location,int locap,long long *length,int *chunked)
{
    int n=0;
    *status=0;
    *length=-1;
    *chunked=0;
    location[0]=0;
    while(n<cap-1){
        unsigned char ch;
        int rc=raw_getc(r,&ch);
        if(rc<=0)return -1;
        head[n++]=ch;
        if(n>=4 && !memcmp(head+n-4,"\r\n\r\n",4))break;
    }
    head[n]=0;
    if(n<12 || memcmp(head+n-4,"\r\n\r\n",4) ||
       (strncmp(head,"HTTP/1.1 ",9) && strncmp(head,"HTTP/1.0 ",9)))return -1;
    if(strspn(head+9,"0123456789")!=3)return -1;
    *status=atoi(head+9);
    const char *end;
    for(const char *line=head;*line!='\r';line=end+2){
        end=strstr(line,"\r\n");
        if(!end)return -1;
        const char *v=memchr(line,':',end-line),*last=end;
        if(!v)continue;
        v++;
        while(*v==' ' || *v=='\t')v++;
        while(last>v && (last[-1]==' ' || last[-1]=='\t'))last--;
        if(!strncasecmp(line,"Content-Length:",15))*length=atoll(v);
        else if(!strncasecmp(line,"Transfer-Encoding:",18)){
            if(last-v==7 && !strncasecmp(v,"chunked",7))*chunked=1;
        }else if(!strncasecmp(line,"Location:",9)){
            if(last-v>=locap)return -1;
            memcpy(location,v,last-v);
            location[last-v]=0;
        }
    }
    return 0;
}

/* Keep the port in Host, but pass only the name to DNS and TLS. */
static bool split_host(const char *host,char *name,size_t cap,const char **port)
{
    size_t n=strspn(host,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-");
    if(!n || n>=cap)return false;
    memcpy(name,host,n);
    name[n]=0;
    *port=NULL;
    if(!host[n])return true;
    if(host[n]!=':')return false;
    const char *p=host+n+1;
    size_t digits=strspn(p,"0123456789");
    if(!digits || digits>5 || p[digits] || !atoi(p) || atoi(p)>65535)return false;
    *port=p;
    return true;
}

static int http_request(bool plain,const char *host,const char *path,const char *extra,const char *body,struct reader *r,int *status,char *location,int locap)
{
    memset(r,0,sizeof *r);
    char name[128];
    const char *port;
    if(!split_host(host,name,sizeof name,&port))return FETCH_BAD_URL;
    r->c=connect_host(name,plain,port);
    if(!r->c)return -1;
    char *head=malloc(HEAD_MAX);
    int len=head?snprintf(head,HEAD_MAX,"%s %s%s HTTP/1.0\r\nHost: %s\r\n%sAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
                          body?"POST":"GET",*path=='/'?"":"/",path,host,extra):-1;
    long long length=-1;
    int chunked=0;
    if(len<=0 || len>=HEAD_MAX || write_all(r->c,head,len) ||
       (body && *body && write_all(r->c,body,strlen(body))) ||
       read_headers(r,head,HEAD_MAX,status,location,locap,&length,&chunked)){
        if(!cancelled())rt_kprintf("[net] HTTP %s failed\n",!head?"allocation":
                                    len<=0 || len>=HEAD_MAX?"format":"exchange");
        free(head);
        conn_close(r->c);
        r->c=NULL;
        return -1;
    }
    free(head);
    r->chunked=chunked;
    r->remain=chunked?-1:length;
    return 0;
}

bool firmware_url(const char *url)
{
    static const char http[]=FIRMWARE_ORIGIN FIRMWARE_HTTP_PATH;
    static const char legacy[]=FIRMWARE_HTTP_ORIGIN FIRMWARE_HTTP_PATH;
    static const char https[]="https://" FIRMWARE_HOST "/";
    const char *id=NULL;
    if(!HAS_CONSOLE || !url)return false;
    if(FIRMWARE_HTTP_PATH[0] && !strncmp(url,http,sizeof http-1))id=url+sizeof http-1;
    else if(FIRMWARE_HTTP_HOST[0] && FIRMWARE_HTTP_PORT[0] && FIRMWARE_HTTP_PATH[0] &&
            !strncmp(url,legacy,sizeof legacy-1))id=url+sizeof legacy-1;
    if(id){
        size_t n=strspn(id,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_");
        if(!n || (id[n] && id[n]!='?'))return false;
    }else if(strncmp(url,https,sizeof https-1) || !url[sizeof https-1])return false;
    return !strpbrk(url," \t\r\n#") && !strstr(url,"NOT_ACTIVATED_FIRMWARE");
}

enum fetch_kind { FETCH_STORE, FETCH_FIRMWARE, FETCH_AVATAR };

static int fetch_follow(const char *url,enum fetch_kind kind,struct reader *r,int *status)
{
    char host[128]=DEVICE_HOST,location[AVATAR_URL_MAX];
    bool avatar=kind==FETCH_AVATAR,plain=false;
    int limit=avatar?AVATAR_URL_MAX:768;
    if(strlen(url)>=(size_t)limit)return kind==FETCH_STORE?-3:FETCH_BAD_URL;
    for(int hop=0;hop<4;hop++){
        if(cancelled())return -1;
        if(kind==FETCH_FIRMWARE && !firmware_url(url))return FETCH_BAD_URL;
        if(kind==FETCH_STORE && strncmp(url,"https://",8))return -1;
        for(const unsigned char *p=(const unsigned char *)url;*p;p++)
            if(*p<=32 || *p==127 || *p=='#' || *p=='\\')return FETCH_BAD_URL;
        /* Only a profile received over HTTPS may supply an HTTP avatar.
         * Never downgrade a secure redirect or send device headers here. */
        const char *path=url,*h=NULL;
        bool http=plain;
        if(!strncasecmp(url,"https://",8)){http=false;h=url+8;}
        else if(!strncasecmp(url,"http://",7)){http=true;h=url+7;}
        else if(!avatar || *url!='/')return FETCH_BAD_URL;
        else if(url[1]=='/')h=url+2;
        if(h){
            size_t n=strcspn(h,"/?");
            if(!n || n>=sizeof host)return FETCH_BAD_URL;
            if(avatar && hop && http && (!plain || strlen(host)!=n || strncasecmp(host,h,n)))
                return FETCH_BAD_URL;
            memcpy(host,h,n);
            host[n]=0;
            path=h+n;
        }
        plain=http;
        if(r->c){conn_close(r->c);r->c=NULL;}
        /* The request is sent before read_headers reuses location. */
        int rc=http_request(plain,host,path,"",NULL,r,status,location,limit);
        if(rc)return rc;
        if(*status!=301 && *status!=302 && *status!=303 && *status!=307 && *status!=308)return 0;
        if(!location[0])return -1;
        url=location;
    }
    return -1;
}

static int begin_fetch(const char *url,enum fetch_kind kind,struct reader *r)
{
    int status=0;
    if(kind==FETCH_AVATAR && hub_account_paused())return -1;
    int rc=fetch_follow(url,kind,r,&status);
    if(!rc && status==200){
        r->avatar=kind==FETCH_AVATAR;
        if(r->avatar)r->started=rt_tick_get();
        return 0;
    }
    if(rc==FETCH_BAD_URL && kind==FETCH_AVATAR)return rc;
    if(status && !cancelled()){
        catalog_error(CATALOG_HTTP,status);
        rt_kprintf("[%s] HTTP status=%d\n",kind==FETCH_AVATAR?"avatar":"store",status);
        if(status>=400 && status<500 && status!=408 && status!=429)return -4;
    }
    return -1;
}

static int read_memory(const char *url,char *buf,int cap,enum fetch_kind kind)
{
    struct reader r={0};
    int n=begin_fetch(url,kind,&r);
    if(!n){
        if(r.remain>cap){n=-3;goto done;}
        n=body_read(&r,(unsigned char *)buf,cap);
        if(n==cap){
            unsigned char extra;
            int more=body_read(&r,&extra,1);
            if(more)n=more<0?-1:-3;
        }
        if(cancelled() || (n>=0 && r.remain>0))n=-1;
        if(n>=0)buf[n]=0;
    }
done:
    if(r.c)conn_close(r.c);
    return n;
}

int fetch_memory(const char *url,char *buf,int cap)
{
    return read_memory(url,buf,cap,FETCH_STORE);
}

int fetch_avatar(const char *url,char *buf,int cap)
{
    return read_memory(url,buf,cap,FETCH_AVATAR);
}

int fetch_original(const char *url,uint16_t *dst)
{
    struct reader r={0};
    int rc=begin_fetch(url,FETCH_AVATAR,&r);
    if(!rc)rc=avatar_decode(&r,dst,body_read);
    if(r.c)conn_close(r.c);
    return rc;
}

static bool digest_matches(mbedtls_sha256_context *ctx,const char *expected)
{
    static const char hex[]="0123456789abcdef";
    unsigned char sum[32];
    char sha[65];
    if(mbedtls_sha256_finish_ret(ctx,sum))return false;
    for(int i=0;i<32;i++){sha[i*2]=hex[sum[i]>>4];sha[i*2+1]=hex[sum[i]&15];}
    sha[64]=0;
    return !strcasecmp(sha,expected);
}

static int download_file(const char *url,const char *path,unsigned limit,const char *expected)
{
    bool firmware=expected!=NULL;
    int oversize=firmware?DOWNLOAD_CORRUPT:-6;
    mbedtls_sha256_context ctx;
    if(firmware)mbedtls_sha256_init(&ctx);
    struct reader r={0};
    int status=0,rc=-1;
    FILE *f=NULL;
    const char *stage="request";
    unsigned size=0;
    int fetched=fetch_follow(url,firmware?FETCH_FIRMWARE:FETCH_STORE,&r,&status);
    if(fetched || status!=200){
        if(firmware && fetched==FETCH_BAD_URL)rc=FETCH_BAD_URL;
        else if(fetched==-3)rc=-3;
        else if(status==401 || status==403 || status==410 || (firmware && status==404))rc=-2;
        else if(firmware && status==409)rc=DOWNLOAD_CORRUPT;
        else if(firmware && status>=500 && status<600)rc=DOWNLOAD_SERVICE;
        else if(status>=400 && status<500 && status!=408 && status!=429)rc=-3;
        goto done;
    }
    stage="length";
    if(r.remain>0 && r.remain>limit){
        rc=oversize;
        goto done;
    }
    stage="hash";
    if(firmware && mbedtls_sha256_starts_ret(&ctx,0))goto done;
    stage="open";
    f=fopen(path,"wb");
    if(!f){rc=-4;goto done;}
    unsigned expect=r.remain>0?(unsigned)r.remain:0;
    stage="read";
    for(;;){
        unsigned char chunk[1024];
        int n=body_read(&r,chunk,sizeof chunk);
        if(n<0)goto done;
        if(!n)break;
        if((unsigned)n>limit-size){stage="length";rc=oversize;goto done;}
        if(fwrite(chunk,1,n,f)!=(size_t)n){stage="write";rc=-4;goto done;}
        if(firmware && mbedtls_sha256_update_ret(&ctx,chunk,n)){stage="hash";goto done;}
        size+=n;
        dl_progress(size,firmware?limit:expect);
        if(cancelled())goto done;
        if(!r.chunked && r.remain==0)break;
    }
    if(expect && size!=expect){stage="length";goto done;}
    stage="hash";
    rc=firmware && (size!=limit || !digest_matches(&ctx,expected))?DOWNLOAD_CORRUPT:0;
done:
    if(firmware)mbedtls_sha256_free(&ctx);
    if(f && fclose(f)){stage="close";rc=-4;}
    if(rc){
        if(!cancelled())rt_kprintf("[%s] download %s status=%d rc=%d bytes=%u\n",
                                   firmware?"ota":"store",stage,status,rc,size);
        unlink(path);
    }
    if(r.c)conn_close(r.c);
    return rc;
}

int fetch_file(const char *url,const char *path,unsigned limit)
{
    return download_file(url,path,limit,NULL);
}

bool file_matches(const char *tmp,unsigned size,const char *expected)
{
    struct stat st;
    unsigned char buf[4096];
    mbedtls_sha256_context ctx;
    size_t n;
    if(stat(tmp,&st) || !S_ISREG(st.st_mode) ||
       (size && (unsigned)st.st_size!=size) || (uint64_t)st.st_size>MD_FILE_MAX)
        return false;
    FILE *f=fopen(tmp,"rb");
    if(!f)return false;
    mbedtls_sha256_init(&ctx);
    bool ok=!mbedtls_sha256_starts_ret(&ctx,0);
    while(ok && (n=fread(buf,1,sizeof buf,f))){
        if(cancelled() || mbedtls_sha256_update_ret(&ctx,buf,n))ok=false;
    }
    ok=ok && !ferror(f) && digest_matches(&ctx,expected);
    mbedtls_sha256_free(&ctx);
    fclose(f);
    return ok;
}

/* Stable UUIDv5 in the DNS namespace, shared by console and voice. */
static bool device_ids(char mac[18],char id[37])
{
    unsigned char name[64]={0x6b,0xa7,0xb8,0x10,0x9d,0xad,0x11,0xd1,
                            0x80,0xb4,0x00,0xc0,0x4f,0xd4,0x30,0xc8},hash[20];
    if(!hub_station_mac(mac))return false;
    snprintf((char *)name+16,sizeof name-16,"%s." HUB_BOARD,mac);
    if(mbedtls_sha1_ret(name,16+strlen((char *)name+16),hash))return false;
    hash[6]=(hash[6]&15)|0x50;
    hash[8]=(hash[8]&63)|0x80;
    for(unsigned i=0,j=0;i<16;i++){
        if(i==4 || i==6 || i==8 || i==10)id[j++]='-';
        snprintf(id+j,3,"%02x",hash[i]);
        j+=2;
    }
    return true;
}

#include "services/ai/hub_ws.inc"

/* NULL selects GET, an empty string selects POST without a JSON body. */
static int api_request(const char *host,const char *path,const char *body,char *buf,int cap)
{
    if(!*host || !*path)return -1;
    struct reader r={0};
    char mac[18],id[37],extra[192],location[768];
    int status=0,n=-1;
    if(!device_ids(mac,id)){
        rt_kprintf("[net] identity unavailable\n");
        return -1;
    }
    int len=snprintf(extra,sizeof extra,"Device-Id: %s\r\n",mac);
    if(!strcmp(host,CONSOLE_HOST))
        len+=snprintf(extra+len,sizeof extra-len,"Client-Id: %s\r\n",id);
    if(body)snprintf(extra+len,sizeof extra-len,"%sContent-Length: %u\r\n",
                     *body?"Content-Type: application/json\r\n":"",(unsigned)strlen(body));
    if(http_request(false,host,path,extra,body,&r,&status,location,sizeof location))return -1;
    if(status==401 || status==403)n=-401;
    else if(status==202 && !strcmp(path,ACTIVATE_PATH))n=0;
    else if(status==200){
        n=body_read(&r,(unsigned char *)buf,cap);
        if(n>=cap || r.remain>0)n=-1;
        else if(n>=0){
            buf[n]=0;
            if(!strcmp(path,ACTIVATE_PATH) && (n!=7 || memcmp(buf,"success",7)))n=-1;
        }
    }
    if(n<0 && !cancelled())rt_kprintf("[net] request status=%d rc=%d\n",status,n);
    conn_close(r.c);
    return n;
}

int device_request(const char *path,const char *body,char *buf,int cap)
{
    return api_request(DEVICE_HOST,path,body,buf,cap);
}

int console_request(const char *body,char *buf,int cap)
{
    return api_request(CONSOLE_HOST,CONSOLE_PATH,body,buf,cap);
}

int console_activate(void)
{
    char reply[16];
    return api_request(CONSOLE_HOST,ACTIVATE_PATH,"",reply,sizeof reply);
}

int device_download(const char *url,const char *tmp,unsigned size,const char *sha)
{
    if(store_busy())return -1;
    dl_reset(size);
    return download_file(url,tmp,size,sha);
}

