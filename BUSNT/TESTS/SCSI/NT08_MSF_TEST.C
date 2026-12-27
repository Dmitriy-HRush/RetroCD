/* Exercise the exact Win95/98/NT4 shared decoder. */
#include <windows.h>
#include <stdio.h>
#include "../../../GENERAL/READ_CD_MSF.H"
static unsigned failures;
static void Check(int pass,const char *label)
{
    if(!pass){++failures;printf("FAIL: %s\n",label);}
}
int main(void)
{
    UCHAR c[12]={0xB9,0,0,0,2,16,0,2,17,0x10,0,0};
    ULONG lba,n;
    Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==0 &&
          lba==16 && n==1,"one sector");
    c[8]=43;
    Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==0 &&
          lba==16 && n==27,"27 sectors exclusive end");
    Check(RcdReadCdMsfDecode(c,12,42,&lba,&n)==2,"cross data end");
    Check(RcdReadCdMsfDecode(c,12,43,&lba,&n)==0,"end exactly at capacity");
    c[8]=16;
    Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==0 && !n,"zero count");
    c[8]=15;Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==1,"reverse");
    c[8]=75;Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==1,"invalid frame");
    c[8]=17;c[4]=1;
    Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==2,"before LBA0");
    c[4]=2;c[9]=0xF8;
    Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==1,"raw MSF not supported");
    c[9]=0x10;c[10]=1;
    Check(RcdReadCdMsfDecode(c,12,300,&lba,&n)==1,"SUB not supported");
    c[10]=0;Check(RcdReadCdMsfDecode(c,11,300,&lba,&n)==1,"short CDB");
    printf("NT08 MSF %s (failures=%u)\n",failures?"FAIL":"PASS",failures);
    return failures?1:0;
}
