#ifndef RCDMDX_MULTI_MOUNT_H
#define RCDMDX_MULTI_MOUNT_H

#include "MULTITRACK.H"

/* Separate v3 experimental mount ABI; v2 single-track packet is retained.
 * All transported fields are explicit little-endian-width 32-bit scalars.
 * Pointers and cache state never cross the IOCTL boundary. */
#define RCD_MDX_MULTI_MOUNT_SIGNATURE 0x3344584dU
#define RCD_MDX_MULTI_MOUNT_VERSION 3U
#define RCD_MDX_MULTI_MOUNT_ERRORS_VERSION 4U
/* Optional index table follows the legacy v3 track array.  Version 6 adds
 * the same sorted error-LBA suffix as v4 after that index table. */
#define RCD_MDX_MULTI_MOUNT_INDEX_VERSION 5U
#define RCD_MDX_MULTI_MOUNT_INDEX_ERRORS_VERSION 6U
/* DPM suffix variants preserve the existing optional index/error prefix.
 * 7=plain+DPM, 8=errors+DPM, 9=indexes+DPM, 10=both+DPM. */
#define RCD_MDX_MULTI_MOUNT_DPM_VERSION 7U
#define RCD_MDX_MULTI_MOUNT_ERRORS_DPM_VERSION 8U
#define RCD_MDX_MULTI_MOUNT_INDEX_DPM_VERSION 9U
#define RCD_MDX_MULTI_MOUNT_INDEX_ERRORS_DPM_VERSION 10U
/* v11: physical track array + mandatory logical INDEX01 array + shift.
 * No DPM/error suffix. Legacy validator rejects it until explicit opt-in. */
#define RCD_MDX_MULTI_AUDIO_VERSION 11U
#define RCD_MDX_MULTI_HAS_INDEX(v) ((v)==5U||(v)==6U||(v)==9U||(v)==10U)
#define RCD_MDX_MULTI_HAS_ERRORS(v) ((v)==4U||(v)==6U||(v)==8U||(v)==10U)
#define RCD_MDX_MULTI_HAS_DPM(v) ((v)>=7U&&(v)<=10U)
#define RCD_MDX_MULTI_MOUNT_PATH 260U

typedef struct RCD_MDX_MULTI_MOUNT_TRACK_TAG {
    RCD_MDX_U32 Number;
    RCD_MDX_U32 DiscLba;
    RCD_MDX_U32 SectorCount;
    RCD_MDX_U32 Audio;
    RCD_MDX_U32 BaseOffset;
    RCD_MDX_U32 RawSectorBytes;
    RCD_MDX_U32 PayloadOffset;
    RCD_MDX_U32 GroupSectors;
    RCD_MDX_U32 GroupCount;
    RCD_MDX_U32 TableOffset;
    RCD_MDX_U32 TableBytes;
} RCD_MDX_MULTI_MOUNT_TRACK;

typedef struct RCD_MDX_MULTI_MOUNT_TAG {
    RCD_MDX_U32 Signature;
    RCD_MDX_U32 Version;
    RCD_MDX_U32 TotalBytes;
    RCD_MDX_U32 Target;
    RCD_MDX_U32 ImageBytes;
    RCD_MDX_U32 FooterOffset;
    RCD_MDX_U32 LeadOutLba;
    RCD_MDX_U32 TrackCount;
    char AnsiPath[RCD_MDX_MULTI_MOUNT_PATH];
    RCD_MDX_U16 WidePath[RCD_MDX_MULTI_MOUNT_PATH];
    RCD_MDX_MULTI_MOUNT_TRACK Tracks[1];
} RCD_MDX_MULTI_MOUNT, *PRCD_MDX_MULTI_MOUNT;

#define RCD_MDX_MULTI_MOUNT_HEAD_BYTES \
    ((RCD_MDX_U32)(sizeof(RCD_MDX_MULTI_MOUNT) - \
                   sizeof(RCD_MDX_MULTI_MOUNT_TRACK)))

int RcdMdxAudioBuildPacket(const RCD_MDX_AUDIO_MAP *map,
                           RCD_MDX_U32 target,const char *path,
                           RCD_MDX_MULTI_MOUNT *packet,
                           RCD_MDX_U32 capacity,RCD_MDX_U32 *written);
int RcdMdxAudioValidatePacket(const RCD_MDX_MULTI_MOUNT *packet,
                              RCD_MDX_U32 bytes,RCD_MDX_MULTI_DISC *disc,
                              RCD_MDX_AUDIO_MAP *map);

/* Append a portable DPM wire profile after indexes/error LBAs. */
int RcdMdxMultiAppendDpm(RCD_MDX_MULTI_MOUNT *packet,
                         RCD_MDX_U32 capacity, RCD_MDX_U32 *written,
                         const RCD_MDX_U8 *profile,
                         RCD_MDX_U32 profileBytes);

/* Locate the validated DPM suffix (returns NULL for old versions). */
const RCD_MDX_U8 *RcdMdxMultiDpmSuffix(
    const RCD_MDX_MULTI_MOUNT *packet, RCD_MDX_U32 bytes,
    RCD_MDX_U32 *profileBytes);

int RcdMdxMultiBuildPacket(const RCD_MDX_MULTI_DISC *disc,
                           RCD_MDX_U32 target, const char *path,
                           RCD_MDX_MULTI_MOUNT *packet,
                           RCD_MDX_U32 capacity,
                           RCD_MDX_U32 *written);

int RcdMdxMultiValidatePacket(const RCD_MDX_MULTI_MOUNT *packet,
                              RCD_MDX_U32 bytes,
                              RCD_MDX_MULTI_DISC *disc);

/* Append one INDEX 01 LBA per track only if any differs from stored start.
 * Thus packets for older images remain binary-identical. */
int RcdMdxMultiAppendIndexes(RCD_MDX_MULTI_MOUNT *packet,
                              RCD_MDX_U32 capacity,RCD_MDX_U32 *written,
                              const RCD_MDX_MULTI_DISC *disc);

/* Optional v4 suffix: DWORD error count followed by sorted DWORD LBAs.
 * Old v3 packets remain byte-for-byte identical. */
int RcdMdxMultiAppendErrors(RCD_MDX_MULTI_MOUNT *packet,
                             RCD_MDX_U32 capacity,RCD_MDX_U32 *written,
                             const RCD_MDX_U8 *descriptor,
                             RCD_MDX_U32 descBytes,
                             RCD_MDX_U32 errorOffset,
                             RCD_MDX_U32 errorCount);

#endif
