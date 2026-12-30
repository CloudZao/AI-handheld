/* SPDX-License-Identifier: GPL-3.0-or-later */
static void draw_qr(const char *link,int x,int y,int width)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(5)],tmp[sizeof qr];
    if(!qrcodegen_encodeText(link,tmp,qr,qrcodegen_Ecc_MEDIUM,1,5,qrcodegen_Mask_AUTO,true))return;
    int n=qrcodegen_getSize(qr),scale=width/(n+8),off=(width-n*scale)/2;
    box(x,y,width,width,10,0xffff);
    for(int j=0;j<n;j++)for(int i=0;i<n;i++)
        if(qrcodegen_getModule(qr,i,j))box(x+off+i*scale,y+off+j*scale,scale,scale,0,0);
}

static void network_view(void)
{
    struct transfer t;
    hub_header(&t_hub_wifi);
    if(hub.net_wait){
        hub_footer(false,NULL);
        centered(&t_hub_netwait,320,220,ICE);
        return;
    }
    bool busy=transfer_snapshot(&t);
    hub_footer(false,!busy && wifi_can_retry(t.state)?&t_hub_retry:NULL);
    if(t.state!=U_READY && t.state!=U_SAVED){
        char line[32];
        bool retry=busy && wifi_retryable(t.state);
        if(t.attempt && hub.ssid[0]){
            int width=text_width(hub.ssid);
            ui_label(320-(width<436?width:436)/2,145,hub.ssid,MINT,18,436);
        }
        const struct label *message=retry && t.state==U_AUTH_FAIL?&t_auth_retry:wifi_message(t.state);
        centered(message,320,retry?195:210,busy && !retry?ICE:HONEY);
        if(retry)centered(&t_hub_rejoining,320,234,ICE);
        attempts_view(t.attempt,busy?0:t.code);
        if(t.ip_check && (t.state==U_DHCP || t.state==U_DHCP_FAIL)){
            snprintf(line,sizeof line,"%u / %u",t.ip_check,HUB_IP_CHECKS);
            status_value(&t_hub_ip_check,line,315);
        }
        if(busy){
            snprintf(line,sizeof line,"%u s",t.seconds);
            status_value(&t_hub_elapsed,line,t.ip_check?353:t.attempt?315:268);
        }
        return;
    }
    char link[96];
    centered(&t_hub_apguide,320,101,ICE);
    snprintf(link,sizeof link,"WIFI:T:WPA;S:%s;P:%s;;",t.hotspot,t.pass);
    draw_qr(link,76,125,190);
    ui_text(171-text_width(t.hotspot)/2,335,t.hotspot,MINT);
    label(&t_hub_pw,87,364,DIM);
    ui_text(139,364,t.pass,ICE);
    snprintf(link,sizeof link,"%s#%s",t.url,t.pin);
    draw_qr(link,375,125,190);
    ui_text(470-text_width(t.url)/2,335,t.url,MINT);
    label(&t_hub_pin,399,364,DIM);
    ui_text(467,364,t.pin,ICE);
    if(t.state==U_SAVED)centered(&t_hub_netok,320,395,HONEY);
}

static void wifi_settings_view(void)
{
    char line[48];
    hub_header(&t_hub_settings);
    menu_option(0,&t_hub_switchwifi,hub_wifi_enabled()?"ON":"OFF");
    menu_option(1,&t_hub_scan,"Wi-Fi");
    menu_option(2,&t_hub_phone,"AP");
    snprintf(line,sizeof line,"%u / 10",hub_saved_count());
    menu_option(3,&t_hub_known,line);
    if(hub.fav_error)label(&t_hub_writefail,220,43,HONEY);
    else if(hub_connected())label(&t_hub_connected,290,43,MINT);
    else if(hub_wifi_enabled())label(&t_hub_disconnected,290,43,DIM);
    if(hub_wifi_enabled()){
        enum transfer_state error=hub_wifi_error();
        const struct label *why=hub_connected()?clock_failure():error!=U_IDLE?wifi_message(error):NULL;
        if(why)centered(why,320,378,HONEY);
    }
    hub_footer(true,hub.item?&t_hub_enter:&t_hub_switch);
}

static void wifi_off_view(void)
{
    hub_header(&t_hub_settings);
    centered(hub.fav_error?&t_hub_writefail:&t_hub_turnon,320,226,HONEY);
    hub_footer(false,hub.fav_error?&t_hub_retry:&t_hub_ready);
}

static void wifi_forget_view(void)
{
    hub_header(&t_hub_known_title);
    centered(&t_hub_confirmwifi,320,188,HONEY);
    int width=text_width(hub.ssid);
    hub_label(320-width/2,259,hub.ssid,ICE,width);
    hub_footer(false,&t_hub_forget);
}

static void wifi_list_view(void)
{
    char line[48];
    bool saved=hub.page==HUB_SAVED;
    unsigned count=saved?hub_saved_count():network_count;
    hub_header(saved?&t_hub_known_title:&t_hub_wifi);
    if(hub.fav_error)label(&t_hub_writefail,300,43,HONEY);
    if(!count)centered(saved?&t_hub_none_saved:&t_hub_nonet,320,225,HONEY);
    unsigned first=menu_first(count,620);
    for(unsigned i=first;i<count && i<first+MENU_ROWS;i++){
        const char *name=saved?hub_saved_name(i):networks[i];
        bool focus=hub.item==i;
        int cy=menu_row(i-first,28,584,focus);
        uint16_t color=focus?ICE:DIM;
        snprintf(line,sizeof line,"%02u",i+1);
        ui_text(56,cy,line,color);
        hub_label(108,cy,name,color,395);
        if(hub_connected() && hub_current(name))label(&t_hub_connected,515,cy,MINT);
        else if(!saved && hub_saved_index(name)>=0)label(&t_hub_saved,515,cy,color);
    }
    if(!saved){
        const struct footer_item keys[]={{NULL,&t_hub_select},{&t_x,&t_hub_again},
            {&t_b,&t_back},{&t_a,&t_hub_enter}};
        if(count)draw_footer(keys,4);
        else draw_footer(keys+1,2);
    }else if(!count)hub_footer(false,NULL);
    else{
        const struct footer_item keys[]={{NULL,&t_hub_select},{&t_x,&t_hub_forget},
            {&t_y,&t_hub_rekey},{&t_b,&t_back},{&t_a,&t_hub_conn}};
        draw_footer(keys,5);
    }
}
