/* Current-position reply from normalized track geometry.
 * No disk I/O. Use the existing SCSI byte/MSF helpers.
 * INDEX00 reports conservative relative position zero, as on Win9x
 * when a countdown cannot be represented reliably. */
#ifndef RCD_SUB_POSITION_H
#define RCD_SUB_POSITION_H
#include "RCDDISC.H"
#include "SCSI_BYTES.H"
static ULONG RcdBuildSubPosition(const RCD_DISC_TRACK_DESC *t,ULONG count,
    ULONG lead,ULONG lba,int idle,UCHAR status,BOOLEAN msf,PUCHAR out)
{
    ULONG i,k,start,rel;
    UCHAR index;
    if(!t || !count || count>RCD_DISC_MAP_MAX_TRACKS || !lead || !out)return 0;
    for(i=0;i<count;++i){
        if(t[i].Number!=i+1 || t[i].DiscStartLba>=lead ||
           (i && t[i].DiscStartLba<=t[i-1].DiscStartLba) ||
           (t[i].Index00!=RCD_DISC_TIME_NONE &&
            t[i].Index00>t[i].DiscStartLba))return 0;
    }
    if(idle){
        lba=t[0].DiscStartLba;
        for(i=0;i<count;++i)if(t[i].Flags&RCD_TRACK_FLAG_AUDIO){
            lba=t[i].DiscStartLba;break;
        }
    }
    if(lba>=lead)lba=lead-1;
    k=0;
    for(i=0;i<count;++i){
        start=t[i].Index00==RCD_DISC_TIME_NONE?t[i].DiscStartLba:t[i].Index00;
        if(start<=lba)k=i;
    }
    index=(UCHAR)(lba<t[k].DiscStartLba?0:1);
    rel=index?lba-t[k].DiscStartLba:0;
    for(i=0;i<16;++i)out[i]=0;
    out[1]=status?status:(UCHAR)RCD_AUDIO_ST_IDLE;
    out[3]=12;out[4]=1;
    out[5]=(UCHAR)((t[k].Flags&RCD_TRACK_FLAG_AUDIO)?0x10:0x14);
    out[6]=(UCHAR)t[k].Number;out[7]=index;
    if(msf){
        RcdLbaToMsf(lba,out+8);
        out[13]=(UCHAR)(rel/4500UL);
        out[14]=(UCHAR)((rel/75UL)%60UL);
        out[15]=(UCHAR)(rel%75UL);
    }else{
        RcdPutBe32(out+8,lba);RcdPutBe32(out+12,rel);
    }
    return 16;
}
#endif
