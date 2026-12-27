/* Identical Win95 and Win98 packet/extension checks, extracted from
 * their working 0.87 mount paths.  This does not open files or alter
 * target, media, IOS or SCSI state.  Requires MDS/DPM/CCD/NRG helpers. */
#ifndef RCD_GENERAL_DISC_MAP_VALIDATE_H
#define RCD_GENERAL_DISC_MAP_VALIDATE_H

/* The shared validator calls RcdMdsErrorsValid below.  It must be
 * declared before first use in VC5 (implicit int is not BOOLEAN).
 * SECTOR_ERROR.H includes the same header later; its guard prevents
 * duplicate definitions. */
#include "..\\FORMATS\\MDS\\ERROR_MAP.H"

static NTSTATUS
RcdValidateDiscMapPacket(PRCD_DISC_MAP_HEADER hdr, ULONG InputBytes,
                         PULONG ExpectedBytes,
                         PRCD_DISC_CCD_EXTRA *CcdExtraOut)
{
    ULONG expected;
    PRCD_DISC_CCD_EXTRA ccdExtra;

    if (hdr->Signature != RCD_DISC_MAP_SIGNATURE ||
        !((hdr->Version == RCD_DISC_MAP_VERSION &&
           hdr->ImageType == RCD_IMAGE_TYPE_CUE_BIN) ||
          (hdr->Version == RCD_DISC_MAP_VERSION_MDS_ERR &&
           hdr->ImageType == RCD_IMAGE_TYPE_CUE_BIN) ||
          (hdr->Version == RCD_DISC_MAP_VERSION_MDS_DPM &&
           hdr->ImageType == RCD_IMAGE_TYPE_CUE_BIN) ||
          ((hdr->Version == RCD_DISC_MAP_VERSION_MDS_V2 ||
             hdr->Version == RCD_DISC_MAP_VERSION_MDS_V2_DPM) &&
           hdr->ImageType == RCD_IMAGE_TYPE_CUE_BIN) ||
          (RCD_DISC_IS_MDS_V2_MULTI(hdr->Version) &&
           hdr->ImageType == RCD_IMAGE_TYPE_CUE_BIN) ||
          (hdr->Version == RCD_DISC_MAP_VERSION_NRG &&
           hdr->ImageType == RCD_IMAGE_TYPE_NRG) ||
          (hdr->Version == RCD_DISC_MAP_VERSION_CCD &&
           hdr->ImageType == RCD_IMAGE_TYPE_CCD)) ||
        hdr->FileCount == 0 || hdr->FileCount > RCD_DISC_MAP_MAX_FILES ||
        hdr->TrackCount == 0 || hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS)
        return STATUS_INVALID_PARAMETER;

    expected = sizeof(RCD_DISC_MAP_HEADER) +
               hdr->FileCount * sizeof(RCD_DISC_FILE_DESC) +
               hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC);
    if (RcdDiscHasAbsoluteTrackOffsets(hdr))
        expected += hdr->TrackCount * sizeof(RCD_DISC_NRG_OFFSET);
    if (hdr->Version == RCD_DISC_MAP_VERSION_MDS_ERR) {
        if (!RcdMdsErrorsValid(hdr,InputBytes))
            return STATUS_INVALID_PARAMETER;
        expected=hdr->TotalBytes;
    }
    if (RCD_DISC_HAS_DPM(hdr->Version)) {
        if (!RcdMdsDpmValid(hdr,InputBytes))
            return STATUS_INVALID_PARAMETER;
        expected=hdr->TotalBytes;
    }
    ccdExtra = NULL;
    if (hdr->ImageType == RCD_IMAGE_TYPE_CCD) {
        ccdExtra = RcdCcdExtraAt(hdr, InputBytes);
        if (ccdExtra == NULL) return STATUS_INVALID_PARAMETER;
        expected = hdr->TotalBytes;
    }
    if (hdr->TotalBytes != expected || InputBytes != expected)
        return STATUS_INVALID_PARAMETER;
    if (RcdDiscHasAbsoluteTrackOffsets(hdr) &&
        !RcdNrgMapOffsetsValid(hdr))
        return STATUS_INVALID_PARAMETER;

    *ExpectedBytes = expected;
    *CcdExtraOut = ccdExtra;
    return STATUS_SUCCESS;
}

