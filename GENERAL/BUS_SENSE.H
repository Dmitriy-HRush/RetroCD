/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_SENSE_CORE_H
#define RCD_GENERAL_RCD_BUS_SENSE_CORE_H
#include "SCSI_BOUNDS.H"

static VOID
RcdScsiSuccess(PVOID Srb, ULONG Bytes)
{
    PUCHAR p;

    p = (PUCHAR)Srb;
    p[RCD_SRB_STATUS_OFFSET] = RCD_SRB_STATUS_SUCCESS;
    p[RCD_SRB_SCSI_STATUS_OFFSET] = RCD_SCSI_STATUS_GOOD;
    RcdSetSrbDataLength(Srb, Bytes);
}

static VOID
RcdScsiCheckUnitEx(PVOID Srb, ULONG Target, UCHAR Key, UCHAR Asc, UCHAR Ascq,
                   BOOLEAN InformationValid, ULONG InformationLba)
{
    PUCHAR p;
    PUCHAR sense;
    UCHAR senseLen;

    p = (PUCHAR)Srb;
    senseLen = p[RCD_SRB_SENSE_LEN_OFFSET];
    sense = *((PUCHAR *)(p + RCD_SRB_SENSE_BUFFER_OFFSET));

    RcdRememberUnitSenseEx(Target, Key, Asc, Ascq,
                           InformationValid, InformationLba);
    if (sense != NULL && senseLen != 0) {
        RcdFillSenseEx(sense, (ULONG)senseLen, Key, Asc, Ascq,
                       InformationValid, InformationLba);
        p[RCD_SRB_STATUS_OFFSET] = RCD_SRB_STATUS_ERROR |
                                   RCD_SRB_AUTOSENSE_VALID;
    } else {
        p[RCD_SRB_STATUS_OFFSET] = RCD_SRB_STATUS_ERROR;
    }
    p[RCD_SRB_SCSI_STATUS_OFFSET] = RCD_SCSI_STATUS_CHECK;
    RcdSetSrbDataLength(Srb, 0);
}

static VOID
RcdScsiCheckUnit(PVOID Srb, ULONG Target, UCHAR Key, UCHAR Asc, UCHAR Ascq)
{
    RcdScsiCheckUnitEx(Srb, Target, Key, Asc, Ascq, FALSE, 0);
}

static VOID
RcdScsiCheckUnitAtLba(PVOID Srb, ULONG Target, UCHAR Key, UCHAR Asc,
                      UCHAR Ascq, ULONG FailedLba)
{
    RcdScsiCheckUnitEx(Srb, Target, Key, Asc, Ascq, TRUE, FailedLba);
}

static ULONG
RcdCopyScsiData(PVOID Srb, PUCHAR Source, ULONG SourceLength, ULONG CdbLimit)
{
    PVOID target;
    ULONG targetLength;
    ULONG n;

    target = RcdSrbDataBuffer(Srb);
    targetLength = RcdSrbDataLength(Srb);
    n = RcdScsiReplyLength(SourceLength, targetLength, CdbLimit);

    if (n != 0 && target != NULL) {
        RtlCopyMemory(target, Source, n);
    }
    RcdScsiSuccess(Srb, n);
    return n;
}

#include "SCSI_BYTES.H"

#endif /* RCD_GENERAL_RCD_BUS_SENSE_CORE_H */
