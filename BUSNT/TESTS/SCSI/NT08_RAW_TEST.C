/* NT08a.1: read-only SCSI pass-through comparison, VC5 / Win32 x86.
 * Usage: NT08_RAW_TEST E: image.img lba [count [file_frame]]
 * For a single-file CCD or gap-free single-file CUE, file_frame=lba.
 * This is a DATA MODE1/XA test, not a CD audio or SUB test. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <ctype.h>
#include "../../SCSI/RAW_READ.H"
#include "../../../GENERAL/SCSI_BYTES.H"
#include "../../../GENERAL/RCDDISC.H"
#include "../../../SECTOR/SUBCHANNEL.H"

/* NT4 x86 SCSI_PASS_THROUGH wire layout, without a newer SDK dependency.
 * IOCTL_SCSI_PASS_THROUGH uses METHOD_BUFFERED and in-buffer offsets. */
#define RCD_TEST_SPT_IOCTL CTL_CODE(0x00000004,0x0401,METHOD_BUFFERED,FILE_READ_ACCESS|FILE_WRITE_ACCESS)
#define RCD_TEST_MAX 27UL
typedef struct _RCD_TEST_SPT {
    USHORT Length;
    UCHAR ScsiStatus,PathId,TargetId,Lun,CdbLength,SenseInfoLength,DataIn;
    ULONG DataTransferLength,TimeOutValue,DataBufferOffset,SenseInfoOffset;
    UCHAR Cdb[16];
} RCD_TEST_SPT;
typedef char RCD_TEST_X86_SPT_SIZE[(sizeof(RCD_TEST_SPT)==44)?1:-1];
typedef struct _RCD_TEST_PACKET {
    RCD_TEST_SPT Spt;
    UCHAR Sense[32];
    UCHAR Data[RCD_TEST_MAX*RCD08_RAW_MODE1_BYTES];
} RCD_TEST_PACKET;
static RCD_TEST_PACKET packet;
static UCHAR expected[RCD_TEST_MAX*RCD08_RAW_MODE1_BYTES];
static UCHAR sourceSector[RCD08_RAW_MODE1_BYTES];

static int Number(const char *s,ULONG *out)
{
    ULONG n=0,d;
    if(!s || !*s)return 0;
    while(*s){
        if(*s<'0' || *s>'9')return 0;
        d=(ULONG)(*s++-'0');
        if(n>(0xFFFFFFFFUL-d)/10UL)return 0;
        n=n*10UL+d;
    }
    *out=n;return 1;
}
static void Prepare(ULONG lba,ULONG count,unsigned int type,int msf)
{
    UCHAR address[4];
    memset(&packet,0,sizeof(packet));
    packet.Spt.Length=sizeof(packet.Spt);
    packet.Spt.CdbLength=12;
    packet.Spt.SenseInfoLength=sizeof(packet.Sense);
    packet.Spt.DataIn=1; /* SCSI_IOCTL_DATA_IN */
    packet.Spt.DataTransferLength=count*(msf?2048UL:RCD08_RAW_MODE1_BYTES);
    packet.Spt.TimeOutValue=30;
    packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
    packet.Spt.SenseInfoOffset=offsetof(RCD_TEST_PACKET,Sense);
    if(msf){
        packet.Spt.Cdb[0]=0xB9;
        RcdLbaToMsf(lba,address);memcpy(packet.Spt.Cdb+3,address+1,3);
        RcdLbaToMsf(lba+count,address);memcpy(packet.Spt.Cdb+6,address+1,3);
        packet.Spt.Cdb[9]=0x10;
        return;
    }
    packet.Spt.Cdb[0]=0xBE;packet.Spt.Cdb[1]=(UCHAR)type;
    packet.Spt.Cdb[2]=(UCHAR)(lba>>24);
    packet.Spt.Cdb[3]=(UCHAR)(lba>>16);
    packet.Spt.Cdb[4]=(UCHAR)(lba>>8);
    packet.Spt.Cdb[5]=(UCHAR)lba;
    packet.Spt.Cdb[6]=(UCHAR)(count>>16);
    packet.Spt.Cdb[7]=(UCHAR)(count>>8);
    packet.Spt.Cdb[8]=(UCHAR)count;
    packet.Spt.Cdb[9]=0xF8;
}
/* Send a block-only descriptor. A successful data-out must not be
 * mistaken for a data-in reply; inspect SCSI status, not returned bytes. */
