#ifndef RCD_BUS_RAW_BLOCK_AVAILABLE_H
#define RCD_BUS_RAW_BLOCK_AVAILABLE_H
/* Every exposed DATA LBA must have a stored 2352/2448 main-channel frame.
 * The embedding bus selects its existing ring-0 file handle bank. */
static BOOLEAN
RcdRawBlockAvailable(PRCD_UNIT_STATE Unit)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    ULONG i, end;
    if (Unit == NULL || !Unit->MediaPresent || Unit->SectorCount == 0 ||
        Unit->MountedImageType != RCD_IMAGE_TYPE_CUE_BIN ||
        Unit->DiscMap == NULL ||
        Unit->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER))
        return FALSE;
    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    if (hdr->Signature != RCD_DISC_MAP_SIGNATURE ||
        hdr->TotalBytes != Unit->DiscMapBytes ||
        hdr->FileCount == 0 || hdr->FileCount > RCD_DISC_MAP_MAX_FILES ||
        hdr->TrackCount == 0 || hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS ||
        hdr->TrackCount > (Unit->DiscMapBytes - sizeof(*hdr)) /
                          sizeof(RCD_DISC_TRACK_DESC))
        return FALSE;
    if (hdr->FileCount >
        (Unit->DiscMapBytes - sizeof(*hdr) -
         hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC)) /
        sizeof(RCD_DISC_FILE_DESC))
        return FALSE;
    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
                                  hdr->FileCount * sizeof(*files));
    if (tracks[0].DiscStartLba != 0 ||
        Unit->SectorCount > hdr->LeadOutLba)
        return FALSE;
    for (i = 0; i < hdr->TrackCount; ++i) {
        if (tracks[i].DiscStartLba >= Unit->SectorCount)
            break;
        end = (i + 1 < hdr->TrackCount) ?
              tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
        if (end <= tracks[i].DiscStartLba ||
            tracks[i].FileIndex >= hdr->FileCount ||
            (tracks[i].Mode != RCD_TRACK_MODE_MODE1_2352 &&
             tracks[i].Mode != RCD_TRACK_MODE_MODE2_2352) ||
            (tracks[i].SectorSize != 2352 &&
             tracks[i].SectorSize != 2448) ||
            files[tracks[i].FileIndex].SectorSize != tracks[i].SectorSize ||
            Unit->RCD_RAW_HANDLE_FIELD[tracks[i].FileIndex] == 0)
            return FALSE;
    }
    return TRUE;
}

#endif
