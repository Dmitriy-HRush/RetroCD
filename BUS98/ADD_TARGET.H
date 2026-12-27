/* Win98/ME only: asynchronous ADD on the existing IOS adapter.
 * A reserved target answers INQUIRY, but is not published by UNIT_TABLE
 * or persisted until IOS confirms its physical DCB and exact letter.
 */
#ifndef RCD_BUS98_ADD_TARGET_H
#define RCD_BUS98_ADD_TARGET_H

static BOOLEAN
RcdAddHidden98(ULONG Target)
{
    return (BOOLEAN)(Target == gRcdAddUnitIndex &&
                     (gRcdAddResult == RCD_ADD_PENDING ||
                      (gRcdAddResult & 0xFFFF0000UL) == RCD_ADD_UNCERTAIN));
}

static VOID
RcdFinishAddLocked98(ULONG Result)
{
    ULONG target;

    if (Result == RCD_ADD_PENDING)
        return;

    target = gRcdAddUnitIndex;
    if (Result == RCD_ADD_DONE &&
        (!gRcdAdapterPresent || gRcdAddTarget == NULL ||
         RcdGetActualLetter(target) != gRcdUnits[target].DesiredLetter))
        Result = RCD_ADD_UNCERTAIN;
    if (Result == RCD_ADD_DONE) {
        /* No rescan/refresh here. The PDR has confirmed the new DCB. */
        if (!NT_SUCCESS(RcdSavePersistentConfig()))
            Result = RCD_ADD_PERSIST_FAILED;
    } else if ((Result & 0xFFFF0000UL) == RCD_ADD_NO_CONFIG) {
        /* PDR guarantees no CONFIG event or live candidate. Only this
         * previously unused slot can be rolled back. */
        RtlZeroMemory(&gRcdUnits[target], sizeof(gRcdUnits[target]));
        gRcdUnits[target].DesiredLetter = RCD_LETTER_AUTO;
        --gRcdActiveUnitCount;
    } else {
        /* A DCB may already be live. Never deactivate it, destroy it or
         * persist it on speculation. Freeze further media modifications
         * until reboot; unrelated normal SCSI reads remain available. */
        if ((Result & 0xFFFF0000UL) != RCD_ADD_UNCERTAIN)
            Result = RCD_ADD_UNCERTAIN;
        gRcdAddResult = Result;
        return;
    }
    gRcdAddResult = Result;
    InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
}

static VOID
RcdReapAddLocked98(VOID)
{
    ULONG result;

    if (gRcdAddResult != RCD_ADD_PENDING)
        return;
    if (!gRcdAdapterPresent || gRcdAddTarget == NULL)
        result = RCD_ADD_UNCERTAIN;
    else
        result = gRcdAddTarget(gRcdAddUnitIndex, 0, 0);
    RcdFinishAddLocked98(result);
}

static VOID
RcdReapAdd98(VOID)
{
    if (InterlockedExchange((PLONG)&gRcdAddPollBusy, 1) != 0)
        return;
    RcdReapAddLocked98();
    InterlockedExchange((PLONG)&gRcdAddPollBusy, 0);
}

static NTSTATUS
RcdStartAdd98(ULONG Letter, PULONG Token)
{
    NTSTATUS status;
    ULONG target;
    ULONG result;

    if (InterlockedExchange((PLONG)&gRcdAddPollBusy, 1) != 0)
        return STATUS_DEVICE_BUSY;
    RcdReapAddLocked98();
    if (InterlockedExchange((PLONG)&gRcdMediaControlBusy, 1) != 0) {
        InterlockedExchange((PLONG)&gRcdAddPollBusy, 0);
        return STATUS_DEVICE_BUSY;
    }

    status = STATUS_DEVICE_NOT_READY;
    if (!gRcdAdapterPresent || gRcdAddTarget == NULL)
        goto Failed;
    status = RcdReserveUnit(Letter, &target);
    if (!NT_SUCCESS(status))
        goto Failed;

    ++gRcdAddToken;
    if (gRcdAddToken == 0)
        ++gRcdAddToken;
    *Token = gRcdAddToken;
    gRcdAddUnitIndex = target;
    gRcdAddResult = RCD_ADD_PENDING;
    if (!gRcdAdapterPresent || gRcdAddTarget == NULL)
        result = RCD_ADD_UNCERTAIN;
    else
        result = gRcdAddTarget(target, Letter, 1);
    RcdFinishAddLocked98(result);
    InterlockedExchange((PLONG)&gRcdAddPollBusy, 0);
    return STATUS_SUCCESS;

Failed:
    InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
    InterlockedExchange((PLONG)&gRcdAddPollBusy, 0);
    return status;
}

static NTSTATUS
RcdPollAdd98(ULONG Token, PULONG Result)
{
    if (InterlockedExchange((PLONG)&gRcdAddPollBusy, 1) != 0) {
        *Result = RCD_ADD_PENDING;
        return STATUS_SUCCESS;
    }
    RcdReapAddLocked98();
    if (Token == 0 || Token != gRcdAddToken) {
        InterlockedExchange((PLONG)&gRcdAddPollBusy, 0);
        return STATUS_INVALID_PARAMETER;
    }
    *Result = gRcdAddResult;
    InterlockedExchange((PLONG)&gRcdAddPollBusy, 0);
    return STATUS_SUCCESS;
}

#endif
