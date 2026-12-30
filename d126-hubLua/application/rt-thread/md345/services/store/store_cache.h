#pragma once
#include "services/store/store.h"

#define THUMB_LIMIT (192*1024)
#define THUMB_PIXELS (216*116)
int cache_next(unsigned focus);
uint16_t *cache_reserve(unsigned index);
void cache_commit(unsigned index,bool success);
void cache_retry(void);
/* Only after the cover worker stops. A new filter can reuse the disk index. */
void cache_reselect(void);
void cache_clear(void);
void cache_warm(const struct store_entry *entry);
bool cache_publish(bool visible);
bool cache_read(unsigned index,uint16_t *pixels,unsigned char *data);
void cache_write(unsigned index,const unsigned char *data,unsigned size);
