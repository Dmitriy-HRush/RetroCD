/* Legacy persistent-drive reader used by the Win98 WDM backend.
 * Win95 does not use this helper for boot-time drive restoration. */
#ifndef RCD_BUS_LOAD_PERSIST_H
#define RCD_BUS_LOAD_PERSIST_H

static NTSTATUS
RcdLoadPersistentConfig(VOID)
{
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) +
                 sizeof(RCD_PERSIST_CONFIG) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION info;
    PRCD_PERSIST_CONFIG config;
    UNICODE_STRING valueName;
    ULONG resultLength;
    ULONG i;
    NTSTATUS status;

    if (gRcdRegistryKey == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    RtlInitUnicodeString(&valueName, L"DriveConfig");
    info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    resultLength = 0;

    status = ZwQueryValueKey(gRcdRegistryKey,
                             &valueName,
                             KeyValuePartialInformation,
                             info,
                             sizeof(buffer),
                             &resultLength);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    if (info->Type != REG_BINARY ||
        info->DataLength != sizeof(RCD_PERSIST_CONFIG)) {
        return STATUS_INVALID_PARAMETER;
    }

    config = (PRCD_PERSIST_CONFIG)info->Data;
    if (config->Signature != RCD_PERSIST_SIGNATURE ||
        config->Version != RCD_PERSIST_VERSION) {
        return STATUS_REVISION_MISMATCH;
    }

    gRcdActiveUnitCount = 0;
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        gRcdUnits[i].Active = 0;
        gRcdUnits[i].DesiredLetter = RCD_LETTER_AUTO;

        if ((config->ActiveMask & (1UL << i)) != 0 &&
            (config->DesiredLetter[i] < 26 ||
             config->DesiredLetter[i] == RCD_LETTER_AUTO)) {
            gRcdUnits[i].Active = 1;
            gRcdUnits[i].DesiredLetter = config->DesiredLetter[i];
            gRcdActiveUnitCount++;
        }
    }

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: 0.70 restored %lu drive(s), mask=%08lX\n",
             gRcdActiveUnitCount,
             config->ActiveMask);
#else
((void)0);
#endif
    return STATUS_SUCCESS;
}

#endif
