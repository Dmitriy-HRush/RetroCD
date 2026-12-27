#ifndef RCDMDX_INFLATE_H
#define RCDMDX_INFLATE_H
#include "IMAGE.H"

/* Minimal no-CRT-allocation decompressor based on Mark Adler's puff.
 * All output lengths must be exact; malformed/truncated input is rejected.
 * A strict zlib wrapper is used for the MDX descriptor and group index.
 * Sector groups use raw DEFLATE without a wrapper.
 */
/* Initialize puff's shared fixed-Huffman tables before concurrent use.
 * Call on the serialized worker startup/control path, not on READ. */
int RcdMdxInitInflate(void);
int RcdMdxInflateRaw(const RCD_MDX_U8 *src, RCD_MDX_U32 srcBytes,
                     RCD_MDX_U8 *dst, RCD_MDX_U32 dstBytes);
int RcdMdxInflateZlib(const RCD_MDX_U8 *src, RCD_MDX_U32 srcBytes,
                      RCD_MDX_U8 *dst, RCD_MDX_U32 dstBytes);

#endif
