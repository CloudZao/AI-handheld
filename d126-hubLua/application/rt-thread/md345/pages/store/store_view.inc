/* SPDX-License-Identifier: GPL-3.0-or-later */
static void store_title(int x,int cy,const char *title,uint16_t color,int limit,bool focus)
{
    int shift=0;
    if(focus && hub.title_shift){
        int travel=text_width(title)-limit;
        if(travel>0)shift=hub.title_shift<(unsigned)travel?(int)hub.title_shift:travel;
    }
    ui_label_window(x,cy,title,color,18,limit,shift);
}

static void store_cover_tile(const uint16_t *src,int x,int y,int w,int h)
{
    int r=10;
    for(int j=0;j<h;j++){
        int dy=corner(j,h,r);
        int sy=116*j/h;
        for(int i=0;i<w;i++){
            uint16_t c=src?src[sy*216+i*216/w]:0x22aa;
            int fade=j*26/h;
            int dx=dy?corner(i,w,r):0;
            blend_pixel(x+i,y+j,mix(c,RGB(0x06171b),fade),dx?circle_alpha(dx,dy,2*r):32);
        }
    }
}

static const char *shop_category(const char *key)
{
    static const struct { const char *key, *zh, *en; } categories[]={
        {"","全部","All"}, {"puzzle","益智","Puzzle"}, {"arcade","街机","Arcade"},
        {"casual","休闲","Casual"}, {"strategy","策略","Strategy"}, {"sim","模拟","Simulation"},
        {"racing","竞速","Racing"}, {"action","动作","Action"}, {"adventure","冒险","Adventure"},
        {"sports","体育","Sports"}, {"rpg","角色扮演","RPG"}, {"music","音乐","Music"},
        {"shooting","射击","Shooter"}, {"other","其他","Other"}
    };
    for(unsigned i=0;i<sizeof categories/sizeof categories[0];i++)
        if(!strcmp(key,categories[i].key))return tr(categories[i].zh,categories[i].en);
    return key;
}

static void shop_filter_view(void)
{
    hub_header(&t_shop_filter);
    const char *labels[]={tr("游戏类型","Genre"),tr("安装状态","Installation"),
                          tr("排序方式","Sort by"),tr("重置筛选","Reset filters")};
    const char *values[]={
        shop_category(hub.shop_genre?store_genre(&store,hub.shop_genre-1):""),
        hub.shop_installed==1?tr("未安装","Not installed"):hub.shop_installed==2?
            tr("已安装","Installed"):tr("全部","All"),
        hub.shop_popular?tr("下载量从高到低","Most downloads"):tr("默认顺序","Store order")
    };
    for(unsigned i=0;i<4;i++){
        bool focus=hub.item==i;
        int cy=menu_row(i,28,584,focus);
        hub_label(56,cy,labels[i],focus?ICE:DIM,244);
        if(i==3)continue;
        int width=text_width(values[i]);
        if(width>196)width=196;
        uint16_t color=focus?MINT:DIM;
        hub_label(541-width,cy,values[i],color,196);
        hub_label(512-width,cy,"<",color,24);
        hub_label(565,cy,">",color,20);
    }
    hub_message(tr("上下选择，左右调整","Up/down to select, left/right to change"),320,382,DIM);
    const struct footer_item items[]={{NULL,&t_shop_change},{&t_b,&t_back},{&t_a,hub.item==3?&t_shop_reset:&t_confirm}};
    draw_footer(items,3);
}

static void shop_footer(const struct label *action,bool installed)
{
    struct footer_item hints[5];
    int n=0;
    hints[n++]=(struct footer_item){&t_y,&t_find};
    hints[n++]=(struct footer_item){&t_r2,&t_shop_refine};
    if(store.notice!=LIST_COMPLETE)hints[n++]=(struct footer_item){&t_x,&t_hub_refresh};
    else if(installed)hints[n++]=(struct footer_item){&t_x,&t_shop_again};
    hints[n++]=(struct footer_item){&t_b,!hub.pane && store_filtered()?&t_clear:&t_back};
    if(action)hints[n++]=(struct footer_item){&t_a,action};
    draw_footer(hints,n);
}

static void shop_status(const struct md_ui *ui)
{
    if(ui->notice==NOTICE_LOAD){
        if(*cart_problem())hub_message(diagnostic(cart_problem()),320,43,HONEY);
        else centered(&t_error,320,43,HONEY);
    }else if(store.notice!=LIST_COMPLETE){
        hub_message(store.notice==LIST_OVERSIZE?tr("商店数据过大","Catalog too large"):
                      tr("仅加载部分游戏","Partial list"),320,43,HONEY);
    }else if(store_reading())hub_message(tr("正在加载更多","Loading more"),320,43,MINT);
    else if(store_filtered()){
        char count[96];
        const char *what=*shop.query?shop.query:*shop.genre?shop_category(shop.genre):
            shop.installed==1?tr("未安装","Not installed"):shop.installed==2?
            tr("已安装","Installed"):tr("下载排行","Top downloads");
        snprintf(count,sizeof count,"%s (%u)",what,store.count);
        if(text_width(count)>238)snprintf(count,sizeof count,tr("匹配 %u 款","%u matches"),store.count);
        hub_message(count,320,43,MINT);
    }
}

