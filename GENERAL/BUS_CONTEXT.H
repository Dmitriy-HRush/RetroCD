/* RetroCD 0.82gd3 - shared unchanged RCD_BUS_CONTEXT ABI. */
#ifndef RCD_GD3_RCD_BUS_CONTEXT_TYPE_H
#define RCD_GD3_RCD_BUS_CONTEXT_TYPE_H
typedef struct _RCD_BUS_CONTEXT {
    ULONG Signature;
    ULONG ConnectCount;
    ULONG PingCount;
    ULONG SrbValidCount;
    ULONG SeenOpcodeMask;
    ULONG LastSrb;
    ULONG LastOpcode;
    ULONG LastIrql;
    NTSTATUS LastBackendStatus;
    PDRIVER_OBJECT DriverObject;
    PDEVICE_OBJECT FunctionalDeviceObject;
} RCD_BUS_CONTEXT, *PRCD_BUS_CONTEXT;
#endif /* RCD_GD3_RCD_BUS_CONTEXT_TYPE_H */
