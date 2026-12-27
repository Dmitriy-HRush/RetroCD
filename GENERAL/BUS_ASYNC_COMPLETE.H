/* RetroCD GENERAL: shared PDR+20 asynchronous completion.
 * Platform expansion preserves the original statements and ordering.
 * Win95: fast-read retirement and completion counters.
 * Win98: SCSI probe and read tracing; direct pool release.
 * Included at the original RcdAsyncCheck definition point.
 */
#ifndef RCD_GENERAL_RCD_BUS_ASYNC_COMPLETE_CORE_H
#define RCD_GENERAL_RCD_BUS_ASYNC_COMPLETE_CORE_H
#if defined(RCD_ASYNC_DONE_BUS95) == defined(RCD_ASYNC_DONE_BUS98)
#error Select exactly one RCD_ASYNC_DONE_BUS95 / RCD_ASYNC_DONE_BUS98
#endif

#if defined(RCD_ASYNC_DONE_BUS95)
#define RCD_ASYNC_CHECK_ITEM owner
#else
#define RCD_ASYNC_CHECK_ITEM item
#endif

static VOID NTAPI
RcdAsyncCheck(PVOID Context, ULONG Target)
{
#if defined(RCD_ASYNC_DONE_BUS95)
    PRCD_WORK_ITEM RCD_ASYNC_CHECK_ITEM;
    PVOID Srb;
    NTSTATUS status;
    KIRQL oldIrql;
#else
    PRCD_WORK_ITEM RCD_ASYNC_CHECK_ITEM;
    PVOID Srb;
    KIRQL oldIrql;
    NTSTATUS status;
#endif

    if (Context != &gRcdBusContext || Target >= RCD_DT_UNIT_COUNT)
        return;
    #if defined(RCD_ASYNC_DONE_BUS95)
    gRcdDiag.AsyncCheckCount++;
#endif
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    RCD_ASYNC_CHECK_ITEM = gRcdAsyncPending[Target];
    if (RCD_ASYNC_CHECK_ITEM == NULL || !RCD_ASYNC_CHECK_ITEM->AsyncReady) {
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        return;
    }
    Srb = RCD_ASYNC_CHECK_ITEM->Srb;
    gRcdAsyncPending[Target] = NULL;
    gRcdIosCompletionInFlight++;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    #if defined(RCD_ASYNC_DONE_BUS95)
    gRcdDiag.AsyncCheckReadyCount++;
#endif

    status = RCD_ASYNC_CHECK_ITEM->Status;
    if (NT_SUCCESS(status) && RcdSrbDataBuffer(Srb) != NULL &&
        RcdSrbDataLength(Srb) >= RCD_ASYNC_CHECK_ITEM->AsyncBytes) {
        RtlCopyMemory(RcdSrbDataBuffer(Srb), RCD_ASYNC_CHECK_ITEM->AsyncBuffer,
                      RCD_ASYNC_CHECK_ITEM->AsyncBytes);
        RcdScsiSuccess(Srb, RCD_ASYNC_CHECK_ITEM->AsyncBytes);
        #if defined(RCD_ASYNC_DONE_BUS95)
    gRcdDiag.AsyncCopyOkCount++;
#endif
        if (!RCD_ASYNC_CHECK_ITEM->AsyncSubQuery) {
            gRcdUnits[Target].ReadCount++;
            gRcdUnits[Target].LastLba = RCD_ASYNC_CHECK_ITEM->Lba;
            gRcdUnits[Target].LastBlocks = RCD_ASYNC_CHECK_ITEM->Blocks;
        }
    } else {
        if (NT_SUCCESS(status))
            status = STATUS_INVALID_PARAMETER;
        #if defined(RCD_ASYNC_DONE_BUS95)
    gRcdDiag.AsyncCopyFailCount++;
#endif
        if (!RCD_ASYNC_CHECK_ITEM->AsyncSubQuery && RCD_ASYNC_CHECK_ITEM->FailureLbaValid)
            RcdScsiCheckUnitAtLba(Srb, Target, 0x03, 0x11, 0,
                                  RCD_ASYNC_CHECK_ITEM->FailureLba);
        else
            RcdScsiCheckUnit(Srb, Target, 0x03, 0x11, 0);
#if defined(RCD_ASYNC_DONE_BUS98)
        if (!RCD_ASYNC_CHECK_ITEM->AsyncSubQuery && RCD_ASYNC_CHECK_ITEM->FailureLbaValid)
            RcdScsiProbeAsyncMediumError(RCD_ASYNC_CHECK_ITEM->FailureLba);
        RcdScsiProbeFailure(Srb, Target, status, TRUE, NULL, 0);
#endif
    }
    gRcdUnits[Target].LastStatus = status;
    gRcdBusContext.LastBackendStatus = status;
#if defined(RCD_ASYNC_DONE_BUS95)
    if (RCD_ASYNC_CHECK_ITEM->FastReadSlot != NULL) {
        RcdRetireFastReadSlot((PRCD_FAST_READ_SLOT)RCD_ASYNC_CHECK_ITEM->FastReadSlot);
    } else {
        ExFreePool(RCD_ASYNC_CHECK_ITEM->AsyncBuffer);
        ExFreePool(RCD_ASYNC_CHECK_ITEM);
    }
#else
    RcdReadTraceFinishSrb(RCD_ASYNC_CHECK_ITEM->TraceSequence, Srb, Target, status,
                         RCD_ASYNC_CHECK_ITEM->FailureLbaValid ? RCD_ASYNC_CHECK_ITEM->FailureLba : 0xFFFFFFFFUL,
                         TRUE);
    ExFreePool(RCD_ASYNC_CHECK_ITEM->AsyncBuffer);
    ExFreePool(RCD_ASYNC_CHECK_ITEM);
    /* This precisely separates Bus state cleanup from IOS completion. */
#endif
    gRcdAsyncReset(Context, Srb);
}

#undef RCD_ASYNC_CHECK_ITEM
#endif /* RCD_GENERAL_RCD_BUS_ASYNC_COMPLETE_CORE_H */
