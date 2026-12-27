/* RetroCD GENERAL: shared asynchronous READ SUB-CHANNEL position queue.
 * Included at the original definition point of BUS95 / BUS98 RCDBUS.C.
 * Platform-only differences: Win98 rejects IRQL > APC_LEVEL before allocation;
 * Win95 rejects pending media updates while holding gRcdAsyncLock.
 * Allocation, ownership, error codes and IOS completion are unchanged.
 */
#ifndef RCD_GENERAL_RCD_BUS_ASYNC_SUB_POSITION_CORE_H
#define RCD_GENERAL_RCD_BUS_ASYNC_SUB_POSITION_CORE_H

#if defined(RCD_ASYNC_SUB_BUS95) == defined(RCD_ASYNC_SUB_BUS98)
#error Select exactly one RCD_ASYNC_SUB_BUS95 / RCD_ASYNC_SUB_BUS98
#endif

static NTSTATUS
RcdQueueAsyncSubPosition(PVOID Srb, ULONG Target, ULONG Lba,
                         PUCHAR Reply, BOOLEAN Msf)
{
    PRCD_WORK_ITEM owner, load;
    KIRQL oldIrql;
#if defined(RCD_ASYNC_SUB_BUS98)
    if (Target >= RCD_DT_UNIT_COUNT || !gRcdWorkerStarted ||
        gRcdWorkerStop || gRcdAsyncNotify == NULL ||
        gRcdAsyncReset == NULL || KeGetCurrentIrql() > APC_LEVEL ||
        !RcdBusHasSubAt(&gRcdUnits[Target],Lba)) {
#else
    if (Target >= RCD_DT_UNIT_COUNT || !gRcdWorkerStarted ||
        gRcdWorkerStop || gRcdAsyncNotify == NULL ||
        gRcdAsyncReset == NULL || !RcdBusHasSubAt(&gRcdUnits[Target],Lba)) {
#endif
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        return STATUS_INVALID_DEVICE_STATE;
    }
    owner = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool, sizeof(*owner));
    if (owner == NULL) goto NoMemory;
    RtlZeroMemory(owner, sizeof(*owner));
    owner->AsyncBuffer = (PUCHAR)ExAllocatePool(NonPagedPool, 16);
    if (owner->AsyncBuffer == NULL) {
        ExFreePool(owner);
        goto NoMemory;
    }
    load = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool, sizeof(*load));
    if (load == NULL) {
        ExFreePool(owner->AsyncBuffer);
        ExFreePool(owner);
        goto NoMemory;
    }
    RtlZeroMemory(load, sizeof(*load));
    RtlCopyMemory(owner->AsyncBuffer, Reply, 16);
    owner->Type = RcdWorkAsyncScsiResume;
    owner->Target = Target;
    owner->Srb = Srb;
    owner->Lba = Lba;
    owner->AsyncBytes = 16;
    owner->AsyncSubQuery = 1;
    load->Type = RcdWorkAsyncImageRead;
    load->Target = Target;
    load->Lba = Lba;
    load->Blocks = Msf ? 1 : 0;
    load->AsyncBytes = 16;
    load->AsyncBuffer = owner->AsyncBuffer;
    load->AsyncOwner = owner;
    load->AsyncSubQuery = 1;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
#if defined(RCD_ASYNC_SUB_BUS98)
    if (gRcdMediaQuiescing[Target] || gRcdAsyncPending[Target] != NULL ||
        gRcdWorkerStop) {
#else
    if (gRcdAdapterRefreshing || gRcdMediaUpdating[Target] ||
        gRcdAsyncPending[Target] != NULL || gRcdWorkerStop) {
#endif
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        ExFreePool(load);
        ExFreePool(owner->AsyncBuffer);
        ExFreePool(owner);
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        return STATUS_DEVICE_BUSY;
    }
    gRcdAsyncPending[Target] = owner;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    RcdQRecordQueued(Target);
    RcdQueueWork(load);
    return STATUS_PENDING;
NoMemory:
    RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
    return STATUS_INSUFFICIENT_RESOURCES;
}

#endif /* RCD_GENERAL_RCD_BUS_ASYNC_SUB_POSITION_CORE_H */
