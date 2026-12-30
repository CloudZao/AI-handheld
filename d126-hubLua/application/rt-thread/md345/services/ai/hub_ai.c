/* SPDX-License-Identifier: GPL-3.0-or-later */
/* System-only, half-duplex Xiaozhi session. The worker owns TLS and audio. */
#include "core/hub.h"
#include "services/ai/hub_ai.h"
#include "services/network/hub_wifi.h"
#include "services/clock/hub_clock.h"
#include "services/network/hub_json.h"
#include "drivers/audio/md_audio.h"
#include <rtthread.h>
#include <opus.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>

struct ai_view chat;
char ai_edit[128];
static struct ai_view live;
static rt_thread_t worker;
static volatile bool cancel,held,interrupt;
static volatile unsigned volume;
static volatile enum { WAIT, TEXT, VOICE } request;
static char prompt[sizeof ai_edit];
static const char voice_question[]="语音提问";
/* A real question may be identical to a UI label. Track its origin separately. */
static enum question_kind { Q_TEXT, Q_VOICE, Q_WEATHER } live_kind;
static volatile rt_tick_t deadline;
static bool receiving;

enum { IDLE_SECONDS=120, RECOGNIZE_SECONDS=15, REPLY_SECONDS=45, VOICE_FRAMES=250 };
struct voice_frame { unsigned char size,data[255]; };
enum text_source { QUESTION, MODEL, SPEECH };
struct text_stream {
    enum text_source source;
    unsigned len,depth;
    bool quoted,escape;
    char json[8192];
};

struct session {
    struct text_stream stream,question;
    struct connection *ws;
    char id[96];
    unsigned char packet[8192];
    int used;
    struct voice_frame *clip;
    unsigned frames;
    OpusDecoder *decoder;
    int16_t samples[2880+800],stereo[800];
    bool playing,spoken,sentence,typed,draining,late_stop;
};

static void state(enum ai_state value)
{
    live.searching=false;
    live.sending_voice=false;
    live.state=value;
    live.revision++;
}

/* Adjacent EPD components can add a space between the marker and the name. */
static const char *skip_spaces(const char *p)
{
    for(;;){
        p+=strspn(p," ");
        if(!strncmp(p,"　",3))p+=3;
        else if(!strncmp(p,"\xc2\xa0",2))p+=2;
        else return p;
    }
}

/* Normalize only displayed captions, after parsing the EPD role separators. */
static void caption_spacing(char *text)
{
    char *out=text;
    const char *p=text;
    while(*p){
        const char *next=skip_spaces(p);
        if(p==next){
            *out++=*p++;
            continue;
        }
        p=next;
        if(out==text || !*p)continue;
        unsigned char a=out[-1],b=*p;
        if((a>=128 && (b>=128 || isdigit(b))) || (isdigit(a) && b>=128))continue;
        /* Only repair a split day in a date such as "12月2 5日".
         * A Chinese prefix or suffix alone does not make "1 2 3" one number. */
        if(isdigit(a) && isdigit(b) && out-text>=4 && !memcmp(out-4,"月",3)){
            const char *suffix=skip_spaces(p+1);
            if(!strncmp(suffix,"日",3) || !strncmp(suffix,"号",3))continue;
        }
        *out++=' ';
    }
    *out=0;
}

bool ai_poll(struct ai_view *out)
{
    rt_enter_critical();
    bool changed=out->revision!=live.revision;
    enum question_kind kind=live_kind;
    if(changed)*out=live;
    rt_exit_critical();
    if(changed){
        if(out->state==AI_RECORD || out->state==AI_CONNECT || out->sending_voice){
            out->question[0]=out->answer[0]=0;
        }else if(out->state==AI_READY && out->unheard){
            out->question[0]=0;
        }else if(kind==Q_VOICE){
            bool pending=out->state==AI_ANSWER && !*out->answer;
            const char *label=hub_english()?(pending?"Recognizing speech":"Voice question"):
                                            (pending?"正在识别语音":voice_question);
            copy_text(out->question,sizeof out->question,label);
        }else if(kind==Q_WEATHER && hub_english()){
            copy_text(out->question,sizeof out->question,"Weather forecast");
        }
        caption_spacing(out->question);
        caption_spacing(out->answer);
    }
    return changed;
}

bool ai_request(void){return worker==rt_thread_self();}

bool ai_waiting(void)
{
    return ai_request() && receiving;
}

static void timeout(unsigned seconds)
{
    deadline=rt_tick_get()+seconds*RT_TICK_PER_SECOND;
}

bool ai_cancelled(void)
{
    return ai_request() && (cancel || interrupt || (int32_t)(rt_tick_get()-deadline)>=0);
}

