/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "pages/library/library_state.h"
#include "library.h"
#include "services/storage/md_storage.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <rtthread.h>

static unsigned folder_hash(const char *id,int fold)
{
    unsigned h=2166136261u;
    for(;*id;id++){
        unsigned char c=*id;
        if(fold && c>='A' && c<='Z')c+=32;
        h=(h^c)*16777619u;
    }
    return h;
}
static int legacy_slot(const char *id)
{
    static const char *const legacy[]={"01_RANCH","02_TIDE","03_SKY"};
    for(unsigned n=0;n<sizeof legacy/sizeof *legacy;n++)
        if(!strcasecmp(id,legacy[n]))return (int)n;
    return -1;
}
static void favorite_path(char *path,unsigned i)
{
    const char *s=library_path(i);
    if(s){
        const char *id=strrchr(s,'/')+1;
        /* Keep the original storage keys solely for existing favorites and history. */
        int slot=legacy_slot(id);
        if(slot>=0){
            snprintf(path,48,"/data/b-%u",(unsigned)slot);
            return;
        }
        snprintf(path,48,"/data/f-%08x",folder_hash(id,1));
    }else path[0]=0;
}
bool hub_favorite(unsigned i)
{
    char path[48];
    favorite_path(path,i);
    return *path && hub_exists(path);
}
void hub_toggle_favorite(unsigned i)
{
    char path[48];
    favorite_path(path,i);
    hub.fav_error=false;
    if(hub_favorite(i))hub.fav_error=unlink(path)!=0;
    else{
        FILE *f=fopen(path,"wb");
        hub.fav_error=!f || fclose(f)!=0;
    }
}

bool hub_forget_favorite(unsigned game)
{
    char path[48];
    favorite_path(path,game);
    if(!unlink(path))return true;
    int err=rt_get_errno();
    return err==ENOENT || err==-ENOENT;
}

/* The same stable keys identify favorites and recent games across SD scans. */
static char recent[12][11];
static bool history_loaded;

unsigned hub_game_at(unsigned index)
{
    return index<hub.count && index<library_count()?lib_filter_order()[index]:0;
}

static bool matches(unsigned game,const char *query)
{
    if(!*query)return true;
    const char *path=library_path(game);
    if(!path)return false;
    const char *names[]={strrchr(path,'/')+1,library_name(game)};
    size_t len=strlen(query);
    for(unsigned i=0;i<2;i++)
        for(const char *p=names[i];p && *p;p++)
            if(!strncasecmp(p,query,len))return true;
    return false;
}

void hub_count_matches(void)
{
    hub.matches=0;
    for(unsigned i=0;i<library_count();i++)if(matches(i,hub.edit))hub.matches++;
}

static void save_history(void)
{
    FILE *f=fopen("/data/recent.tmp","wb");
    if(!f)return;
    bool ok=fwrite(recent,1,sizeof recent,f)==sizeof recent;
    if(fclose(f) || !ok || rename("/data/recent.tmp","/data/recent"))
        unlink("/data/recent.tmp");
}

static void migrate_keys(void)
{
    static unsigned migrated;
    bool dirty=false;
    if(!library_scanned() || migrated==library_revision())return;
    migrated=library_revision();
    for(unsigned i=0;i<library_count();i++){
        const char *path=library_path(i),*id;
        unsigned old,now;
        char from[48],to[48];
        if(!path)continue;
        id=strrchr(path,'/')+1;
        if(legacy_slot(id)>=0)continue;
        old=folder_hash(id,0);
        now=folder_hash(id,1);
        if(old==now)continue;
        snprintf(from,sizeof from,"/data/f-%08x",old);
        snprintf(to,sizeof to,"/data/f-%08x",now);
        /* Favorites are empty files. Never overwrite or remove unrelated data. */
        struct stat st;
        if(!stat(from,&st) && S_ISREG(st.st_mode) && !st.st_size){
            if(!stat(to,&st)){
                if(S_ISREG(st.st_mode) && !st.st_size)unlink(from);
            }else{
                int err=rt_get_errno();
                if(err==ENOENT || err==-ENOENT)rename(from,to);
            }
        }
        const char *oldkey=strrchr(from,'/')+1,*newkey=strrchr(to,'/')+1;
        for(unsigned j=0;j<12 && recent[j][0];j++){
            if(strncmp(recent[j],oldkey,sizeof recent[j]))continue;
            snprintf(recent[j],sizeof recent[j],"%s",newkey);
            dirty=true;
        }
    }
    if(dirty)save_history();
}

void hub_filter(struct md_ui *ui)
{
    if (!history_loaded && md_storage_ready()) {
        FILE *f=fopen("/data/recent","rb");
        if (f) {
            if (fread(recent,1,sizeof recent,f)!=sizeof recent) memset(recent,0,sizeof recent);
            fclose(f);
        }
        history_loaded=true;
    }
    if(history_loaded)migrate_keys();
    unsigned *games_order=lib_filter_order();
    hub.count=0;
    if (hub.tab==RECENT_GAMES) {
        for (unsigned j=0;j<12 && recent[j][0];j++) {
            for (unsigned i=0;i<library_count();i++) {
                char path[48];
                favorite_path(path,i);
                if (!strncmp(strrchr(path,'/')+1,recent[j],sizeof recent[j])) {
                    unsigned at=0;
                    while(at<hub.count && games_order[at]!=i)at++;
                    if(at==hub.count)games_order[hub.count++]=i;
                    break;
                }
            }
        }
    } else {
        for (unsigned i=0;i<library_count();i++) {
            if (!matches(i,hub.query)) continue;
            if (hub.tab==FAVORITE_GAMES && !hub_favorite(i)) continue;
            games_order[hub.count++]=i;
        }
    }
    for (unsigned i=0;i<hub.count;i++) if (games_order[i]==ui->game) return;
    ui->game=hub_game_at(0);
}

void hub_played(struct md_ui *ui)
{
    if(!library_path(ui->game))return;
    char path[48];
    favorite_path(path,ui->game);
    const char *key=strrchr(path,'/')+1;
    unsigned pos=0;
    while (pos<11 && strncmp(recent[pos],key,sizeof recent[0])) pos++;
    if (!pos) return;
    memmove(recent+1,recent,pos*sizeof recent[0]);
    snprintf(recent[0],sizeof recent[0],"%s",key);
    if(md_storage_ready())save_history();
    if (hub.tab==RECENT_GAMES) hub_filter(ui);
}
