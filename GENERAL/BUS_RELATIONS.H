/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_RELATIONS_CORE_H
#define RCD_GENERAL_RCD_BUS_RELATIONS_CORE_H

static NTSTATUS
RcdBuildBusRelations(PRCD_DEVICE_EXTENSION FdoExt, PIRP Irp)
{
    NTSTATUS status;
    PDEVICE_RELATIONS oldRelations;
    PDEVICE_RELATIONS newRelations;
    ULONG oldCount;
    ULONG bytes;
    ULONG i;

    /*
     * The WDM child is the RetroCD SCSI adapter, not an individual CD-ROM.
     * It is normally always present.  RcdRefreshAdapter temporarily omits
     * it from BusRelations to force IOS to rescan the active SCSI targets.
     */
    if (!gRcdAdapterPresent) {
        Irp->IoStatus.Status = STATUS_SUCCESS;
        return STATUS_SUCCESS;
    }

    status = RcdEnsureChildPdo(FdoExt);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    oldRelations = (PDEVICE_RELATIONS)Irp->IoStatus.Information;
    oldCount = (oldRelations != NULL) ? oldRelations->Count : 0;

    /* DEVICE_RELATIONS already contains storage for Objects[0]. */
    bytes = sizeof(DEVICE_RELATIONS) + oldCount * sizeof(PDEVICE_OBJECT);

    newRelations = (PDEVICE_RELATIONS)ExAllocatePool(PagedPool, bytes);
    if (newRelations == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    newRelations->Count = oldCount + 1;

    for (i = 0; i < oldCount; i++) {
        newRelations->Objects[i] = oldRelations->Objects[i];
    }

    newRelations->Objects[oldCount] = FdoExt->ChildPdo;
    ObReferenceObject(FdoExt->ChildPdo);

    if (oldRelations != NULL) {
        ExFreePool(oldRelations);
    }

    Irp->IoStatus.Information = (ULONG)newRelations;
    Irp->IoStatus.Status = STATUS_SUCCESS;

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: BusRelations -> child PDO %08lX\n",
             (ULONG)FdoExt->ChildPdo);
#else
((void)0);
#endif

    return STATUS_SUCCESS;
}

#endif /* RCD_GENERAL_RCD_BUS_RELATIONS_CORE_H */