void ai_stop(void)
{
    cancel=true;
    held=false;
    ai_edit[0]=0;
    if(!worker)state(AI_IDLE);
}

bool ai_busy(void){return worker!=NULL;}

bool ai_interrupt(void)
{
    rt_enter_critical();
    bool active=worker && (ai_replying(live.state) || live.state==AI_RECORD ||
                           (ai_can_ask(live.state) && request!=WAIT));
    if(active){
        held=false;
        request=WAIT;
        if(live.state==AI_RECORD || ai_replying(live.state))interrupt=true;
    }
    rt_exit_critical();
    return active;
}

bool ai_ask(const char *text)
{
    if(text && !text[strspn(text," ")])return false;
    rt_enter_critical();
    bool ready=worker && !cancel && request==WAIT && ai_can_ask(live.state);
    if(ready){
        if(text)copy_text(prompt,sizeof prompt,text);
        held=!text;
        if(ai_replying(live.state))interrupt=true;
        /* A half-read idle frame must yield to a new question. The worker
         * restores the full deadline before connecting or sending anything. */
        timeout(1);
        request=text?TEXT:VOICE;
    }
    rt_exit_critical();
    return ready;
}

static enum ai_state connect_chat(struct session *s)
{
    if(!hub_connected())return AI_OFFLINE;
    if(!hub_utc())return AI_CLOCK;
    for(int i=0;i<2 && !ai_cancelled();i++){
        int status;
        cJSON *root=console_info(&status);
        cJSON *pending=cJSON_GetObjectItemCaseSensitive(root,"activation");
        cJSON *ws=cJSON_GetObjectItemCaseSensitive(root,"websocket");
        enum ai_state result=AI_CONFIG;
        if(!root || cJSON_GetObjectItemCaseSensitive(root,"error") ||
           cJSON_GetObjectItemCaseSensitive(root,"code")){
            cJSON_Delete(root);
            return AI_CONFIG;
        }
        if(pending && !cJSON_IsNull(pending))result=AI_BIND;
        else if(*json_text(ws,"url")){
            s->ws=ws_open(json_text(ws,"url"),json_text(ws,"token"));
            result=s->ws?AI_READY:AI_LINK;
        }
        cJSON_Delete(root);
        if(result!=AI_CONFIG)return result;
    }
    return AI_CONFIG;
}

static bool hello(struct session *s)
{
    static const char greet[]="{\"type\":\"hello\",\"version\":1,\"transport\":\"websocket\","
        "\"audio_params\":{\"format\":\"opus\",\"sample_rate\":16000,\"channels\":1,\"frame_duration\":60}}";
    unsigned size;
    if(!ws_send(s->ws,1,greet,sizeof greet-1))return false;
    int op;
    do op=ws_receive(s->ws,s->packet,sizeof s->packet,&size);
    while(op==WS_CONTROL && !ai_cancelled());
    if(op!=1)return false;
    cJSON *root=cJSON_ParseWithOpts((char *)s->packet,NULL,1);
    const char *id=json_text(root,"session_id");
    cJSON *params=cJSON_GetObjectItemCaseSensitive(root,"audio_params");
    const cJSON *rate=cJSON_GetObjectItemCaseSensitive(params,"sample_rate");
    const cJSON *channels=cJSON_GetObjectItemCaseSensitive(params,"channels");
    const cJSON *duration=cJSON_GetObjectItemCaseSensitive(params,"frame_duration");
    int hz=rate?rate->valueint:24000;
    int ms=duration?duration->valueint:60;
    bool ok=!strcmp(json_text(root,"type"),"hello") &&
        !strcmp(json_text(root,"transport"),"websocket") && *id && strlen(id)<sizeof s->id &&
        strspn(id,"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_")==strlen(id) &&
        (!channels || channels->valueint==1) &&
        (!*json_text(params,"format") || !strcmp(json_text(params,"format"),"opus")) &&
        (ms==10 || ms==20 || ms==40 || ms==60) &&
        (hz==8000 || hz==12000 || hz==16000 || hz==24000 || hz==48000);
    if(ok)strcpy(s->id,id);
    cJSON_Delete(root);
    return ok;
}

static bool send_listen(struct session *s,const char *action,const char *text)
{
    cJSON *msg=cJSON_CreateObject();
    bool ok=msg && cJSON_AddStringToObject(msg,"session_id",s->id) &&
        cJSON_AddStringToObject(msg,"type","listen") &&
        cJSON_AddStringToObject(msg,"state",action) &&
        (!strcmp(action,"stop") || cJSON_AddStringToObject(msg,text?"text":"mode",text?text:"manual")) &&
        cJSON_PrintPreallocated(msg,(char *)s->packet,sizeof s->packet,0) &&
        ws_send(s->ws,1,s->packet,strlen((char *)s->packet));
    cJSON_Delete(msg);
    return ok;
}

