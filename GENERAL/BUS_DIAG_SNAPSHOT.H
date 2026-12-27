/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_DIAG_SNAPSHOT_CORE_H
#define RCD_GENERAL_RCD_BUS_DIAG_SNAPSHOT_CORE_H

static VOID NTAPI
RcdDiagSnapshot(PVOID Context, PULONG Values, ULONG DwordCount)
{
    PRCD_BUS_CONTEXT bus = (PRCD_BUS_CONTEXT)Context;

    if (bus == NULL ||
        bus->Signature != RCD_BUS_SIGNATURE ||
        Values == NULL ||
        DwordCount < RCD_DIAG_DWORDS) {
        return;
    }

    /*
     * Stage..LastTarget are deliberately contiguous and match the PDR block.
     * Copying into RCDBUS makes the state survive even if *IOS unloads PDR.
     */
    RtlCopyMemory(&gRcdDiag.Stage,
                  Values,
                  RCD_DIAG_DWORDS * sizeof(ULONG));

    gRcdDiag.SnapshotCount++;
    gRcdDiag.PingCount = bus->PingCount;

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: diag snapshot #%lu stage=%lu error=%lu aep=%lu reg=%lu\n",
             gRcdDiag.SnapshotCount,
             gRcdDiag.Stage,
             gRcdDiag.Error,
             gRcdDiag.LastAep,
             gRcdDiag.RegResult);
#else
((void)0);
#endif
}

#endif /* RCD_GENERAL_RCD_BUS_DIAG_SNAPSHOT_CORE_H */
