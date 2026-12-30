/* RFC 6455 client. Use the scheme supplied by the authenticated console, without fallback. */
#include <rtthread.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>

static bool printable(const char *s)
{
    for(;*s;s++)if((unsigned char)*s<32 || (unsigned char)*s>126)return false;
    return true;
}

static bool upgrade(struct connection *c,const char *host,const char *path,const char *token)
{
    unsigned char nonce[16],key[25],digest[20],expected[29];
    char mac[18],id[37],line[HEAD_MAX],challenge[64];
    size_t len;
    /* Plain sockets also need a random handshake nonce and frame masks. */
    if(c->plain && seed_rng(c))return false;
    if(!device_ids(mac,id) || mbedtls_ctr_drbg_random(&c->rng,nonce,sizeof nonce) ||
       mbedtls_base64_encode(key,sizeof key,&len,nonce,sizeof nonce))return false;
    int n=snprintf(challenge,sizeof challenge,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key);
    if(mbedtls_sha1_ret((unsigned char *)challenge,n,digest) ||
       mbedtls_base64_encode(expected,sizeof expected,&len,digest,sizeof digest))return false;
    n=snprintf(line,sizeof line,
        "GET %s%s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: %s\r\nProtocol-Version: 1\r\n"
        "Device-Id: %s\r\nClient-Id: %s\r\n%s%s%s%s\r\n",
        *path=='/'?"":"/",path,host,key,mac,id,*token?"Authorization: ":"",
        *token && strncasecmp(token,"Bearer ",7)?"Bearer ":"",token,*token?"\r\n":"");
    if(n<=0 || n>=sizeof line || write_all(c,line,n))return false;
    bool accept=false,ws=false,conn=false;
    int used=0;
    for(int i=0;i<HEAD_MAX;i++){
        unsigned char b;
        if(read_more(c,&b,1)!=1)return false;
        if(b=='\r')continue;
        if(b!='\n'){line[used++]=b;continue;}
        if(!used)return accept && ws && conn;
        line[used]=0;
        if(i==used+1){
            if(strncmp(line,"HTTP/1.1 101 ",13)){
                int status=used>=12 && !strncmp(line,"HTTP/1.",7) && line[8]==' ' &&
                           strspn(line+9,"0123456789")==3?atoi(line+9):0;
                rt_kprintf("[ai] handshake status=%d\n",status);
                return false;
            }
        }else{
            char *value=strchr(line,':');
            if(!value)return false;
            *value++=0;
            value+=strspn(value," \t");
            if(!strcasecmp(line,"Sec-WebSocket-Accept"))accept=!strcmp(value,(char *)expected);
            if(!strcasecmp(line,"Upgrade"))ws=!strcasecmp(value,"websocket");
            if(!strcasecmp(line,"Connection")){
                while(*value){
                    value+=strspn(value," ,\t");
                    size_t n=strcspn(value," ,\t");
                    if(n==7 && !strncasecmp(value,"Upgrade",n))conn=true;
                    value+=n;
                }
            }
        }
        used=0;
    }
    return false;
}

struct connection *ws_open(const char *url,const char *token)
{
    char host[128],name[128];
    bool plain=!strncmp(url,"ws://",5);
    if((!plain && strncmp(url,"wss://",6)) || !printable(url) ||
       !printable(token) || strpbrk(url," #\\"))return NULL;
    const char *authority=url+(plain?5:6);
    size_t len=strcspn(authority,"/?");
    if(!len || len>=sizeof host)return NULL;
    const char *path=authority+len;
    memcpy(host,authority,len);
    host[len]=0;
    const char *port;
    if(!split_host(host,name,sizeof name,&port) || !strcasecmp(name,"example.org"))return NULL;
    struct connection *c=connect_host(name,plain,port);
    if(c && !upgrade(c,host,path,token)){conn_close(c);return NULL;}
    return c;
}

int ws_poll(struct connection *c)
{
    if(!c->plain && mbedtls_ssl_check_pending(&c->ssl))return 1;
    fd_set read;
    FD_ZERO(&read);
    FD_SET(c->fd,&read);
    struct timeval tv={0,40000};
    return lwip_select(c->fd+1,&read,NULL,NULL,&tv);
}

void ws_close(struct connection *c){conn_close(c);}

bool ws_send(struct connection *c,int type,const void *data,unsigned size)
{
    unsigned char head[8],block[512];
    int h=size<126?2:4;
    if(size>65535 || mbedtls_ctr_drbg_random(&c->rng,head+h,4))return false;
    head[0]=0x80|type;
    head[1]=0x80|(h==2?size:126);
    if(h==4){head[2]=size>>8;head[3]=size;}
    if(write_all(c,(char *)head,h+4))return false;
    for(unsigned i=0;i<size;){
        unsigned n=size-i<sizeof block?size-i:sizeof block;
        for(unsigned j=0;j<n;j++)block[j]=((const unsigned char *)data)[i+j]^head[h+((i+j)&3)];
        if(write_all(c,(char *)block,n))return false;
        i+=n;
    }
    return true;
}

static bool ws_read(struct connection *c,unsigned char *dst,unsigned size)
{
    while(size){
        int n=read_more(c,dst,size);
        if(n<=0 || cancelled())return false;
        dst+=n;
        size-=n;
    }
    return true;
}

/* One complete message, including continuations and interleaved pings. */
int ws_receive(struct connection *c,unsigned char *data,unsigned cap,unsigned *size)
{
    int type=0;
    *size=0;
    for(;;){
        unsigned char h[2],ctrl[125];
        if(!ws_read(c,h,2) || (h[0]&0x70) || h[1]>=127)return -1;
        int op=h[0]&15;
        bool fin=h[0]&128;
        unsigned n=h[1];
        if(op>=8){
            if(!fin || n>125 || !ws_read(c,ctrl,n))return -1;
            if(op==8)return 0;
            if(op!=10 && (op!=9 || !ws_send(c,10,ctrl,n)))return -1;
            /* Standalone heartbeats must yield to input and timeout handling. */
            if(!type)return WS_CONTROL;
            continue;
        }
        if(type?op!=0:(op!=1 && op!=2))return -1;
        if(op)type=op;
        if(n==126){
            if(!ws_read(c,h,2))return -1;
            n=h[0]*256u+h[1];
        }
        if(n>=cap-*size || !ws_read(c,data+*size,n))return -1;
        *size+=n;
        if(fin){data[*size]=0;return type;}
    }
}
