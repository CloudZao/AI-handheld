/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The first two hardware rows have two columns. All other rows span the card. */
static void profile_field(int row,int col,const struct label *name,
                          const char *value,const struct label *text)
{
    int cy=263+row*40,right=col==1?298:590;
    label(name,col==2?342:50,cy,DIM);
    if(value)ui_text(right-text_width(value),cy,value,ICE);
    else{
        if(!text)text=&t_unread;
        label(text,right-label_width(text),cy,text==&t_unavailable?HONEY:ICE);
    }
}

static void profile_capacity(int col,const struct label *name,unsigned mib)
{
    char text[16];
    snprintf(text,sizeof text,"%u MiB",mib);
    profile_field(1,col,name,mib?text:NULL,NULL);
}

static void profile_avatar(int cx,int cy,const uint16_t *pixels)
{
    const int r=AVATAR/2;
    box(cx-r-4,cy-r-4,AVATAR+8,AVATAR+8,r+4,LINE);
    box(cx-r-2,cy-r-2,AVATAR+4,AVATAR+4,r+2,INK);
    if(!pixels){
        centered(&t_cloudzao,cx,cy,MINT);
        return;
    }
    /* Match the half-pixel center used by the two circular borders. */
    for(int y=0;y<AVATAR;y++){
        int dy=corner(y,AVATAR,r);
        for(int x=0;x<AVATAR;x++){
            int alpha=circle_alpha(corner(x,AVATAR,r),dy,2*r);
            blend_pixel(cx-r+x,cy-r+y,pixels[y*AVATAR+x],alpha);
        }
    }
}

static void profile_view(void)
{
    struct hub_device device;
    char mac[18],ip[16];
    bool binding=hub.item==0;
    hub_device_info(&device);
    hub_header(&t_profile);
    profile_avatar(116,130,hub_avatar);
    centered(&t_device_name,116,191,ICE);
    for(int i=HAS_PROFILE?0:1;i<2;i++){
        bool focus=hub.item==i;
        int y=ROW_TOP+(HAS_PROFILE?i*ROW_STEP:ROW_STEP/2);
        menu_card(208,y,404,ROW_HEIGHT,focus);
        int cy=y+ROW_HEIGHT/2;
        label(i?&t_firmware:&t_binding,232,cy,focus?ICE:DIM);
        if(i)ui_text(550-text_width("v" HUB_VERSION),cy,"v" HUB_VERSION,focus?MINT:ICE);
        else{
            const struct label *state=account.error?&t_account_error:!account.known?
                &t_unavailable:account.bound?&t_linked:&t_unlinked;
            label(state,550-label_width(state),cy,account.bound?MINT:DIM);
        }
        ui_text(572,cy,">",focus?MINT:DIM);
    }
    label(!hub.pane?&t_hardware:binding?&t_bind_info:&t_version_info,30,224,MINT);
    menu_card(28,243,584,162,false);
    for(int i=1;i<4;i++)strip(48,243+40*i,544,LINE);
    if(!hub.pane){
        box(320,255,1,56,0,LINE);
        profile_field(0,1,&t_chip,device.chip,NULL);
        profile_field(0,2,&t_cores,NULL,&t_single_core);
        profile_capacity(1,&t_flash,device.flash_mib);
        profile_capacity(2,&t_ram,device.ram_mib);
        profile_field(2,0,&t_mac,hub_station_mac(mac)?mac:NULL,NULL);
        profile_field(3,0,&t_build,device.build,NULL);
    }else if(binding){
        bool online=hub_station_ip(ip);
        if(account.bound && account.avatar_status){
            const char *status=diagnostic(account.avatar_status);
            hub_label(590-text_width(status),224,status,HONEY,390);
        }
        profile_field(0,0,&t_net_state,NULL,online?&t_hub_connected:
                      hub_wifi_enabled()?&t_hub_disconnected:&t_wifi_disabled);
        profile_field(1,0,&t_ip,online?ip:NULL,NULL);
        profile_field(2,0,&t_mac,hub_station_mac(mac)?mac:NULL,NULL);
        if(account.bound && account.nickname[0]){
            int width=text_width(account.nickname);
            label(&t_player_name,50,383,DIM);
            hub_label(590-(width>390?390:width),383,account.nickname,ICE,390);
        }else if(account.bound)profile_field(3,0,&t_player_name,NULL,&t_unavailable);
        else profile_field(3,0,&t_code,online && account.code[0]?account.code:NULL,&t_unavailable);
    }else{
        profile_field(0,0,&t_os,device.system,NULL);
        profile_field(1,0,&t_runtime,device.runtime,NULL);
        profile_field(2,0,&t_board,device.board,NULL);
        profile_field(3,0,&t_sd_update,"/ota.cpio",NULL);
    }
    if(hub.pane && !binding && HAS_ONLINE_OTA){
        const struct footer_item keys[]={{&t_b,&t_back},{&t_x,&t_online_ota},{&t_a,&t_sd_update}};
        draw_footer(keys,3);
    }else if(hub.pane)hub_footer(false,binding?&t_hub_refresh:&t_sd_update);
    else hub_footer(HAS_PROFILE,&t_hub_detail);
}
