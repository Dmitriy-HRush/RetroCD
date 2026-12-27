/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_TARGET_CORE_H
#define RCD_GENERAL_RCD_BUS_TARGET_CORE_H

static ULONG
RcdResolveTarget(ULONG Target)
{
    ULONG i;

    if (Target != RCD_TARGET_DEFAULT) {
        if (Target < RCD_DT_UNIT_COUNT && gRcdUnits[Target].Active) {
            return Target;
        }
        return RCD_TARGET_DEFAULT;
    }

    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdUnits[i].Active) {
            return i;
        }
    }

    return RCD_TARGET_DEFAULT;
}

static ULONG NTAPI
RcdGetDesiredLetter(ULONG Target)
{
    if (Target >= RCD_DT_UNIT_COUNT || !gRcdUnits[Target].Active) {
        return RCD_LETTER_AUTO;
    }
    return gRcdUnits[Target].DesiredLetter;
}

static ULONG
RcdGetActualLetter(ULONG Target)
{
    ULONG letter;

    if (Target >= RCD_DT_UNIT_COUNT || !gRcdUnits[Target].Active) {
        return RCD_LETTER_AUTO;
    }

    /*
     * ActualLetter is deliberately the letter currently published by IOS.
     * Do not fall back to DesiredLetter here: after an adapter rescan Win9x
     * may compact CD-ROM letters (for example F: -> E: after E: is removed).
     * Treating the stale requested letter as the actual letter caused 0.45c
     * to address the wrong target and to reject a later ADD F: with 183.
     */
    if (gRcdGetDriveLetter != NULL && gRcdAdapterPresent) {
        letter = gRcdGetDriveLetter(Target);
        if (letter < 26) {
            return letter;
        }
    }

    return RCD_LETTER_AUTO;
}

static VOID
RcdSyncCurrentLetters(VOID)
{
    ULONG i;
    ULONG letter;

    if (gRcdGetDriveLetter == NULL || !gRcdAdapterPresent) {
        return;
    }

    /*
     * IOS is the authority for the current logical letter.  A target keeps
     * its stable SCSI ID, while its letter may change after a full adapter
     * rescan.  Reconcile DesiredLetter with the actual IOS assignment before
     * resolving another command.
     */
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdUnits[i].Active) {
            letter = gRcdGetDriveLetter(i);
            if (letter < 26 &&
                gRcdUnits[i].DesiredLetter == RCD_LETTER_AUTO) {
                /* Learn the boot-time/automatic assignment once.  Explicit
                 * ADD X: requests stay pinned to X across later rescans. */
                gRcdUnits[i].DesiredLetter = letter;
            }
        }
    }
}

static NTSTATUS
RcdOpenConfigKey(PUNICODE_STRING RegistryPath)
{
    OBJECT_ATTRIBUTES objectAttributes;

    gRcdRegistryKey = NULL;

    if (RegistryPath == NULL ||
        RegistryPath->Buffer == NULL ||
        RegistryPath->Length == 0) {
        return STATUS_INVALID_PARAMETER;
    }

    InitializeObjectAttributes(&objectAttributes,
                               RegistryPath,
                               OBJ_CASE_INSENSITIVE,
                               NULL,
                               NULL);

    return ZwOpenKey(&gRcdRegistryKey,
                     KEY_QUERY_VALUE | KEY_SET_VALUE,
                     &objectAttributes);
}

#endif /* RCD_GENERAL_RCD_BUS_TARGET_CORE_H */