static int SelectBlock(HANDLE h,ULONG bytes,int expectReject)
{
    ULONG attempt,got,size;
    BOOL ok;
    size=offsetof(RCD_TEST_PACKET,Data)+12;
    for(attempt=0;attempt<2;++attempt){
        memset(&packet,0,sizeof(packet));
        packet.Spt.Length=sizeof(packet.Spt);
        packet.Spt.CdbLength=6;
        packet.Spt.SenseInfoLength=sizeof(packet.Sense);
        packet.Spt.DataIn=0;
        packet.Spt.DataTransferLength=12;
        packet.Spt.TimeOutValue=30;
        packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
        packet.Spt.SenseInfoOffset=offsetof(RCD_TEST_PACKET,Sense);
        packet.Spt.Cdb[0]=0x15;packet.Spt.Cdb[1]=0x10;packet.Spt.Cdb[4]=12;
        packet.Data[3]=8;packet.Data[9]=(UCHAR)(bytes>>16);
        packet.Data[10]=(UCHAR)(bytes>>8);packet.Data[11]=(UCHAR)bytes;
        ok=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,size,&packet,size,&got,NULL);
        if(!ok){printf("MODE SELECT IOCTL failed: %lu\n",GetLastError());return 0;}
        if(!packet.Spt.ScsiStatus)break;
        if((packet.Sense[2]&15)!=6)break;
    }
    ok=expectReject?(packet.Spt.ScsiStatus==2 && (packet.Sense[2]&15)==5 &&
        packet.Sense[12]==0x26 && packet.Sense[13]==0):packet.Spt.ScsiStatus==0;
    printf("MODE SELECT %lu %s status=%02X sense=%02X/%02X/%02X\n",
        bytes,ok?"PASS":"FAIL",(unsigned)packet.Spt.ScsiStatus,
        (unsigned)(packet.Sense[2]&15),(unsigned)packet.Sense[12],
        (unsigned)packet.Sense[13]);
    return ok!=0;
}
static int CheckBlockCapacity(HANDLE h,ULONG bytes)
{
    ULONG got,size;
    BOOL ok;
    memset(&packet,0,sizeof(packet));
    packet.Spt.Length=sizeof(packet.Spt);packet.Spt.CdbLength=10;
    packet.Spt.SenseInfoLength=sizeof(packet.Sense);packet.Spt.DataIn=1;
    packet.Spt.DataTransferLength=8;packet.Spt.TimeOutValue=30;
    packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
    packet.Spt.SenseInfoOffset=offsetof(RCD_TEST_PACKET,Sense);
    packet.Spt.Cdb[0]=0x25;size=offsetof(RCD_TEST_PACKET,Data)+8;
    ok=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
        &packet,size,&got,NULL);
    ok=ok && !packet.Spt.ScsiStatus && packet.Spt.DataTransferLength==8 &&
        got>=size && RcdGetBe32(packet.Data+4)==bytes;
    printf("READ CAPACITY block=%lu %s\n",bytes,ok?"PASS":"FAIL");
    return ok!=0;
}
/* Exercise the exact Win9x eight-byte reply and allocation clipping.
 * Keep the host transfer size at the expected returned byte count. */
