/* Host-only test of the actual NT_POOL.H namespace/reset code.
 * Fixed-width Win32 types and fake class/registry APIs; no NT kernel. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <stddef.h>
typedef unsigned int DWORD,ULONG,UINT;
typedef unsigned short WCHAR,USHORT;
typedef unsigned char UCHAR,*LPBYTE;
typedef int HANDLE,HKEY,HMODULE,BOOL,LONG;
typedef void *PVOID;
typedef const char *LPCSTR;
typedef char *LPSTR;
#define WINAPI
#define FALSE 0
#define NULL_HANDLE 0
#define INVALID_HANDLE_VALUE (-1)
#define GENERIC_READ 0x80000000U
#define GENERIC_WRITE 0x40000000U
#define SYNCHRONIZE 0x100000
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_SUCCESS 0
#define DRIVE_CDROM 5
#define REG_DWORD 4
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define REG_OPTION_VOLATILE 1
#define HKEY_LOCAL_MACHINE 1
#define DDD_RAW_TARGET_PATH 1
#define DDD_REMOVE_DEFINITION 2
#define DDD_EXACT_MATCH_ON_REMOVE 4
#define WAIT_OBJECT_0 0
#define WAIT_ABANDONED 0x80
#define FILE_DEVICE_UNKNOWN 0x22
#define METHOD_BUFFERED 0
#define FILE_READ_ACCESS 1
#define FILE_WRITE_ACCESS 2
#define CTL_CODE(t,f,m,a) (((t)<<16)|((a)<<14)|((f)<<2)|(m))
#define ZeroMemory(a,b) memset((a),0,(b))
#include "../../DRIVER/CONTROL_ABI.H"
static char links[26][48];
static int mounted[4],busy[4],ready,failDefine;
static int exactRemoves,physicalChanged,repairAdds,failRecreate;
static DWORD ghostMask,staleOnce,staleAlways,foreignDuringRemove;
static DWORD lastError;
static int sleeps,releaseAt,releaseTarget,changeAt,defineCalls,denyTarget=-1,badInquiry=-1,deviceBusy;
static void Sleep(DWORD ms)
{
    assert(ms==100);
    ++sleeps;
    if(sleeps==releaseAt){busy[releaseTarget]=0;mounted[releaseTarget]=0;}
    if(sleeps==changeAt)strcpy(links[24],"\\Device\\CdRom0");
}
static int targetOfName(const char *p)
{
    int n;
    if(sscanf(p,"\\Device\\CdRom%d",&n)==1 && n>=1 && n<=4)return n-1;
    return -1;
}
static int RcdNtTargetOfHandle(HANDLE h){return h>=1 && h<=4?h-1:-1;}
static int RcdNtTargetOfDrive(DWORD l){return targetOfName(links[l]);}
static int lstrcmpiA(const char *a,const char *b){return strcmp(a,b);}
static DWORD GetLogicalDrives(void){DWORD m=ghostMask,i;for(i=0;i<26;++i)if(links[i][0])m|=1UL<<i;return m;}
static DWORD GetLastError(void){return lastError;}
static UINT GetDriveTypeA(const char *root)
{
    unsigned int i=(unsigned int)(root[0]-'A');
    return (ghostMask&(1UL<<i)) || targetOfName(links[i])>=0?DRIVE_CDROM:3;
}
static DWORD QueryMock(LPCSTR l,LPSTR b,DWORD n)
{
    DWORD len=(DWORD)strlen(links[l[0]-'A'])+1;
    if(len==1){lastError=ERROR_FILE_NOT_FOUND;return 0;}
    assert(n>=len+1);memcpy(b,links[l[0]-'A'],len);b[len]=0;return len+1;
}
static BOOL DefineMock(DWORD flags,LPCSTR l,LPCSTR target)
{
    unsigned int i=(unsigned int)(l[0]-'A');DWORD bit=1UL<<i;
    char *name=links[i];
    ++defineCalls;
    if(failDefine)return 0;
    if(flags&DDD_REMOVE_DEFINITION){
        assert((flags&DDD_EXACT_MATCH_ON_REMOVE) && !strcmp(name,target));
        if(targetOfName(name)<0)++physicalChanged;
        ++exactRemoves;name[0]=0;
        if((staleOnce|staleAlways)&bit){
            ghostMask|=bit;staleOnce&=~bit;
        }else ghostMask&=~bit;
        if(foreignDuringRemove&bit)strcpy(links[24],"\\Device\\CdRom0");
    }else{
        assert(!name[0] && targetOfName(target)>=0);
        if(ghostMask&bit){
            if(failRecreate)return 0;
            ++repairAdds;
        }
        strcpy(name,target);
    }
    return 1;
}
static BOOL DeviceIoControl(HANDLE h,DWORD code,void *in,DWORD inBytes,void *out,DWORD outBytes,DWORD *got,void *over);
static HANDLE CreateFileA(const char *path,DWORD a,DWORD b,void *c,DWORD d,DWORD e,void *f)
{
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;
    if(!strcmp(path,RCD04_WIN32))return 10;
    if(!strcmp(path,RCD04_WIN32_SECOND))return 11;
    if(!strcmp(path,RCD04_WIN32_THIRD))return 12;
    if(!strcmp(path,RCD04_WIN32_FOURTH))return 13;
    return INVALID_HANDLE_VALUE;
}
static int RcdNtExchange(HANDLE h,RCD04_REQUEST *q,RCD04_REPLY *r,const char *s)
{(void)q;(void)s;assert(h>=10&&h<=13);ZeroMemory(r,sizeof(*r));r->Mounted=mounted[h-10];return 0;}
static BOOL CloseHandle(HANDLE h){(void)h;return 1;}
static HANDLE CreateMutexA(void *a,BOOL b,const char *c){(void)a;(void)b;(void)c;return 99;}
static DWORD WaitForSingleObject(HANDLE h,DWORD ms){(void)h;(void)ms;return WAIT_OBJECT_0;}
static BOOL ReleaseMutex(HANDLE h){(void)h;return 1;}
static LONG RegOpenKeyExA(HKEY a,const char *b,DWORD c,DWORD d,HKEY *k)
{(void)a;(void)b;(void)c;(void)d;*k=1;return ready?0:ERROR_FILE_NOT_FOUND;}
static LONG RegQueryValueExA(HKEY a,const char *b,void *c,DWORD *t,LPBYTE v,DWORD *n)
{DWORD val=ready;(void)a;(void)b;(void)c;*t=REG_DWORD;*n=sizeof(val);memcpy(v,&val,*n);return 0;}
static LONG RegCloseKey(HKEY k){(void)k;return 0;}
static LONG RegCreateKeyExA(HKEY a,const char *b,DWORD c,void *d,DWORD opt,DWORD access,void *e,HKEY *k,DWORD *disp)
{(void)a;(void)b;(void)c;(void)d;(void)access;(void)e;assert(opt==REG_OPTION_VOLATILE);*k=1;*disp=1;return 0;}
static LONG RegSetValueExA(HKEY k,const char *a,DWORD b,DWORD t,LPBYTE d,DWORD n)
{(void)k;(void)a;(void)b;assert(t==REG_DWORD && n==sizeof(DWORD));memcpy(&ready,d,n);return 0;}
static HMODULE GetModuleHandleA(const char *s){(void)s;return 1;}
typedef void (*MOCK_PROC)(void);
static MOCK_PROC GetProcAddress(HMODULE h,const char *s);
#include "../../../CONTROL/NT_POOL.H"
static LONG NativeMock(HANDLE *h,ULONG access,RCD_NT_POOL_OA *oa,RCD_NT_POOL_IOS *ios,ULONG share,ULONG options)
{
    char name[48];int t;unsigned int i;
    (void)ios;(void)options;
    for(i=0;i<oa->ObjectName->Length/2;++i)name[i]=(char)oa->ObjectName->Buffer[i];
    name[i]=0;t=targetOfName(name);
    if(t<0)return -1;
    if(!share && t==denyTarget && (access&GENERIC_WRITE))return (LONG)0xC0000022UL;
    if(!share && (busy[t] || mounted[t]) && (access&GENERIC_WRITE))return (LONG)(deviceBusy==2?0xC0000098UL:(deviceBusy?0x80000011UL:0xC0000043UL));
    *h=t+1;return 0;
}
static MOCK_PROC GetProcAddress(HMODULE h,const char *s)
{
    (void)h;
    if(!strcmp(s,"NtOpenFile"))return (MOCK_PROC)NativeMock;
    if(!strcmp(s,"QueryDosDeviceA"))return (MOCK_PROC)QueryMock;
    if(!strcmp(s,"DefineDosDeviceA"))return (MOCK_PROC)DefineMock;
    return NULL;
}
static BOOL DeviceIoControl(HANDLE h,DWORD code,void *in,DWORD inBytes,void *out,DWORD outBytes,DWORD *got,void *over)
{
    static const char *ids[]={RCD09_PRIMARY_ID,RCD09_SECOND_ID,RCD09_THIRD_ID,RCD09_FOURTH_ID};
    PACKET *v=(PACKET*)out;int t=h-1;
    (void)in;(void)inBytes;(void)over;
    assert(code==RCD_TEST_SPT_IOCTL && t>=0 && t<4 && v->Spt.TargetId==t);
    *got=outBytes;
    if(v->Spt.Cdb[0]==0x12){v->Data[0]=5;memcpy(v->Data+8,ids[t],24);if(t==badInquiry)v->Data[8]=0;return 1;}
    assert(v->Spt.Cdb[0]==0);
    if(!mounted[t]){v->Spt.ScsiStatus=2;v->Sense[2]=2;v->Sense[12]=0x3A;}
    return 1;
}
int main(void)
{
    int t;strcpy(links[2],"\\Device\\Harddisk0");strcpy(links[23],"\\Device\\CdRom0");
    for(t=0;t<4;++t)sprintf(links[t+4],"\\Device\\CdRom%d",t+1);
    assert(RcdPoolInit());
    mounted[1]=1;assert(!RcdPoolReset() && !ready && !exactRemoves);mounted[1]=0;
    assert(RcdPoolReset() && ready && exactRemoves==4 && !physicalChanged);
    assert(!strcmp(links[23],"\\Device\\CdRom0") && links[2][0]);
    for(t=0;t<4;++t)assert(RcdPoolChange(1,t,4+t));
    assert(!RcdPoolChange(1,0,9));assert(!RcdPoolChange(0,0,23));
    assert(RcdPoolReset() && exactRemoves==4); /* idempotent within boot */
    busy[3]=1;assert(!RcdPoolChange(0,3,7));
    assert((ULONG)RcdPoolLastOpenStatus==0xC0000043UL && links[7][0] && exactRemoves==4);
    busy[3]=0;
    failDefine=1;assert(!RcdPoolChange(0,3,7));failDefine=0;
    assert(RcdPoolChange(0,3,7));assert(!links[7][0] && links[4][0]);
    ready=0;assert(RcdPoolReset() && ready && exactRemoves==8 && !physicalChanged);
    /* NT4 logs: E/G saved; F/H automatically assigned. First DELETE
     * succeeds yet F/H retain a logical-drive bit without a DOS link. */
    ready=0;strcpy(links[4],"\\Device\\CdRom1");strcpy(links[6],"\\Device\\CdRom2");
    strcpy(links[5],"\\Device\\CdRom3");strcpy(links[7],"\\Device\\CdRom4");
    staleOnce=(1UL<<5)|(1UL<<7);
    assert(RcdPoolReset() && ready && !ghostMask && repairAdds==2 && exactRemoves==14);
    assert(!links[4][0] && !links[5][0] && !links[6][0] && !links[7][0]);
    /* Never use a pre-existing, unknown ghost. */
    ready=0;ghostMask=1UL<<5;
    assert(!RcdPoolReset() && !ready && repairAdds==2 && exactRemoves==14);ghostMask=0;
    /* Persistent stale bit: bounded retry, no false reset success on
     * the next service attempt, no arbitrary recovery. */
    strcpy(links[5],"\\Device\\CdRom3");staleAlways=1UL<<5;
    assert(!RcdPoolReset() && !ready && repairAdds==3 && exactRemoves==16 && ghostMask);
    assert(!RcdPoolReset() && !ready && repairAdds==3 && exactRemoves==16);
    ghostMask=staleAlways=0;
    /* Recreate failure likewise stops without adopting unknown letter. */
    strcpy(links[5],"\\Device\\CdRom3");staleOnce=1UL<<5;failRecreate=1;
    assert(!RcdPoolReset() && !ready && repairAdds==3 && exactRemoves==17 && ghostMask);
    ghostMask=0;failRecreate=0;
    /* Concurrent unrelated letter change blocks the privileged repair. */
    strcpy(links[5],"\\Device\\CdRom3");staleOnce=1UL<<5;foreignDuringRemove=1UL<<5;
    assert(!RcdPoolReset() && !ready && repairAdds==3 && exactRemoves==18 && ghostMask);
    assert(!physicalChanged && !strcmp(links[23],"\\Device\\CdRom0") && links[2][0]);
    /* Runtime REMOVE: wait for media state AND exclusive open, without
     * modifying any aliases during a retry. */
    memset(links[4],0,48);memset(links[5],0,48);memset(links[24],0,48);
    ghostMask=staleOnce=foreignDuringRemove=0;
    assert(RcdPoolChange(1,0,4));assert(RcdPoolChange(1,1,5));
    sleeps=0;releaseTarget=1;releaseAt=2;busy[1]=1;deviceBusy=1;
    t=defineCalls;
    assert(RcdPoolChangeEx(0,1,5,1) && sleeps==2 && defineCalls==t+1 && links[4][0]);
    deviceBusy=0;sleeps=0;releaseTarget=0;releaseAt=3;mounted[0]=1;
    assert(RcdPoolChangeEx(0,0,4,1) && sleeps==3 && !links[4][0]);
    assert(RcdPoolChange(1,0,4));
    sleeps=0;releaseAt=0;busy[0]=1;t=defineCalls;
    assert(!RcdPoolChangeEx(0,0,4,1) && sleeps==RCD_POOL_REMOVE_RETRIES && defineCalls==t && links[4][0]);
    sleeps=0;busy[0]=0;mounted[0]=1;
    assert(!RcdPoolChangeEx(0,0,4,1) && sleeps==RCD_POOL_REMOVE_RETRIES && defineCalls==t);
    mounted[0]=0;sleeps=0;denyTarget=0;
    assert(!RcdPoolChangeEx(0,0,4,1) && !sleeps && defineCalls==t);denyTarget=-1;
    badInquiry=0;
    assert(!RcdPoolChangeEx(0,0,4,1) && !sleeps && defineCalls==t);badInquiry=-1;
    changeAt=1;busy[0]=1;
    assert(!RcdPoolChangeEx(0,0,4,1) && sleeps==1 && defineCalls==t && links[4][0]);
    changeAt=0;busy[0]=0;links[24][0]=0;sleeps=0;
    failDefine=1;
    assert(!RcdPoolChangeEx(0,0,4,1) && !sleeps && defineCalls==t+1 && links[4][0]);failDefine=0;
    assert(RcdPoolChangeEx(0,0,4,1) && !sleeps && !links[4][0]);
    /* FILE_INVALID after unmount: retry only runtime removal, never mutate on timeout. */
    assert(RcdPoolChange(1,0,4));
    deviceBusy=2;busy[0]=1;sleeps=0;releaseAt=0;t=defineCalls;
    assert(!RcdPoolChange(0,0,4) && !sleeps && defineCalls==t);
    assert(!RcdPoolChangeEx(0,0,4,1) && sleeps==RCD_POOL_REMOVE_RETRIES && defineCalls==t && links[4][0]);
    assert((ULONG)RcdPoolLastOpenStatus==0xC0000098UL);
    sleeps=0;releaseTarget=0;releaseAt=2;
    assert(RcdPoolChangeEx(0,0,4,1) && sleeps==2 && defineCalls==t+1 && !links[4][0]);
    deviceBusy=0;
    puts("NT09 POOL NAMESPACE/BOOT/SETTLE MOCK PASS");return 0;
}
