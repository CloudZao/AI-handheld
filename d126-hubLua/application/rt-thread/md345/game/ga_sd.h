#ifndef GA_SD_H
#define GA_SD_H
#ifdef GA_SD_PACKAGE
#include <stddef.h>
#include <stdint.h>
uint32_t md_crc(uint32_t crc,const void *data,size_t n);
int ga_lua_load(const char *root);
/* Call after draining any queued frames from the outgoing game. */
void ga_lua_close(void);
int ga_lua_ok(void);
unsigned ga_lua_peak(void);
#define G2_GAMES_ROOT "/sdcard/Games"
unsigned ga_script_read(const char *root,char *dest,unsigned cap);
#ifdef GA_HOST
#include <stdio.h>
#define GA_LOG printf
#else
#include <rtthread.h>
#define GA_LOG rt_kprintf
#endif
#endif
#endif
