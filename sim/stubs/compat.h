#pragma once

#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

size_t strlcpy(char *dst,const char *src,size_t size);
struct tm *localtime_r(const time_t *t,struct tm *out);

#ifdef __cplusplus
}
#endif
