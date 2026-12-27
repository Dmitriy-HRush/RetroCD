/* Alcohol MDS v1 extra-block scanning shared with portable regression tests.
 * No external API beyond FILE/fseek/fread; caller provides DWORD/BYTE and
 * the MDS limits from the unchanged Disc Map definitions.
 * Keep these functions identical to their validated original implementation. */
#ifndef RCD_MDS_V1_EXTRA_BLOCKS_H
#define RCD_MDS_V1_EXTRA_BLOCKS_H

static DWORD RcdMdsU16(const BYTE *p)
{
    return (DWORD)p[0] | ((DWORD)p[1] << 8);
}

static DWORD RcdMdsU32(const BYTE *p)
{
    return RcdMdsU16(p) | (RcdMdsU16(p+2) << 16);
}

static int RcdMdsReadAt(FILE *fp, DWORD pos, BYTE *dst, DWORD len)
{
    if (pos > 0x7FFFFFFFUL || len > 0x7FFFFFFFUL - pos)
        return 0;
    if (fseek(fp, (long)pos, SEEK_SET) != 0)
        return 0;
    return fread(dst, 1, (size_t)len, fp) == (size_t)len;
}

/* MDS v1 header+0x54 references {count, offset[count]}. Each referenced
 * block starts with a DWORD type: 1 = DPM, 2 = read-error LBA list.
 * Legacy Alcohol images have one block; newer images may have both.
 * Keep the bounded metadata scan independent of the MDF payload. */
#define RCD_MDS_MAX_EXTRA_BLOCKS 16UL
static DWORD RcdMdsFindExtraBlock(FILE *fp, const BYTE *header,
                                 DWORD kind, BYTE desc[16])
{
    BYTE word[4];
    DWORD ptr, count, i, blockOffset;
    ptr=RcdMdsU32(header+84);
    if (!ptr || ptr>0x7FFFFFFFUL-4UL ||
        !RcdMdsReadAt(fp,ptr,word,sizeof(word)))
        return 0;
    count=RcdMdsU32(word);
    if (!count || count>RCD_MDS_MAX_EXTRA_BLOCKS ||
        ptr>0x7FFFFFFFUL-4UL-count*4UL)
        return 0;
    for (i=0;i<count;++i) {
        if (!RcdMdsReadAt(fp,ptr+4UL+i*4UL,word,sizeof(word)))
            return 0;
        blockOffset=RcdMdsU32(word);
        if (!blockOffset || blockOffset>0x7FFFFFFFUL-16UL ||
            !RcdMdsReadAt(fp,blockOffset,desc,16UL))
            continue;
        if (RcdMdsU32(desc)==kind)
            return blockOffset;
    }
    return 0;
}

/* Explicit unreadable-sector LBA list (MDS extra block type 2).
 * The descriptor layout is {2,4,1,count,LBA[count]}; malformed or
 * oversized tables are ignored, keeping the raw EDC/ECC fallback. */
static DWORD RcdMdsErrorRecords(FILE *fp, const BYTE *header,
                                DWORD *recordsOffset)
{
    BYTE desc[16];
    DWORD blockOffset, count;
    *recordsOffset=0;
    blockOffset=RcdMdsFindExtraBlock(fp,header,2UL,desc);
    if (!blockOffset || RcdMdsU32(desc+4)!=4UL ||
        RcdMdsU32(desc+8)!=1UL)
        return 0;
    count=RcdMdsU32(desc+12);
    if (!count || count>RCD_MDS_MAX_ERROR_LBAS ||
        blockOffset+16UL>0x7FFFFFFFUL-count*4UL)
        return 0;
    *recordsOffset=blockOffset+16UL;
    return count;
}

/* Optional DPM (MDS extra block type 1).
 * Layout: {1,start,resolution,count,angle[count]}.
 * Older one-block MDS files take the same path. */
static DWORD RcdMdsDpmRecords(FILE *fp, const BYTE *header,
                              DWORD *valuesOffset, DWORD *startOut,
                              DWORD *resolutionOut)
{
    BYTE desc[16];
    DWORD blockOffset, count, start, resolution;
    *valuesOffset=0;
    *startOut=0;
    *resolutionOut=0;
    blockOffset=RcdMdsFindExtraBlock(fp,header,1UL,desc);
    if (!blockOffset)
        return 0;
    start=RcdMdsU32(desc+4);
    resolution=RcdMdsU32(desc+8);
    count=RcdMdsU32(desc+12);
    if (!resolution || resolution>RCD_MDS_DPM_MAX_RESOLUTION ||
        count<2UL || count>RCD_MDS_DPM_MAX_ENTRIES ||
        blockOffset+16UL>0x7FFFFFFFUL-count*4UL)
        return 0;
    *valuesOffset=blockOffset+16UL;
    *startOut=start;
    *resolutionOut=resolution;
    return count;
}

#endif /* RCD_MDS_V1_EXTRA_BLOCKS_H */
