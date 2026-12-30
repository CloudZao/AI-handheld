/* SPDX-License-Identifier: GPL-3.0-or-later */
static void ai_view(void)
{
    static const char *const status[][2]={
        [AI_IDLE]={"会话已结束","Session ended"},
        [AI_CONNECT]={"正在连接助手","Connecting"},
        [AI_READY]={"可以提问","Ready"},
        [AI_RECORD]={"正在录音，松开发送","Release A to send"},
        [AI_ANSWER]={"正在等待回复","Waiting for reply"},
        [AI_SPEAK]={"正在播报","Speaking"},
        [AI_BIND]={"请先绑定设备","Link device first"},
        [AI_OFFLINE]={"无线网络未连接","Wi-Fi offline"},
        [AI_CLOCK]={"等待网络校时","Syncing time"},
        [AI_CONFIG]={"未获取到对话配置","No AI settings"},
        [AI_LINK]={"连接失败或已断开","Disconnected"},
        [AI_PROTOCOL]={"对话服务响应异常","Invalid AI response"},
        [AI_TIMEOUT]={"等待回复超时","Reply timed out"},
        [AI_AUDIO]={"录音或播放失败","Audio failed"},
        [AI_MEMORY]={"内存不足","Out of memory"}
    };
    hub_header(&t_ai_title);
    enum ai_state state=chat.state;
    const char *status_text=state==AI_BIND && !HAS_PROFILE?tr("绑定未配置","Linking disabled"):
        chat.sending_voice?tr("正在发送","Sending"):
        state==AI_ANSWER && chat.play_failed?tr("播放失败，转为文字","Text only"):
        state==AI_ANSWER && *chat.answer?tr("正在回复","Replying"):status[state][hub_english()];
    hub_message(status_text,320,43,state>=AI_BIND?HONEY:MINT);
    menu_card(28,94,584,54,false);
    const char *title=chat.sending_voice?tr("语音提问","Voice question"):
        state==AI_RECORD?tr("请说出你的问题","Ask your question"):
        state==AI_READY?tr("按住 A 说话，按 X 输入文字","Hold A to talk or press X to type"):tr("AI 助手","AI chat");
    unsigned pages=ai_pages(),page=hub.ai_line<pages?hub.ai_line:0;
    char line[HUB_LINE_BYTES(AI_WIDTH)];
    int width=AI_WIDTH;
    if(pages>1){
        snprintf(line,sizeof line,"%u / %u",page+1,pages);
        int x=592-text_width(line);
        ui_text(x,121,line,MINT);
        width=x-60;
    }
    ui_label(48,121,*chat.question?chat.question:title,ICE,18,width);
    menu_card(28,160,584,240,false);
    const char *p=chat.answer;
    for(unsigned i=0;*p && i<(page+1)*AI_ROWS;i++){
        int n=hub_take(p,line,sizeof line,AI_WIDTH);
        if(i>=page*AI_ROWS)ui_text(48,186+26*(i%AI_ROWS),line,ICE);
        p+=n?n:1;
    }
    if(!*chat.answer){
        const char *hint=chat.sending_voice?tr("正在发送语音","Sending your recording"):
            state==AI_READY && chat.stopped?tr("已停止，可以继续提问","Stopped. Ask another question."):
            state==AI_READY && chat.play_failed?tr("播放失败，未收到文字回复","Playback failed. No text reply received."):
            state==AI_READY && chat.unheard?tr("未收到语音转写，请按住 A 重试","No speech detected. Hold A to try again."):
            state==AI_READY?(*chat.question?tr("本次未收到文字回复","No text reply received"):tr("你好，想聊点什么？","Hi! What would you like to ask?")):
            chat.searching?tr("正在搜索","Searching"):state==AI_RECORD?tr("最长录音 15 秒","Record for up to 15 seconds"):
            state==AI_ANSWER?tr("正在等待助手回复","Waiting for a reply"):
            state==AI_SPEAK?tr("正在播报，等待字幕","Speaking. Waiting for captions."):
            state==AI_BIND?(HAS_PROFILE?tr("请先绑定设备","Link your device first"):
                             tr("设备绑定未配置","Device linking not configured")):
            state==AI_OFFLINE?tr("请到网络设置连接无线网络","Connect to Wi-Fi in Network settings"):state==AI_CONNECT?tr("正在建立会话","Starting chat"):
            state==AI_TIMEOUT?tr("本次提问未收到回复","No reply received"):tr("暂时无法对话","Chat unavailable");
        hub_message(hint,320,280,DIM);
    }
    struct footer_item keys[4];
    int n=0;
    if(pages>1)keys[n++]=(struct footer_item){NULL,&t_ai_scroll};
    bool replying=ai_replying(state);
    if(ai_can_ask(state)){
        keys[n++]=(struct footer_item){&t_x,&t_ai_type};
        keys[n++]=(struct footer_item){&t_a,&t_ai_talk};
    }else if((state==AI_BIND && HAS_PROFILE) || state>=AI_OFFLINE || state==AI_IDLE)
        keys[n++]=(struct footer_item){&t_a,state==AI_BIND?&t_ai_bind:&t_hub_retry};
    keys[n++]=(struct footer_item){&t_b,replying || state==AI_RECORD?&t_ai_stop:&t_back};
    draw_footer(keys,n);
}
