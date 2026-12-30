/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include <string.h>

unsigned hub_next_char(const char **text)
{
    unsigned c=(unsigned char)*(*text)++;
    if(c<128)return c;
    if(c<194 || c>244)return '?';
    unsigned n=c<224?1:c<240?2:3;
    c&=63>>n;
    while(n--){
        unsigned b=(unsigned char)**text;
        if((b&192)!=128)return '?';
        c=c*64+(b&63);
        (*text)++;
    }
    if(c==0xa0 || c==0x202f)return ' ';
    return c;
}

/* Return source bytes consumed, but only emit visible UTF-8. Formatting
 * characters must not force extra lines compared to the pagination pass. */
int hub_take(const char *s,char *chunk,int cap,int limit)
{
    const char *p=s,*previous=s;
    int width=0,n=0,previous_n=0;
    while(*p){
        const char *next=p;
        unsigned cp=hub_next_char(&next);
        int w=hub_char_width(cp);
        if(!w){p=next;continue;}
        int bytes=cp==' '?1:(int)(next-p);
        if(width+w>limit || (chunk && n+bytes>=cap)){
            if(limit==AI_WIDTH && previous>s &&
               (cp==0x3002 || cp==0xff0c || cp==0xff01 || cp==0xff1f ||
                (cp<128 && strchr(",.!?",cp)))){
                p=previous;
                n=previous_n;
            }
            break;
        }
        previous=p;
        previous_n=n;
        if(chunk){
            if(cp==' ')chunk[n]=' ';
            else memcpy(chunk+n,p,bytes);
        }
        n+=bytes;
        width+=w;
        p=next;
    }
    if(chunk && cap>0)chunk[n]=0;
    return p-s;
}
/* Match the non-breaking spaces normalized by hub_next_char(). */
static const char *intro_skip_spaces(const char *s)
{
    while(*s){
        const char *next=s;
        if(hub_next_char(&next)!=' ')break;
        s=next;
    }
    return s;
}
/* Consume a complete row including any separating spaces. Keep words intact
 * when possible. An unbroken token wider than one row still makes progress. */
int hub_intro_take(const char *s,char *chunk,int cap)
{
    const char *start=intro_skip_spaces(s),*p=start,*last=NULL;
    int width=0;
    while(*p){
        const char *next=p;
        unsigned cp=hub_next_char(&next);
        int w=hub_char_width(cp);
        if(cp==' ' || (w==18 && cp>=0x2e80))last=p;
        if(width+w>STORE_INTRO_W){
            if(last && last>start)p=last;
            break;
        }
        width+=w;
        p=next;
        if(w==18 && cp>=0x2e80)last=p;
    }
    if(chunk && cap>0){
        int n=0;
        for(const char *a=start;a<p;){
            const char *b=a;
            unsigned cp=hub_next_char(&b);
            if(hub_char_width(cp)){
                int bytes=cp==' '?1:(int)(b-a);
                if(n+bytes>=cap)break;
                if(cp==' ')chunk[n]=' ';
                else memcpy(chunk+n,a,bytes);
                n+=bytes;
            }
            a=b;
        }
        while(n && chunk[n-1]==' ')n--;
        chunk[n]=0;
    }
    return intro_skip_spaces(p)-s;
}
