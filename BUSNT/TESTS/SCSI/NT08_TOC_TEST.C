/* C89 pure byte test. No SCSI transport or image files. */
#include <stdio.h>
#include <string.h>
#ifdef _MSC_VER
#include <windows.h>
#else
typedef unsigned char UCHAR,*PUCHAR,BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned long ULONG;
typedef void VOID;
#define TRUE 1
#define FALSE 0
#endif
#include "../../../GENERAL/SCSI_BYTES.H"
#include "../../../GENERAL/TOC_REPLIES.H"
#include "../../../GENERAL/CCD_FULL_TOC.H"
#include "../../../GENERAL/TOC_ADDRESS.H"
static RCD_DISC_TRACK_DESC t[99];
static UCHAR out[1126],old[1126],cdb[10];
int main(void)
{
    ULONG i,n;
    static const UCHAR session[12]={0,10,1,1,0,0x14,1,0,0,0,2,0};
    static const UCHAR lead[12]={0,10,1,2,0,0x10,0xAA,0,0,0,3,25};
    memset(t,0,sizeof(t));
    t[0].Number=1;t[0].Flags=RCD_TRACK_FLAG_DATA;
    t[1].Number=2;t[1].Flags=RCD_TRACK_FLAG_AUDIO;t[1].DiscStartLba=75;
    if(RcdBuildDiscToc(t,2,100,1,0,TRUE,out,sizeof(out))!=12 ||
       memcmp(out,session,12))return 1;
    if(RcdBuildDiscToc(t,2,100,0,0xAA,TRUE,out,sizeof(out))!=12 ||
       memcmp(out,lead,12))return 2;
    n=RcdBuildDiscToc(t,2,100,2,0,TRUE,out,sizeof(out));
    if(n!=59 || out[3]!=1 || out[7]!=0xA0 || out[18]!=0xA1 ||
       out[29]!=0xA2 || out[40]!=1 || out[51]!=2 ||
       out[52]!=0 || out[56]!=0 || out[57]!=3 || out[58]!=0)return 3;
    if(RcdCcdFullTocEncode(t,2,100,old,sizeof(old))!=n ||
       memcmp(out,old,n))return 4;
    if(RcdBuildDiscToc(t,2,100,0,2,FALSE,out,sizeof(out))!=20 ||
       RcdGetBe32(out+8)!=75 || RcdGetBe32(out+16)!=100)return 5;
    if(RcdBuildDiscToc(t,2,100,2,1,TRUE,out,sizeof(out)) ||
       RcdBuildDiscToc(t,2,100,3,0,TRUE,out,sizeof(out)) ||
       RcdBuildDiscToc(t,2,100,0,3,TRUE,out,sizeof(out)) ||
       RcdBuildDiscToc(t,2,100,2,0,TRUE,out,58))return 6;
    if(RcdTocIndex01Lba(200,150,1)!=350 ||
       RcdTocIndex01Lba(200,150,0)!=200 ||
       RcdTocIndex01Lba(0xFFFFFFFEUL,3,1)!=0xFFFFFFFFUL)return 7;
    cdb[9]=0x80;if(RcdTocFormat(cdb)!=2)return 8;
    cdb[2]=1;if(RcdTocFormat(cdb)!=1)return 9;
    for(i=0;i<99;++i){t[i].Number=i+1;t[i].DiscStartLba=i*75;
        t[i].Flags=RCD_TRACK_FLAG_DATA;}
    if(RcdBuildDiscToc(t,99,7500,2,0,TRUE,out,sizeof(out))!=1126)return 10;
    t[98].DiscStartLba=t[97].DiscStartLba;
    if(RcdBuildDiscToc(t,99,7500,2,0,TRUE,out,sizeof(out)))return 11;
    puts("NT08 TOC CORE PASS");return 0;
}
