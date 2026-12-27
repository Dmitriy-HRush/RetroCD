#ifndef RCDMDX_MOUNT_H
#define RCDMDX_MOUNT_H

#include "IMAGE.H"
#include <stddef.h>

/* New Win98-only MDX IOCTL; existing ISO/CUE/DiscMap v1 ABIs are untouched.
 * The MDX client sends validated metadata + decompressed group table.
 * No crypto operation, password or derived key crosses into kernel memory.
 */
#define RCD_MDX_MOUNT_SIGNATURE 0x58444d52U  /* "RMDX" */
#define RCD_MDX_MOUNT_VERSION   2U
#define RCD_MDX_MOUNT_DPM_VERSION 7U /* v2 + validated DPM after group table */
#define RCD_MDX_MOUNT_MAX_GROUPS 32768U
#define RCD_MDX_MOUNT_PATH 260U

typedef struct RCD_MDX_MOUNT_TAG {
    RCD_MDX_U32 Signature;
    RCD_MDX_U32 Version;
    RCD_MDX_U32 TotalBytes;
    RCD_MDX_U32 Target;
    RCD_MDX_U32 ImageBytes;
    RCD_MDX_U32 BaseOffset;
    RCD_MDX_U32 SectorCount;
    RCD_MDX_U32 GroupSectors;
    RCD_MDX_U32 GroupCount;
    RCD_MDX_U32 TableOffset;
    RCD_MDX_U32 RawSectorBytes;
    RCD_MDX_U32 PayloadOffset;
    char AnsiPath[RCD_MDX_MOUNT_PATH];
    RCD_MDX_U16 WidePath[RCD_MDX_MOUNT_PATH];
    RCD_MDX_U8 Table[1];
} RCD_MDX_MOUNT, *PRCD_MDX_MOUNT;

#define RCD_MDX_MOUNT_HEAD_BYTES ((RCD_MDX_U32)offsetof(RCD_MDX_MOUNT, Table))

/* Exact offset of the optional DPM suffix; 0 on old v2 packets. */
static RCD_MDX_U32 RcdMdxMountDpmOffset(const RCD_MDX_MOUNT *p)
{
    return RCD_MDX_MOUNT_HEAD_BYTES +
           (p->TableOffset ? p->GroupCount * 2U : 0U);
}

/* Called on kernel/user boundary before acquiring/opening file handles.
 * For compressed images groups and groupCapacity are caller-owned.
 */
int RcdMdxValidateMount(const RCD_MDX_MOUNT *packet, RCD_MDX_U32 bytes,
                         RCD_MDX_IMAGE *image, RCD_MDX_GROUP *groups,
                         RCD_MDX_U32 groupCapacity);

#endif
