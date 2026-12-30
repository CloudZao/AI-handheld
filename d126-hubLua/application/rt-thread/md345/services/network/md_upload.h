#ifndef MD_UPLOAD_H
#define MD_UPLOAD_H
#include <stdbool.h>
int provision_request(int fd,const char *pin_code,bool (*stopped)(void),
                      bool (*save)(const char *,const char *));
#endif
