/* Win98/ME independent REMOVE.
 * Appy-time query/destroy lives entirely in PDR; never wait for Appy Time
 * in an IOCTL, hold a spinlock over IOS, or invalidate BusRelations here.
 */
#ifndef RCD_BUS98_REMOVE_TARGET_H
#define RCD_BUS98_REMOVE_TARGET_H

/* Caller owns the short-lived poll gate, and a pending transaction owns
 * gRcdMediaControlBusy until this function consumes its terminal result. */
static VOID
RcdFinishRemoveLocked98(ULONG result)
{
    ULONG target;

    target = gRcdRemoveUnitIndex;
    if (result == RCD_REMOVE_PENDING)
        return;

    if (result == RCD_REMOVE_DONE) {
        /* IOS has drained this target and UNCONFIG has cleared its DCB.
         * The backing was already removed by the staged media transaction. */
        RcdAudioResetTarget(target);
        InterlockedExchange((PLONG)&gRcdPreventRemoval[target], 0);
        gRcdUnits[target].Active = 0;
        gRcdUnits[target].DesiredLetter = RCD_LETTER_AUTO;
        if (gRcdActiveUnitCount != 0)
            --gRcdActiveUnitCount;
        /* Cannot roll back a destroyed DCB. Report persistence failure
         * honestly instead of claiming the IOS device still exists. */
        if (!NT_SUCCESS(RcdSavePersistentConfig()))
            result = RCD_REMOVE_PERSIST_FAILED;
    }
    /* Unknown response is not proof that no destructive step occurred. */
    if (result != RCD_REMOVE_DONE && result != RCD_REMOVE_PERSIST_FAILED &&
        (result & 0xFFFF0000UL) != RCD_REMOVE_QUERY_FAILED &&
        (result & 0xFFFF0000UL) != RCD_REMOVE_IDENTITY_FAILED &&
        (result & 0xFFFF0000UL) != RCD_REMOVE_APPY_TIMEOUT &&
        (result & 0xFFFF0000UL) != RCD_REMOVE_SCHEDULE_FAILED &&
        (result & 0xFFFF0000UL) != RCD_REMOVE_DESTROY_FAILED &&
        (result & 0xFFFF0000UL) != RCD_REMOVE_UNCONFIRMED)
        result = RCD_REMOVE_UNCONFIRMED;
    gRcdRemoveResult = result;
    /* A failed destroy or failed postcheck can mean a partially removed
     * DCB. Do not retry, reuse its slot, or persist later topology changes.
     * Keep normal I/O on other drives available until reboot. */
    if ((result & 0xFFFF0000UL) == RCD_REMOVE_DESTROY_FAILED ||
        (result & 0xFFFF0000UL) == RCD_REMOVE_UNCONFIRMED)
        return;
    InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
}

static VOID
RcdReapRemoveLocked98(VOID)
{
    ULONG result;

    if (gRcdRemoveResult != RCD_REMOVE_PENDING)
        return;
    if (!gRcdAdapterPresent || gRcdRemoveTarget == NULL)
        result = RCD_REMOVE_UNCONFIRMED;
    else
        result = gRcdRemoveTarget(gRcdRemoveUnitIndex, 0, 0);
    RcdFinishRemoveLocked98(result);
}

static VOID
RcdReapRemove98(VOID)
{
    if (InterlockedExchange((PLONG)&gRcdRemovePollBusy, 1) != 0)
        return;
    RcdReapRemoveLocked98();
    InterlockedExchange((PLONG)&gRcdRemovePollBusy, 0);
}

static NTSTATUS
RcdStartRemove98(ULONG Target, ULONG Letter, PULONG Token)
{
    NTSTATUS status;
    ULONG actual;
    ULONG result;

    if (InterlockedExchange((PLONG)&gRcdRemovePollBusy, 1) != 0)
        return STATUS_DEVICE_BUSY;
    RcdReapRemoveLocked98();
    if (InterlockedExchange((PLONG)&gRcdMediaControlBusy, 1) != 0) {
        InterlockedExchange((PLONG)&gRcdRemovePollBusy, 0);
        return STATUS_DEVICE_BUSY;
    }

    status = STATUS_DEVICE_NOT_READY;
    if (!gRcdAdapterPresent || gRcdRemoveTarget == NULL)
        goto Failed;
    status = STATUS_NO_SUCH_DEVICE;
    if (Target >= RCD_DT_UNIT_COUNT || !gRcdUnits[Target].Active)
        goto Failed;
    actual = RcdGetActualLetter(Target);
    if (actual >= 26 || (Letter != RCD_LETTER_AUTO && actual != Letter))
        goto Failed;

    /* Preserve the existing mounted-image eject
     * path. On empty targets avoid a global media drain: IOS owns the
     * per-DCB drain. No other unit's backing is retired or fenced here. */
    if (gRcdUnits[Target].MediaPresent) {
        status = RcdSubmitUnmountWork98(Target);
        if (!NT_SUCCESS(status))
            goto Failed;
    }
    if (!gRcdAdapterPresent || gRcdRemoveTarget == NULL ||
        RcdGetActualLetter(Target) != actual) {
        status = STATUS_NO_SUCH_DEVICE;
        goto Failed;
    }

    ++gRcdRemoveToken;
    if (gRcdRemoveToken == 0)
        ++gRcdRemoveToken;
    *Token = gRcdRemoveToken;
    gRcdRemoveUnitIndex = Target;
    gRcdRemoveResult = RCD_REMOVE_PENDING;
    result = gRcdRemoveTarget(Target, actual, 1);
    /* Consume an immediate terminal result exactly as a polled result.
     * Do not query a stale/replaced mailbox after a synchronous finish. */
    RcdFinishRemoveLocked98(result);
    InterlockedExchange((PLONG)&gRcdRemovePollBusy, 0);
    return STATUS_SUCCESS;

Failed:
    InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
    InterlockedExchange((PLONG)&gRcdRemovePollBusy, 0);
    return status;
}

static NTSTATUS
RcdPollRemove98(ULONG Token, PULONG Result)
{
    if (InterlockedExchange((PLONG)&gRcdRemovePollBusy, 1) != 0) {
        /* Another query may be reaping. Do not lose or overwrite its result. */
        *Result = RCD_REMOVE_PENDING;
        return STATUS_SUCCESS;
    }
    RcdReapRemoveLocked98();
    if (Token == 0 || Token != gRcdRemoveToken) {
        InterlockedExchange((PLONG)&gRcdRemovePollBusy, 0);
        return STATUS_INVALID_PARAMETER;
    }
    *Result = gRcdRemoveResult;
    InterlockedExchange((PLONG)&gRcdRemovePollBusy, 0);
    return STATUS_SUCCESS;
}

#endif
