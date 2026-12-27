/* RetroCD 0.82gd3 - shared unchanged RCD_DEVICE_EXTENSION ABI. */
#ifndef RCD_GD3_RCD_DEVICE_EXTENSION_TYPE_H
#define RCD_GD3_RCD_DEVICE_EXTENSION_TYPE_H
typedef struct _RCD_DEVICE_EXTENSION {
    ULONG Signature;
    ULONG Kind;
    PDEVICE_OBJECT Self;

    /* FDO fields */
    PDEVICE_OBJECT PhysicalDeviceObject;
    PDEVICE_OBJECT LowerDeviceObject;
    PDEVICE_OBJECT ChildPdo;

    /* PDO fields */
    PDEVICE_OBJECT ParentFdo;
    BOOLEAN Present;
    BOOLEAN Started;
} RCD_DEVICE_EXTENSION, *PRCD_DEVICE_EXTENSION;
#endif /* RCD_GD3_RCD_DEVICE_EXTENSION_TYPE_H */