static void shop_start_view(void)
{
    hub_header(&t_hub_store);
    centered(&t_game_loading,320,229,ICE);
    hub_footer(false,NULL);
}

static void shop_replace_view(void)
{
    hub_header(&t_hub_store);
    centered(&t_hub_store_reask,320,130,HONEY);
    const char *dir=strrchr(hub.replace_path,'/');
    char path[80];
    snprintf(path,sizeof path,"/Games/%s",dir?dir+1:"");
    hub_message(path,320,181,MINT);
    hub_label(53,250,tr("原游戏","Current game"),DIM,148);
    hub_label(210,250,*hub.replace_title?hub.replace_title:tr("未收录到游戏库","Not in library"),ICE,377);
    hub_label(53,304,tr("新游戏","New game"),DIM,148);
    if(hub.item<store.count)hub_label(210,304,store_at(hub.item)->title,ICE,377);
    hub_message(tr("存档标识相同的游戏会共用进度","Games with the same save ID share progress."),320,371,HONEY);
    hub_footer(false,&t_confirm);
}

static void shop_cancel_view(void)
{
    hub_header(&t_hub_store);
    download_cancel_view();
}

static void shop_catalog_view(void)
{
    char line[48];
    unsigned first=menu_first(store.count,278);
    int extra=hub_store_inset(store.count);
    const struct store_entry *g=store_at(hub.item<store.count?hub.item:0);
    const char *local=store_dl==DL_WORK?NULL:store_local_name(hub.item);
    /* Titles only affect the hint. The directory always requires consent. */
    bool same=store_same_game(g,local);
    const struct label *status=same?&t_hub_store_have:&t_hub_store_folder;
    const struct label *action=!local?&t_hub_store_down:same?&t_play:&t_hub_store_replace;
    const uint16_t *cover=store_cover_px(hub.item);
    const char *s=store_intro(g);
    if(hub.intro_offset<=strlen(s))s+=hub.intro_offset;
    unsigned intro_rows=store_dl==DL_WORK?1:STORE_INTRO_ROWS;
    box(28,83,248,328,14,hub.pane?LINE:MINT);
    box(30,85,244,324,12,RGB(0x172e31));
    box(284,83,328,328,14,hub.pane?MINT:LINE);
    box(286,85,324,324,12,RGB(0x172e31));
    for(unsigned i=first;i<store.count && i<first+MENU_ROWS;i++){
        bool focus=hub.item==i;
        int cy=menu_row(i-first,36,232,focus);
        snprintf(line,sizeof line,"%02u",i+1);
        hub_label(46,cy,line,focus?ICE:DIM,36+extra);
        store_title(88+extra,cy,store_at(i)->title,focus?ICE:DIM,STORE_LIST_W-extra,focus);
    }
    store_cover_tile(cover,298,100,300,161);
    if(!cover && store_reading())hub_message(tr("正在加载封面","Loading cover"),448,180,DIM);
    store_title(296,276,g->title,ICE,STORE_INTRO_W,true);
    hub_label(296,298,g->author,DIM,300);
    for(int line_i=0;line_i<(int)intro_rows && *s;line_i++){
        char chunk[HUB_LINE_BYTES(STORE_INTRO_W)];
        int n=hub_intro_take(s,chunk,sizeof chunk);
        s+=n?n:1;
        hub_label(296,322+line_i*22,chunk,DIM,STORE_INTRO_W);
    }
    if(store_dl!=DL_WORK){
        for(int i=0;i<4;i++){
            if(hub.intro_line)strip(602-i,317+i,1+2*i,hub.pane?MINT:DIM);
            if(*s)strip(602-i,370-i,1+2*i,hub.pane?MINT:DIM);
        }
    }
    if(store_dl==DL_WORK){
        char speed[16];
        centered(&t_hub_store_dling,448,348,HONEY);
        if(store_total)
            snprintf(line,sizeof line,"%u%%  %u/%u KB",
                store_percent,(store_got+1023)/1024,(store_total+1023)/1024);
        else
            snprintf(line,sizeof line,"%u KB",(store_got+1023)/1024);
        if(store_speed<1024)snprintf(speed,sizeof speed,"%u B/s",store_speed);
        else snprintf(speed,sizeof speed,"%u KB/s",store_speed/1024);
        int speed_w=text_width(speed);
        if(text_width(line)+12+speed_w>STORE_INTRO_W)
            snprintf(line,sizeof line,"%u%%  %u KB",store_percent,(store_got+1023)/1024);
        if(text_width(line)+12+speed_w>STORE_INTRO_W)
            snprintf(line,sizeof line,"%u%%",store_percent);
        hub_label(296,372,line,MINT,STORE_INTRO_W-speed_w);
        hub_label(596-speed_w,372,speed,MINT,speed_w);
        box(300,392,296,8,3,LINE);
        if(store_percent)box(300,392,296*store_percent/100,8,2,MINT);
    }else if(store_dl==DL_OK)centered(&t_hub_store_ok,448,388,MINT);
    else if(store_dl==DL_CARD)centered(card_error(),448,388,HONEY);
    else if(store_dl==DL_FULL){
        if(store_missing)snprintf(line,sizeof line,tr("存储卡还需约 %u KB","Need %u KB more"),store_missing);
        hub_message(store_missing?line:tr("存储卡空间不足","SD card full"),448,388,HONEY);
    }else if(store_dl==DL_RANGE)hub_message(tr("单个文件过大","File too large"),448,388,HONEY);
    else if(store_dl==DL_HASH)hub_message(tr("游戏包校验失败","Game checksum failed"),448,388,HONEY);
    else if(store_dl==DL_FORMAT)hub_message(tr("游戏包格式错误","Invalid game package"),448,388,HONEY);
    else if(store_dl==DL_EXTRA)centered(&t_extra_files,448,388,HONEY);
    else if(store_dl==DL_POWER)hub_message(tr("电量过低，请连接充电器","Low battery. Plug in."),448,388,HONEY);
    else if(store_dl==DL_CONFLICT)hub_message(tr("同名目录已存在，请重新确认","Folder exists. Confirm again."),448,388,HONEY);
    else if(store_dl==DL_RESCAN)hub_message(tr("已安装，请重新扫描游戏库","Installed. Rescan games."),448,388,HONEY);
    else if(store_dl==DL_BACKUP)hub_message(tr("请检查 Games/.CZLOLD 备份","Check Games/.CZLOLD"),448,388,HONEY);
    else if(store_dl==DL_STORAGE)hub_message(tr("请检查存储卡及剩余空间","Check SD card and space"),448,388,HONEY);
    else if(store_dl==DL_FAIL)centered(&t_hub_store_dfail,448,388,HONEY);
    else{
        snprintf(line,sizeof line,"%u KB",(g->size+1023)/1024);
        int kw=hub_label(296,388,line,MINT,STORE_INTRO_W-(local?16+label_width(status):0));
        if(local)label(status,296+kw+16,388,MINT);
    }
    if(store_dl==DL_WORK){
        const struct footer_item items[]={{&t_b,&t_hub_store_cancel}};
        draw_footer(items,1);
    }else shop_footer(action,same);
}

