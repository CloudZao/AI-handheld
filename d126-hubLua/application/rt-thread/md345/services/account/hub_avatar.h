/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { AVATAR=72 };
struct reader;
typedef int (*avatar_body_fn)(struct reader *r,unsigned char *buf,int n);
struct avatar_stream {
    struct reader *http;
    unsigned char *head;
    int have,pos;
    avatar_body_fn read;
    bool failed,eof,no_memory;
};

int avatar_read(struct avatar_stream *s,unsigned char *buf,int n);
int avatar_decode(struct reader *r,uint16_t *dst,avatar_body_fn read);
bool avatar_legacy(struct avatar_stream *s,uint16_t *dst);
bool avatar_jpeg(struct avatar_stream *s,uint16_t *dst,bool *legacy);
bool avatar_png(struct avatar_stream *s,uint16_t *dst,int w,int h,int channels);

static inline bool avatar_size(unsigned w,unsigned h)
{
    return w && h && w<=16384 && h<=16384 && w*h<=64*1024*1024;
}

static inline uint32_t avatar_be32(const unsigned char *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | p[2]<<8 | p[3];
}

static inline int avatar_sample(int i,int side,int edge)
{
    return (edge-side)/2+i*side/AVATAR;
}

static inline uint16_t avatar_rgb(unsigned char *p,int a)
{
    int r=(p[0]*a+32*(255-a))/255;
    int g=(p[1]*a+84*(255-a))/255,b=(p[2]*a+85*(255-a))/255;
    return ((r>>3)<<11)|((g>>2)<<5)|(b>>3);
}
