#ifndef RCDQ_DIAG_H
#define RCDQ_DIAG_H

#include "..\RCD_RELEASE.H"
#if RCD_RELEASE_BUILD
#define RcdQReset(Target) ((void)0)
#define RcdQSetMedia(Target,Ccd,Sub) ((void)0)
#define RcdQRecordCcd(Target,Lba,Track,Index) ((void)0)
#define RcdQRecordQueued(Target) ((void)0)
#define RcdQRecordSub(Target,Lba,ReadStatus,QResult,Reply) ((void)0)
#define RcdQSnapshot(Target,Result) ((void)0)
#else

/* Tiny optional Q diagnostics. No logging and no work on the PDR callback
 * beyond one short spinlock; the SUB file is read only by the VMM worker. */
static KSPIN_LOCK gRcdQLock;
static RCD_Q_STATUS gRcdQStats[RCD_DT_UNIT_COUNT];

static VOID RcdQReset(ULONG Target)
{
    KIRQL irq;
    ULONG ccd, sub;
    if (Target >= RCD_DT_UNIT_COUNT) return;
    KeAcquireSpinLock(&gRcdQLock, &irq);
    ccd = gRcdQStats[Target].CcdMounted;
    sub = gRcdQStats[Target].SubPresent;
    RtlZeroMemory(&gRcdQStats[Target], sizeof(RCD_Q_STATUS));
    gRcdQStats[Target].Version = RCD_Q_STATUS_VERSION;
    gRcdQStats[Target].Target = Target;
    gRcdQStats[Target].CcdMounted = ccd;
    gRcdQStats[Target].SubPresent = sub;
    KeReleaseSpinLock(&gRcdQLock, irq);
}

static VOID RcdQSetMedia(ULONG Target, ULONG Ccd, ULONG Sub)
{
    KIRQL irq;
    if (Target >= RCD_DT_UNIT_COUNT) return;
    KeAcquireSpinLock(&gRcdQLock, &irq);
    gRcdQStats[Target].CcdMounted = Ccd ? 1UL : 0UL;
    gRcdQStats[Target].SubPresent = Sub ? 1UL : 0UL;
    KeReleaseSpinLock(&gRcdQLock, irq);
}

static VOID RcdQRecordCcd(ULONG Target, ULONG Lba,
                          ULONG Track, ULONG Index)
{
    KIRQL irq;
    PRCD_Q_STATUS stat;
    if (Target >= RCD_DT_UNIT_COUNT) return;
    KeAcquireSpinLock(&gRcdQLock, &irq);
    stat = &gRcdQStats[Target];
    ++stat->PositionRequests;
    ++stat->CcdFallbacks;
    stat->LastLba = Lba;
    stat->LastTrack = Track;
    stat->LastIndex = Index;
    stat->LastSource = RCD_Q_SOURCE_CCD;
    KeReleaseSpinLock(&gRcdQLock, irq);
}

static VOID RcdQRecordQueued(ULONG Target)
{
    KIRQL irq;
    if (Target >= RCD_DT_UNIT_COUNT) return;
    KeAcquireSpinLock(&gRcdQLock, &irq);
    ++gRcdQStats[Target].PositionRequests;
    KeReleaseSpinLock(&gRcdQLock, irq);
}

static VOID RcdQRecordSub(ULONG Target, ULONG Lba, NTSTATUS ReadStatus,
                          int QResult, const unsigned char *Reply)
{
    KIRQL irq;
    PRCD_Q_STATUS stat;
    if (Target >= RCD_DT_UNIT_COUNT) return;
    KeAcquireSpinLock(&gRcdQLock, &irq);
    stat = &gRcdQStats[Target];
    ++stat->SubReadAttempts;
    stat->LastLba = Lba;
    if (Reply != NULL) {
        stat->LastTrack = Reply[6];
        stat->LastIndex = Reply[7];
    }
    if (!NT_SUCCESS(ReadStatus)) {
        ++stat->SubReadFailures;
        stat->LastSource = RCD_Q_SOURCE_NONE;
    } else if (QResult == RCD_SUB_Q_VALID) {
        ++stat->ValidQ;
        stat->LastSource = RCD_Q_SOURCE_SUB;
    } else {
        ++stat->CcdFallbacks;
        stat->LastSource = RCD_Q_SOURCE_CCD;
        if (QResult == RCD_SUB_Q_BAD_CRC)
            ++stat->CrcErrors;
        else if (QResult == RCD_SUB_Q_BAD_TIME)
            ++stat->PositionErrors;
        else
            ++stat->OtherQErrors;
    }
    KeReleaseSpinLock(&gRcdQLock, irq);
}

static VOID RcdQSnapshot(ULONG Target, PRCD_Q_STATUS Result)
{
    KIRQL irq;
    PRCD_UNIT_STATE unit;
    if (Target >= RCD_DT_UNIT_COUNT || Result == NULL) return;
    KeAcquireSpinLock(&gRcdQLock, &irq);
    RtlCopyMemory(Result, &gRcdQStats[Target], sizeof(*Result));
    KeReleaseSpinLock(&gRcdQLock, irq);
    unit = &gRcdUnits[Target];
    /* Never dereference DiscMap here: an IOCTL snapshot must not race with
     * mount/unmount freeing that packet. These are scalar media flags. */
    if (!unit->MediaPresent ||
        (unit->MountedImageType != RCD_IMAGE_TYPE_CUE_BIN &&
         unit->MountedImageType != RCD_IMAGE_TYPE_MDX &&
         unit->MountedImageType != RCD_IMAGE_TYPE_MDX_MULTI)) {
        Result->CcdMounted = 0;
        Result->SubPresent = 0;
    }else if(unit->MountedImageType != RCD_IMAGE_TYPE_CUE_BIN)
        Result->CcdMounted = 0;
}

#endif /* !RCD_RELEASE_BUILD */

#endif
