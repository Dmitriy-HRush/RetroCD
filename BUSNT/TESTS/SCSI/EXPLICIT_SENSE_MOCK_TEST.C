#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <ctype.h>
#include <assert.h>

typedef unsigned long ULONG;
typedef uint16_t USHORT;
typedef unsigned char UCHAR;
typedef int BOOL;
typedef void *HANDLE;
#define RCD_TEST_SPT_IOCTL 1
#define GENERIC_READ 1
#define GENERIC_WRITE 2
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define ERROR_SUCCESS 0
#define ERROR_IO_DEVICE 1117
#define INVALID_HANDLE_VALUE ((HANDLE)-1)

typedef struct _RCD_TEST_SPT {
    USHORT Length;
    UCHAR ScsiStatus,PathId,TargetId,Lun,CdbLength,SenseInfoLength,DataIn;
    ULONG DataTransferLength,TimeOutValue,DataBufferOffset,SenseInfoOffset;
    UCHAR Cdb[16];
} RCD_TEST_SPT;
typedef struct _RCD_TEST_PACKET {
    RCD_TEST_SPT Spt;
    UCHAR Sense[32];
    UCHAR Data[2048];
} RCD_TEST_PACKET;
static RCD_TEST_PACKET packet;
static UCHAR sourceSector[2352];
static int phase,scenario;
static ULONG lastError;

static ULONG RcdGetBe32(const UCHAR *p)
{
    return ((ULONG)p[0]<<24)|((ULONG)p[1]<<16)|
           ((ULONG)p[2]<<8)|p[3];
}
static void RcdPutBe32(UCHAR *p,ULONG n)
{
    p[0]=(UCHAR)(n>>24);p[1]=(UCHAR)(n>>16);
    p[2]=(UCHAR)(n>>8);p[3]=(UCHAR)n;
}
static void RcdPutBe16(UCHAR *p,USHORT n)
{
    p[0]=(UCHAR)(n>>8);p[1]=(UCHAR)n;
}
static BOOL DeviceIoControl(HANDLE h,ULONG code,void *in,ULONG inBytes,
                            void *out,ULONG outBytes,ULONG *got,void *overlap)
{
    RCD_TEST_PACKET *p=(RCD_TEST_PACKET *)out;
    (void)h;(void)code;(void)in;(void)inBytes;(void)overlap;
    if(phase==0){
        assert(p->Spt.Cdb[0]==0x28 && p->Spt.SenseInfoLength==0);
        assert(RcdGetBe32(p->Spt.Cdb+2)==41 && p->Spt.DataTransferLength==2048);
        if(scenario==1 || scenario==2){
            lastError=(ULONG)(scenario==1?ERROR_IO_DEVICE:87);
            *got=0;++phase;return 0;
        }
        if(scenario==3){p->Spt.ScsiStatus=0;*got=outBytes;return 1;}
        p->Spt.ScsiStatus=2;p->Spt.DataTransferLength=0;
        *got=sizeof(p->Spt);++phase;return 1;
    }
    assert(p->Spt.Cdb[0]==0x03 && p->Spt.Cdb[4]==18 &&
           p->Spt.SenseInfoLength==0 && p->Spt.DataTransferLength==18);
    p->Data[0]=(UCHAR)(phase==1?0xf0:0x70);
    p->Data[2]=(UCHAR)(phase==1?3:0);
    p->Data[12]=(UCHAR)(phase==1?0x11:0);
    if(phase==1)RcdPutBe32(p->Data+3,(ULONG)(scenario==4?42:41));
    if(phase==2 && scenario==5){p->Data[0]=0xf0;p->Data[2]=3;
        p->Data[12]=0x11;RcdPutBe32(p->Data+3,41);}
    p->Spt.ScsiStatus=0;*got=outBytes;++phase;return 1;
}
static ULONG GetLastError(void){return lastError;}
static HANDLE CreateFileA(const char *p,ULONG a,ULONG b,void *c,
                          ULONG d,ULONG e,void *f)
{(void)p;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return (HANDLE)1;}
static int CloseHandle(HANDLE h){(void)h;return 1;}
static int CheckBlockCapacity(HANDLE h,ULONG bytes)
{(void)h;return bytes==2048;}
static int IntegrityRead(HANDLE h,FILE *f,ULONG lba,ULONG count,
                         int command,ULONG unit,int bad,ULONG failed)
{(void)h;(void)f;(void)lba;(void)count;(void)command;(void)unit;
 (void)bad;(void)failed;return 1;}

#include "EXPLICIT_SENSE_TEST.H"

int main(void)
{
    static const int expectedResult[6]={1,1,0,0,0,0};
    for(scenario=0;scenario<6;++scenario){
        phase=0;lastError=ERROR_SUCCESS;
        assert(ExplicitSenseTransport((HANDLE)1)==expectedResult[scenario]);
    }
    puts("NT08 explicit sense mock 6/6 PASS");
    return 0;
}