static int CheckConfiguration(HANDLE h,USHORT allocation,UCHAR rt,USHORT feature)
{
    static const UCHAR want[8]={0,0,0,4,0,0,0,8};
    ULONG got=0,n=allocation<8?allocation:8;
    ULONG size=offsetof(RCD_TEST_PACKET,Data)+n;
    BOOL ok;
    memset(&packet,0,sizeof(packet));
    packet.Spt.Length=sizeof(packet.Spt);
    packet.Spt.CdbLength=10;
    packet.Spt.SenseInfoLength=sizeof(packet.Sense);
    packet.Spt.DataIn=1;
    packet.Spt.DataTransferLength=n;
    packet.Spt.TimeOutValue=30;
    packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
    packet.Spt.SenseInfoOffset=offsetof(RCD_TEST_PACKET,Sense);
    packet.Spt.Cdb[0]=0x46;packet.Spt.Cdb[1]=rt;
    RcdPutBe16(packet.Spt.Cdb+2,feature);
    RcdPutBe16(packet.Spt.Cdb+7,allocation);
    ok=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
        &packet,size,&got,NULL);
    if(!ok){printf("GET CONFIGURATION IOCTL failed: %lu\n",GetLastError());return 0;}
    ok=!packet.Spt.ScsiStatus && packet.Spt.DataTransferLength==n &&
       got>=size && !memcmp(packet.Data,want,n);
    printf("GET CONFIGURATION alloc=%u RT=%u feature=%04X bytes=%lu %s\n",
       (unsigned)allocation,(unsigned)rt,(unsigned)feature,
       packet.Spt.DataTransferLength,ok?"PASS":"FAIL");
    if(!ok)printf("status=%02X sense=%02X/%02X/%02X\n",
       (unsigned)packet.Spt.ScsiStatus,(unsigned)(packet.Sense[2]&15),
       (unsigned)packet.Sense[12],(unsigned)packet.Sense[13]);
    return ok!=0;
}
static int ConfigurationTest(const char *drive,int waitMount)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    int ok;
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) || drive[1]!=':')return 2;
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());return 2;}
    ok=CheckConfiguration(h,8,0,0);
    ok=CheckConfiguration(h,4,0,0) && ok;
    ok=CheckConfiguration(h,32,1,0) && ok;
    ok=CheckConfiguration(h,8,2,0x001E) && ok;
    if(waitMount){
        puts("Mount the image in another command window, then press Enter here.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);return 2;}
        ok=CheckConfiguration(h,8,0,0) && ok;
        ok=CheckConfiguration(h,4,0,0) && ok;
        ok=CheckConfiguration(h,32,1,0) && ok;
        ok=CheckConfiguration(h,8,2,0x001E) && ok;
    }
    CloseHandle(h);
    puts(ok?"NT08 GET CONFIGURATION PASS":"NT08 GET CONFIGURATION FAIL");
    return ok?0:1;
}
/* Read exactly the requested prefix, avoiding host overrun semantics.
 * A single retry is allowed for normal medium-change UNIT ATTENTION. */
