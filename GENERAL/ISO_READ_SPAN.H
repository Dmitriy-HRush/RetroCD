/* NT05d: contiguous cooked ISO read span, independent of OS and file I/O.
 * Requires x86 unsigned long (32 bits), as does ISO_DISC_MAP.H.
 * Caller owns a validated, stable map for the entire I/O operation.
 * Output is untouched on failure. No 64-bit multiply/divide helpers. */
#ifndef RCD_GENERAL_ISO_READ_SPAN_H
#define RCD_GENERAL_ISO_READ_SPAN_H
#include "ISO_DISC_MAP.H"
#include "TRACK_ADDRESS.H"

static int
RcdIsoReadSpan(const RCD_ISO_DISC_MAP *Map, unsigned long Lba,
               unsigned long Bytes, unsigned long MaxBytes,
               unsigned long *ByteOffset)
{
    unsigned long count, blocks, offset;
    const RCD_DISC_TRACK_DESC *track;

    if(!Map || !ByteOffset || !Bytes || Bytes>MaxBytes ||
       (Bytes & (RCD_ISO_SECTOR_BYTES-1)))
        return 0;
    track=&Map->Track;
    /* This fast path is deliberately only for contiguous cooked ISO. */
    if(Map->ImageType!=RCD_IMAGE_TYPE_ISO ||
       Map->FileCount!=1 || Map->TrackCount!=1 ||
       track->Number!=1 || track->FileIndex!=0 ||
       track->Mode!=RCD_TRACK_MODE_MODE1_2048 ||
       track->Flags!=RCD_TRACK_FLAG_DATA ||
       track->Index00!=RCD_DISC_TIME_NONE || track->Index01!=0 ||
       track->Pregap!=0 || track->Postgap!=0 ||
       track->DiscStartLba!=0 ||
       track->SectorSize!=RCD_ISO_SECTOR_BYTES ||
       track->PayloadOffset!=0 || track->PayloadSize!=RCD_ISO_SECTOR_BYTES ||
       Map->File.DiscBaseLba!=0 ||
       Map->File.SectorSize!=RCD_ISO_SECTOR_BYTES || Map->File.SizeHigh ||
       (Map->File.SizeLow & (RCD_ISO_SECTOR_BYTES-1)))
        return 0;

    count=Map->File.SizeLow>>11;
    blocks=Bytes>>11;
    if(count!=Map->LeadOutLba || count!=Map->File.FrameCount ||
       Lba>=count || blocks>count-Lba)
        return 0;

    /* With INDEX 01 and DiscStartLba both zero and Lba<count,
     * the shared formula is bounded by the 32-bit physical file size. */
    offset=RCD_TRACK_INDEX01_BYTE_OFFSET(track,Lba,unsigned long);
    if(Bytes>Map->File.SizeLow-offset)
        return 0;
    *ByteOffset=offset;
    return 1;
}
#endif
