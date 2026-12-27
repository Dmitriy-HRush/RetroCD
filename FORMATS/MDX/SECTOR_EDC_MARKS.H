#ifndef RCDMDX_MARKS_CORE_H
#define RCDMDX_MARKS_CORE_H

#include "SECTOR_55_PATTERN.H"

/* Dev30 offline diagnostics. No guess about which game or LBA is protected.
 * Check raw MODE1 EDC only when the original 2352-byte IMG is supplied.
 * All helpers are C89 and do not depend on Windows or SCSI. */

#define RCD_MDX_MARKS_UNCHECKED (-1)
#define RCD_MDX_MARKS_GOOD       0
#define RCD_MDX_MARKS_BAD_EDC    1

static void RcdMdxMarksEdcTable(unsigned long table[256])
{
    unsigned long i,v,j;
    for (i=0;i<256UL;++i) {
        v=i;
        for (j=0;j<8UL;++j)
            v=(v>>1)^((v&1UL)?0xD8018001UL:0UL);
        table[i]=v;
    }
}

static int RcdMdxMarksMode1Edc(const unsigned char *raw,
                                const unsigned long table[256])
{
    unsigned long i,crc,stored;
    if (raw[0]!=0 || raw[11]!=0 || raw[15]!=1)
        return RCD_MDX_MARKS_UNCHECKED;
    for (i=1;i<11UL;++i)
        if (raw[i]!=0xFFU) return RCD_MDX_MARKS_UNCHECKED;
    crc=0;
    for (i=0;i<2064UL;++i)
        crc=(crc>>8)^table[(crc^raw[i])&255UL];
    stored=(unsigned long)raw[2064] |
           ((unsigned long)raw[2065]<<8) |
           ((unsigned long)raw[2066]<<16) |
           ((unsigned long)raw[2067]<<24);
    return ((crc&0xFFFFFFFFUL)==stored) ?
           RCD_MDX_MARKS_GOOD : RCD_MDX_MARKS_BAD_EDC;
}

#endif