static NTSTATUS
RcdValidateDiscMapLayout(PRCD_DISC_MAP_HEADER hdr,
                         PRCD_DISC_FILE_DESC files,
                         PRCD_DISC_TRACK_DESC tracks,
                         PRCD_DISC_TRACK_DESC *DataTrackOut)
{
    ULONG i;
    PRCD_DISC_TRACK_DESC dataTrack;

    dataTrack = NULL;
    for (i = 0; i < hdr->FileCount; i++) {
        files[i].Path[RCD_DISC_MAP_PATH - 1] = 0;
        files[i].Type[RCD_DISC_MAP_FILETYPE - 1] = 0;
        if (files[i].Path[0] == 0 || files[i].SizeHigh != 0 ||
            (files[i].SectorSize != 2048 && files[i].SectorSize != 2352 &&
             files[i].SectorSize != 2448 &&
             !(RCD_DISC_IS_MDS_V2(hdr->Version) &&
               files[i].SectorSize == 2144)) ||
            files[i].FrameCount == 0)
            return STATUS_INVALID_PARAMETER;
    }

    for (i = 0; i < hdr->TrackCount; i++) {
        if (tracks[i].Number == 0 || tracks[i].Number > 99 ||
            tracks[i].FileIndex >= hdr->FileCount ||
            tracks[i].Index01 == RCD_DISC_TIME_NONE ||
            (tracks[i].SectorSize != 2048 && tracks[i].SectorSize != 2352 &&
             tracks[i].SectorSize != 2448 &&
             !(RCD_DISC_IS_MDS_V2(hdr->Version) &&
               tracks[i].SectorSize == 2144)))
            return STATUS_INVALID_PARAMETER;

        if (i != 0 && tracks[i].DiscStartLba < tracks[i - 1].DiscStartLba)
            return STATUS_INVALID_PARAMETER;

        if (tracks[i].Mode != RCD_TRACK_MODE_MODE1_2048 &&
            tracks[i].Mode != RCD_TRACK_MODE_MODE1_2352 &&
            tracks[i].Mode != RCD_TRACK_MODE_MODE2_2352 &&
            tracks[i].Mode != RCD_TRACK_MODE_AUDIO)
            return STATUS_NOT_SUPPORTED;

        if (tracks[i].SectorSize == 2448 &&
            ((tracks[i].Flags & RCD_TRACK_FLAG_SUBCHANNEL) == 0 ||
             files[tracks[i].FileIndex].SectorSize != 2448))
            return STATUS_INVALID_PARAMETER;

        if ((hdr->Version == RCD_DISC_MAP_VERSION_MDS_V2 ||
             hdr->Version == RCD_DISC_MAP_VERSION_MDS_V2_DPM) &&
            (hdr->TrackCount != 1 || tracks[i].SectorSize != 2144 ||
             tracks[i].Mode != RCD_TRACK_MODE_MODE1_2048 ||
             tracks[i].PayloadOffset != 0 ||
             tracks[i].PayloadSize != RCD_SECTOR_SIZE ||
             files[tracks[i].FileIndex].SectorSize != 2144))
            return STATUS_INVALID_PARAMETER;

        if (RCD_DISC_IS_MDS_V2_MULTI(hdr->Version) &&
            tracks[i].SectorSize == 2144UL &&
            (tracks[i].Mode != RCD_TRACK_MODE_MODE1_2048 ||
             tracks[i].PayloadOffset != 0UL ||
             tracks[i].PayloadSize != RCD_SECTOR_SIZE ||
             (tracks[i].Flags & RCD_TRACK_FLAG_SUBCHANNEL) == 0 ||
             files[tracks[i].FileIndex].SectorSize != 2144UL))
            return STATUS_INVALID_PARAMETER;

        if (tracks[i].Mode == RCD_TRACK_MODE_MODE2_2352 &&
            ((tracks[i].SectorSize != 2352 &&
              tracks[i].SectorSize != 2448) ||
             tracks[i].PayloadOffset != 24 ||
             (tracks[i].Flags & RCD_TRACK_FLAG_VAR_PAYLOAD) == 0))
            return STATUS_INVALID_PARAMETER;

        if (dataTrack == NULL &&
            (tracks[i].Mode == RCD_TRACK_MODE_MODE1_2048 ||
             tracks[i].Mode == RCD_TRACK_MODE_MODE1_2352 ||
             tracks[i].Mode == RCD_TRACK_MODE_MODE2_2352))
            dataTrack = &tracks[i];
    }

    /* Subtract only after ordering the LBAs: addition can wrap ULONG. */
    if (dataTrack == NULL ||
        hdr->LeadOutLba <= dataTrack->DiscStartLba ||
        hdr->LeadOutLba - dataTrack->DiscStartLba <= 16UL)
        return STATUS_NOT_SUPPORTED;

    *DataTrackOut = dataTrack;
    return STATUS_SUCCESS;
}

#endif /* RCD_GENERAL_DISC_MAP_VALIDATE_H */