static void shop_view(const struct md_ui *ui)
{
    char line[48];
    hub_header(&t_hub_store);
    shop_status(ui);
    if(store_state==STORE_LOADING || store_state==STORE_IDLE){
        centered(&t_hub_store_wait,320,220,ICE);
        if(store_state==STORE_LOADING)attempts_view(store_attempt,0);
    }else if(store_state==STORE_POWER){
        hub_message(tr("电量过低，请连接充电器","Low battery. Plug in."),320,229,HONEY);
    }else if(store_state==STORE_OFFLINE){
        centered(&t_hub_store_neednet,320,210,HONEY);
        enum transfer_state error=hub_wifi_error();
        centered(error==U_IDLE?&t_hub_offline:wifi_message(error),320,258,DIM);
    }else if(store_state==STORE_CLOCK){
        const struct label *why=clock_failure();
        centered(why?why:&t_hub_store_clock,320,229,why?HONEY:ICE);
    }else if(store_state==STORE_ERROR || store_state==STORE_LIMIT){
        static const char *const why[][2]={
            [CATALOG_NETWORK]={"与商店服务器通信失败","Could not reach the store"},
            [CATALOG_DNS]={"无法解析商店服务器地址","Store DNS lookup failed"},
            [CATALOG_TLS]={"安全连接失败，请检查时间和网络","TLS failed. Check time and network."},
            [CATALOG_HTTP]={"商店服务器返回异常状态","Store returned an error"},
            [CATALOG_DATA]={"商店列表格式异常","Invalid store list"},
            [CATALOG_MEMORY]={"系统资源不足，请稍后重试","Low memory. Try again later."}
        };
        if(store_state==STORE_LIMIT)centered(&t_hub_store_limit,320,229,HONEY);
        else{
            centered(&t_hub_store_fail,320,178,HONEY);
            const char *message=why[store_error][hub_english()];
            if(store_error==CATALOG_HTTP && store.http_status>=300 && store.http_status<600){
                snprintf(line,sizeof line,"%s (HTTP %d)",store.http_status>=500?
                         tr("商店暂不可用","Store down"):tr("商店请求失败","Store error"),store.http_status);
                message=line;
            }
            hub_message(message,320,228,ICE);
            attempts_view(store_attempt,0);
        }
    }else if(!store.count){
        if(store.total || store_filtered() || store_reading()){
            if(store_reading())centered(&t_hub_store_wait,320,220,ICE);
            else hub_message(tr("没有匹配的游戏","No matching games"),320,229,ICE);
            shop_footer(NULL,false);
            return;
        }
        centered(&t_hub_store_empty,320,229,ICE);
    }else{
        shop_catalog_view();
        return;
    }
    hub_footer(false,hub_store_refreshable()?&t_hub_refresh:NULL);
}
