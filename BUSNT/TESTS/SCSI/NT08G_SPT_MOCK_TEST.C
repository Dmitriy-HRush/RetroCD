/* Test the shared SPT adapter without a drive or Windows storage stack. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
static BOOL MockIo(HANDLE,DWORD,void *,DWORD,void *,DWORD,DWORD *,void *);
static DWORD MockError(void){return 123;}
#define DeviceIoControl MockIo
#define GetLastError MockError
#define RCD_TEST_BUFFER_BYTES 4096
#include "../../SCSI/SPT_TRANSPORT.H"
static unsigned calls,mode;
static BOOL MockIo(HANDLE h,DWORD ioctl,void *in,DWORD inBytes,
                   void *out,DWORD outBytes,DWORD *got,void *ov)
{
    PACKET *q=(PACKET*)in;
    (void)h;(void)ov;
    assert(ioctl==RCD_TEST_SPT_IOCTL && in==out);
    assert(q->Spt.Length==44 && q->Spt.DataBufferOffset==76 &&
           q->Spt.SenseInfoOffset==44);
    assert(outBytes==76+q->Spt.DataTransferLength);
    ++calls;
    if(mode==3)return FALSE;
    if(q->Spt.DataIn==0){
        assert(inBytes==outBytes && q->Data[3]==8 && q->Data[10]==8);
        q->Spt.DataTransferLength=0;*got=76;return TRUE;
    }
    assert(inBytes==44);
    if(mode==1){
        q->Spt.ScsiStatus=2;q->Sense[0]=0x70;q->Sense[2]=6;
        q->Spt.DataTransferLength=0;*got=76;mode=0;return TRUE;
    }
    if(mode==2){q->Spt.DataTransferLength=4;*got=80;return TRUE;}
    memset(q->Data,0x5A,q->Spt.DataTransferLength);*got=outBytes;return TRUE;
}
int main(void)
{
    unsigned prior;
    Init(6,12);p.Spt.Cdb[0]=0x15;p.Spt.DataIn=0;p.Data[3]=8;p.Data[10]=8;
    assert(SptExchange((HANDLE)1,12) && sptGot==76 && calls==1);
    Init(10,8);mode=2;assert(SptExchange((HANDLE)1,8) && p.Spt.DataTransferLength==4);
    Init(10,8);mode=1;prior=calls;
    assert(!SptExchange((HANDLE)1,8) && calls==prior+1 && p.Sense[2]==6);
    Init(10,8);mode=1;prior=calls;
    assert(SendSpt((HANDLE)1,8,1) && calls==prior+2 && p.Data[7]==0x5A);
    Init(10,8);mode=3;assert(!SptExchange((HANDLE)1,8) && sptError==123);
    prior=calls;assert(!SptExchange((HANDLE)1,4097) && calls==prior);
    puts("NT08G SPT MOCK PASS");return 0;
}
