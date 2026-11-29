/* DOS memory's words as the runtime reads them. How it works: rtwords.c. */
#ifndef CORE_VM_RTWORDS_H
#define CORE_VM_RTWORDS_H
#include "session.h"

/* In each of count records of stride bytes, the first n integers of size (2 or 4) bytes. */
typedef struct {
    uint32_t count, stride, n, size;
} RtWords;

/* The bytes bytes at a as the runtime (qbrt) reads them, its integers in host order: the bytes
   themselves on a little-endian host, else a copy. Out of memory. */
void *rtw_in(Session *S, Addr a, uint32_t bytes, RtWords w);
/* The integers the runtime wrote at a in host order, back to little-endian. */
void rtw_out(Addr a, RtWords w);
#endif
