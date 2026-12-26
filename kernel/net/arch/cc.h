#ifndef VIBEOS_LWIP_ARCH_H
#define VIBEOS_LWIP_ARCH_H
#include <limits.h>
#define SSIZE_MAX LONG_MAX
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H 1
#define LWIP_PLATFORM_DIAG(x) ((void)0)
unsigned int net_random(void);
#define LWIP_RAND() net_random()
#endif
