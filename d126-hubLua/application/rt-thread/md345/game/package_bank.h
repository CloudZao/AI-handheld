/* On-disk layouts shared by the SD loaders. */
#ifndef G2_PACKAGE_BANK_H
#define G2_PACKAGE_BANK_H
#ifdef GA_SD_PACKAGE
#include <stdint.h>

/* Little-endian disk layout, no host pointers. Each file has a CRC32 prefix
 * outside the following structure. All records are naturally aligned.
 * GTX1 and CARTSND1 constants below are for legacy files only. */
struct ga_slice { uint32_t start, length; };
struct ga_frame { int16_t x,y; uint16_t rows,reserved; uint32_t start; };
struct ga_edge { uint16_t x,y,n; };
struct hd_run { uint8_t y,x,len,a; };
struct ga_mask { uint16_t w,h; uint32_t start,count; };
struct ga_badge { uint16_t x; uint8_t y,w,c,reserved; };
struct ga_graphics {
    uint8_t magic[8];
    uint32_t edge_count,badge_count,edge_pixels,reserved[3];
    uint16_t tiles[720*318 + 1152*(480-318) + 139264];
    struct ga_edge edges[1024];
    uint16_t club[256];
    uint32_t offset[40];
    uint8_t fans[80*1024];
    uint16_t art_color[4*256];
    uint8_t art_index[4*100*132];
    struct ga_badge badge[4096];
    struct ga_mask masks[102];
    struct hd_run runs[32768];
    struct ga_frame frames[80];
    uint16_t dyes[4][64];
    uint8_t li[512*1024];
    struct ga_slice fine[72];
    uint16_t palettes[72][256];
    uint8_t sprites[1536*1024];
    uint8_t pad[24];
};
struct ga_audio {
    uint8_t magic[8];
    struct ga_slice clips[20];
    int16_t expand[256],low[512],guitar[512],solo[512];
    uint32_t pitch[70];
    uint8_t roots[32];
    int8_t lines[4][16];
    uint8_t theme[8][8],bridge[8][8];
    uint16_t beats[4],power[4];
    uint8_t pad[16];
    uint8_t samples[128*1024];
};

enum { CART_IMAGES=256, CART_PIXELS=524288, CART_VOICES=9, CART_AUDIO_BYTES=409600 };
struct cart_texture {
    uint32_t offset; /* file records use pixels, loader converts to byte offsets */
    uint16_t w, h;
};
#ifdef G2_LIBRARY_BANK
/* One package owns the arena until its last drawing job has finished.
 * Read each section directly into its typed member. Only the library
 * switches engines. The second member of each pair is cache aligned. */
struct gale_bank {
    struct ga_graphics graphics;
    _Alignas(32) struct ga_audio audio;
};
extern struct gale_bank *ga_bank;
int g2_bank_hold(int engine);
void g2_bank_drop(void);
#endif
#endif
#endif
