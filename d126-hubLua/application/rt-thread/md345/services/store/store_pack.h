#ifndef STORE_PACK_H
#define STORE_PACK_H
#include "services/store/store.h"
enum store_dl store_space(unsigned size);
enum store_dl store_reclaim(void);
enum store_dl store_unpack(const char *pack,const char *file_name,bool replace);
#endif
