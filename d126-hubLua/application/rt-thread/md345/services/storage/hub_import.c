/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include <sys/stat.h>
#include <stdio.h>
#include "services/store/store_config.h"
#define ROOT STORE_ROOT

bool hub_dirs(void)
{
    struct stat st;
    if(!library_ready())return false;
    if(stat(ROOT,&st)){
        if(mkdir(ROOT,0777))return false;
    }else if(!S_ISDIR(st.st_mode))return false;
    return true;
}

bool hub_import(struct md_ui *ui,struct scan_result *result)
{
    static char previous[96];
    const char *path=library_path(ui->game);
    if(path)snprintf(previous,sizeof previous,"%s",path);
    bool ok=library_scan(result);
    if(ok && *previous){
        ui->game=library_find(previous);
        previous[0]=0;
    }
    hub_filter(ui);
    return ok;
}
