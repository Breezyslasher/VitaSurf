#ifndef STUB_DMAC_H
#define STUB_DMAC_H
#include <string.h>
static inline int sceDmacMemcpy(void *dst, const void *src, unsigned int size)
{
	memcpy(dst, src, size);
	return 0;
}
#endif
