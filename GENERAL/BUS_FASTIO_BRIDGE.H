/* RetroCD 0.82gd3 - shared unchanged RCD_FASTIO_BRIDGE ABI. */
#ifndef RCD_GD3_RCD_FASTIO_BRIDGE_TYPE_H
#define RCD_GD3_RCD_FASTIO_BRIDGE_TYPE_H
typedef struct _RCD_FASTIO_BRIDGE {
    FAST_IO_DISPATCH FastIo;     /* 0x00 .. 0x6F */
    PVOID PrivateBridge;         /* 0x70 */
} RCD_FASTIO_BRIDGE, *PRCD_FASTIO_BRIDGE;
#endif /* RCD_GD3_RCD_FASTIO_BRIDGE_TYPE_H */
