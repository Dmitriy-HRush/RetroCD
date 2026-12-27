#ifndef RCD_SECTOR_ERROR_CORE_H
#define RCD_SECTOR_ERROR_CORE_H

/* RetroCD 0.80 dev34: shared, allocation-free sector-error decisions.
 *
 * This header deliberately does not read files, build a speculative map,
 * modify SCSI sense state or allocate buffers. Win95 and Win98 retain their
 * own proven transport and async completion paths. Only the format-specific
 * classification is shared.
 *
 * RCDDISC.H, MOUNT_PACKET.H and the CD integrity core are included by the
 * driver before this header. The dependencies below have their own guards.
 */
#include "..\FORMATS\MDS\ERROR_MAP.H"
#include "..\FORMATS\MDX\SECTOR_55_PATTERN.H"
#include "CD_INTEGRITY.H"

static int RcdSectorErrorHasMap(PRCD_DISC_MAP_HEADER hdr)
{
    return hdr != 0 && hdr->Version == RCD_DISC_MAP_VERSION_MDS_ERR;
}

/* MDS v1 provides an authoritative, already validated, sorted LBA list.
 * Do not infer errors from ECC anomalies elsewhere on this kind of disc. */
static int RcdSectorErrorMappedLba(PRCD_DISC_MAP_HEADER hdr,
                                   unsigned long packetBytes,
                                   unsigned long lba)
{
    return RcdSectorErrorHasMap(hdr) &&
           RcdMdsHasBadLba(hdr,packetBytes,lba);
}

/* Only the decoded 2048+96 MDX variant carries this established marker.
 * Plain ISO/MODE1-2048 payloads must never be interpreted as error marks. */
static int RcdSectorErrorMdxCooked(const RCD_MDX_IMAGE *image,
                                   const unsigned char *cooked)
{
    return RcdMdxDev31Bad55(image,cooked);
}

/* MDS v2.1 has a different map ABI, but the same 2048+96 backing layout.
 * Verify the mode/stride so unrelated MDS sectors cannot match by accident. */
static int RcdSectorErrorMdsV2CookedVersion(unsigned long version,
                                     const RCD_DISC_TRACK_DESC *track,
                                     const unsigned char *cooked)
{
    return track != 0 && cooked != 0 &&
           (version == RCD_DISC_MAP_VERSION_MDS_V2 ||
            (version == RCD_DISC_MAP_VERSION_MDS_V2_MULTI &&
             (track->Flags & RCD_TRACK_FLAG_SUBCHANNEL) != 0)) &&
           track->Mode == RCD_TRACK_MODE_MODE1_2048 &&
           track->SectorSize == 2144UL &&
           track->PayloadOffset == 0UL &&
           track->PayloadSize == 2048UL &&
           RcdMdxMarksAll55(cooked,2048UL);
}

static int RcdSectorErrorMdsV2Cooked(PRCD_DISC_MAP_HEADER hdr,
                                     PRCD_DISC_TRACK_DESC track,
                                     const unsigned char *cooked)
{
    return hdr != 0 && RcdSectorErrorMdsV2CookedVersion(hdr->Version,track,cooked);
}

/* FullCheck is used for raw READ CD and armed diagnostic probes. Ordinary
 * cooked reads use the fast EDC-only validator, preserving dev15 behavior.
 * A validated MDS v1 error list takes precedence over raw EDC/ECC. */
static int RcdSectorErrorRawIntegrity(PRCD_DISC_MAP_HEADER hdr,
                                      const unsigned char *raw,
                                      int expectedMode2, int fullCheck)
{
    if (RcdSectorErrorHasMap(hdr)) return RCD_CD_GOOD;
    return fullCheck ?
        RcdCdCheckRaw2352(raw,expectedMode2) :
        RcdCdCheckRaw2352Edc(raw,expectedMode2);
}

static int RcdSectorErrorRejectRaw(int integrity, int strictEcc)
{
    return integrity == RCD_CD_BAD_EDC ||
           (strictEcc && integrity == RCD_CD_BAD_ECC);
}

#endif /* RCD_SECTOR_ERROR_CORE_H */