static enum ai_state record(struct session *s)
{
    int err;
    OpusEncoder *enc=opus_encoder_create(16000,1,OPUS_APPLICATION_VOIP,&err);
    if(!enc)return AI_MEMORY;
    opus_encoder_ctl(enc,OPUS_SET_COMPLEXITY(2));
    opus_encoder_ctl(enc,OPUS_SET_BITRATE(24000));
    enum ai_state result=AI_AUDIO;
    unsigned have=0,frames=0;
    rt_tick_t begin=rt_tick_get(),last=begin;
    int start=md_mic_start();
    if(start){
        if(start==-RT_ENOMEM)result=AI_MEMORY;
        goto done;
    }
    if(!held){result=AI_READY;goto done;}
    if(!s->clip && !send_listen(s,"start",NULL)){result=AI_LINK;goto done;}
    last=begin=rt_tick_get();
    while(!ai_cancelled() && frames<VOICE_FRAMES &&
          (rt_tick_t)(rt_tick_get()-begin)<15u*RT_TICK_PER_SECOND){
        /* Release stops the producer. Drain only the periods already captured. */
        bool recording=held;
        int n=md_mic_read(s->samples+have,3680-have);
        if(n<0)goto done;
        if(n){
            last=rt_tick_get();
            have+=n;
            if(have<2880)continue;
        }else if(recording){
            if((rt_tick_t)(rt_tick_get()-last)>RT_TICK_PER_SECOND/2)goto done;
            rt_thread_mdelay(2);
            continue;
        }else{
            /* Preserve the last syllable when release falls inside a frame. */
            if(!frames || !have)break;
            memset(s->samples+have,0,(2880-have)*sizeof *s->samples);
            have=2880;
        }
        /* 48 kHz left channel to a 60 ms mono frame at 16 kHz. */
        for(int i=0;i<960;i++){
            int16_t *p=s->samples+3*i;
            s->samples[i]=(p[0]+p[1]+p[2])/3;
        }
        struct voice_frame *f=s->clip?&s->clip[frames]:NULL;
        int bytes=opus_encode(enc,s->samples,960,f?f->data:s->packet,f?sizeof f->data:1275);
        if(bytes<=0)goto done;
        if(f)f->size=bytes;
        else if(!ws_send(s->ws,2,s->packet,bytes)){result=AI_LINK;goto done;}
        frames++;
        have-=2880;
        memmove(s->samples,s->samples+2880,have*sizeof(int16_t));
    }
    if(s->clip)s->frames=frames;
    if(!ai_cancelled() && (s->clip || send_listen(s,"stop",NULL)))result=frames?AI_ANSWER:AI_READY;
    else result=AI_LINK;
done:
    md_mic_stop();
    opus_encoder_destroy(enc);
    return result;
}

static enum ai_state send_voice(struct session *s)
{
    if(!s->clip)return record(s);
    if(!send_listen(s,"start",NULL))return AI_LINK;
    /* Reconnected recordings use the same 60 ms cadence as the microphone. */
    rt_tick_t begin=rt_tick_get();
    for(unsigned i=0;i<s->frames;i++){
        struct voice_frame *f=&s->clip[i];
        rt_tick_t due=rt_tick_from_millisecond((i+1)*60);
        while((rt_tick_t)(rt_tick_get()-begin)<due){
            if(ai_cancelled())return AI_LINK;
            rt_thread_mdelay(5);
        }
        if(ai_cancelled() || !ws_send(s->ws,2,f->data,f->size))return AI_LINK;
    }
    rt_free(s->clip);
    s->clip=NULL;
    return send_listen(s,"stop",NULL)?AI_ANSWER:AI_LINK;
}

static bool play_block(struct session *s)
{
    if(cancel || interrupt)return false;
    rt_tick_t start=rt_tick_get();
    while(!md_audio_space()){
        if(ai_cancelled() || rt_tick_get()-start>RT_TICK_PER_SECOND/4)return false;
        rt_thread_mdelay(2);
    }
    md_audio_volume(volume);
    md_audio_submit(s->stereo,400);
    s->used=0;
    return true;
}

static bool speak(struct session *s,unsigned bytes)
{
    int err;
    if(!volume){
        if(live.searching)state(AI_ANSWER);
        return true;
    }
    if(!bytes || bytes>1275)return false;
    if(!s->decoder)s->decoder=opus_decoder_create(24000,1,&err);
    if(!s->decoder)return false;
    /* Opus can decode any negotiated input rate directly at the game mixer rate. */
    int n=opus_decode(s->decoder,s->packet,bytes,s->samples,2880,0);
    if(n<=0)return false;
    if(!s->playing){
        if(md_audio_init(24000))return false;
        s->playing=true;
        state(AI_SPEAK);
    }
    for(int i=0;i<n;i++){
        s->stereo[s->used++]=s->samples[i];
        s->stereo[s->used++]=s->samples[i];
        if(s->used==800 && !play_block(s))return false;
    }
    return true;
}

