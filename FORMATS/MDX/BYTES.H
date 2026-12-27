#ifndef RCD_MDX_BYTES_H
#define RCD_MDX_BYTES_H
/* Shared unaligned little-endian descriptor/packet access. */
#include "IMAGE.H"

static RCD_MDX_U32 RcdMdxLe16(const RCD_MDX_U8 *p)
{
    return (RCD_MDX_U32)p[0] | ((RCD_MDX_U32)p[1] << 8);
}

static RCD_MDX_U32 RcdMdxLe32(const RCD_MDX_U8 *p)
{
    return (RCD_MDX_U32)p[0] | ((RCD_MDX_U32)p[1] << 8) |
           ((RCD_MDX_U32)p[2] << 16) | ((RCD_MDX_U32)p[3] << 24);
}

static void RcdMdxPutLe32(RCD_MDX_U8 *p, RCD_MDX_U32 n)
{
    p[0] = (RCD_MDX_U8)n;
    p[1] = (RCD_MDX_U8)(n >> 8);
    p[2] = (RCD_MDX_U8)(n >> 16);
    p[3] = (RCD_MDX_U8)(n >> 24);
}

#endif
