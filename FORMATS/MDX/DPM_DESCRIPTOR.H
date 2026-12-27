#ifndef RCD_MDX_DPM_DESCRIPTOR_H
#define RCD_MDX_DPM_DESCRIPTOR_H
#include "BYTES.H"
/* Portable MDSv2/MDX decrypted-descriptor DPM extractor (libMirage layout).
 * Use only in user mode. Returns: 1 valid DPM, 0 no DPM, -1 malformed.
 * View references existing decoded descriptor; the IOCTL receives a copy.
 */
typedef struct RCD_MDX_DPM_VIEW_TAG {
    RCD_MDX_U32 StartLba, Resolution, Count;
    const RCD_MDX_U8 *Samples;
} RCD_MDX_DPM_VIEW;

static int
RcdMdxDpmExtract(const RCD_MDX_U8 *desc, RCD_MDX_U32 bytes,
                 RCD_MDX_U32 leadOut, RCD_MDX_DPM_VIEW *v)
{
    RCD_MDX_U32 offsets, block, i, n, prev, val, slope, last;
    if (!v) return -1;
    memset(v, 0, sizeof(*v));
    if (!desc || bytes < 0x60U) return -1;
    offsets = RcdMdxLe32(desc + 0x54U);
    if (!offsets) return 0;
    if (offsets > bytes || bytes - offsets < 8U ||
        RcdMdxLe32(desc + offsets) != 1U)
        return -1;
    block = RcdMdxLe32(desc + offsets + 4U);
    if (!block || block > bytes || bytes - block < 16U ||
        RcdMdxLe32(desc + block) != 1U)
        return -1;
    v->StartLba = RcdMdxLe32(desc + block + 4U);
    v->Resolution = RcdMdxLe32(desc + block + 8U);
    v->Count = n = RcdMdxLe32(desc + block + 12U);
    if (v->StartLba >= leadOut || !v->Resolution ||
        v->Resolution > RCD_MDS_DPM_MAX_RESOLUTION ||
        n < 2U || n > RCD_MDS_DPM_MAX_ENTRIES ||
        n > (bytes - block - 16U) / 4U)
        return -1;
    v->Samples = desc + block + 16U;
    prev = 0;
    last = 0;
    for (i = 0; i < n; ++i) {
        val = RcdMdxLe32(v->Samples + i * 4U);
        if (val <= prev) return -1;
        last = prev;
        prev = val;
    }
    slope = prev - last;
    if (prev > 0xFFFFFFFFU - slope) return -1;
    return 1;
}
static RCD_MDX_U32 RcdMdxDpmBytes(const RCD_MDX_DPM_VIEW *v)
{
    return v && v->Count ? 16U + v->Count * 4U : 0U;
}
static void RcdMdxDpmWrite(RCD_MDX_U8 *out, const RCD_MDX_DPM_VIEW *v)
{
    RCD_MDX_U32 i;
    RcdMdxPutLe32(out, v->StartLba);
    RcdMdxPutLe32(out + 4U, v->Resolution);
    RcdMdxPutLe32(out + 8U, v->Count);
    RcdMdxPutLe32(out + 12U, 0U);
    for (i = 0; i < v->Count; ++i)
        RcdMdxPutLe32(out + 16U + i * 4U,
                        RcdMdxLe32(v->Samples + i * 4U));
}
#endif