static int TocCommand(HANDLE h,UCHAR format,UCHAR legacy,UCHAR track,
                      USHORT allocation,int reject)
{
    ULONG got,size=offsetof(RCD_TEST_PACKET,Data)+allocation,attempt;
    BOOL ok;
    for(attempt=0;attempt<2;++attempt){
        memset(&packet,0,sizeof(packet));
        packet.Spt.Length=sizeof(packet.Spt);
        packet.Spt.CdbLength=10;
        packet.Spt.SenseInfoLength=sizeof(packet.Sense);
        packet.Spt.DataIn=1;
        packet.Spt.DataTransferLength=allocation;
        packet.Spt.TimeOutValue=30;
        packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
        packet.Spt.SenseInfoOffset=offsetof(RCD_TEST_PACKET,Sense);
        packet.Spt.Cdb[0]=0x43;packet.Spt.Cdb[1]=2;
        packet.Spt.Cdb[2]=format;packet.Spt.Cdb[6]=track;
        RcdPutBe16(packet.Spt.Cdb+7,allocation);
        packet.Spt.Cdb[9]=legacy;
        ok=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
                           &packet,size,&got,NULL);
        if(!ok){printf("READ TOC IOCTL failed: %lu\n",GetLastError());return 0;}
        if(!packet.Spt.ScsiStatus || (packet.Sense[2]&15)!=6)break;
    }
    if(reject)ok=packet.Spt.ScsiStatus==2 && (packet.Sense[2]&15)==5 &&
                 packet.Sense[12]==0x24 && packet.Sense[13]==0;
    else ok=!packet.Spt.ScsiStatus && packet.Spt.DataTransferLength==allocation &&
            got>=size;
    printf("TOC format=%u legacy=%02X start=%02X alloc=%u %s sense=%02X/%02X/%02X\n",
       (unsigned)format,(unsigned)legacy,(unsigned)track,(unsigned)allocation,
       ok?"PASS":"FAIL",(unsigned)(packet.Sense[2]&15),
       (unsigned)packet.Sense[12],(unsigned)packet.Sense[13]);
    return ok!=0;
}
static UCHAR basicToc[4+100*8],fullToc[4+102*11];
static int TocChecks(HANDLE h)
{
    ULONG count,n,full,i,off;
    UCHAR *p,*b,control;
    if(!TocCommand(h,0,0,0,4,0))return 0;
    n=RcdGetBe16(packet.Data)+2UL;
    count=packet.Data[3];
    if(packet.Data[2]!=1 || !count || count>99 || n!=4+(count+1)*8)return 0;
    if(!TocCommand(h,0,0,0,(USHORT)n,0))return 0;
    memcpy(basicToc,packet.Data,n);
    for(i=0;i<=count;++i){
        b=basicToc+4+i*8;
        if(b[2]!=(i==count?0xAA:i+1))return 0;
        printf("Track %02X control=%02X MSF=%02u:%02u:%02u\n",
          (unsigned)b[2],(unsigned)b[1],(unsigned)b[5],(unsigned)b[6],(unsigned)b[7]);
    }
    if(!TocCommand(h,0,0,0xAA,12,0) ||
       memcmp(packet.Data+4,basicToc+4+count*8,8))return 0;
    if(!TocCommand(h,1,0,0,12,0) ||
       packet.Data[2]!=1 || packet.Data[3]!=1 ||
       memcmp(packet.Data+4,basicToc+4,8))return 0;
    if(!TocCommand(h,3,0,0,4,1))return 0;
    full=4+(count+3)*11;
    if(!TocCommand(h,2,0,0,4,0) ||
       RcdGetBe16(packet.Data)+2UL!=full ||
       packet.Data[2]!=1 || packet.Data[3]!=1)return 0;
    if(!TocCommand(h,2,0,0,(USHORT)full,0))return 0;
    memcpy(fullToc,packet.Data,full);
    control=basicToc[5];
    for(i=0;i<3;++i){
        p=fullToc+4+i*11;
        if(p[0]!=1 || p[1]!=control || p[3]!=0xA0+i)return 0;
    }
    if(fullToc[12]!=1 || fullToc[23]!=count ||
       memcmp(fullToc+4+2*11+8,basicToc+4+count*8+5,3))return 0;
    for(i=0;i<count;++i){
        off=4+(3+i)*11;p=fullToc+off;b=basicToc+4+i*8;
        if(p[0]!=1 || p[1]!=b[1] || p[3]!=b[2] || memcmp(p+8,b+5,3))return 0;
    }
    if(!TocCommand(h,0,0x80,0,(USHORT)full,0) ||
       memcmp(packet.Data,fullToc,full))return 0;
    if(!TocCommand(h,2,0,1,4,1))return 0;
    puts("A0/A1/A2, track MSF and legacy Full TOC agree.");
    return 1;
}
static int TocTest(const char *drive,int waitMount)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    int ok;
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) || drive[1]!=':')return 2;
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());return 2;}
    if(waitMount){
        puts("Mount the image in another command window, then press Enter here.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);return 2;}
    }
    ok=TocChecks(h);
    CloseHandle(h);
    puts(ok?"NT08 TOC CHECK PASS":"NT08 TOC CHECK FAIL");
    return ok?0:1;
}
static int SubCommand(HANDLE h,int msf,int sub,UCHAR format,USHORT n,int reject)
{
    ULONG got,attempt,size=offsetof(RCD_TEST_PACKET,Data)+n;
    BOOL ok;
    for(attempt=0;attempt<2;++attempt){
        memset(&packet,0,sizeof(packet));
        packet.Spt.Length=sizeof(packet.Spt);packet.Spt.CdbLength=10;
        packet.Spt.SenseInfoLength=sizeof(packet.Sense);packet.Spt.DataIn=1;
        packet.Spt.DataTransferLength=n;packet.Spt.TimeOutValue=30;
        packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
        packet.Spt.SenseInfoOffset=offsetof(RCD_TEST_PACKET,Sense);
        packet.Spt.Cdb[0]=0x42;packet.Spt.Cdb[1]=(UCHAR)(msf?2:0);
        packet.Spt.Cdb[2]=(UCHAR)(sub?0x40:0);packet.Spt.Cdb[3]=format;
        RcdPutBe16(packet.Spt.Cdb+7,n);
        ok=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
                           &packet,size,&got,NULL);
        if(!ok){printf("READ SUB-CHANNEL IOCTL failed: %lu\n",GetLastError());return 0;}
        if(!packet.Spt.ScsiStatus || (packet.Sense[2]&15)!=6)break;
    }
    if(reject)ok=packet.Spt.ScsiStatus==2 && (packet.Sense[2]&15)==5 &&
        packet.Sense[12]==0x24 && packet.Sense[13]==0;
    else ok=!packet.Spt.ScsiStatus && packet.Spt.DataTransferLength==n && got>=size;
    printf("READ SUB-CHANNEL MSF=%d SUBQ=%d format=%u alloc=%u %s\n",
           msf,sub,(unsigned)format,(unsigned)n,ok?"PASS":"FAIL");
    return ok!=0;
}
static int SubChecks(HANDLE h)
{
    ULONG n,count,i,lba;
    UCHAR *b,control,track;
    if(!TocCommand(h,0,0,0,4,0))return 0;
    n=RcdGetBe16(packet.Data)+2UL;count=packet.Data[3];
    if(!count || count>99 || n!=4+(count+1)*8)return 0;
    if(!TocCommand(h,0,0,0,(USHORT)n,0))return 0;
    memcpy(basicToc,packet.Data,n);b=basicToc+4;
    for(i=0;i<count;++i)if(!(basicToc[5+i*8]&4)){b=basicToc+4+i*8;break;}
    control=b[1];track=b[2];
    lba=((ULONG)b[5]*60+b[6])*75+b[7];
    if(lba<150)return 0;
    lba-=150;
    if(!SubCommand(h,0,0,0,4,0) || packet.Data[1]!=0x15 ||
       packet.Data[2] || packet.Data[3])return 0;
    if(!SubCommand(h,0,1,1,16,0) || packet.Data[1]!=0x15 ||
       packet.Data[3]!=12 || packet.Data[4]!=1 ||
       packet.Data[5]!=control || packet.Data[6]!=track || packet.Data[7]!=1 ||
       RcdGetBe32(packet.Data+8)!=lba || RcdGetBe32(packet.Data+12))return 0;
    if(!SubCommand(h,1,1,1,16,0) || packet.Data[5]!=control ||
       packet.Data[6]!=track || packet.Data[7]!=1 ||
       memcmp(packet.Data+8,b+4,4) || RcdGetBe32(packet.Data+12))return 0;
    if(!SubCommand(h,1,1,1,4,0) || packet.Data[3]!=12)return 0;
    if(!SubCommand(h,0,1,2,16,1))return 0;
    printf("Idle track=%u control=%02X INDEX=1 LBA=%lu matches TOC.\n",
        (unsigned)track,(unsigned)control,lba);
    return 1;
}
static int SubTest(const char *drive,int waitMount)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    int ok;
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) || drive[1]!=':')return 2;
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());return 2;}
    if(waitMount){
        puts("Mount the image in another command window, then press Enter here.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);return 2;}
    }
    ok=SubChecks(h);CloseHandle(h);
    puts(ok?"NT08 SUB POSITION PASS":"NT08 SUB POSITION FAIL");
    return ok?0:1;
}
static int SubCcdTest(const char *drive,const char *path,int waitMount)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    FILE *f;
    ULONG lba;
    UCHAR sub[96],want[16],actual[16];
    int msf,valid=0,ok=1;
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) || drive[1]!=':')return 2;
    f=fopen(path,"rb");if(!f){printf("Cannot open SUB: %s\n",path);return 2;}
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){fclose(f);printf("Open %s failed: %lu\n",device,GetLastError());return 2;}
    if(waitMount){
        puts("Mount the CCD image in another command window, then press Enter here.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);fclose(f);return 2;}
    }
    for(msf=0;msf<2;++msf){
        if(!SubCommand(h,msf,1,1,16,0)){ok=0;break;}
        memcpy(actual,packet.Data,16);
        if(actual[1]!=0x15 || actual[3]!=12 || actual[4]!=1){ok=0;break;}
        if(msf){
            lba=((ULONG)actual[9]*60+actual[10])*75+actual[11];
            if(lba<150){ok=0;break;}lba-=150;
        }else lba=RcdGetBe32(actual+8);
        if(lba>0x7FFFFFFFUL/96UL || fseek(f,(long)(lba*96UL),SEEK_SET) ||
           fread(sub,1,96,f)!=96){ok=0;break;}
        memset(want,0,16);
        if(RcdSubQApplyEx(want,sub,lba,msf)!=RCD_SUB_Q_VALID){
            printf("LBA %lu: source Q invalid; choose a CCD with valid idle Q.\n",lba);
            ok=0;break;
        }
        /* INDEX00 relative time is synthetic; verify Q fields, not that time. */
        if(memcmp(want+5,actual+5,3) ||
           (want[7] && memcmp(want+12,actual+12,4))){ok=0;break;}
        ++valid;
        printf("Original SUB Q matches LBA=%lu track=%u index=%u MSF=%d\n",
               lba,(unsigned)actual[6],(unsigned)actual[7],msf);
    }
    CloseHandle(h);fclose(f);
    puts(ok && valid==2?"NT08 CCD SUB Q PASS":"NT08 CCD SUB Q FAIL");
    return ok && valid==2?0:1;
}
#include "INTEGRITY_SCSI_TEST.H"
#include "ERROR_MAP_SCSI_TEST.H"
#include "EXPLICIT_SENSE_TEST.H"
#include "XA1_SCSI_TEST.H"
int main(int argc,char **argv)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    FILE *f;
    ULONG lba,count=1,frame,bytes,i,got=0,attempt,size;
    ULONG offset=0,stride=2352UL,span,actual,unit,sourceBytes;
    unsigned int type,sectorType;
    BOOL ok=FALSE;
    int waitMount=0,haveOffset=0,msf=0,blockMode=0,reject=0,restoreOk=1,readOk;
    if(argc>=3 && !_stricmp(argv[2],"--xa1-suite")){
        if(argc==4 || (argc==5 && !_stricmp(argv[4],"--wait-mount")))
            return Xa1Suite(argv[1],argv[3],argc==5);
        puts("Usage: NT08_RAW_TEST E: --xa1-suite NT08_XA1.BIN [--wait-mount]");
        return 2;
    }
    if(argc>=3 && !_stricmp(argv[2],"--explicit-sense")){
        if(argc==4 || (argc==5 && !_stricmp(argv[4],"--wait-mount")))
            return ExplicitSenseTest(argv[1],argv[3],argc==5);
        puts("Usage: NT08_RAW_TEST E: --explicit-sense M1DATA.MDF [--wait-mount]");
        return 2;
    }
    if(argc>=3 && !_stricmp(argv[2],"--error-map")){
        if((argc==6 || (argc==7 && !_stricmp(argv[6],"--wait-mount"))) &&
           (!_stricmp(argv[4],"mds1") || !_stricmp(argv[4],"mds2") ||
            !_stricmp(argv[4],"mdx") || !_stricmp(argv[4],"mdxmap")) &&
           (!_stricmp(argv[5],"good") || !_stricmp(argv[5],"bad")))
            return ErrorMapTest(argv[1],argv[3],!_stricmp(argv[4],"mds1"),
                                !_stricmp(argv[5],"bad"),argc==7);
        puts("Usage: NT08_RAW_TEST E: --error-map M1DATA.MDF mds1|mds2|mdx|mdxmap good|bad [--wait-mount]");
        return 2;
    }
    if(argc>=3 && !_stricmp(argv[2],"--integrity")){
        if((argc==5 || (argc==6 && !_stricmp(argv[5],"--wait-mount"))) &&
           (!_stricmp(argv[4],"good") || !_stricmp(argv[4],"bad")))
            return IntegrityTest(argv[1],argv[3],!_stricmp(argv[4],"bad"),argc==6);
        puts("Usage: NT08_RAW_TEST E: --integrity NT08_BAD.BIN bad [--wait-mount]");
        return 2;
    }
    if(argc>=3 && !_stricmp(argv[2],"--sub-ccd")){
        if(argc==4 || (argc==5 && !_stricmp(argv[4],"--wait-mount")))
            return SubCcdTest(argv[1],argv[3],argc==5);
        puts("Usage: NT08_RAW_TEST E: --sub-ccd D:\\disc.sub [--wait-mount]");
        return 2;
    }
    if(argc>=3 && !_stricmp(argv[2],"--sub-position")){
        if(argc==3 || (argc==4 && !_stricmp(argv[3],"--wait-mount")))
            return SubTest(argv[1],argc==4);
        puts("Usage: NT08_RAW_TEST E: --sub-position [--wait-mount]");
        return 2;
    }
    if(argc>=3 && (!_stricmp(argv[2],"--toc") || !_stricmp(argv[2],"--toc-ccd") || !_stricmp(argv[2],"--toc-basic"))){
        if(argc==3 || (argc==4 && !_stricmp(argv[3],"--wait-mount")))
            return TocTest(argv[1],argc==4);
        puts("Usage: NT08_RAW_TEST E: --toc [--wait-mount]");
        return 2;
    }
    if(argc>=3 && !_stricmp(argv[2],"--config")){
        if(argc==3)return ConfigurationTest(argv[1],0);
        if(argc==4 && !_stricmp(argv[3],"--wait-mount"))
            return ConfigurationTest(argv[1],1);
        puts("Usage: NT08_RAW_TEST E: --config [--wait-mount]");
        return 2;
    }
    while(argc>1){
        if(!_stricmp(argv[argc-1],"--wait-mount")){waitMount=1;--argc;}
        else if(!_stricmp(argv[argc-1],"--msf")){msf=1;--argc;}
        else if(!_stricmp(argv[argc-1],"--block10")){blockMode=10;--argc;}
        else if(!_stricmp(argv[argc-1],"--block12")){blockMode=12;--argc;}
        else if(!_stricmp(argv[argc-1],"--reject-block")){reject=1;--argc;}
        else if(argc>2 && !_stricmp(argv[argc-2],"--stride")){
            if(!Number(argv[argc-1],&stride) ||
               (stride!=2048UL && stride!=2352UL && stride!=2448UL)){
                puts("Invalid stride: use 2048, 2352 or 2448.");return 2;
            }
            argc-=2;
        }else if(argc>2 && !_stricmp(argv[argc-2],"--offset")){
            if(!Number(argv[argc-1],&offset)){
                puts("Invalid absolute byte offset.");return 2;
            }
            haveOffset=1;argc-=2;
        }else break;
    }
    if(argc<4 || argc>6 || strlen(argv[1])!=2 ||
       !isalpha((unsigned char)argv[1][0]) || argv[1][1]!=':' ||
       !Number(argv[3],&lba) ||
       (argc>=5 && !Number(argv[4],&count)) ||
       !count || count>RCD_TEST_MAX ||
       lba>0xFFFFFFFFUL-(count-1)){
        puts("Usage: NT08_RAW_TEST E: image.img lba [count=1 [file_frame=lba]]");
        puts("       NT08_RAW_TEST E: --config [--wait-mount]");
        puts("       NT08_RAW_TEST E: --toc [--wait-mount]");
        puts("Use recorded MODE1 or MODE2 XA DATA; count 1..27.");
        puts("Optional: --stride 2048/2352/2448 --offset decimal_byte_offset --wait-mount --msf");
        puts("--msf compares cooked DATA via READ CD MSF; 2048 stride only with --msf.");
        puts("Offset replaces file_frame; source type detected automatically.");
        puts("--block10 / --block12 selects 2352, reads, then restores 2048.");
        puts("--reject-block expects 05/26 for 2352, then reads cooked (ISO).");
        return 2;
    }
    frame=lba;
    if(argc==6 && (haveOffset || !Number(argv[5],&frame))){
        puts("Invalid file frame.");return 2;
    }
    if(reject){if(blockMode || msf || stride!=2048UL)return 2;msf=1;}
    if((blockMode && msf) || (stride==2048UL && !msf) ||
       (msf && (lba>449849UL || count>449849UL-lba))){
        puts("Invalid source stride or MSF address range.");return 2;
    }
    unit=msf?2048UL:2352UL;
    sourceBytes=stride==2048UL?2048UL:2352UL;
    bytes=count*unit;
    span=(count-1)*stride+sourceBytes;
    if(!haveOffset){
        if(frame>(0x7FFFFFFFUL-span)/stride){
            puts("File offset outside signed 32-bit seek range.");return 2;
        }
        offset=frame*stride;
    }
    if(offset>0x7FFFFFFFUL-span){
        puts("File offset outside signed 32-bit seek range.");return 2;
    }
    f=fopen(argv[2],"rb");
    if(!f){perror(argv[2]);return 2;}
    type=0;
    for(i=0;i<count;++i){
        if(fseek(f,(long)(offset+i*stride),SEEK_SET)){
            printf("Source seek failed at byte %lu\n",offset+i*stride);
            fclose(f);return 2;
        }
        actual=(ULONG)fread(sourceSector,1,sourceBytes,f);
        if(actual!=sourceBytes){
            printf("Source read failed at byte %lu: got=%lu expected=%lu\n",
                   offset+i*stride,actual,sourceBytes);
            fclose(f);return 2;
        }
        if(stride==2048UL){
            memcpy(expected+i*unit,sourceSector,unit);
            continue;
        }
        sectorType=Rcd08RawSectorType(sourceSector);
        if(!sectorType || (type && sectorType!=type) ||
           (msf && sectorType==RCD08_RAW_TYPE_XA2)){
            puts("Source is not a uniform supported DATA range.");
            fclose(f);return 2;
        }
        type=sectorType;
        memcpy(expected+i*unit,sourceSector+(msf?
                 (type==RCD08_RAW_TYPE_MODE1?16:24):0),unit);
    }
    fclose(f);
    device[4]=(char)toupper((unsigned char)argv[1][0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,
                  FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){
        printf("Open %s failed: %lu\n",device,GetLastError());return 2;
    }
    if(waitMount){
        printf("Open %s PASS (read/write handle held).\n",device);
        puts("Mount the source image in another command window, then press Enter here.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);return 2;}
    }
    if(blockMode || reject){
        if(!SelectBlock(h,2352UL,reject) || !CheckBlockCapacity(h,reject?2048UL:2352UL)){
            SelectBlock(h,2048UL,0);CloseHandle(h);return 1;
        }
    }
    size=offsetof(RCD_TEST_PACKET,Data)+bytes;
    printf("%s %s LBA=%lu sectors=%lu offset=%lu stride=%lu bytes=%lu type=%02X\n",
           blockMode==10?"READ(10)":blockMode==12?"READ(12)":msf?"READ CD MSF":"READ CD",device,lba,count,offset,stride,bytes,type);
    for(attempt=0;attempt<2;attempt++){
        Prepare(lba,count,type,msf);got=0;
        if(blockMode){
            memset(packet.Spt.Cdb,0,sizeof(packet.Spt.Cdb));
            packet.Spt.CdbLength=(UCHAR)blockMode;
            packet.Spt.Cdb[0]=(UCHAR)(blockMode==10?0x28:0xA8);
            RcdPutBe32(packet.Spt.Cdb+2,lba);
            if(blockMode==10)RcdPutBe16(packet.Spt.Cdb+7,(USHORT)count);
            else RcdPutBe32(packet.Spt.Cdb+6,count);
        }
        ok=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
                           &packet,size,&got,NULL);
        if(!ok){
            printf("DeviceIoControl failed: %lu\n",GetLastError());break;
        }
        if(packet.Spt.ScsiStatus==0)break;
        printf("SCSI status=%02X sense=%02X/%02X/%02X\n",
               (unsigned)packet.Spt.ScsiStatus,
               (unsigned)(packet.Sense[2]&15),
               (unsigned)packet.Sense[12],(unsigned)packet.Sense[13]);
        /* One retry for ordinary medium-change UNIT ATTENTION only. */
        if((packet.Sense[2]&15)!=6)break;
    }
    readOk=ok && !packet.Spt.ScsiStatus &&
        packet.Spt.DataTransferLength==bytes && got>=size;
    if(!readOk){
        printf("FAIL transfer: returned=%lu data length=%lu expected=%lu\n",
               got,packet.Spt.DataTransferLength,bytes);
    }else{
        for(i=0;i<bytes;i++)if(expected[i]!=packet.Data[i]){
            printf("FAIL mismatch: LBA=%lu byte=%lu expected=%02X actual=%02X\n",
                   lba+i/unit,i%unit,(unsigned)expected[i],(unsigned)packet.Data[i]);
            readOk=0;break;
        }
    }
    if(blockMode || reject){
        restoreOk=SelectBlock(h,2048UL,0);
        if(restoreOk)restoreOk=CheckBlockCapacity(h,2048UL);
    }
    CloseHandle(h);
    if(!readOk || !restoreOk)return 1;
    printf("PASS: %lu sectors, %lu bytes identical.\n",count,bytes);
    return 0;
}

