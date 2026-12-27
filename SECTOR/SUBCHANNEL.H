#ifndef RCDSUB_CORE_H
#define RCDSUB_CORE_H

#include "SUB96.H"

/* CloneCD sidecars use deinterleaved P (0..11), Q (12..23), R-W (24..95).
 * No whole-file buffering and no mutating or repairing original Q bytes.
 * Both Win9x buses call these pure C89 helpers in their VMM read workers. */

static int RcdCcdIndexRecordsValid(const RCD_DISC_CCD_INDEX *index,
    unsigned long count,unsigned long tracks,unsigned long lead)
{
    unsigned long i;
    if(count>RCD_CCD_MAX_INDEX_RECORDS || (count && !index))return 0;
    for (i = 0; i < count; ++i) {
        if (index[i].Track < 1 || index[i].Track > tracks ||
            index[i].Index > 99 || index[i].Lba >= lead)
            return 0;
        if (i && (index[i].Track < index[i - 1].Track ||
            (index[i].Track == index[i - 1].Track &&
             (index[i].Index <= index[i - 1].Index ||
              index[i].Lba < index[i - 1].Lba))))
            return 0;
    }
    return 1;
}
static unsigned char RcdCcdIndexRecordsAt(const RCD_DISC_CCD_INDEX *index,
    unsigned long count,unsigned long track,unsigned long lba,unsigned char fallback)
{
    unsigned long i;
    unsigned char result=fallback;
    for(i=0;i<count;++i){
        if(index[i].Track>track)break;
        if(index[i].Track==track && index[i].Lba<=lba)
            result=(unsigned char)index[i].Index;
    }
    return result;
}

static PRCD_DISC_CCD_EXTRA
RcdCcdExtraAt(PRCD_DISC_MAP_HEADER hdr, unsigned long mapBytes)
{
    unsigned long base;
    PRCD_DISC_CCD_EXTRA extra;
    PRCD_DISC_CCD_INDEX index;
    if (hdr == NULL || hdr->Signature != RCD_DISC_MAP_SIGNATURE ||
        hdr->Version != RCD_DISC_MAP_VERSION_CCD ||
        hdr->ImageType != RCD_IMAGE_TYPE_CCD ||
        hdr->FileCount == 0 || hdr->FileCount > RCD_DISC_MAP_MAX_FILES ||
        hdr->TrackCount == 0 || hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS)
        return NULL;
    base = sizeof(*hdr) + hdr->FileCount * sizeof(RCD_DISC_FILE_DESC) +
           hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC);
    if (mapBytes < base + sizeof(*extra)) return NULL;
    extra = (PRCD_DISC_CCD_EXTRA)((unsigned char *)hdr + base);
    if (extra->IndexCount > RCD_CCD_MAX_INDEX_RECORDS ||
        mapBytes != base + sizeof(*extra) +
                    extra->IndexCount * sizeof(RCD_DISC_CCD_INDEX) ||
        hdr->TotalBytes != mapBytes ||
        extra->SubPath[RCD_DISC_MAP_PATH - 1] != 0 ||
        (extra->SubPath[0] == 0 && extra->SubBytes != 0) ||
        (extra->SubPath[0] != 0 &&
         (hdr->LeadOutLba > 0xFFFFFFFFUL / 96UL ||
          extra->SubBytes != hdr->LeadOutLba * 96UL)))
        return NULL;
    index = (PRCD_DISC_CCD_INDEX)(extra + 1);
    if (!RcdCcdIndexRecordsValid(index, extra->IndexCount, hdr->TrackCount, hdr->LeadOutLba)) return NULL;
    return extra;
}

static unsigned char
RcdCcdIndexAt(PRCD_DISC_MAP_HEADER hdr, unsigned long mapBytes,
              unsigned long track, unsigned long lba)
{
    PRCD_DISC_CCD_EXTRA extra = RcdCcdExtraAt(hdr, mapBytes);
    if (!extra) return 1;
    return RcdCcdIndexRecordsAt((const RCD_DISC_CCD_INDEX*)(extra+1),
                               extra->IndexCount,track,lba,1);
}

#endif
