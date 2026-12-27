#ifndef RCDNRG_OFFSET_H
#define RCDNRG_OFFSET_H
#include "../../GENERAL/TRACK_ADDRESS.H"

/* Shared BUS95/BUS98 absolute-byte mapping. For CUE/MDS v1 this is
 * exactly the historical Index01-relative multiplication. For NRG v2 and
 * MDS v2 multitrack, one absolute byte offset is appended per track. No changes
 * to worker callbacks, IOCTL number, the CUE map layout or file I/O API. */
static BOOLEAN
RcdDiscHasAbsoluteTrackOffsets(PRCD_DISC_MAP_HEADER Header)
{
    return (Header->Version==RCD_DISC_MAP_VERSION_NRG &&
            Header->ImageType==RCD_IMAGE_TYPE_NRG) ||
           (RCD_DISC_IS_MDS_V2_MULTI(Header->Version) &&
            Header->ImageType==RCD_IMAGE_TYPE_CUE_BIN);
}

static ULONGLONG
RcdDiscTrackByteOffset(PRCD_DISC_MAP_HEADER Header,
                       PRCD_DISC_TRACK_DESC Track, ULONG Lba)
{
    if (RcdDiscHasAbsoluteTrackOffsets(Header)) {
        PRCD_DISC_FILE_DESC files;
        PRCD_DISC_TRACK_DESC tracks;
        PRCD_DISC_NRG_OFFSET offsets;
        ULONG idx;
        files=(PRCD_DISC_FILE_DESC)((PUCHAR)Header+sizeof(*Header));
        tracks=(PRCD_DISC_TRACK_DESC)((PUCHAR)files+
                           Header->FileCount*sizeof(*files));
        idx=(ULONG)(Track-tracks);
        if (Header->Version==RCD_DISC_MAP_VERSION_NRG &&
            Header->ImageType==RCD_IMAGE_TYPE_NRG &&
            Track->Postgap!=0) {
            ULONG end=(idx+1UL<Header->TrackCount) ?
                        tracks[idx+1UL].DiscStartLba : Header->LeadOutLba;
            ULONG total;
            if (end<=Track->DiscStartLba)
                return ((ULONGLONG)0xFFFFFFFFUL + (ULONGLONG)1UL);
            total=end-Track->DiscStartLba;
            /* Gap sectors have no track payload. Return an invalid
             * offset instead of reading bytes of the following track. */
            if (Track->Postgap>=total ||
                Lba<Track->DiscStartLba ||
                Lba-Track->DiscStartLba>=total-Track->Postgap)
                return ((ULONGLONG)0xFFFFFFFFUL + (ULONGLONG)1UL);
        }
        offsets=(PRCD_DISC_NRG_OFFSET)((PUCHAR)tracks+
                           Header->TrackCount*sizeof(*tracks));
        /* Mount rejects nonzero high halves. Avoid 64-bit shifts on
         * ancient kernel C compilers (and unexpected CRT helpers). */
        return RCD_TRACK_ABSOLUTE_BYTE_OFFSET(offsets[idx].Index1ByteLow,
                                              Track,Lba,ULONGLONG);
    }
    return RCD_TRACK_INDEX01_BYTE_OFFSET(Track,Lba,ULONGLONG);
}

/* Must be called only AFTER TotalBytes/Version/TrackCount/FileCount have
 * been validated against the incoming IOCTL buffer length. */
#ifndef RCD_NRG_NO_VALIDATOR
static BOOLEAN
RcdNrgMapOffsetsValid(PRCD_DISC_MAP_HEADER Header)
{
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_NRG_OFFSET offsets;
    ULONG i;
    if (!RcdDiscHasAbsoluteTrackOffsets(Header))
        return FALSE;
    files=(PRCD_DISC_FILE_DESC)((PUCHAR)Header+sizeof(*Header));
    tracks=(PRCD_DISC_TRACK_DESC)((PUCHAR)files+
                                 Header->FileCount*sizeof(*files));
    offsets=(PRCD_DISC_NRG_OFFSET)((PUCHAR)tracks+
                                  Header->TrackCount*sizeof(*tracks));
    for (i=0;i<Header->TrackCount;i++) {
        ULONG fi=tracks[i].FileIndex;
        ULONG end=(i+1<Header->TrackCount) ?
                      tracks[i+1].DiscStartLba:Header->LeadOutLba;
        ULONGLONG count,last;
        if (fi>=Header->FileCount || offsets[i].Index1ByteHigh!=0 ||
            tracks[i].Index01!=0 || end<=tracks[i].DiscStartLba ||
            files[fi].SectorSize!=tracks[i].SectorSize)
            return FALSE;
        count=(ULONGLONG)(end-tracks[i].DiscStartLba);
        if (Header->Version==RCD_DISC_MAP_VERSION_NRG &&
            Header->ImageType==RCD_IMAGE_TYPE_NRG) {
            if ((ULONGLONG)tracks[i].Postgap>=count)
                return FALSE;
            count-=(ULONGLONG)tracks[i].Postgap;
        }
        last=(ULONGLONG)offsets[i].Index1ByteLow +
             count*(ULONGLONG)tracks[i].SectorSize;
        if (last>(ULONGLONG)files[fi].SizeLow ||
            last>(ULONGLONG)0xFFFFFFFFUL)
            return FALSE;
    }
    return TRUE;
}
#endif

#endif
