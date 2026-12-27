/* NT05c.1: internal single-track cooked ISO geometry.
 * Shares RCDDISC track fields/constants, not the narrow-path wire packet.
 * No file I/O, PVD parsing, allocation, platform state or publication.
 * All sizes and LBAs are unsigned 32-bit on the supported x86 targets. */
#ifndef RCD_GENERAL_ISO_DISC_MAP_H
#define RCD_GENERAL_ISO_DISC_MAP_H
#include "RCDDISC.H"

#define RCD_ISO_SECTOR_BYTES 2048UL

typedef struct _RCD_ISO_FILE_GEOMETRY {
    unsigned long SizeLow;
    unsigned long SizeHigh;
    unsigned long SectorSize;
    unsigned long FrameCount;
    unsigned long DiscBaseLba;
} RCD_ISO_FILE_GEOMETRY;

typedef struct _RCD_ISO_DISC_MAP {
    unsigned long ImageType;
    unsigned long FileCount;
    unsigned long TrackCount;
    unsigned long LeadOutLba;
    RCD_ISO_FILE_GEOMETRY File;
    RCD_DISC_TRACK_DESC Track;
} RCD_ISO_DISC_MAP, *PRCD_ISO_DISC_MAP;

/* Internal ABI only. Not a mount IOCTL or RCD_DISC_MAP_HEADER. */
typedef char RCD_ISO_MAP_84[(sizeof(RCD_ISO_DISC_MAP)==84)?1:-1];

/* On failure the caller's map is not modified. Bounds are caller policy.
 * This geometry is based on physical file length, not PVD volume size.
 * The caller still has to validate the image and own the file handle. */
static int
RcdBuildIsoDiscMap(PRCD_ISO_DISC_MAP Map, unsigned long SizeLow,
                   unsigned long SizeHigh, unsigned long MinSectors,
                   unsigned long MaxSectors)
{
    unsigned long count;
    if(!Map || SizeHigh || (SizeLow & (RCD_ISO_SECTOR_BYTES-1)))
        return 0;
    count=SizeLow>>11;
    if(!count || count<MinSectors || count>MaxSectors)
        return 0;

    Map->ImageType=RCD_IMAGE_TYPE_ISO;
    Map->FileCount=1;
    Map->TrackCount=1;
    Map->LeadOutLba=count;
    Map->File.SizeLow=SizeLow;
    Map->File.SizeHigh=0;
    Map->File.SectorSize=RCD_ISO_SECTOR_BYTES;
    Map->File.FrameCount=count;
    Map->File.DiscBaseLba=0;

    Map->Track.Number=1;
    Map->Track.FileIndex=0;
    Map->Track.Mode=RCD_TRACK_MODE_MODE1_2048;
    Map->Track.Flags=RCD_TRACK_FLAG_DATA;
    Map->Track.Index00=RCD_DISC_TIME_NONE;
    Map->Track.Index01=0;
    Map->Track.Pregap=0;
    Map->Track.Postgap=0;
    Map->Track.DiscStartLba=0;
    Map->Track.SectorSize=RCD_ISO_SECTOR_BYTES;
    Map->Track.PayloadOffset=0;
    Map->Track.PayloadSize=RCD_ISO_SECTOR_BYTES;
    return 1;
}
#endif
