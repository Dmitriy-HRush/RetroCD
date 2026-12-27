/* One-session TOC command policy, shared across Win95/98 and NT.
 * Uses normalized INDEX01 addresses, never changes read geometry. */
#ifndef RCD_TOC_REPLIES_H
#define RCD_TOC_REPLIES_H
#include "FULL_TOC.H"
#include "SCSI_REPLIES.H"

/* Legacy format bits are interpreted only when the explicit format is 0. */
static unsigned int RcdTocFormat(const UCHAR *cdb)
{
    unsigned int format=cdb[2]&15;
    return format?format:((cdb[9]>>6)&3);
}

/* Caller supplies a validated, single-session track map and lead-out.
 * Format 0: starting track (0 = first; AA = lead-out only).
 * Format 1: one completed session, first track descriptor.
 * Format 2: original CCD encoder's byte policy; start session 0 only.
 * Return zero for unsupported format or invalid request/geometry. */
static ULONG RcdBuildDiscToc(const RCD_DISC_TRACK_DESC *tracks,ULONG count,
    ULONG lead,UCHAR format,UCHAR start,BOOLEAN msf,PUCHAR out,ULONG capacity)
{
    ULONG i,index=0,size;
    UCHAR control;
    if(!tracks || !out || !count || count>RCD_DISC_MAP_MAX_TRACKS || !lead)
        return 0;
    for(i=0;i<count;++i){
        if(tracks[i].Number!=i+1 || tracks[i].DiscStartLba>=lead ||
           (i && tracks[i].DiscStartLba<=tracks[i-1].DiscStartLba))return 0;
    }
    if(format==2){
        if(start)return 0;
        return (ULONG)RcdFullTocEncode(tracks,count,lead,out,capacity);
    }
    if(format==1){
        if(start>1 || capacity<12)return 0;
        if(msf && tracks[0].DiscStartLba>RCD_FULL_TOC_MAX_MSF_LBA)return 0;
        RcdPutBe16(out,10);out[2]=out[3]=1;
        RcdBuildTocDescriptor(out+4,
            (UCHAR)((tracks[0].Flags&RCD_TRACK_FLAG_AUDIO)?0x10:0x14),
            (UCHAR)tracks[0].Number,tracks[0].DiscStartLba,msf);
        return 12;
    }
    if(format!=0 || (start>count && start!=0xAA))return 0;
    if(msf && lead>RCD_FULL_TOC_MAX_MSF_LBA)return 0;
    index=start==0xAA?count:(start?start-1:0);
    size=4+(count-index+1)*8;
    if(capacity<size)return 0;
    RcdPutBe16(out,(USHORT)(size-2));out[2]=1;out[3]=(UCHAR)count;
    size=4;
    for(i=index;i<count;++i){
        control=(tracks[i].Flags&RCD_TRACK_FLAG_AUDIO)?0x10:0x14;
        RcdBuildTocDescriptor(out+size,control,(UCHAR)tracks[i].Number,
                               tracks[i].DiscStartLba,msf);
        size+=8;
    }
    control=(tracks[count-1].Flags&RCD_TRACK_FLAG_AUDIO)?0x10:0x14;
    RcdBuildTocDescriptor(out+size,control,0xAA,lead,msf);
    return size+8;
}
#endif
