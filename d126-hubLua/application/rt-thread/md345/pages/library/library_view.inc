/* SPDX-License-Identifier: GPL-3.0-or-later */
static void issues_view(void)
{
    char line[48];
    hub_header(&t_invalid_title);
    unsigned page=hub.item/MENU_ROWS,first=page*MENU_ROWS;
    snprintf(line,sizeof line,"%u / %u",page+1,(hub.scan.invalid+MENU_ROWS-1)/MENU_ROWS);
    ui_text(320-text_width(line)/2,43,line,DIM);
    for(unsigned i=first;i<hub.scan.invalid && i<first+MENU_ROWS;i++){
        const LibIssue *issue=lib_issue(i);
        if(!issue)break;
        int cy=menu_row(i-first,28,584,i==hub.item);
        bool wide=text_width(issue->dir)>238;
        hub_label(48,cy-(wide?11:0),issue->dir,i==hub.item?ICE:DIM,wide?540:238);
        const char *reason=diagnostic(issue->reason);
        hub_label(wide?48:590-text_width(reason),cy+(wide?11:0),reason,HONEY,298);
    }
    const struct footer_item keys[]={{NULL,hub.scan.invalid>MENU_ROWS?&t_page_hint:&t_hub_select},{&t_b,&t_back}};
    draw_footer(keys,2);
}

static void remove_view(const struct md_ui *ui)
{
    hub_header(&t_hub_confirmremove);
    removal_card(ui->game);
    centered(hub.remove_extra?&t_extra_files:hub.fav_error?&t_hub_remove_fail:&t_hub_keep,320,290,hub.fav_error?HONEY:ICE);
    hub_footer(false,hub.fav_error?&t_hub_retry:&t_hub_remove);
}

static void cleanup_view(void)
{
    hub_header(&t_hub_confirmremove);
    centered(&t_hub_cleanup_fail,320,220,HONEY);
    hub_footer(false,&t_hub_retry);
}
