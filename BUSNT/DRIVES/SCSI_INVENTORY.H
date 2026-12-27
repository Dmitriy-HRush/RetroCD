/* Bounded x86 SCSI_ADAPTER_BUS_INFO parser. The port's table is a cached
 * observation, not proof that a removed unit has ceased to be claimed. */
#ifndef RCD09_INVENTORY_H
#define RCD09_INVENTORY_H
#include "ADAPTER_CONTROL.H"

typedef struct _RCD09_INVENTORY {
    unsigned int Primary,PrimaryClaimed,Probe,ProbeClaimed,Third,ThirdClaimed,Fourth,FourthClaimed;
} RCD09_INVENTORY;

typedef void (*RCD09_VISIT)(const UCHAR *entry,ULONG inquiryBytes);
static ULONG Rcd09Le32(const UCHAR *p)
{
    return (ULONG)p[0]|((ULONG)p[1]<<8)|((ULONG)p[2]<<16)|((ULONG)p[3]<<24);
}
static int Rcd09Id(const UCHAR *p,const char *id)
{
    unsigned int i;
    for(i=0;i<24;++i)if(p[i]!=(UCHAR)id[i])return 0;
    return 1;
}
static int Rcd09Inventory(const UCHAR *p,ULONG n,RCD09_INVENTORY *out,RCD09_VISIT visit)
{
    ULONG buses,b,at,bytes,next,base,count,header;
    const UCHAR *e;
    out->Primary=out->PrimaryClaimed=out->Probe=out->ProbeClaimed=0;
    out->Third=out->ThirdClaimed=out->Fourth=out->FourthClaimed=0;
    if(!p || n<4)return 0;
    buses=p[0];header=4+buses*8;
    if(n<header)return 0;
    for(b=0;b<buses;++b){
        base=4+b*8;at=Rcd09Le32(p+base+4);count=0;
        while(at){
            if(at<header || at>n || n-at<12 || ++count>256)return 0;
            e=p+at;bytes=Rcd09Le32(e+4);next=Rcd09Le32(e+8);
            if(bytes>n-at-12 || (next && (next<=at || next-at<12+bytes)))return 0;
            if(visit)visit(e,bytes);
            if(bytes>=32 && (e[12]&0x1F)==5 && e[0]==0 && e[2]==0){
                if(e[1]==0 && Rcd09Id(e+20,RCD09_PRIMARY_ID)){
                    ++out->Primary;if(e[3])++out->PrimaryClaimed;
                }
                if(e[1]==RCD09_TARGET && (Rcd09Id(e+20,RCD09_PROBE_ID) || Rcd09Id(e+20,RCD09_SECOND_ID))){
                    ++out->Probe;if(e[3])++out->ProbeClaimed;
                }
                if(e[1]==2 && Rcd09Id(e+20,RCD09_THIRD_ID)){
                    ++out->Third;if(e[3])++out->ThirdClaimed;
                }
                if(e[1]==3 && Rcd09Id(e+20,RCD09_FOURTH_ID)){
                    ++out->Fourth;if(e[3])++out->FourthClaimed;
                }
            }
            at=next;
        }
    }
    return 1;
}
#endif
