/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Both language names stay readable even when the wrong one was selected. */
static const struct label *const language_names[]={&t_lang_zh,&t_lang_en};

static void language_view(void)
{
    hub_header(&t_language_title);
    for(unsigned i=0;i<2;i++){
        bool focus=hub.item==i;
        int cy=menu_row(i,28,584,focus);
        label(language_names[i],56,cy,focus?ICE:DIM);
        if(i==(unsigned)hub_english())
            label(&t_current_language,576-label_width(&t_current_language),cy,MINT);
    }
    if(hub.language_error)centered(&t_language_error,320,280,HONEY);
    hub_footer(true,&t_confirm);
}

static void menu_view(const struct md_ui *ui)
{
    static const struct label *const rows[]={
        [MENU_PROFILE]=&t_profile_row, [MENU_TRANSFER]=&t_hub_transfer_row,
        [MENU_NETWORK]=&t_settings_row, [MENU_STORE]=&t_hub_store_row,
        [MENU_AI]=&t_ai, [MENU_LANGUAGE]=&t_language,
        [MENU_HELP]=&t_help, [MENU_DIAG]=&t_diag_row, [MENU_REMOVE]=&t_hub_remove
    };
    hub_header(&t_menu_title);
    unsigned count=hub_menu_rows(),first=menu_first(count,620);
    for(unsigned i=first;i<count && i<first+MENU_ROWS;i++){
        bool focus=hub.item==i;
        int cy=menu_row(i-first,28,584,focus);
        enum hub_menu action=hub_menu_action(i);
        const struct label *name=action==MENU_STORE && !HAS_STORE?&t_manage_games:rows[action];
        label(name,56,cy,focus?ICE:DIM);
        const struct label *detail=action==MENU_LANGUAGE?language_names[hub_english()]:
                                   action==MENU_HELP?&t_control_scope:NULL;
        uint16_t color=focus?MINT:DIM;
        if(detail)label(detail,547-label_width(detail),cy,color);
        ui_text(565,cy,">",color);
    }
    hub_footer(true,&t_hub_enter);
}
