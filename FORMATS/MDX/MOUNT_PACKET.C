#include "MOUNT_PACKET.H"
#include <string.h>

static int mdx_range(RCD_MDX_U32 pos, RCD_MDX_U32 count,
                      RCD_MDX_U32 limit)
{
    return pos <= limit && count <= limit - pos;
}

int RcdMdxValidateMount(const RCD_MDX_MOUNT *p, RCD_MDX_U32 bytes,
                         RCD_MDX_IMAGE *image, RCD_MDX_GROUP *groups,
                         RCD_MDX_U32 groupCapacity)
{
    RCD_MDX_U32 tableBytes, expected, groupsNeeded;
    RCD_MDX_U32 i;
    if (!p || !image || sizeof(RCD_MDX_U32) != 4 ||
        sizeof(RCD_MDX_U16) != 2 ||
        bytes < RCD_MDX_MOUNT_HEAD_BYTES ||
        p->Signature != RCD_MDX_MOUNT_SIGNATURE ||
        (p->Version != RCD_MDX_MOUNT_VERSION &&
         p->Version != RCD_MDX_MOUNT_DPM_VERSION) ||
        p->TotalBytes != bytes ||
        !p->ImageBytes || p->ImageBytes > 0x7fffffffU ||
        !p->SectorCount ||
        !((p->RawSectorBytes == 2048U && p->PayloadOffset == 0U) ||
          (p->RawSectorBytes == 2144U && p->PayloadOffset == 0U) ||
          (p->RawSectorBytes == 2336U && p->PayloadOffset == 8U)) ||
        p->SectorCount > 0x7fffffffU / p->RawSectorBytes ||
        p->BaseOffset >= p->ImageBytes ||
        !p->AnsiPath[0] || !p->WidePath[0])
        return RCD_MDX_BAD_FORMAT;
    for (i = 0; i < RCD_MDX_MOUNT_PATH; ++i) {
        if (p->AnsiPath[i] == 0)
            break;
    }
    if (i == RCD_MDX_MOUNT_PATH)
        return RCD_MDX_BAD_FORMAT;
    for (i = 0; i < RCD_MDX_MOUNT_PATH; ++i) {
        if (p->WidePath[i] == 0)
            break;
    }
    if (i == RCD_MDX_MOUNT_PATH)
        return RCD_MDX_BAD_FORMAT;

    tableBytes = 0;
    if (!p->TableOffset) {
        if (p->GroupSectors != 1 || p->GroupCount != p->SectorCount ||
            !mdx_range(p->BaseOffset,
                       p->SectorCount * p->RawSectorBytes,
                       p->ImageBytes))
            return RCD_MDX_BAD_FORMAT;
    } else {
        if ((p->RawSectorBytes != 2048U && p->RawSectorBytes != 2144U) ||
            !p->GroupSectors ||
            p->GroupSectors > RCD_MDX_GROUP_BUFFER / p->RawSectorBytes ||
            p->TableOffset <= p->BaseOffset ||
            p->TableOffset >= p->ImageBytes)
            return RCD_MDX_BAD_FORMAT;
        groupsNeeded = p->SectorCount / p->GroupSectors +
                       ((p->SectorCount % p->GroupSectors) != 0);
        if (!groupsNeeded || groupsNeeded > RCD_MDX_MOUNT_MAX_GROUPS ||
            p->GroupCount != groupsNeeded || !groups ||
            groupCapacity < groupsNeeded)
            return RCD_MDX_BAD_FORMAT;
        tableBytes = groupsNeeded * 2;
    }
    expected = RCD_MDX_MOUNT_HEAD_BYTES + tableBytes;
    if (p->Version == RCD_MDX_MOUNT_VERSION) {
        if (bytes != expected) return RCD_MDX_BAD_FORMAT;
    } else {
        RCD_MDX_U32 n;
        const RCD_MDX_U8 *d;
        if (expected > bytes || bytes - expected < 24U)
            return RCD_MDX_BAD_FORMAT;
        d = (const RCD_MDX_U8 *)p + expected;
        n = (RCD_MDX_U32)d[8] | ((RCD_MDX_U32)d[9] << 8) |
            ((RCD_MDX_U32)d[10] << 16) |
            ((RCD_MDX_U32)d[11] << 24);
        if (n < 2U || n > 8192U ||
            n != (bytes - expected - 16U) / 4U ||
            bytes - expected != 16U + n * 4U)
            return RCD_MDX_BAD_FORMAT;
    }
    memset(image, 0, sizeof(*image));
    image->ImageBytes = p->ImageBytes;
    image->BaseOffset = p->BaseOffset;
    image->SectorCount = p->SectorCount;
    image->SectorBytes = 2048;
    image->RawSectorBytes = p->RawSectorBytes;
    image->PayloadOffset = p->PayloadOffset;
    image->GroupSectors = p->GroupSectors;
    image->GroupCount = p->GroupCount;
    image->TableOffset = p->TableOffset;
    if (tableBytes)
        return RcdMdxBuildIndex(image, p->Table, tableBytes,
                                groups, groupCapacity);
    return RCD_MDX_OK;
}
