#ifndef RCDMDX_MARK55_CORE_H
#define RCDMDX_MARK55_CORE_H

#include "IMAGE.H"

/* DEV31 experimental recovered read errors for cooked MDX MODE1/2144.
 * The original raw EDC is not present in this layout. A 55h-filled sector
 * was found to match each bad EDC sector of one converted CCD image,
 * but this is NOT proof that every 55h-filled sector on other discs is bad.
 * Keep the predicate independent of game names and sector addresses. */
static int RcdMdxMarksAll55(const unsigned char *p,unsigned long bytes)
{
    unsigned long i;
    if (p==0) return 0;
    for (i=0;i<bytes;++i)
        if (p[i]!=0x55U) return 0;
    return 1;
}

static int RcdMdxDev31Bad55(const RCD_MDX_IMAGE *image,
                             const RCD_MDX_U8 *cooked)
{
    return image!=0 && image->RawSectorBytes==2144U &&
           image->SectorBytes==2048U && image->PayloadOffset==0U &&
           image->TableOffset==0U &&
           RcdMdxMarksAll55(cooked,2048UL);
}

#endif
