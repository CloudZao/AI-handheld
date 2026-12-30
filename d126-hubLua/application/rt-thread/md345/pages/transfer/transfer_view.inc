/* SPDX-License-Identifier: GPL-3.0-or-later */
static void transfer_view(void)
{
    hub_header(&t_hub_transfer);
    menu_option(0,&t_hub_usb_row,"USB");
    menu_option(1,&t_hub_tf,"TF");
    hub_footer(true,&t_hub_enter);
}

static void usb_paths(void)
{
    menu_card(28,201,584,133,false);
    label(&t_hub_usb_in,56,231,ICE);
    int path_x=56+label_width(&t_hub_usb_in)+12;
    ui_text(path_x,231,"/Games/",MINT);
    label(&t_hub_usb_mkdir,path_x+text_width("/Games/")+12,231,ICE);
    label(&t_hub_usb_put,56,265,DIM);
    label(&t_hub_usb_ota,56,303,ICE);
    ui_text(56+label_width(&t_hub_usb_ota)+12,303,"/ota.cpio",MINT);
}

static void usb_confirm_view(void)
{
    hub_header(&t_hub_usb);
    centered(&t_hub_usbwarn,320,120,HONEY);
    centered(&t_hub_usbtip,320,166,ICE);
    usb_paths();
    if(hub.net_wait){
        if(hub_shutdown_seconds(false))hub_message(tr("电量过低，接电后可开启传输","Plug in to start USB transfer"),320,360,HONEY);
        else centered(&t_hub_usb_wait,320,360,HONEY);
        hub_footer(false,NULL);
    }else hub_footer(false,&t_hub_ready);
}

static void usb_exit_view(void)
{
    hub_header(&t_hub_usb);
    centered(&t_hub_eject,320,192,HONEY);
    centered(&t_hub_exitusb,320,260,ICE);
    hub_footer(false,&t_hub_stop);
}

static void usb_view(void)
{
    hub_header(&t_hub_usb);
    centered(&t_hub_usbgo,320,135,MINT);
    usb_paths();
    centered(hub_ejected()?&t_hub_ejected:&t_hub_eject,320,386,HONEY);
    hub_footer(false,NULL);
}

static void usb_fail_view(void)
{
    hub_header(&t_hub_usb);
    centered(&t_usb_failed,320,222,HONEY);
    hub_footer(false,&t_hub_retry);
}

static void transfer_progress_view(void)
{
    hub_header(hub.quick_scan?&t_games_title:&t_hub_transfer);
    centered(hub.page==HUB_IMPORT?&t_hub_importing:card_error(),320,222,HONEY);
    if(hub.page==HUB_NO_CARD)hub_footer(false,&t_hub_retry);
    else if(hub_usb_active())hub_footer(false,NULL);
}

static void result_view(void)
{
    const struct scan_result *r=&hub.scan;
    const struct label *rows[]={&t_hub_added,&t_hub_existing,&t_hub_invalid,&t_hub_valid};
    unsigned counts[]={r->added,r->existing,r->invalid,r->added+r->existing};
    enum ota_state state=hub.probe?OTA_SCAN:ota_state;
    bool ready=state==OTA_AVAILABLE;
    hub_header(hub.usb_result?&t_hub_usb_done:&t_hub_summary);
    if(hub.usb_result==USB_CHECKING){
        centered(&t_ota_scan,320,229,ICE);
        hub_footer(false,NULL);
        return;
    }
    menu_card(28,92,584,164,false);
    label(&t_summary_games,54,124,ICE);
    ui_text(584-text_width("/Games/"),126,"/Games/",DIM);
    strip(52,153,536,LINE);
    bool indexed=library_scanned();
    if(!indexed)centered(&t_scan_failed,320,203,HONEY);
    else for(int i=0;i<4;i++){
        int x=i%2?342:54,y=183+42*(i/2);
        char line[16];
        snprintf(line,sizeof line,"%u",counts[i]);
        label(rows[i],x,y,DIM);
        ui_text(x+240-text_width(line),y,line,!counts[i]?DIM:i==2?HONEY:i?ICE:MINT);
    }
    menu_card(28,268,584,132,false);
    label(&t_sd_update,54,300,ICE);
    ui_text(584-text_width("/ota.cpio"),302,"/ota.cpio",DIM);
    strip(52,326,536,LINE);
    const struct label *msg=ready?&t_hub_ota_ready:state==OTA_MISSING?&t_hub_ota_absent:ota_message(state);
    label(msg,54,363,ready?MINT:state==OTA_MISSING || state==OTA_SCAN?DIM:HONEY);
    if(ready || state==OTA_SAME || state==OTA_OLDER){
        char version[36];
        snprintf(version,sizeof version,"v%s",ota_version);
        ui_text(584-text_width(version),365,version,ready?MINT:ICE);
    }
    struct footer_item keys[4]={{&t_b,&t_back}};
    int count=1;
    if(r->invalid)keys[count++]=(struct footer_item){&t_y,&t_hub_invalid};
    if(ready)keys[count++]=(struct footer_item){&t_x,&t_sd_update};
    keys[count++]=(struct footer_item){&t_a,indexed?&t_hub_view_games:&t_hub_retry};
    draw_footer(keys,count);
}
