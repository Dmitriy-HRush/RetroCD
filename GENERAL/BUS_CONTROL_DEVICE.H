/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_CONTROL_DEVICE_CORE_H
#define RCD_GENERAL_RCD_BUS_CONTROL_DEVICE_CORE_H

static NTSTATUS
RcdCreateControlDevice(PDRIVER_OBJECT DriverObject)
{
    NTSTATUS status;
    UNICODE_STRING deviceName;
    UNICODE_STRING dosName;
    PDEVICE_OBJECT deviceObject;
    PRCD_DEVICE_EXTENSION ext;

    RtlInitUnicodeString(&deviceName, L"\\Device\\RetroCDDiag");
    RtlInitUnicodeString(&dosName, L"\\DosDevices\\RetroCDDiag");

    deviceObject = NULL;

    status = IoCreateDevice(
        DriverObject,
        sizeof(RCD_DEVICE_EXTENSION),
        &deviceName,
        FILE_DEVICE_UNKNOWN,
        0,
        FALSE,
        &deviceObject
        );

    if (!NT_SUCCESS(status)) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: diagnostic IoCreateDevice failed %08lX\n", status);
#else
((void)0);
#endif
        return status;
    }

    ext = (PRCD_DEVICE_EXTENSION)deviceObject->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->Signature = RCD_BUS_SIGNATURE;
    ext->Kind = RCD_KIND_CONTROL;
    ext->Self = deviceObject;

    deviceObject->Flags |= DO_BUFFERED_IO;
    deviceObject->Flags &= ~DO_DEVICE_INITIALIZING;

    status = IoCreateSymbolicLink(&dosName, &deviceName);
    if (!NT_SUCCESS(status)) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: diagnostic IoCreateSymbolicLink failed %08lX\n", status);
#else
((void)0);
#endif
        IoDeleteDevice(deviceObject);
        return status;
    }

    gRcdControlDevice = deviceObject;
    gRcdControlLinkCreated = TRUE;
    gRcdDiag.ControlReady = 1;

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: diagnostic device \\\\.\\RetroCDDiag ready\n");
#else
((void)0);
#endif
    return STATUS_SUCCESS;
}


static VOID
RcdDeleteControlDevice(VOID)
{
    UNICODE_STRING dosName;

    if (gRcdControlLinkCreated) {
        RtlInitUnicodeString(&dosName, L"\\DosDevices\\RetroCDDiag");
        IoDeleteSymbolicLink(&dosName);
        gRcdControlLinkCreated = FALSE;
    }

    if (gRcdControlDevice != NULL) {
        IoDeleteDevice(gRcdControlDevice);
        gRcdControlDevice = NULL;
    }

    gRcdDiag.ControlReady = 0;
}

#endif /* RCD_GENERAL_RCD_BUS_CONTROL_DEVICE_CORE_H */
