#ifndef RCD_MDS_DPM_MAP_CORE_H
#define RCD_MDS_DPM_MAP_CORE_H
/* Optional format-independent DPM suffix for MDS v7, v8, and v9 maps. */
static PRCD_DISC_MDS_DPM
RcdMdsDpmAt(PRCD_DISC_MAP_HEADER hdr, ULONG packetBytes)
{
    ULONG base;
    if (hdr == NULL ||
        hdr->Signature != RCD_DISC_MAP_SIGNATURE ||
        !RCD_DISC_HAS_DPM(hdr->Version) ||
        hdr->ImageType != RCD_IMAGE_TYPE_CUE_BIN ||
        hdr->FileCount == 0 || hdr->FileCount > RCD_DISC_MAP_MAX_FILES ||
        (hdr->Version == RCD_DISC_MAP_VERSION_MDS_DPM &&
         hdr->FileCount != 1) ||
        hdr->TrackCount == 0 || hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS ||
        packetBytes < sizeof(*hdr))
        return NULL;
    base = sizeof(*hdr) + hdr->FileCount * sizeof(RCD_DISC_FILE_DESC) +
           hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC);
    if (RCD_DISC_IS_MDS_V2_MULTI(hdr->Version))
        base += hdr->TrackCount * sizeof(RCD_DISC_NRG_OFFSET);
    if (packetBytes < base ||
        packetBytes - base < sizeof(RCD_DISC_MDS_DPM))
        return NULL;
    return (PRCD_DISC_MDS_DPM)((PUCHAR)hdr + base);
}
static BOOLEAN
RcdMdsDpmValid(PRCD_DISC_MAP_HEADER hdr, ULONG packetBytes)
{
    PRCD_DISC_MDS_DPM dpm;
    ULONG base;
    dpm = RcdMdsDpmAt(hdr, packetBytes);
    if (dpm == NULL || packetBytes != hdr->TotalBytes)
        return FALSE;
    base = (ULONG)((PUCHAR)dpm - (PUCHAR)hdr);
    return RcdDpmProfileValid((PRCD_DPM_PROFILE)dpm,
                              packetBytes - base, hdr->LeadOutLba);
}
#endif
