/* NT06g.1-3: reuse the existing RMDX v2/v7 mount packet unchanged.
 * This only defines the NT transport and bounded envelope. Full
 * geometry/index validation uses the common RcdMdxValidateMount. */
#ifndef RCD_NT06_MDX_CONTROL_H
#define RCD_NT06_MDX_CONTROL_H
#include "../DRIVER/CONTROL_ABI.H"
#include "../../GENERAL/RCDDISC.H"
#include "../../FORMATS/MDX/MOUNT_PACKET.H"
#include "../../FORMATS/MDX/MULTITRACK_MOUNT.H"
#define RCD06_MDX_MULTI_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN,0x805,METHOD_BUFFERED,FILE_READ_ACCESS|FILE_WRITE_ACCESS)
/* Reply-only tag: never accepted by the mapped-image mount validator. */
#define RCD06_AUDIO_MDX_MULTI 0x4D445841UL
#define RCD06_MDX_MULTI_MAX_BYTES (RCD_MDX_MULTI_MOUNT_HEAD_BYTES+RCD_MDX_MULTI_MAX_TRACKS*(sizeof(RCD_MDX_MULTI_MOUNT_TRACK)+4UL)+4UL+4UL*RCD_MDX_MULTI_MAX_ERROR_LBAS+16UL+4UL*RCD_MDS_DPM_MAX_ENTRIES)
static int Rcd06MdxMultiWireShape(const RCD_MDX_MULTI_MOUNT *p,ULONG bytes)
{
    return p && bytes>=RCD_MDX_MULTI_MOUNT_HEAD_BYTES &&
        bytes<=RCD06_MDX_MULTI_MAX_BYTES && p->Signature==RCD_MDX_MULTI_MOUNT_SIGNATURE &&
        p->TotalBytes==bytes && !p->Target && p->Version>=3 && p->Version<=RCD_MDX_MULTI_AUDIO_VERSION &&
        p->TrackCount && p->TrackCount<=RCD_MDX_MULTI_MAX_TRACKS &&
        p->LeadOutLba>=18 && p->LeadOutLba<=RCD04_MAX_SECTORS &&
        p->WidePath[0] && !p->WidePath[RCD_MDX_MULTI_MOUNT_PATH-1];
}
#define RCD06_MDX_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN,0x804,METHOD_BUFFERED,FILE_READ_ACCESS|FILE_WRITE_ACCESS)
#define RCD06_MDX_MAX_BYTES (RCD_MDX_MOUNT_HEAD_BYTES+2UL*RCD_MDX_MOUNT_MAX_GROUPS+16UL+4UL*RCD_MDS_DPM_MAX_ENTRIES)
static int Rcd06MdxWireShape(const RCD_MDX_MOUNT *p,ULONG bytes)
{
    if(!p || bytes<RCD_MDX_MOUNT_HEAD_BYTES || bytes>RCD06_MDX_MAX_BYTES ||
       p->Signature!=RCD_MDX_MOUNT_SIGNATURE || p->TotalBytes!=bytes ||
       p->Target || (p->Version!=RCD_MDX_MOUNT_VERSION &&
                     p->Version!=RCD_MDX_MOUNT_DPM_VERSION) ||
       p->SectorCount<18 || p->SectorCount>RCD04_MAX_SECTORS ||
       !p->WidePath[0] || p->WidePath[RCD_MDX_MOUNT_PATH-1] ||
       (p->TableOffset && (!p->GroupCount || p->GroupCount>RCD_MDX_MOUNT_MAX_GROUPS)))
        return 0;
    return 1;
}
#endif
