/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_UNITS_CORE_H
#define RCD_GENERAL_RCD_BUS_UNITS_CORE_H

static NTSTATUS
RcdReserveUnit(ULONG Letter, PULONG TargetOut)
{
    ULONG i;
    ULONG j;

    if (Letter >= 26 || TargetOut == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    if (gRcdActiveUnitCount >= RCD_DT_UNIT_COUNT) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    RcdSyncCurrentLetters();

    for (j = 0; j < RCD_DT_UNIT_COUNT; j++) {
        ULONG actualLetter;

        if (!gRcdUnits[j].Active) {
            continue;
        }

        actualLetter = RcdGetActualLetter(j);
        if ((actualLetter < 26 && actualLetter == Letter) ||
            (actualLetter >= 26 &&
             gRcdUnits[j].DesiredLetter == Letter)) {
            return STATUS_OBJECT_NAME_COLLISION;
        }
    }

    /*
     * Append after the highest live target whenever possible.  The legacy Win95 refresh
     * recreates the IOS adapter and scans targets in numeric order.  Reusing
     * a low-numbered hole would move surviving drives around unnecessarily.
     * Example: after target 0/E: is removed, target 1 may become E:.  A new F:
     * should therefore use target 2 rather than reusing target 0.
     */
    i = RCD_DT_UNIT_COUNT;
    for (j = RCD_DT_UNIT_COUNT; j != 0; j--) {
        ULONG candidate;
        candidate = j - 1;
        if (gRcdUnits[candidate].Active) {
            if (candidate + 1 < RCD_DT_UNIT_COUNT &&
                !gRcdUnits[candidate + 1].Active) {
                i = candidate + 1;
            }
            break;
        }
    }

    if (j == 0 && !gRcdUnits[0].Active) {
        i = 0;
    }

    /* If target 7 is occupied, fall back to the first available hole. */
    if (i >= RCD_DT_UNIT_COUNT) {
        for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
            if (!gRcdUnits[i].Active) {
                break;
            }
        }
    }

    if (i >= RCD_DT_UNIT_COUNT) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    RtlZeroMemory(&gRcdUnits[i], sizeof(gRcdUnits[i]));
    gRcdUnits[i].Active = 1;
    gRcdUnits[i].DesiredLetter = Letter;
    gRcdUnits[i].SenseKey = 0x02;
    gRcdUnits[i].SenseAsc = 0x3A;
    gRcdActiveUnitCount++;

    *TargetOut = i;
    return STATUS_SUCCESS;
}

/* Win95 retains its original adapter refresh. Win98 owns ADD separately. */
#if !defined(RCD_UNIT_SAFE_MEDIA_CHANGE98)
static NTSTATUS
RcdAddUnit(ULONG Letter, PULONG TargetOut)
{
    ULONG i;
    NTSTATUS status;

    if (TargetOut == NULL)
        return STATUS_INVALID_PARAMETER;
    status = RcdReserveUnit(Letter, &i);
    if (!NT_SUCCESS(status))
        return status;
    status = RcdRefreshAdapter();
    if (!NT_SUCCESS(status)) {
        RtlZeroMemory(&gRcdUnits[i], sizeof(gRcdUnits[i]));
        gRcdUnits[i].DesiredLetter = RCD_LETTER_AUTO;
        gRcdActiveUnitCount--;
        return status;
    }

    /* Persist only after the new target survived the PnP refresh. */
    (VOID)RcdSavePersistentConfig();

    *TargetOut = i;
    return STATUS_SUCCESS;
}

#endif

/* Win98 experiment owns REMOVE in BUS98, without an adapter refresh. */
#if !defined(RCD_UNIT_SAFE_MEDIA_CHANGE98)
static NTSTATUS
RcdRemoveUnit(ULONG Target)
{
    ULONG resolved;
    ULONG oldLetter;
#if !defined(RCD_UNIT_SAFE_MEDIA_CHANGE98) && !defined(RCD_UNIT_SAFE_MEDIA_CHANGE95)
    ULONG wasPresent;
#endif
    NTSTATUS status;

    resolved = RcdResolveTarget(Target);
    if (resolved == RCD_TARGET_DEFAULT) {
        return STATUS_NO_SUCH_DEVICE;
    }

    RcdSyncCurrentLetters();
    oldLetter = gRcdUnits[resolved].DesiredLetter;
#if !defined(RCD_UNIT_SAFE_MEDIA_CHANGE98) && !defined(RCD_UNIT_SAFE_MEDIA_CHANGE95)
    wasPresent = gRcdUnits[resolved].MediaPresent;
#endif

#if defined(RCD_UNIT_SAFE_MEDIA_CHANGE98)
    /* REMOVE is also a media eject: preserve old backing until IOS has
     * acknowledged removal. Never remove the adapter on a failed eject. */
    status = RcdSubmitUnmountWork98(resolved);
#else
    status = RcdUnmountTarget(resolved);
#endif
    if (!NT_SUCCESS(status)) {
        return status;
    }

#if !defined(RCD_UNIT_SAFE_MEDIA_CHANGE98) && !defined(RCD_UNIT_SAFE_MEDIA_CHANGE95)
    if (wasPresent) {
        (VOID)RcdNotifyMediaChange(resolved, 0);
    }
#endif

    gRcdUnits[resolved].Active = 0;
    gRcdUnits[resolved].DesiredLetter = RCD_LETTER_AUTO;
    if (gRcdActiveUnitCount != 0) {
        gRcdActiveUnitCount--;
    }

    status = RcdRefreshAdapter();
    if (!NT_SUCCESS(status)) {
        gRcdUnits[resolved].Active = 1;
        gRcdUnits[resolved].DesiredLetter = oldLetter;
        gRcdActiveUnitCount++;
        return status;
    }

    (VOID)RcdSavePersistentConfig();
    return STATUS_SUCCESS;
}
#endif

static NTSTATUS
RcdReturnAllocated(PIRP Irp, PVOID Source, ULONG Bytes)
{
    PVOID copy;

    copy = ExAllocatePool(PagedPool, Bytes);
    if (copy == NULL) {
        return RcdComplete(Irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    }

    RtlCopyMemory(copy, Source, Bytes);
    return RcdComplete(Irp, STATUS_SUCCESS, (ULONG)copy);
}


static NTSTATUS
RcdComplete(PIRP Irp, NTSTATUS Status, ULONG Information)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Information;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

#endif /* RCD_GENERAL_RCD_BUS_UNITS_CORE_H */
