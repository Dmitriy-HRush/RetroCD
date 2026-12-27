/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_PERSIST_CORE_H
#define RCD_GENERAL_RCD_BUS_PERSIST_CORE_H

static NTSTATUS
RcdSavePersistentConfig(VOID)
{
    RCD_PERSIST_CONFIG config;
    UNICODE_STRING valueName;
    ULONG i;
    ULONG letter;
    NTSTATUS status;

    if (gRcdRegistryKey == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    RtlZeroMemory(&config, sizeof(config));
    config.Signature = RCD_PERSIST_SIGNATURE;
    config.Version = RCD_PERSIST_VERSION;

    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        config.DesiredLetter[i] = RCD_LETTER_AUTO;
        if (!gRcdUnits[i].Active) {
            continue;
        }

        config.ActiveMask |= (1UL << i);
        letter = gRcdUnits[i].DesiredLetter;
        if (letter >= 26) {
            letter = RcdGetActualLetter(i);
        }
        config.DesiredLetter[i] = letter;
    }

    RtlInitUnicodeString(&valueName, L"DriveConfig");
    status = ZwSetValueKey(gRcdRegistryKey,
                           &valueName,
                           0,
                           REG_BINARY,
                           &config,
                           sizeof(config));

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: 0.70 saved drive config mask=%08lX status=%08lX\n",
             config.ActiveMask,
             status);
#else
((void)0);
#endif
    return status;
}


static VOID
RcdRememberUnitSenseEx(ULONG Target, UCHAR Key, UCHAR Asc, UCHAR Ascq,
                       BOOLEAN InformationValid, ULONG InformationLba)
{
    if (Target < RCD_DT_UNIT_COUNT) {
        gRcdUnits[Target].SenseKey = Key;
        gRcdUnits[Target].SenseAsc = Asc;
        gRcdUnits[Target].SenseAscq = Ascq;
        gRcdUnits[Target].SenseInformationValid = InformationValid;
        gRcdUnits[Target].SenseInformationLba =
            InformationValid ? InformationLba : 0;
    }
}

static VOID
RcdRememberUnitSense(ULONG Target, UCHAR Key, UCHAR Asc, UCHAR Ascq)
{
    RcdRememberUnitSenseEx(Target, Key, Asc, Ascq, FALSE, 0);
}

#endif /* RCD_GENERAL_RCD_BUS_PERSIST_CORE_H */
