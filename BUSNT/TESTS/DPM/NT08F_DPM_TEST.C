/* NT08f: synthetic NT4 acceptance plus real-media NT4/Win9x comparison. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <ctype.h>
#include <stdlib.h>
#include <math.h>
#include "DPM_STATS.H"
#include "../../SCSI/SPT_TRANSPORT.H"
static void Put16(UCHAR *q,ULONG n){q[0]=(UCHAR)(n>>8);q[1]=(UCHAR)n;}
static void Put32(UCHAR *q,ULONG n){q[0]=(UCHAR)(n>>24);q[1]=(UCHAR)(n>>16);q[2]=(UCHAR)(n>>8);q[3]=(UCHAR)n;}
static ULONG Get32(const UCHAR *q){return ((ULONG)q[0]<<24)|((ULONG)q[1]<<16)|((ULONG)q[2]<<8)|q[3];}
#include "DPM_ASPI.H"
static int Send(HANDLE h,ULONG bytes,int retryUa)
{
    return aspiModule ? SendAspi(bytes,retryUa,0) : SendSpt(h,bytes,retryUa);
}
static int Capacity(HANDLE h)
{
    Init(10,8);p.Spt.Cdb[0]=0x25;
    if(!Send(h,8,1) || Get32(p.Data)!=127UL || Get32(p.Data+4)!=2048UL){
        puts("Use generated M1DPM.MDS/M1DATA.MDF fixture.");return 0;
    }
    puts("DPM fixture capacity PASS");return 1;
}
static int ModeSpeed(HANDLE h,ULONG expected)
{
    ULONG current;
    Init(10,28);p.Spt.Cdb[0]=0x5A;p.Spt.Cdb[1]=8;p.Spt.Cdb[2]=0x2A;Put16(p.Spt.Cdb+7,28);
    if(!Send(h,28,0) || p.Data[8]!=0x2A)return 0;
    current=((ULONG)p.Data[22]<<8)|p.Data[23];
    printf("MODE SENSE current read speed=%lu expected=%lu %s\n",current,expected,
           current==expected?"PASS":"FAIL");
    return current==expected;
}
static int SetSpeed(HANDLE h,ULONG speed)
{
    Init(12,0);p.Spt.Cdb[0]=0xBB;Put16(p.Spt.Cdb+2,speed);p.Spt.Cdb[4]=p.Spt.Cdb[5]=0xFF;
    if(!Send(h,0,0))return 0;
    return ModeSpeed(h,speed==0xFFFFUL?0x0B40UL:speed);
}
static int ReadTimed(HANDLE h,ULONG lba,ULONG *elapsed)
{
    ULONG begin;
    Init(10,2048);p.Spt.Cdb[0]=0x28;Put32(p.Spt.Cdb+2,lba);Put16(p.Spt.Cdb+7,1);
    begin=GetTickCount();if(!Send(h,2048,0))return 0;*elapsed=GetTickCount()-begin;
    if(memcmp(p.Data,"NT08 ERROR MAP FIXTURE V1",25) || p.Data[32]!=(UCHAR)lba)return 0;
    printf("READ(10) LBA=%lu time=%lu ms PASS\n",lba,*elapsed);return 1;
}
static int Synthetic(int argc,char **argv)
{
    static const ULONG randomLba[4]={40,96,55,110};
    char device[]="\\\\.\\E:";HANDLE h;ULONG randomMs[4],linearMs[6];
    ULONG i,randomMin=0xFFFFFFFFUL,slow=0,fast=0;int ok=1,waitMount=0;
    if(argc==3 && !_stricmp(argv[2],"--wait-mount"))waitMount=1;
    else if(argc!=2){puts("Usage: NT08F_DPM_TEST E: [--wait-mount]");return 2;}
    if(strlen(argv[1])!=2 || !isalpha((unsigned char)argv[1][0]) || argv[1][1]!=':')return 2;
    device[4]=(char)toupper((unsigned char)argv[1][0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());return 2;}
    if(waitMount){puts("Mount generated M1DPM.MDS in another console, then press Enter.");
        fflush(stdout);if(getchar()==EOF){CloseHandle(h);return 2;}}
    ok=Capacity(h) && ModeSpeed(h,0x0B40UL) && SetSpeed(h,1411UL);
    for(i=0;ok && i<4;++i){
        if(i==2)ok=SetSpeed(h,705UL);
        if(ok)ok=ReadTimed(h,randomLba[i],&randomMs[i]);
        if(ok && randomMs[i]<randomMin)randomMin=randomMs[i];
    }
    if(ok)ok=SetSpeed(h,0xFFFFUL);
    for(i=0;ok && i<6;++i)ok=ReadTimed(h,60UL+i,&linearMs[i]);
    if(ok){
        for(i=0;i<4;++i)slow+=linearMs[i];
        fast=linearMs[4]+linearMs[5];
        printf("DPM random-min=%lu linear-slow-avg=%lu linear-fast-avg=%lu ms\n",
               randomMin,(slow+2)/4,(fast+1)/2);
        ok=randomMin>=20UL && (slow+2)/4>=20UL && (fast+1)/2+5UL<=(slow+2)/4;
    }
    CloseHandle(h);puts(ok?"NT08F DPM/SPEED PASS":"NT08F DPM/SPEED FAIL");return ok?0:1;
}

#include "DPM_REAL.H"
int main(int argc,char **argv)
{
    if(argc==2 && !_stricmp(argv[1],"--aspi-info"))return AspiInfo();
    if(argc==2 && !_stricmp(argv[1],"--list-aspi"))return ListAspi();
    if(argc==3 && !_stricmp(argv[1],"--aspi-probe"))return AspiProbe(argv[2]);
    if(argc>=3 && !_stricmp(argv[2],"--real-dpm"))return Real(argc,argv);
    return Synthetic(argc,argv);
}
