#ifdef GA_SD_PACKAGE
#include "gale.h"
#include "ga_assets.h"
#include "ga_slots.h"
#include <string.h>

/* PSRAM allocated by the linker. The on-card data is read directly into
 * the final buffers, including the RGB565 tiles and decoded sprite spans. */
#ifndef G2_LIBRARY_BANK
struct ga_graphics ga_gfx __attribute__((aligned(32)));
struct ga_audio ga_snd __attribute__((aligned(32)));
#endif
_Static_assert(sizeof ga_gfx==GA_GRAPHICS_BYTES && !(sizeof ga_gfx%32),"graphics layout");
_Static_assert(sizeof ga_snd==GA_AUDIO_BYTES && !(sizeof ga_snd%32),"audio layout");
static int loaded;

#ifdef G2_LIBRARY_BANK
void ga_resources_release(void)
{
    /* Bindings are rebuilt in full on every load. Do not wipe the backing
     * store on exit: the next package can overwrite it directly. */
    loaded=0;
    ga_sound_reset();
}
#endif

static int valid_audio(void)
{
    for(unsigned i=0;i<20;i++){
        struct ga_slice s=ga_snd.clips[i];
        if(!s.length || s.start>=sizeof ga_snd.samples ||
           s.length>sizeof ga_snd.samples-s.start)return 0;
    }
    /* MIDI 24..93 maps to pitch[0..69]. Root + fifth is +19. */
    for(unsigned bar=0;bar<32;bar++){
        int root=ga_snd.roots[bar];
        if(root<24 || root+19>93)return 0;
        for(unsigned s=0;s<16;s++)
            if(root+ga_snd.lines[bar>>3][s]>93)return 0;
    }
    for(unsigned i=0;i<8;i++)for(unsigned j=0;j<8;j++){
        unsigned a=ga_snd.theme[i][j],b=ga_snd.bridge[i][j];
        if((a && (a<24 || a>93)) || (b && (b<24 || b>93)))return 0;
    }
    return 1;
}

int ga_resources_load(const char *root)
{
    loaded=0;
    if(!ga_bank || !root || !ga_read_exact(root,"GFX.BIN",&ga_gfx,sizeof ga_gfx,0) ||
       memcmp(ga_gfx.magic,"GALEPIX1",8) ||
       !ga_read_exact(root,"AUDIO.BIN",&ga_snd,sizeof ga_snd,0) ||
       memcmp(ga_snd.magic,"GALESND1",8))return 0;
    loaded=valid_audio() && ga_actor_bind() && ga_ui_bind() && ga_stage_bind();
    return loaded;
}
int ga_assets_init(void) { return loaded; }
#endif
