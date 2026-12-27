/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_CONTROL_WORK_CORE_H
#define RCD_GENERAL_RCD_BUS_CONTROL_WORK_CORE_H

static NTSTATUS
RcdSubmitControlWork(PRCD_WORK_ITEM Item)
{
    NTSTATUS status;

    Item->WaitForCompletion = TRUE;
    KeInitializeEvent(&Item->DoneEvent, NotificationEvent, FALSE);
    RcdQueueWork(Item);

    status = KeWaitForSingleObject(&Item->DoneEvent,
                                   Executive,
                                   KernelMode,
                                   FALSE,
                                   NULL);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    return Item->Status;
}

#endif /* RCD_GENERAL_RCD_BUS_CONTROL_WORK_CORE_H */
