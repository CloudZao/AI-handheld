/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include "ui/md_pixels.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_OUTLINE_H
#include <dirent.h>
#include <stdio.h>
#include <strings.h>
#include <sys/stat.h>

enum { FONT_BUDGET=1024*1024, FONT_SLOTS=64 };
static struct md_glyph glyph_cache[FONT_SLOTS];
static unsigned glyph_next;
static FT_Library library;
static FT_Face face;
static bool tried;
static size_t allocated;

static void *font_alloc(FT_Memory memory,long size)
{
    if(size<=0 || (size_t)size>FONT_BUDGET-allocated)return NULL;
    void *p=pix_alloc(size);
    if(p)allocated+=size;
    return p;
}

static void font_free(FT_Memory memory,void *p)
{
    allocated-=pix_size(p);
    pix_free(p);
}

static void *font_resize(FT_Memory memory,long old,long size,void *p)
{
    /* pix_realloc allocates the new block before freeing the old one. */
    if(size<=0 || (size_t)size>FONT_BUDGET-allocated)return NULL;
    void *q=pix_realloc(p,size);
    if(q)allocated=allocated-old+size;
    return q;
}

static void close_face(void)
{
    if(face)FT_Done_Face(face);
    if(library)FT_Done_Library(library);
    face=NULL;
    library=NULL;
}

/* Only the UI thread reads fonts. Never keep an SD file across USB MSC. */
void library_font_close(bool clear_cache)
{
    close_face();
    tried=false;
    for(unsigned i=0;i<FONT_SLOTS;i++)
        if(clear_cache || (glyph_cache[i].code&0x80000000u))glyph_cache[i].code=0;
    if(clear_cache)glyph_next=0;
}

/* Try extra.ttf first, then advance alphabetically only on open failure. */
static bool next_font(char *path)
{
    DIR *dir=opendir(FONT_DIR);
    if(!dir)return false;
    struct dirent *entry;
    char after[256]="";
    char *name=path+sizeof FONT_DIR;
    bool first=!*path;
    if(!first && strcasecmp(name,"extra.ttf"))strcpy(after,name);
    *path=0;
    while((entry=readdir(dir))){
        const char *file=entry->d_name,*ext=strrchr(file,'.');
        if(*file=='.' || !ext || strcasecmp(ext,".ttf") || strlen(file)>=256)continue;
        bool preferred=!strcasecmp(file,"extra.ttf");
        if(!first && (preferred || strcasecmp(file,after)<=0))continue;
        if(*path && !preferred && strcasecmp(file,name)>=0)continue;
        char candidate[sizeof FONT_DIR+256];
        struct stat st;
        snprintf(candidate,sizeof candidate,FONT_DIR "/%s",file);
        if(stat(candidate,&st) || !S_ISREG(st.st_mode))continue;
        strcpy(path,candidate);
        if(preferred)break;
    }
    closedir(dir);
    return *path!=0;
}

static bool open_face(void)
{
    static struct FT_MemoryRec_ memory={NULL,font_alloc,font_free,font_resize};
    static char path[sizeof FONT_DIR+256];
    if(tried)return face!=NULL;
    tried=true;
    *path=0;
    if(!next_font(path) || FT_New_Library(&memory,&library))return false;
    FT_Add_Default_Modules(library);
    do{
        if(FT_New_Face(library,path,0,&face))continue;
        if(FT_IS_SCALABLE(face) && !FT_Select_Charmap(face,FT_ENCODING_UNICODE))return true;
        FT_Done_Face(face);
        face=NULL;
    }while(next_font(path));
    close_face();
    return false;
}

/* Match the existing 3x body/title cells and pack two A4 pixels per byte. */
static bool mask(FT_UInt index,unsigned code,bool large,uint8_t *out)
{
    static uint8_t pixels[96*102];
    int w=large?32:18,h=large?34:20,stroke=large?2:1;
    int size=large?31:18,baseline=large?85:50;
    if(FT_Set_Pixel_Sizes(face,0,size*3) ||
       FT_Load_Glyph(face,index,FT_LOAD_NO_BITMAP|FT_LOAD_NO_HINTING|FT_LOAD_NO_AUTOHINT))
        return false;
    FT_GlyphSlot slot=face->glyph;
    FT_Outline *shape=&slot->outline;
    if(slot->format!=FT_GLYPH_FORMAT_OUTLINE || !shape->n_points ||
       FT_Outline_Embolden(shape,stroke*128))return false;
    int cell=hub_cell_width(code)==12?(large?20:12):w;
    FT_Pos x=(cell*3*64-slot->advance.x)/2-stroke*64;
    FT_Pos y=(h*3-baseline-stroke)*64;
    FT_Outline_Translate(shape,x,y);
    FT_Bitmap bmp={.width=w*3,.rows=h*3,.pitch=w*3,.buffer=pixels,
                   .num_grays=256,.pixel_mode=FT_PIXEL_MODE_GRAY};
    memset(pixels,0,w*h*9);
    if(FT_Outline_Get_Bitmap(library,shape,&bmp))return false;
    unsigned ink=0;
    for(int row=0;row<h;row++){
        for(int col=0;col<w;col++){
            const uint8_t *p=pixels+row*3*bmp.pitch+col*3;
            unsigned sum=0;
            for(int k=0;k<3;k++){
                const uint8_t *q=p+k*bmp.pitch;
                sum+=q[0]+q[1]+q[2];
            }
            unsigned a=(sum+76)/153;
            ink|=a;
            if(col&1)*out++|=a;
            else *out=a<<4;
        }
    }
    return ink!=0;
}

static bool load_glyph(unsigned code,struct md_glyph *g)
{
    if(!open_face())return false;
    FT_UInt index=FT_Get_Char_Index(face,code);
    return index && mask(index,code,false,g->body) && mask(index,code,true,g->title);
}

const struct md_glyph *library_glyph(unsigned code)
{
    if(!code || hub_usb_active())return NULL;
    for(unsigned i=0;i<FONT_SLOTS;i++){
        const struct md_glyph *g=&glyph_cache[i];
        if(g->code==code)return g;
        if(g->code==(code|0x80000000u))return NULL;
    }
    /* Progress redraws reuse the library preview while the game owns CMA. */
    if(hub.loading || !library_ready())return NULL;
    struct md_glyph *g=&glyph_cache[glyph_next++%FONT_SLOTS];
    bool ok=load_glyph(code,g);
    g->code=ok?code:code|0x80000000u;
    return ok?g:NULL;
}
