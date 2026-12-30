/* SPDX-License-Identifier: GPL-3.0-or-later */
static const struct label *ota_message(enum ota_state state)
{
    static const struct label *const status[]={
        [OTA_SCAN]=&t_ota_scan, [OTA_QUERY]=&t_ota_query, [OTA_DOWNLOAD]=&t_ota_download,
        [OTA_CHECK]=&t_ota_check, [OTA_FONT]=&t_ota_font, [OTA_WRITE]=&t_ota_write,
        [OTA_VERIFY]=&t_ota_verify, [OTA_DONE]=&t_ota_done, [OTA_AVAILABLE]=&t_ota_found,
        [OTA_CURRENT]=&t_ota_latest, [OTA_OFFLINE]=&t_ota_offline, [OTA_AUTH]=&t_ota_auth,
        [OTA_FAILED]=&t_ota_failed, [OTA_REBOOT]=&t_ota_reset, [OTA_NO_CARD]=&t_ota_card,
        [OTA_MISSING]=&t_ota_missing, [OTA_FORMAT]=&t_ota_format, [OTA_BOARD_MISMATCH]=&t_ota_board,
        [OTA_SAME]=&t_ota_same, [OTA_OLDER]=&t_ota_older, [OTA_CHANGED]=&t_ota_changed,
        [OTA_READ_ERROR]=&t_ota_read, [OTA_CORRUPT]=&t_ota_corrupt, [OTA_FONT_ERROR]=&t_ota_font_error,
        [OTA_LAYOUT]=&t_ota_layout, [OTA_ENV]=&t_ota_env, [OTA_FLASH_ERROR]=&t_ota_flash,
        [OTA_VERIFY_ERROR]=&t_ota_bad_verify, [OTA_COMMIT_ERROR]=&t_ota_commit,
        [OTA_MEMORY]=&t_ota_memory, [OTA_TIMEOUT]=&t_ota_timeout, [OTA_CANCELLED]=&t_ota_cancelled,
        [OTA_PENDING]=&t_ota_pending, [OTA_ACTIVATE]=&t_ota_activate,
        [OTA_POWER]=&t_ota_power, [OTA_UNAVAILABLE]=&t_ota_none, [OTA_SPACE]=&t_ota_space,
        [OTA_SOURCE]=&t_ota_source, [OTA_SERVICE]=&t_ota_service, [OTA_CLOCK]=&t_ota_clock,
        [OTA_MOUNT_ERROR]=&t_card_mount
    };
    if(state==OTA_ACTIVATE && !HAS_PROFILE)return &t_ota_service;
    return status[state];
}

static void ota_view(void)
{
    bool online=hub.probe?hub.probe==PROBE_WEB:ota_online;
    enum ota_state state=hub.probe?(online?OTA_QUERY:OTA_SCAN):ota_state;
    bool offered=state==OTA_AVAILABLE;
    strcpy(hub.ota_shown,offered?ota_version:"");
    char line[48];
    hub_header(online?&t_online_title:&t_sd_title);
    if(state==OTA_CANCEL_ASK){
        download_cancel_view();
        return;
    }
    if(!online && (state==OTA_MISSING || state==OTA_FORMAT)){
        centered(ota_message(state),320,170,HONEY);
        centered(&t_ota_tip,320,235,ICE);
        centered(&t_ota_img,320,282,DIM);
    }else if(ota_progressing(state) || state==OTA_DOWNLOAD){
        unsigned pct=state==OTA_DOWNLOAD?store_percent:ota_percent;
        snprintf(line,sizeof line,"%u%%",pct);
        centered(ota_message(state),320,175,ICE);
        ui_text(320-text_width(line)/2,228,line,MINT);
        box(110,268,420,10,5,LINE);
        if(pct)box(110,268,420*pct/100,10,pct<3?1:5,MINT);
    }else{
        if(offered || state==OTA_SAME || state==OTA_OLDER)
            snprintf(line,sizeof line,"v%s",ota_version);
        else snprintf(line,sizeof line,"v%s",HUB_VERSION);
        ui_text(320-text_width(line)/2,188,line,MINT);
        const struct label *message=offered && !ota_online?&t_ota_ask:ota_message(state);
        if(state==OTA_QUERY && !hub_utc())message=&t_hub_store_clock;
        if(online && state==OTA_CORRUPT)hub_message(tr("升级包校验失败，请重新下载","Update check failed. Download again."),320,245,ICE);
        else centered(message,320,245,ICE);
        if(offered)centered(&t_ota_idle,320,306,DIM);
    }
    if(ota_reading(state) || state==OTA_DOWNLOAD){
        const struct footer_item keys[]={{&t_b,&t_ota_cancel}};
        draw_footer(keys,1);
    }else if(offered && hub_update_prompt()){
        const struct footer_item keys[]={{&t_b,&t_ota_no},{&t_a,&t_ota_yes}};
        draw_footer(keys,2);
    }else if(offered)hub_footer(false,&t_ota_go);
    else if(state==OTA_REBOOT || state==OTA_PENDING || ((state==OTA_TIMEOUT || state==OTA_CANCELLED) && ota_busy))
        hub_footer(false,NULL);
    else if(!ota_busy && state!=OTA_DONE)hub_footer(false,&t_hub_refresh);
}
