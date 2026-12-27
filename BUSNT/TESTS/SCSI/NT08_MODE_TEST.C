/* C89 unit test: shared Win9x/NT MODE SELECT block descriptor policy. */
#include <stdio.h>
#include "../../../GENERAL/MODE_BLOCK_SELECT.H"
int main(void)
{
    unsigned char p[12]={0,0,0,8,0,0,0,0,0,0,9,48};
    unsigned long n=0;
    if(RcdModeBlockSelect6(0x10,p,12,1,&n) || n!=2352UL)return 1;
    if(RcdModeBlockSelect6(0x10,p,12,0,&n)!=0x26 || n!=2352UL)return 2;
    p[11]=36; /* 2340 */
    if(RcdModeBlockSelect6(0x10,p,12,1,&n)!=0x26)return 3;
    p[10]=8;p[11]=0;
    if(RcdModeBlockSelect6(0x10,p,12,0,&n) || n!=2048UL)return 4;
    if(RcdModeBlockSelect6(0x11,p,12,1,&n)!=0x24)return 5;
    if(RcdModeBlockSelect6(0x10,p,11,1,&n)!=0x1A)return 6;
    p[3]=0;
    if(RcdModeBlockSelect6(0x10,p,12,1,&n)!=0x26)return 7;
    p[3]=8;p[4]=1;
    if(RcdModeBlockSelect6(0x10,p,12,1,&n)!=0x26)return 8;
    puts("NT08 MODE SELECT CHECK PASS");
    return 0;
}
