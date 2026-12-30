#ifndef CART_IO_H
#define CART_IO_H
#include <stdio.h>
#include <stdint.h>

struct cart_file {
    FILE *fp;
    uint8_t *data;
    unsigned size,slots,clock,reads,read_us;
    struct cache_tag *tags;
    const char *loading;
};
unsigned cart_ms(void);
unsigned cart_us(void);
extern int (*cart_progress)(const char *file,unsigned at,unsigned size);
int cart_size(FILE *fp,unsigned *size);
int cart_open(struct cart_file *f,const char *root,const char *file,unsigned budget);
void cart_release(struct cart_file *f);
const void *cart_bytes(struct cart_file *f,unsigned offset,unsigned *available);
int cart_copy(struct cart_file *f,unsigned offset,void *dst,unsigned size);
void *cart_resize(void *p,size_t old,size_t bytes);
int cart_error(const char *reason);
const char *cart_problem(void);
void cart_clear(void);
#endif
