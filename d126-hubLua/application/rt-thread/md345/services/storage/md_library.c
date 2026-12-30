/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/storage/md_library.h"
#include "game/md_core.h"
#include "library.h"
#include <aic_core.h>
#include <rtdevice.h>
#include <drivers/mmcsd_core.h>
#include <dfs_fs.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "services/store/store_config.h"
#define ROOT STORE_ROOT
extern struct rt_mmcsd_host *aic_sdmc_get_rthost(int id);
static bool scanned;
static unsigned revision;
unsigned library_revision(void){return revision;}
bool library_scanned(void){return scanned;}
static unsigned cover_game[COVER_SLOTS];
unsigned library_count(void){return scanned?(unsigned)lib_count():0;}
const char *library_path(unsigned i){return i<library_count()?lib_get(i)->path:NULL;}
const char *library_name(unsigned i)
{
    const LibGame *item=i<library_count()?lib_get(i):NULL;
    return item?item->name:NULL;
}

bool library_present(void)
{
    return rt_device_find("sd0")!=NULL;
}

bool library_ready(void)
{
    /* An unmounted /sdcard can resolve to the root ROMFS. */
    if(hub_usb_active())return false;
    const struct dfs_filesystem *fs=dfs_filesystem_lookup("/sdcard");
    return fs && fs->dev_id && fs->dev_id==rt_device_find("sd0") &&
           fs->path && !strcmp(fs->path,"/sdcard") && fs->ops &&
           !strcmp(fs->ops->name,"elm") && fs->data;
}

bool library_release(void)
{
    library_font_close(true);
    if(!library_ready())return false;
    /* Only offer the optional font folder when sharing the card. */
    struct stat st;
    if(stat(FONT_DIR,&st))mkdir(FONT_DIR,0777);
    int rc=dfs_unmount("/sdcard");
    if(rc)rt_kprintf("[tf] unmount failed rc=%d errno=%d\n",rc,rt_get_errno());
    return rc==0;
}

bool library_mount(void)
{
    if(hub_usb_active())return false;
    if(library_ready())return true;
    struct rt_mmcsd_host *h=aic_sdmc_get_rthost(0);
    if(!h){rt_kprintf("[tf] host missing\n");return false;}
    if(!library_present() && rt_mutex_take(&h->bus_lock,RT_TICK_PER_SECOND)==RT_EOK){
        if(!h->card) mmcsd_change(h);
        mmcsd_host_unlock(h);
    }
    for(int i=0;i<60&&!library_present();i++) rt_thread_mdelay(25);
    if(!library_present()){
        rt_kprintf("[tf] sd0 missing\n");
        return false;
    }
    for(int i=0;i<3;i++){
        if(i)rt_thread_mdelay(100);
        if(library_ready() || !dfs_mount("sd0","/sdcard","elm",0,RT_NULL))break;
    }
    if(library_ready()){
        rt_kprintf("[tf] sd0 mounted\n");
        return true;
    }
    rt_kprintf("[tf] mount failed errno=%d\n",rt_get_errno());
    return false;
}
unsigned library_find(const char *path)
{
    for(unsigned i=0;i<library_count();i++)
        if(!strcasecmp(library_path(i),path))return i;
    return library_count();
}

bool library_scan(struct scan_result *result)
{
    if(result)memset(result,0,sizeof *result);
    if(hub_usb_active())return false;
    /* Keep paths for the next comparison, never offer a failed scan for play. */
    scanned=false;
    memset(cover_game,0,sizeof cover_game);
    library_font_close(true);
    if(!library_mount())return false;
    if(!hub_dirs()){
        rt_kprintf("[tf] game directory unavailable\n");
        return false;
    }
    int valid=lib_scan(ROOT,result?&result->invalid:NULL);
    if(valid<0){
        rt_kprintf("[tf] scan failed errno=%d\n",rt_get_errno());
        return false;
    }
    unsigned total=(unsigned)valid;
    if(result){
        for(unsigned i=0;i<total;i++){
            if(!lib_get(i)->added)result->existing++;
            else{
                if(!result->added)result->first=i;
                result->added++;
            }
        }
    }
    revision++;
    scanned=true;
    if(result)rt_kprintf("[tf] scan total=%u added=%u invalid=%u\n",total,result->added,result->invalid);
    else rt_kprintf("[tf] scan total=%u\n",total);
    return true;
}
/* Four visible covers. Index zero is a playable card game. */
const uint16_t *library_art(unsigned game)
{
    static uint16_t raw[320*240];
    static uint16_t covers[COVER_SLOTS][COVER_W*COVER_H];
    static unsigned next;
    const char *path=library_path(game);
    if(!path || hub_usb_active())return NULL;
    for(unsigned i=0;i<COVER_SLOTS;i++)
        if(cover_game[i]==game+1)return covers[i];

    char file[120];
    if(snprintf(file,sizeof file,"%s/cover.bin",path)>=(int)sizeof file)return NULL;
    FILE *f=fopen(file,"rb");
    if(!f)return NULL;
    bool ok=fread(raw,1,sizeof raw,f)==sizeof raw;
    fclose(f);
    if(!ok)return NULL;

    uint16_t *art=covers[next];
    for(int j=0;j<COVER_H;j++)for(int i=0;i<COVER_W;i++)
        art[COVER_W*j+i]=raw[(j*240/COVER_H)*320+i*320/COVER_W];
    cover_game[next]=game+1;
    next=(next+1)%COVER_SLOTS;
    return art;
}

bool library_remove(unsigned game,bool *extra)
{
    const char *path=library_path(game);
    int rc=path && library_ready()?lib_clean_dir(path,LIB_REMOVE):LIB_DIR_ERROR;
    *extra=rc==LIB_DIR_EXTRA;
    return rc==LIB_DIR_OK;
}
