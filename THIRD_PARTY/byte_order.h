#ifndef RCD_RHASH_BYTE_ORDER_H
#define RCD_RHASH_BYTE_ORDER_H
#include <string.h>
/* Minimal LE-x86 adapter for the BSD-0 RHash RIPEMD implementation.
 * Avoid unaligned word access; this is safe for 486 and ancient compilers. */
#define ROTL32(v,n) (((unsigned)(v) << (n)) | ((unsigned)(v) >> (32 - (n))))
#define IS_LITTLE_ENDIAN 1
#define IS_ALIGNED_32(p) 0
static void le32_copy(void *dest, unsigned offset,
                      const void *source, size_t bytes)
{
    memcpy((unsigned char *)dest + offset, source, bytes);
}
#endif
