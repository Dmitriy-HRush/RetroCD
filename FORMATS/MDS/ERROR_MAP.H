#ifndef RCD_MDS_ERRORS_CORE_H
#define RCD_MDS_ERRORS_CORE_H

/* Pure, allocation-free validation and lookup for the optional MDS v1
 * read-error extension. All fields are DWORDs, sorted ascending. The map
 * is validated once at mount; reads then use a logarithmic binary search. */
static PRCD_DISC_MDS_ERRORS
RcdMdsErrorsAt(PRCD_DISC_MAP_HEADER hdr, ULONG packetBytes)
{
    ULONG base;
    if (hdr == NULL || hdr->Version != RCD_DISC_MAP_VERSION_MDS_ERR ||
        hdr->ImageType != RCD_IMAGE_TYPE_CUE_BIN ||
        hdr->FileCount != 1 ||
        hdr->TrackCount == 0 || hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS ||
        packetBytes < sizeof(*hdr))
        return NULL;
    base = sizeof(*hdr) + sizeof(RCD_DISC_FILE_DESC) +
           hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC);
    if (packetBytes < base + sizeof(RCD_DISC_MDS_ERRORS))
        return NULL;
    return (PRCD_DISC_MDS_ERRORS)((PUCHAR)hdr + base);
}

/* Shared by the original RMAP and the normalized NT mount suffix. */
static BOOLEAN
RcdMdsErrorListValid(const ULONG *list,ULONG count,ULONG leadout)
{
    ULONG i;
    if(!list || !count || count>RCD_MDS_MAX_ERROR_LBAS)return FALSE;
    for(i=0;i<count;++i)
        if(list[i]>=leadout || (i && list[i]<=list[i-1]))return FALSE;
    return TRUE;
}

/* Find the first listed LBA in a span, without wrapping first+blocks. */
static BOOLEAN
RcdMdsFirstBadLba(const ULONG *list,ULONG count,ULONG first,ULONG blocks,
                  ULONG *failed)
{
    ULONG lo=0,hi=count,mid;
    if(!list || !count || !blocks || !failed)return FALSE;
    while(lo<hi){
        mid=lo+(hi-lo)/2;
        if(list[mid]<first)lo=mid+1;
        else hi=mid;
    }
    if(lo==count || list[lo]-first>=blocks)return FALSE;
    *failed=list[lo];return TRUE;
}

static BOOLEAN
RcdMdsErrorsValid(PRCD_DISC_MAP_HEADER hdr, ULONG packetBytes)
{
    PRCD_DISC_MDS_ERRORS errors;
    ULONG *list;
    ULONG count, base;
    errors = RcdMdsErrorsAt(hdr, packetBytes);
    if (errors == NULL || hdr->TotalBytes != packetBytes)
        return FALSE;
    count = errors->ErrorCount;
    base = (ULONG)((PUCHAR)errors - (PUCHAR)hdr);
    if (count == 0 || count > RCD_MDS_MAX_ERROR_LBAS ||
        count > (packetBytes - base - sizeof(*errors)) / sizeof(ULONG) ||
        packetBytes != base + sizeof(*errors) + count * sizeof(ULONG))
        return FALSE;
    list = (ULONG *)((PUCHAR)errors + sizeof(*errors));
    return RcdMdsErrorListValid(list,count,hdr->LeadOutLba);
}

static BOOLEAN
RcdMdsHasBadLba(PRCD_DISC_MAP_HEADER hdr, ULONG packetBytes, ULONG lba)
{
    PRCD_DISC_MDS_ERRORS errors;
    ULONG *list,failed;
    errors = RcdMdsErrorsAt(hdr, packetBytes);
    if (errors == NULL) return FALSE;
    list = (ULONG *)((PUCHAR)errors + sizeof(*errors));
    return RcdMdsFirstBadLba(list,errors->ErrorCount,lba,1,&failed);
}

#endif /* RCD_MDS_ERRORS_CORE_H */
