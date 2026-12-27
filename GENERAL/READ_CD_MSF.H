#ifndef RCD_READ_CD_MSF_H
#define RCD_READ_CD_MSF_H
#include "SCSI_BOUNDS.H"

/* MMC READ CD MSF (B9h), cooked 2048-byte user-data subset.
 *
 * Deliberately pure C89, with no kernel imports and no special LBAs.
 * The ending MSF address is exclusive. Physical addresses before LBA 0
 * and after the validated data capacity are not backed by RetroCD.
 * Both Win9x drivers can use this decoder before their existing READ(10)
 * deferred-I/O path. The remainder of MMC's raw/subchannel combinations
 * is not advertised as supported.
 *
 * Caller provides UCHAR, ULONG, PULONG with Win9x (32-bit) definitions.
 */
#define RCD_MSF_DATA_OK             0UL
#define RCD_MSF_DATA_BAD_FIELD      1UL
#define RCD_MSF_DATA_BAD_ADDRESS    2UL

static ULONG RcdReadCdMsfDecode(const UCHAR *Cdb, ULONG CdbLength,
                                ULONG DataSectors, PULONG StartLba,
                                PULONG SectorCount)
{
    ULONG startFrames, endFrames, lba, blocks;

    if (!Cdb || !StartLba || !SectorCount || CdbLength < 12UL)
        return RCD_MSF_DATA_BAD_FIELD;

    /* Support only expected-sector-type ANY, 2048 user-data bytes, no
     * auxiliary headers/EDC-ECC/error flags or subchannel selection.
     * Unsupported transfer layouts are INVALID FIELD, not INVALID OPCODE. */
    if (Cdb[1] != 0 || Cdb[2] != 0 || Cdb[9] != 0x10 ||
        Cdb[10] != 0 || Cdb[11] != 0 ||
        Cdb[3] > 99 || Cdb[4] >= 60 || Cdb[5] >= 75 ||
        Cdb[6] > 99 || Cdb[7] >= 60 || Cdb[8] >= 75)
        return RCD_MSF_DATA_BAD_FIELD;

    startFrames = ((ULONG)Cdb[3] * 60UL + (ULONG)Cdb[4]) * 75UL +
                  (ULONG)Cdb[5];
    endFrames = ((ULONG)Cdb[6] * 60UL + (ULONG)Cdb[7]) * 75UL +
                (ULONG)Cdb[8];
    if (endFrames < startFrames)
        return RCD_MSF_DATA_BAD_FIELD;

    /* 00:02:00 corresponds to LBA 0. A negative MSF address is a
     * syntactically valid request, but it is not part of our image. */
    if (startFrames < 150UL || endFrames < 150UL)
        return RCD_MSF_DATA_BAD_ADDRESS;

    lba = startFrames - 150UL;
    blocks = endFrames - startFrames;
    if (!RcdScsiRangeFits(lba, blocks, DataSectors))
        return RCD_MSF_DATA_BAD_ADDRESS;

    *StartLba = lba;
    *SectorCount = blocks;
    return RCD_MSF_DATA_OK;
}

#endif /* RCD_READ_CD_MSF_H */
