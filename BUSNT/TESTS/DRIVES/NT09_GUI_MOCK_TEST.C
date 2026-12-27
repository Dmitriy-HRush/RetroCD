/* Host-only test of the actual NT tray adapter and shared SCSI identity.
 * No NT kernel, no GUI runtime, no mutation APIs. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef unsigned int DWORD,ULONG;
typedef unsigned short WCHAR;
typedef unsigned char UCHAR,*LPBYTE;
typedef int HANDLE,HKEY,HMODULE,BOOL,LONG;
typedef const char *LPCSTR;
typedef char *LPSTR;
#define WINAPI
#define FALSE 0
#define TRUE 1
#define INVALID_HANDLE_VALUE (-1)
#define GENERIC_READ 0x80000000U
#define GENERIC_WRITE 0x40000000U
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_SUCCESS 0
#define DRIVE_CDROM 5
#define REG_DWORD 4
#define REG_SZ 1
#define KEY_QUERY_VALUE 1
#define HKEY_LOCAL_MACHINE 1
#define WAIT_OBJECT_0 0
#define WAIT_ABANDONED 0x80
#define WAIT_TIMEOUT 258
#define FILE_DEVICE_CONTROLLER 4
#define FILE_READ_ACCESS 1
#define FILE_WRITE_ACCESS 2
#define lstrcpyA strcpy
#define lstrlenA strlen
#define lstrcmpiA strcmp
#include "../../../GENERAL/RCD_UNIT_ABI.H"
#include "../../DRIVER/CONTROL_ABI.H"

static DWORD mask,err;
static int ready=1,lockBusy,lockHeld,statusCalls,failSlot=-1,badAbi,badReply,nativeError;
static int mapping[26],stacked,changedMask,openHandles;
static RCD04_REPLY replies[RCD04_SLOT_COUNT];
static char aliases[26][48];
static void ClearMemory(void *p,unsigned n){memset(p,0,n);}
static DWORD GetLogicalDrives(void){return mask;}
static DWORD GetLastError(void){return err;}
static DWORD GetDriveTypeA(const char *root){return mapping[root[0]-'A']>=0?DRIVE_CDROM:3;}
static HANDLE CreateMutexA(void *a,BOOL b,const char *c)
{(void)a;(void)b;assert(!strcmp(c,"RetroCD_NT_Pool"));return 99;}
static DWORD WaitForSingleObject(HANDLE h,DWORD ms)
{assert(h==99 && !ms);if(lockBusy)return WAIT_TIMEOUT;assert(!lockHeld);lockHeld=1;return WAIT_OBJECT_0;}
static BOOL ReleaseMutex(HANDLE h){assert(h==99 && lockHeld && !openHandles);lockHeld=0;return TRUE;}
static BOOL CloseHandle(HANDLE h){if(h!=99){assert(openHandles>0);--openHandles;}return TRUE;}
static HMODULE GetModuleHandleA(const char *s){assert(!strcmp(s,"kernel32.dll"));return 1;}
static DWORD QueryMock(LPCSTR l,LPSTR b,DWORD n)
{
    DWORD len=(DWORD)strlen(aliases[l[0]-'A'])+1;
    if(len==1){err=ERROR_FILE_NOT_FOUND;return 0;}
    assert(n>=len+7);memcpy(b,aliases[l[0]-'A'],len);
    if(stacked && l[0]=='E'){memcpy(b+len,"other",6);len+=6;}
    b[len]=0;return len+1;
}
typedef void (*MOCK_PROC)(void);
static MOCK_PROC GetProcAddress(HMODULE h,const char *s)
{assert(h==1 && !strcmp(s,"QueryDosDeviceA"));return (MOCK_PROC)QueryMock;}
static LONG RegOpenKeyExA(HKEY a,const char *b,DWORD c,DWORD d,HKEY *k)
{
    (void)a;(void)c;(void)d;
    if(!strcmp(b,"SYSTEM\\CurrentControlSet\\Services\\RcdNtCtl\\PoolSession")){
        *k=1;return ready?0:ERROR_FILE_NOT_FOUND;
    }
    if(!strcmp(b,"HARDWARE\\DEVICEMAP\\Scsi\\Scsi Port 3"))*k=3;
    else if(!strcmp(b,"HARDWARE\\DEVICEMAP\\Scsi\\Scsi Port 1"))*k=2;
    else return ERROR_FILE_NOT_FOUND;
    return 0;
}
static LONG RegQueryValueExA(HKEY a,const char *b,void *c,DWORD *t,LPBYTE v,DWORD *n)
{
    DWORD val=ready;const char *name;
    (void)c;
    if(a==1){assert(!strcmp(b,"Ready"));*t=REG_DWORD;*n=sizeof(val);memcpy(v,&val,*n);}
    else{
        assert(!strcmp(b,"Driver"));name=a==3?"RcdNt":"Atapi";
        *t=REG_SZ;*n=(DWORD)strlen(name)+1;memcpy(v,name,*n);
    }
    return 0;
}
static LONG RegCloseKey(HKEY k){(void)k;return 0;}
static HANDLE CreateFileA(const char *path,DWORD a,DWORD b,void *c,DWORD d,DWORD e,void *f)
{
    int letter;
    (void)d;(void)e;(void)f;
    assert(!c); /* NULL security attributes: non-inheritable */
    assert(lockHeld && b==(FILE_SHARE_READ|FILE_SHARE_WRITE));
    if(!strcmp(path,RCD04_WIN32)){assert(a==(GENERIC_READ|GENERIC_WRITE));++openHandles;return 10;}
    if(!strcmp(path,RCD04_WIN32_SECOND)){++openHandles;return 11;}
    if(!strcmp(path,RCD04_WIN32_THIRD)){++openHandles;return 12;}
    if(!strcmp(path,RCD04_WIN32_FOURTH)){++openHandles;return 13;}
    assert(!a && strlen(path)==6 && path[5]==':');
    letter=path[4]-'A';
    if(mapping[letter]<0)return INVALID_HANDLE_VALUE;
    ++openHandles;return 100+letter;
}
static BOOL DeviceIoControl(HANDLE h,DWORD code,void *in,DWORD inBytes,void *out,DWORD outBytes,DWORD *got,void *over);
#include "../../../GUI/NT_UNIT_TABLE.H"
static BOOL DeviceIoControl(HANDLE h,DWORD code,void *in,DWORD inBytes,void *out,DWORD outBytes,DWORD *got,void *over)
{
    int t;RCD_NT_SCSI_ADDRESS *address;RCD04_REQUEST *request;RCD04_REPLY *reply;
    (void)over;
    assert(lockHeld);
    if(h>=100){
        assert(code==RCD_NT_GET_SCSI_ADDRESS && !in && !inBytes);
        address=(RCD_NT_SCSI_ADDRESS*)out;assert(outBytes==sizeof(*address));
        ClearMemory(address,sizeof(*address));address->Length=sizeof(*address);
        t=mapping[h-100];address->PortNumber=(UCHAR)(t==4?1:3);
        address->TargetId=(UCHAR)(t==4?1:t);*got=sizeof(*address);
        return TRUE;
    }
    t=h-10;assert(t>=0 && t<4 && code==RCD04_IOCTL);
    request=(RCD04_REQUEST*)in;reply=(RCD04_REPLY*)out;
    assert(inBytes==sizeof(*request) && outBytes==sizeof(*reply));
    assert(request->Abi==RCD04_ABI && request->Operation==RCD04_STATUS && !request->Path[0]);
    ++statusCalls;
    if(t==failSlot)return FALSE;
    *reply=replies[t];reply->Abi=badAbi?1:RCD04_ABI;
    reply->NativeStatus=nativeError?1:0;*got=badReply?0:sizeof(*reply);
    if(changedMask && t==3)mask^=1UL;
    return TRUE;
}
static void Map(int letter,int target,const char *alias,int bit)
{
    mapping[letter]=target;strcpy(aliases[letter],alias);
    if(bit)mask|=1UL<<letter;else mask&=~(1UL<<letter);
}
int main(void)
{
    RCD_UNIT_TABLE table;DWORD occupied;int i,n;char key[64];
    for(i=0;i<26;++i)mapping[i]=-1;
    Map(2,-1,"\\Device\\Harddisk0",1);
    Map(23,4,"\\Device\\CdRom0",1); /* physical port, same target as virtual */
    assert(RcdGuiNtReadUnits(&table,&occupied) && !table.ActiveUnits && statusCalls==4);
    assert(occupied==mask && !lockHeld);
    Map(4,2,"\\Device\\CdRom3",1);Map(6,0,"\\Device\\CdRom1",1);
    replies[2].Mounted=1;replies[2].Sectors=123;replies[2].Reads=99;
    replies[2].Path[0]='D';replies[2].Path[1]=':';replies[2].Path[2]='x';
    assert(RcdGuiNtReadUnits(&table,&occupied) && table.ActiveUnits==2);
    assert(table.Units[0].ActualLetter==6 && !table.Units[0].Present);
    assert(table.Units[2].ActualLetter==4 && table.Units[2].Present &&
           table.Units[2].SectorCount==123 && table.Units[2].ReadCount==99 &&
           table.Units[2].Path[2]=='x' && !table.Units[2].Path[3]);
    assert(!table.Units[1].Active && !table.Units[3].Active);
    Map(5,-1,"",1); /* orphan bit: not a RetroCD drive, still unavailable */
    Map(7,-1,"\\Device\\Other",0); /* alias-only also unavailable */
    assert(RcdGuiNtReadUnits(&table,&occupied) && table.ActiveUnits==2 &&
           (occupied&(1UL<<5)) && (occupied&(1UL<<7)));
    Map(5,1,"\\Device\\CdRom2",1);Map(7,3,"\\Device\\CdRom4",1);
    assert(RcdGuiNtReadUnits(&table,&occupied) && table.ActiveUnits==4);
    Map(8,3,"\\Device\\CdRom4",1);
    assert(!RcdGuiNtReadUnits(&table,&occupied) && !lockHeld);Map(8,-1,"",0);
    stacked=1;assert(!RcdGuiNtReadUnits(&table,&occupied));stacked=0;
    failSlot=3;assert(!RcdGuiNtReadUnits(&table,&occupied));failSlot=-1;
    badAbi=1;assert(!RcdGuiNtReadUnits(&table,&occupied));badAbi=0;
    badReply=1;assert(!RcdGuiNtReadUnits(&table,&occupied));badReply=0;
    nativeError=1;assert(!RcdGuiNtReadUnits(&table,&occupied));nativeError=0;
    changedMask=1;assert(!RcdGuiNtReadUnits(&table,&occupied));changedMask=0;mask^=1UL;
    n=statusCalls;ready=0;assert(!RcdGuiNtReadUnits(&table,&occupied) && statusCalls==n);ready=1;
    lockBusy=1;assert(!RcdGuiNtReadUnits(&table,&occupied) && statusCalls==n && !lockHeld);lockBusy=0;
    Map(4,-1,"",0);assert(!RcdGuiNtReadUnits(&table,&occupied)); /* hidden but mounted */
    replies[2].Mounted=0;
    assert(RcdGuiNtReadUnits(&table,&occupied) && table.ActiveUnits==3);
    for(i=0;i<256;++i){char expect[64];RcdNtPortKey(key,(UCHAR)i);
        sprintf(expect,"HARDWARE\\DEVICEMAP\\Scsi\\Scsi Port %u",(unsigned)i);assert(!strcmp(key,expect));}
    puts("NT09 GUI adapter mock PASS");
    return 0;
}
