/* Exercise the actual ASPI transport with C-call Win32 x86 mock exports.
 * No ASPI DLL, drive or driver is used. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <assert.h>

typedef struct _MOCK_PACKET {
    struct { UCHAR CdbLength,Cdb[16]; } Spt;
    UCHAR Data[2048];
} MOCK_PACKET;
static MOCK_PACKET p;
static void Init(int cdb,ULONG bytes)
{
    (void)bytes;memset(&p,0,sizeof(p));p.Spt.CdbLength=(UCHAR)cdb;
}
static DWORD __cdecl MockSend(void *ptr);
static DWORD __cdecl MockInfo(void){return 0x0102UL;}
static HMODULE MockLoad(const char *name)
{
    assert(!strcmp(name,"WNASPI32.DLL"));return (HMODULE)1;
}
static BOOL MockFree(HMODULE module){assert(module==(HMODULE)1);return TRUE;}
static DWORD MockName(HMODULE module,char *path,DWORD size)
{
    assert(module==(HMODULE)1 && size>12);
    strcpy(path,"WNASPI32.DLL");return 12;
}
static FARPROC MockGetProc(HMODULE module,const char *name)
{
    assert(module==(HMODULE)1);
    if(!strcmp(name,"GetASPI32SupportInfo"))return (FARPROC)MockInfo;
    if(!strcmp(name,"SendASPI32Command"))return (FARPROC)MockSend;
    return NULL;
}
static DWORD MockError(void){return 0;}
static DWORD MockTicks(void){return 0;}
static void MockSleep(DWORD ms);
#define LoadLibraryA MockLoad
#define FreeLibrary MockFree
#define GetModuleFileNameA MockName
#define GetProcAddress MockGetProc
#define GetLastError MockError
#define GetTickCount MockTicks
#define Sleep MockSleep
#include "DPM_ASPI.H"

static unsigned hosts,types,execs,sleeps,mode;
static DPM_ASPI_EXEC *pending;
static void MockSleep(DWORD ms)
{
    assert(ms==0 && pending && !pending->Status);
    ++sleeps;pending->Status=1;pending=NULL;
}
static DWORD __cdecl MockSend(void *ptr)
{
    DPM_ASPI_EXEC *r=ptr;
    assert(!r->Reserved);
    if(r->Cmd==0){
        DPM_ASPI_HA *ha=ptr;
        assert(ha->Ha<2 && !ha->Flags && !ha->Reserved2);++hosts;
        ha->Unique[3]=ha->Ha?0:16; /* second adapter uses fallback */
        memcpy(ha->Identifier,"RCDPRT",6);ha->Unique[0]=63;ha->Status=1;return 1;
    }
    if(r->Cmd==1){
        DPM_ASPI_TYPE *d=ptr;
        assert(d->Ha<2 && d->Target<(d->Ha?8:16) && !d->Flags && !d->Reserved2);
        ++types;
        d->Status=1;d->DeviceType=(UCHAR)(!d->Ha && d->Target==9?5:0);
        return 1;
    }
    assert(r->Cmd==2 && !r->PostProc && !r->Reserved2 && r->SenseLen==14);
    assert(r->Ha==0 && r->Target==9 && r->Lun==0);
    ++execs;
    if(r->BufLen){
        assert(r->Buf && !((ULONG)r->Buf&63));
        if(r->Flags==0x10){assert(r->BufLen==12 && r->Buf[3]==8 && r->Buf[10]==8);}
        else{assert(r->Flags==8);memset(r->Buf,0x5A,r->BufLen);r->Buf[0]=5;}
    }else assert(!r->Flags && !r->Buf);
    if(mode==1){
        mode=0;r->Status=4;r->TargStatus=2;r->Sense[2]=6;return 4;
    }
    if(mode==2){pending=r;return 0;}
    if(mode==3){r->Status=4;return 4;}
    r->Status=1;return 1;
}
int main(void)
{
    unsigned prior;
    assert(AspiInfo()==0 && !aspiModule);
    assert(ListAspi()==0 && hosts==2 && types==24 && !execs);
    assert(OpenAspi());
    aspiHa=0;aspiTarget=9;aspiLun=0;
    assert(AspiSelect() && aspiVirtualHost && !((ULONG)aspiData&63));
    assert(AspiInquiry(0));
    mode=2;Init(10,2048);p.Spt.Cdb[0]=0x28;
    assert(SendAspi(2048,0,0) && sleeps==1 && p.Data[2047]==0x5A && !pending);
    prior=execs;mode=1;
    assert(SendAspi(2048,1,0) && execs==prior+2);
    mode=3;assert(!SendAspi(2048,0,1));
    mode=0;Init(12,0);p.Spt.Cdb[0]=0xBB;assert(SendAspi(0,0,0));
    Init(6,12);p.Spt.Cdb[0]=0x15;p.Data[3]=8;p.Data[10]=8;
    assert(AspiExchange(12,0,0xA5) && p.Data[3]==8 && p.Data[10]==8);
    mode=1;prior=execs;
    assert(!AspiExchange(12,0,0xA5) && execs==prior+1 &&
           aspiRequest.TargStatus==2 && aspiRequest.Sense[2]==6);
    assert(!AspiExchange(sizeof(p.Data)+1,1,0xA5) && execs==prior+1);
    CloseAspi();assert(!aspiModule && !aspiSend && !aspiData);
    puts("NT08F ASPI MOCK PASS");return 0;
}
