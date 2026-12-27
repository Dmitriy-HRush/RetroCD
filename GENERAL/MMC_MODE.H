/* NT08g.3: portable mode parameter headers and pages, no transport/state.
 * Caller supplies at least 36 bytes for a single page + descriptor.
 * CCD-specific mode 2A remains in CCD_MODE_SENSE_2A.H. */
#ifndef RCD_MMC_MODE_H
#define RCD_MMC_MODE_H
#include "SCSI_BYTES.H"
#include "CD_SPEED.H"

static ULONG RcdMmcModeHeader(PUCHAR p, int ten, int descriptor,
                              ULONG blockBytes)
{
    ULONG n=ten?8UL:4UL, i;
    for(i=0;i<n+(descriptor?8UL:0UL);++i)p[i]=0;
    p[ten?3:2]=0x80;
    if(descriptor){
        p[ten?7:3]=8;
        RcdPutBe32(p+n+4,blockBytes);
        n+=8;
    }
    return n;
}
static ULONG RcdMmcModeFinish(PUCHAR p,int ten,ULONG n)
{
    if(ten)RcdPutBe16(p,(USHORT)(n-2));
    else p[0]=(UCHAR)(n-1);
    return n;
}
static ULONG RcdMmcMode2a(PUCHAR p,UCHAR pc,ULONG speed,int tray)
{
    ULONG i;
    for(i=0;i<20;++i)p[i]=0;
    p[0]=0x2A;p[1]=0x12;
    if(pc!=0x40){
        p[4]=1; /* audio play, not raw READ CD CDDA */
        if(tray)p[6]=0x20;
        RcdPutBe16(p+8,0x0B40);
        RcdPutBe16(p+14,RcdMmcCurrentReadSpeedKbps(pc==0?speed:0,0x0B40));
    }
    return 20;
}
/* Current arrays only required for PC=current/saved legacy fallback. */
static ULONG RcdMmcModeAudio(PUCHAR p,UCHAR pc,const UCHAR *channel,
                             const UCHAR *volume)
{
    ULONG i;
    for(i=0;i<16;++i)p[i]=0;
    p[0]=p[1]=0x0E;
    if(pc==0x40){
        p[8]=p[10]=3;p[9]=p[11]=255;
    }else{
        p[2]=4;p[7]=75;
        if(pc==0x80){p[8]=1;p[10]=2;p[9]=p[11]=255;}
        else for(i=0;i<4;++i){p[8+2*i]=channel[i];p[9+2*i]=volume[i];}
    }
    return 16;
}
/* Audio MODE SELECT(6) legacy layout. No block change with an audio
 * page: optional descriptor is informational (existing Win9x contract).
 * Do not publish any state until the complete list has been validated. */
static unsigned int RcdMmcAudioSelect6(const UCHAR *p,ULONG n,ULONG *offset)
{
    ULONG at,k;
    if(!p || n<12)return 0x1A;
    if(n<20 || (p[3]!=0 && p[3]!=8))return 0x26;
    at=4UL+p[3];
    if(n-at!=16 || (p[at]&0x7F)!=0x0E || p[at+1]!=0x0E)return 0x26;
    for(k=0;k<4;++k)if(p[at+8+2*k]&0xFC)return 0x26;
    *offset=at;
    return 0;
}
#endif
