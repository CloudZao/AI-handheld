/* SPDX-License-Identifier: GPL-3.0-or-later */
static void keyboard_view(void)
{
    bool catalog=hub.page==HUB_STORE_SEARCH;
    bool search=hub.page==HUB_SEARCH || catalog,ai=hub.page==HUB_AI_EDIT;
    hub_header(catalog?&t_shop_find:ai?&t_ai_input:search?&t_find_title:&t_hub_pass);
    input_box(hub.page,ai?ai_edit:search?hub.edit:hub.password);
    for(int i=0;keyboard[i];i++){
        int x=KEYBOARD_X+KEY_STEP*(i%HUB_KEY_COLS),y=135+37*(i/HUB_KEY_COLS);
        char c[2]={keyboard[i],0};
        box(x,y,KEY_SIZE,KEY_SIZE,6,i==hub.cursor?MINT:LINE);
        if(*c==' ')strip(x+8,y+23,16,i==hub.cursor?INK:ICE);
        else ui_cells(x+10,y+16,c,i==hub.cursor?INK:ICE);
    }
    centered(catalog?&t_shop_find_hint:ai?&t_ai_tip:search?&t_find_tip:&t_hub_keys2,320,387,DIM);
    const struct footer_item hints[]={{&t_a,&t_hub_input},{&t_x,&t_hub_delete},
        {&t_y,(ai || search)?&t_clear:&t_hub_show},{&t_b,&t_back},{&t_start,ai?&t_ai_send:search?&t_find:&t_hub_conn}};
    draw_footer(hints,5);
}