static void quiet(struct session *s)
{
    if(s->playing){
        if(volume && !cancel && !interrupt && !live.play_failed && s->used){
            memset(s->stereo+s->used,0,(800-s->used)*sizeof(int16_t));
            play_block(s);
        }
        if(volume && !cancel && !interrupt && !live.play_failed)rt_thread_mdelay(80);
        md_audio_deinit();
        s->playing=false;
        s->used=0;
    }
    if(s->decoder)opus_decoder_destroy(s->decoder);
    s->decoder=NULL;
}

static void append(char *out,const char *text,bool space)
{
    size_t n=strlen(out),room=sizeof live.answer-n;
    if(!*text || room<=4)return;
    if(n && space && out[n-1]!=' ' && *text!=' '){
        out[n++]=' ';
        room--;
    }
    if(strlen(text)>=room){
        copy_text(out+n,room-3,text);
        strcat(out,"...");
    }else copy_text(out+n,room,text);
}

/* Follow the visible tree in reading order. Ignore actions, IDs and layout. */
static void component(char *out,const cJSON *items,const char *id,unsigned depth,int *left)
{
    if(!depth || *left<=0 || (id && !*id))return;
    const cJSON *item,*child;
    cJSON_ArrayForEach(item,items)if(!id || !strcmp(json_text(item,"id"),id))break;
    /* Partial updates also reference earlier children absent from this batch. */
    if(!item)return;
    (*left)--;
    const char *type=json_text(item,"component");
    if(!strcmp(type,"Column") || !strcmp(type,"Row") || !strcmp(type,"Card")){
        cJSON_ArrayForEach(child,cJSON_GetObjectItemCaseSensitive(item,"children"))
            if(cJSON_IsString(child))component(out,items,child->valuestring,depth-1,left);
        component(out,items,json_text(item,"child"),depth-1,left);
    }else if(!strcmp(type,"RichText")){
        bool first=true;
        cJSON_ArrayForEach(child,cJSON_GetObjectItemCaseSensitive(item,"spans")){
            const char *text=json_text(child,"text");
            append(out,text,first);
            if(*text)first=false;
        }
    }else if(!strcmp(type,"Header")){
        append(out,json_text(item,"title"),true);
        append(out,json_text(item,"subtitle"),true);
    }else if(!strcmp(type,"Status") || !strcmp(type,"Progress")){
        append(out,json_text(item,"label"),true);
        append(out,json_text(item,"value"),true);
    }else if(!strcmp(type,"Text") || !strcmp(type,"ListItem") || !strcmp(type,"Badge") ||
             !strcmp(type,"Math") || !strcmp(type,"Formula")){
        append(out,json_text(item,"text"),true);
        if(!strcmp(type,"ListItem"))append(out,json_text(item,"hint"),true);
    }
}

static void surface(char *out,const cJSON *msg)
{
    const cJSON *body=cJSON_GetObjectItemCaseSensitive(msg,"updateComponents");
    const cJSON *items=cJSON_GetObjectItemCaseSensitive(body,"components");
    if(!cJSON_IsArray(items))return;
    const char *root=json_text(body,"root");
    int left=cJSON_GetArraySize(items);
    component(out,items,*root?root:NULL,16,&left);
}

static void surfaces(char *out,const cJSON *root)
{
    const cJSON *msg;
    if(cJSON_IsArray(root)){
        cJSON_ArrayForEach(msg,root)surface(out,msg);
    }else surface(out,root);
}

/* One sentence can contain several EPD messages or part of a message. */
static void read_surfaces(struct text_stream *t,char *out,const char *p)
{
    for(;*p;p++){
        if(!t->depth){
            if(*p!='{' && *p!='['){
                if(!strncmp(p,"```",3)){p+=2;continue;}
                size_t n=strcspn(p,"[{`");
                if(!n)continue;
                size_t used=strlen(out),room=sizeof live.answer-used;
                if(n>strspn(p," \r\n\t"))copy_text(out+used,n<room?n+1:room,p);
                p+=n-1;
                continue;
            }
            t->len=0;
            t->quoted=t->escape=false;
        }
        if(t->len<sizeof t->json-1)t->json[t->len++]=*p;
        else t->len=sizeof t->json;
        if(t->escape)t->escape=false;
        else if(t->quoted && *p=='\\')t->escape=true;
        else if(*p=='"')t->quoted=!t->quoted;
        else if(!t->quoted){
            if(*p=='{' || *p=='['){
                if(++t->depth>24)t->len=sizeof t->json;
            }else if((*p=='}' || *p==']') && !--t->depth && t->len<sizeof t->json){
                t->json[t->len]=0;
                cJSON *root=cJSON_ParseWithOpts(t->json,NULL,1);
                if(root){
                    surfaces(out,root);
                    cJSON_Delete(root);
                }else if(!strchr(t->json,'"')){
                    append(out,t->json,false);
                }
            }
        }
    }
}

