/* C89 pure current-position byte tests. */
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
#include "../../../GENERAL/SUB_POSITION.H"
static RCD_DISC_TRACK_DESC t[2];
static UCHAR b[16];
int main(void)
{
    memset(t,0,sizeof(t));
    t[0].Number=1;t[0].Flags=RCD_TRACK_FLAG_DATA;t[0].Index00=RCD_DISC_TIME_NONE;
    t[1].Number=2;t[1].Flags=RCD_TRACK_FLAG_AUDIO;t[1].DiscStartLba=300;t[1].Index00=150;
    if(RcdBuildSubPosition(t,2,1000,0,1,0,TRUE,b)!=16 ||
       b[1]!=0x15 || b[5]!=0x10 || b[6]!=2 || b[7]!=1 ||
       b[9]!=0 || b[10]!=6 || b[11]!=0 || RcdGetBe32(b+12))return 1;
    if(RcdBuildSubPosition(t,2,1000,200,0,0x11,FALSE,b)!=16 ||
       b[6]!=2 || b[7]!=0 || RcdGetBe32(b+8)!=200 || RcdGetBe32(b+12))return 2;
    if(RcdBuildSubPosition(t,2,1000,375,0,0x12,TRUE,b)!=16 ||
       b[1]!=0x12 || b[7]!=1 || b[10]!=7 || b[11]!=0 ||
       b[13]!=0 || b[14]!=1 || b[15]!=0)return 3;
    if(RcdBuildSubPosition(t,2,1000,1000,0,0x13,FALSE,b)!=16 ||
       RcdGetBe32(b+8)!=999 || RcdGetBe32(b+12)!=699)return 4;
    if(RcdBuildSubPosition(t,1,150,0,1,0,FALSE,b)!=16 ||
       b[5]!=0x14 || b[6]!=1 || b[7]!=1 || RcdGetBe32(b+8))return 5;
    t[1].Index00=301;
    if(RcdBuildSubPosition(t,2,1000,0,1,0,TRUE,b))return 6;
    puts("NT08 SUB POSITION CORE PASS");return 0;
}