/* EPD spans may put the speaker label and the tool status in separate runs. */
static const char *caption_body(const char *p,bool question)
{
    p+=strspn(p," ");
    const char *label=question?"用户":"AI";
    if(!question && !strncmp(p,"助手",sizeof "助手"-1))label="助手";
    size_t n=strlen(label);
    if(!strncmp(p,label,n)){
        if(p[n]==':')p+=n+1;
        else if(!strncmp(p+n,"：",3))p+=n+3;
    }
    return p+strspn(p," ");
}

static const char *skip_marks(const char *p)
{
    while(*p){
        if(strchr(" .!?",*p))p++;
        else if(!strncmp(p,"…",3) || !strncmp(p,"。",3) ||
                !strncmp(p,"！",3) || !strncmp(p,"？",3))p+=3;
        else break;
    }
    return p;
}

static const char *tool_name(const char *p)
{
    p=skip_spaces(p);
    if(*p!='%')return NULL;
    p=skip_spaces(p+1);
    size_t n=strspn(p,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
    return memchr(p,'_',n) && !*skip_spaces(p+n)?p:NULL;
}

static bool search_status(const char *p)
{
    const char mark[]="正在搜索";
    if(strncmp(p,mark,sizeof mark-1))return false;
    p+=sizeof mark-1;
    if(!strncmp(p,"中",3))p+=3;
    return !*skip_marks(p);
}

/* A transcript may arrive after the final playback event. */
static void set_question(const char *text,enum question_kind kind)
{
    live_kind=kind;
    copy_text(live.question,sizeof live.question,text);
    live.unheard=false;
}

static bool receive_text(struct session *s,enum text_source source,const cJSON *data)
{
    if(!data || (source==QUESTION && s->typed))return false;
    if(source==MODEL && (s->spoken ||
       (s->stream.depth && s->stream.source==SPEECH)))return false;
    struct text_stream *t=source==QUESTION?&s->question:&s->stream;
    if(t->source!=source){
        t->source=source;
        t->depth=0;
    }
    char out[sizeof live.answer]={0};
    const char *text=cJSON_IsString(data)?data->valuestring:"",*p=text;
    bool structured=true;
    if(cJSON_IsArray(data) || cJSON_IsObject(data)){
        t->depth=0;
        surfaces(out,data);
    }else if(!t->depth){
        p+=strspn(p," \r\n\t");
        if(!strncmp(p,"```json",7))p+=7;
        else if(!strncmp(p,"```",3))return false;
        else{
            const char *start=strpbrk(p,"[{");
            bool embedded=start && (strstr(start,"\"updateComponents\"") ||
                strstr(start,"\"createSurface\"") || strstr(start,"\"epd-"));
            const char *next=p+strspn(p,"[{ \r\n\t");
            if(!embedded && ((*p!='{' && *p!='[') || (*next && !strchr("\"}]",*next)))){
                append(out,text,false);
                structured=false;
            }
        }
    }
    if(structured && *p)read_surfaces(t,out,p);
    if(!out[strspn(out," \r\n\t")]){
        /* Keep a lone space between words, but ignore blank subtitle chunks. */
        if(source==QUESTION || strcmp(text," ") || !*live.answer)return false;
        rt_enter_critical();
        append(live.answer," ",false);
        live.revision++;
        rt_exit_critical();
        return true;
    }
    /* A full EPD card can echo both participants in one update. */
    const char *caption=out;
    if(structured && (!strncmp(out,"用户：",sizeof "用户："-1) ||
                      !strncmp(out,"用户:",sizeof "用户:"-1))){
        /* A full history card can repeat earlier questions and answers. */
        char *turn=out;
        for(char *p=out;(p=strstr(p," 用户"))!=NULL;){
            p++;
            if(!strncmp(p,"用户：",sizeof "用户："-1) || !strncmp(p,"用户:",sizeof "用户:"-1))
                turn=p;
        }
        caption=turn;
        char *reply=strstr(turn," 助手：");
        if(!reply)reply=strstr(turn," AI：");
        if(!reply)reply=strstr(turn," 助手:");
        if(!reply)reply=strstr(turn," AI:");
        if(reply){
            *reply=0;
            const char *q=caption_body(turn,true);
            if(source!=QUESTION){
                if(!s->typed && (live_kind==Q_VOICE || live_kind==Q_WEATHER) && *q && !tool_name(q)){
                    rt_enter_critical();
                    set_question(q,Q_TEXT);
                    live.revision++;
                    rt_exit_critical();
                }
                caption=reply+1;
            }
        }
    }
    const char *body=caption_body(caption,source==QUESTION);
    if(!*body)return false;
    const char *tool=tool_name(body);
    if(tool){
        /* Never replace an actual transcript with a tool invocation. */
        const char weather[]="get_device_weather";
        if(source!=QUESTION || strncmp(tool,weather,sizeof weather-1) ||
           *skip_spaces(tool+sizeof weather-1) ||
           (*live.question && live_kind!=Q_VOICE))return false;
        body="天气预报";
    }
    if(source!=QUESTION && search_status(body)){
        if(!*live.answer && !live.searching && live.state==AI_ANSWER){
            live.searching=true;
            live.revision++;
        }
        return false;
    }
    /* Punctuation after a progress message must not replace a model reply. */
    if(source!=QUESTION && !s->spoken && (source==SPEECH || !*live.answer) &&
       !*skip_marks(body))return false;
    rt_enter_critical();
    if(source==QUESTION)set_question(body,tool?Q_WEATHER:Q_TEXT);
    else{
        live.searching=false;
        if(source==SPEECH && !s->spoken){
            live.answer[0]=0;
            s->spoken=true;
        }
        append(live.answer,structured?body:out,structured);
    }
    live.revision++;
    rt_exit_critical();
    return true;
}

static bool has_reply(const struct session *s)
{
    return s->playing || (live.state==AI_ANSWER && *live.answer);
}

static bool event(struct session *s)
{
    cJSON *msg=cJSON_ParseWithOpts((char *)s->packet,NULL,1);
    const char *type=json_text(msg,"type"),*action=json_text(msg,"state");
    const cJSON *data=cJSON_GetObjectItemCaseSensitive(msg,"text");
    if(!data || (cJSON_IsString(data) && !*data->valuestring))
        data=cJSON_GetObjectItemCaseSensitive(msg,"content");
    bool end=!strcmp(type,"error") || !strcmp(type,"goodbye");
    /* Late captions can complete a normal turn, never an aborted one. */
    if(live.stopped && live.state==AI_READY){
        cJSON_Delete(msg);
        return !end;
    }
    bool ok=*type && !end;
    /* A direct follow-up may overtake the previous downlink. A new
     * transcript or TTS start can arrive without an explicit old stop. */
    if(s->draining && !end){
        bool tts=!strcmp(type,"tts");
        if(!strcmp(type,"stt") || (tts && !strcmp(action,"start"))){
            s->draining=false;
            s->late_stop=!tts;
        }
        else{
            if(tts && !strcmp(action,"stop"))s->draining=false;
            cJSON_Delete(msg);
            return true;
        }
    }
    if(!strcmp(type,"goodbye")){
        if(has_reply(s))state(AI_READY);
    }else if(!strcmp(type,"stt"))receive_text(s,QUESTION,data);
    else if(!strcmp(type,"tts")){
        /* An aborted reply can send its empty stop after the next STT.
         * Once the new reply starts, its own stop must always be honored. */
        bool stale=s->late_stop && !strcmp(action,"stop") && !data &&
                   !s->playing && !*live.answer && !live.searching;
        s->late_stop=false;
        if(stale){cJSON_Delete(msg);return true;}
        if(!strcmp(action,"sentence_start"))s->sentence=receive_text(s,SPEECH,data);
        else if(!strcmp(action,"sentence_end")){
            if(!s->sentence)receive_text(s,SPEECH,data);
            s->sentence=false;
        }else if(!strcmp(action,"stop")){
            if(!s->spoken)receive_text(s,SPEECH,data);
            s->stream.depth=0;
            live.unheard=!s->typed && !*live.answer && live_kind==Q_VOICE;
            quiet(s);
            rt_kprintf("[ai] reply text=%d unheard=%d audio_error=%d\n",
                       !!*live.answer,live.unheard,live.play_failed);
            state(AI_READY);
        }else if(!strcmp(action,"start")){
            timeout(REPLY_SECONDS);
            receive_text(s,MODEL,data);
        }
        else if(!*action)receive_text(s,SPEECH,data);
    }else if(!strcmp(type,"llm")){
        receive_text(s,MODEL,data);
    }else if(!strcmp(type,"custom")){
        const cJSON *payload=cJSON_GetObjectItemCaseSensitive(msg,"payload");
        const cJSON *text=cJSON_GetObjectItemCaseSensitive(payload,"text");
        if(!text && !cJSON_GetObjectItemCaseSensitive(payload,"updateComponents"))
            text=cJSON_GetObjectItemCaseSensitive(payload,"message");
        if(text || cJSON_IsObject(payload) || cJSON_IsArray(payload))
            receive_text(s,MODEL,text?text:payload);
    }else if(cJSON_IsArray(msg) || cJSON_GetObjectItemCaseSensitive(msg,"updateComponents") ||
             cJSON_GetObjectItemCaseSensitive(msg,"createSurface")){
        receive_text(s,MODEL,msg);
        ok=true;
    }
    cJSON_Delete(msg);
    return ok;
}

static void turn_stopped(void)
{
    rt_enter_critical();
    interrupt=false;
    live.stopped=true;
    live.unheard=false;
    state(AI_READY);
    rt_exit_critical();
}

static bool abort_reply(struct session *s)
{
    bool speaking=s->playing || s->spoken;
    quiet(s);
    turn_stopped();
    timeout(1);
    int n=snprintf((char *)s->packet,sizeof s->packet,
                   "{\"session_id\":\"%s\",\"type\":\"abort\"}",s->id);
    if(n<=0 || n>=sizeof s->packet || !ws_send(s->ws,1,s->packet,n))return false;
    /* Once playback has started, abort and listen on this same session.
     * The recorder must not wait for the remaining audio to drain. */
    if(speaking && request==VOICE && held){
        s->draining=true;
        return true;
    }
    while(!ai_cancelled() && hub_connected()){
        int ready=ws_poll(s->ws);
        if(ready<0 || (!ready && request!=WAIT))break;
        if(!ready)continue;
        unsigned size;
        int op=ws_receive(s->ws,s->packet,sizeof s->packet,&size);
        if(op==WS_CONTROL || op==2){
            if(request==VOICE)break;
            continue;
        }
        if(op!=1)break;
        cJSON *msg=cJSON_ParseWithOpts((char *)s->packet,NULL,1);
        bool end=!strcmp(json_text(msg,"type"),"tts") && !strcmp(json_text(msg,"state"),"stop");
        cJSON_Delete(msg);
        if(end)return true;
        if(request==VOICE)break;
    }
    return false;
}

static enum ai_state converse(struct session *s)
{
    timeout(15);
    if(!hello(s))return AI_PROTOCOL;
    if(!s->clip)state(AI_READY);
    receiving=true;
    timeout(IDLE_SECONDS);
    while(!cancel && hub_connected()){
        if(interrupt){
            if(live.state==AI_READY)interrupt=false;
            else if(!abort_reply(s))break;
            timeout(IDLE_SECONDS);
        }
        if(ai_cancelled())break;
        /* A tap can end before the microphone yields a frame. There is no
         * new transcript to delimit the aborted reply. Reopen on demand. */
        if(s->draining && live.state==AI_READY && request!=VOICE)return AI_READY;
        if(s->clip || (live.state==AI_READY && request!=WAIT)){
            rt_enter_critical();
            bool voice=s->clip || request==VOICE;
            bool send=s->clip || request==TEXT || (voice && held);
            request=WAIT;
            if(send){
                state(voice && !s->clip?AI_RECORD:AI_ANSWER);
                /* Keep the previous turn for a failed send, but never place
                 * it back on screen during a real-time replay after reconnect. */
                live.sending_voice=s->clip!=NULL;
            }
            rt_exit_critical();
            if(!send){timeout(IDLE_SECONDS);continue;}
            timeout(REPLY_SECONDS);
            enum ai_state next=voice?send_voice(s):
                send_listen(s,"detect",prompt)?AI_ANSWER:AI_LINK;
            if(next!=AI_ANSWER && next!=AI_READY){
                /* The visible answer still belongs to the previous turn. */
                receiving=false;
                return next;
            }
            /* Clear the previous turn only after a real question has been sent. */
            if(next==AI_ANSWER){
                s->spoken=s->sentence=s->late_stop=false;
                s->typed=!voice;
                live.stopped=live.play_failed=false;
                s->stream.depth=s->question.depth=0;
                rt_enter_critical();
                set_question(voice?voice_question:prompt,voice?Q_VOICE:Q_TEXT);
                live.answer[0]=0;
                if(!voice)ai_edit[0]=0;
                rt_exit_critical();
            }
            state(next);
            timeout(next==AI_READY?IDLE_SECONDS:voice?RECOGNIZE_SECONDS:REPLY_SECONDS);
        }
        int ready=ws_poll(s->ws);
        if(ready<0)break;
        /* Drop buffered speech on mute, even between server packets. */
        if(s->playing && !volume){
            quiet(s);
            state(AI_ANSWER);
        }
        if(!ready || interrupt)continue;
        unsigned n;
        int op=ws_receive(s->ws,s->packet,sizeof s->packet,&n);
        if(op==WS_CONTROL || (interrupt && op>0))continue;
        if(op==1){
            unsigned revision=live.revision;
            if(!event(s))return AI_PROTOCOL;
            if(revision!=live.revision)timeout(live.state==AI_READY?IDLE_SECONDS:REPLY_SECONDS);
        }else if(op==2){
            if(s->draining || live.state==AI_READY)continue;
            if(!live.play_failed && !speak(s,n)){
                if(cancel || interrupt)continue;
                /* Keep receiving subtitles. Retry playback on the next turn. */
                live.play_failed=true;
                quiet(s);
                state(AI_ANSWER);
            }
            timeout(REPLY_SECONDS);
        }else break;
    }
    return AI_LINK;
}

/* After an idle disconnect or a cut-off reply, start the microphone before
 * reconnecting. The clip is bounded to the same 15 seconds as live capture. */
static enum ai_state open_session(struct session *s)
{
    rt_enter_critical();
    bool capture=request==VOICE && held;
    if(capture){
        state(AI_RECORD);
        request=WAIT;
    }
    rt_exit_critical();
    if(capture){
        s->clip=rt_malloc(VOICE_FRAMES*sizeof *s->clip);
        if(!s->clip)return AI_MEMORY;
        enum ai_state result=record(s);
        if(result!=AI_ANSWER)return result;
        state(AI_CONNECT);
        timeout(25);
    }
    while((s->clip || request!=WAIT) && !ai_cancelled() && !hub_connected())rt_thread_mdelay(100);
    if(ai_cancelled())return AI_LINK;
    rt_tick_t start=rt_tick_get();
    enum ai_state result=connect_chat(s);
    if(!ai_cancelled())rt_kprintf("[ai] connect state=%d ms=%u\n",result,HUB_ELAPSED_MS(start));
    return result==AI_READY?converse(s):result;
}

static void run_ai(void *arg)
{
    enum ai_state result=AI_IDLE;
    while(!cancel){
        timeout(25);
        struct session *s=rt_calloc(1,sizeof *s);
        if(!s){rt_kprintf("[ai] no session memory\n");result=AI_MEMORY;break;}
        result=open_session(s);
        bool expired=ai_cancelled();
        bool waiting=receiving && live.state==AI_ANSWER;
        bool timed_out=expired && waiting && !*live.answer && !interrupt;
        bool unheard=timed_out && !s->typed && live_kind==Q_VOICE;
        bool idle=timed_out || result==AI_READY || (receiving && (live.state==AI_READY ||
                  (has_reply(s) && (expired || result==AI_LINK))));
        quiet(s);
        ws_close(s->ws);
        if(s->clip)rt_free(s->clip);
        rt_free(s);
        receiving=false;
        if(cancel)break;
        if(interrupt){
            turn_stopped();
            idle=true;
        }else if(unheard)live.unheard=true;
        if(!idle){
            if(!hub_connected())result=AI_OFFLINE;
            else if(expired)result=AI_LINK;
            rt_kprintf("[ai] stage=%d result=%d timeout=%d\n",live.state,result,expired);
            break;
        }
        /* Idle channels may expire on either end. Reopen only for the next turn. */
        if(timed_out)rt_kprintf("[ai] reply timeout unheard=%d\n",unheard);
        state(timed_out && !unheard?AI_TIMEOUT:AI_READY);
        while(!cancel && request==WAIT)rt_thread_mdelay(40);
        if(!cancel)state(AI_CONNECT);
    }
    rt_enter_critical();
    state(cancel?AI_IDLE:result);
    worker=NULL;
    rt_exit_critical();
}

void ai_start(void)
{
    if(worker)return;
    cancel=held=interrupt=false;
    request=WAIT;
    if(live.state==AI_IDLE){
        live_kind=Q_TEXT;
        live.question[0]=live.answer[0]=0;
        live.stopped=live.unheard=live.play_failed=false;
    }
    state(AI_CONNECT);
    worker=rt_thread_create("ai",run_ai,NULL,98304,18,10);
    if(!worker || rt_thread_startup(worker)!=RT_EOK){
        if(worker)rt_thread_delete(worker);
        rt_kprintf("[ai] worker unavailable\n");
        worker=NULL;
        state(AI_MEMORY);
    }
}

void ai_keys(uint32_t keys,unsigned percent)
{
    volume=percent;
    if(held && !(keys&MD_KEY_A)){
        md_mic_release();
        held=false;
    }
}
