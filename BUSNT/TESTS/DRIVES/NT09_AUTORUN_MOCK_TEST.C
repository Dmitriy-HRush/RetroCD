/* Host-only test of the NT ADD default and the real per-letter policy. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef unsigned int DWORD;
typedef long LONG;
typedef int HKEY,HANDLE,BOOL;
typedef unsigned int UINT;
typedef long LPARAM;
typedef unsigned short WCHAR;
#define HWND_BROADCAST 0xffff
#define WM_WININICHANGE 0x1a
#define SMTO_ABORTIFHUNG 2
#define INVALID_HANDLE_VALUE (-1)
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define DRIVE_NO_ROOT_DIR 1
#define DRIVE_REMOVABLE 2
#define DRIVE_FIXED 3
#define DRIVE_REMOTE 4
#define DRIVE_CDROM 5
#define ZeroMemory(a,b) memset(a,0,b)

typedef unsigned char BYTE,*LPBYTE;
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define REG_DWORD 4
#define REG_OPTION_NON_VOLATILE 0
#define HKEY_CURRENT_USER 1
#define RCD04_SLOT_COUNT 4
#include "../../../GENERAL/AUTORUN_REGISTRY.H"
static DWORD values[3];
static int exists[3],failPolicy,rollbackCalls,rollbackOk=1,notifications,policyNotifications,notifyFail;
static DWORD occupied,retro,physical;
static DWORD GetLogicalDrives(void){return occupied;}
static DWORD GetLastError(void){return 0;}
static UINT GetDriveTypeA(const char *root){return physical&(1UL<<(root[0]-'A'))?DRIVE_CDROM:DRIVE_FIXED;}
static HANDLE CreateFileA(const char *p,DWORD a,DWORD b,void *c,DWORD d,DWORD e,void *f)
{(void)p;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return INVALID_HANDLE_VALUE;}
static BOOL DeviceIoControl(HANDLE h,DWORD c,void *a,DWORD b,void *d,DWORD e,DWORD *f,void *g)
{(void)h;(void)c;(void)a;(void)b;(void)d;(void)e;(void)f;(void)g;return 0;}
static BOOL CloseHandle(HANDLE h){(void)h;return 1;}
static DWORD MockRetro(int *queried){*queried=1;return retro;}
static LONG SendMessageTimeoutA(int h,UINT m,DWORD w,LPARAM l,UINT flags,UINT ms,DWORD *result)
{
    assert(h==HWND_BROADCAST && m==WM_WININICHANGE && !w);
    assert(!strcmp((const char*)l,"Policy") && flags==SMTO_ABORTIFHUNG && ms==250 && result);
    ++policyNotifications;
    return !notifyFail;
}
static int Id(HKEY key,const char *name)
{
    if(key==2 && !strcmp(name,RCD_AR_POLICY_VAL))return 0;
    if(key==3 && !strcmp(name,RCD_AR_OWNER_VAL))return 1;
    assert(key==3 && !strcmp(name,RCD_AR_ABSENT_VAL));return 2;
}
static LONG RegOpenKeyExA(HKEY base,const char *path,DWORD reserved,DWORD access,HKEY *key)
{
    (void)reserved;(void)access;assert(base==HKEY_CURRENT_USER);
    *key=!strcmp(path,RCD_AR_POLICY_KEY)?2:3;
    return ERROR_SUCCESS;
}
static LONG RegCreateKeyExA(HKEY base,const char *path,DWORD reserved,void *cls,DWORD opt,DWORD access,void *sec,HKEY *key,DWORD *disp)
{(void)cls;(void)opt;(void)sec;*disp=1;return RegOpenKeyExA(base,path,reserved,access,key);}
static LONG RegQueryValueExA(HKEY key,const char *name,void *unused,DWORD *type,LPBYTE out,DWORD *size)
{
    int id=Id(key,name);(void)unused;
    if(!exists[id])return ERROR_FILE_NOT_FOUND;
    assert(*size==sizeof(DWORD));*type=REG_DWORD;memcpy(out,&values[id],*size);return ERROR_SUCCESS;
}
static LONG RegSetValueExA(HKEY key,const char *name,DWORD reserved,DWORD type,const BYTE *data,DWORD size)
{
    int id=Id(key,name);(void)reserved;
    if(id==0 && failPolicy)return ERROR_ACCESS_DENIED;
    assert(type==REG_DWORD && size==sizeof(DWORD));exists[id]=1;memcpy(&values[id],data,size);return ERROR_SUCCESS;
}
static LONG RegDeleteValueA(HKEY key,const char *name){int id=Id(key,name);exists[id]=0;values[id]=0;return ERROR_SUCCESS;}
static LONG RegCloseKey(HKEY key){(void)key;return ERROR_SUCCESS;}
static int RcdPoolChange(int show,unsigned int target,unsigned int letter)
{assert(!show && target==2 && letter==7);++rollbackCalls;return rollbackOk;}
static void RcdD24NotifyUnitsChanged(void){++notifications;}
#include "../../../CONTROL/AUTORUN_POLICY.H"
#include "../../../CONTROL/AUTORUN_SCAN.H"
#include "../../../CONTROL/NT_ADD_AUTORUN.H"
int main(void)
{
    DWORD x=1UL<<23,e=1UL<<4,g=1UL<<6,h=1UL<<7;
    /* Existing unrelated ban (X:) never becomes owned or changes. */
    exists[0]=1;values[0]=x;
    assert(RcdNtDefaultAutoRun(0,4));assert(values[0]==(x|e) && values[1]==e);
    assert(RcdNtDefaultAutoRun(1,6));assert(values[0]==(x|e|g) && values[1]==(e|g));
    assert(RcdArChange(e,0,0));assert(values[0]==(x|g) && values[1]==g);
    assert(RcdNtDefaultAutoRun(0,4));assert(values[0]==(x|e|g) && values[1]==(e|g));
    assert(RcdNtDefaultAutoRun(1,6));assert(values[1]==(e|g)); /* idempotent */
    failPolicy=1;assert(!RcdNtDefaultAutoRun(2,7));
    assert(values[0]==(x|e|g) && values[1]==(e|g) && rollbackCalls==1 && !notifications);
    rollbackOk=0;assert(!RcdNtDefaultAutoRun(2,7));assert(rollbackCalls==2 && notifications==1);
    failPolicy=0;assert(RcdNtDefaultAutoRun(2,7));assert(values[0]==(x|e|g|h));
    assert(RcdArChange(values[1],0,0));assert(values[0]==x && !exists[1] && !exists[2]);
    assert(!RcdNtDefaultAutoRun(4,4) && !RcdNtDefaultAutoRun(0,26));
    /* Initial install scan before Explorer starts: all eligible future
     * letters, including all four slots, already disabled. Physical X
     * retains its preexisting independent ban (or its enabled state). */
    values[0]=0;exists[0]=0;occupied=(1UL<<2)|(1UL<<3)|x;physical=x;retro=0;
    RcdArRetroLettersOverride=MockRetro;
    assert(RcdArAutoConfigure(0));
    assert(values[0]==(0x03fffff0UL&~x) && values[1]==values[0]);
    assert(RcdNtDefaultAutoRun(0,4) && RcdNtDefaultAutoRun(1,5) &&
           RcdNtDefaultAutoRun(2,6) && RcdNtDefaultAutoRun(3,7));
    assert(!(values[0]&x) && (values[0]&(e|g|h|(1UL<<5)))==(e|g|h|(1UL<<5)));
    assert(RcdNtArChange(g,0) && !(values[0]&g));
    notifyFail=1;
    assert(RcdNtArChange(g,1) && (values[0]&g)); /* registry succeeds even when Explorer is hung */
    assert(policyNotifications==11);
    assert(RcdArChange(values[1],0,0) && !exists[0] && !exists[1]);
    puts("NT09 AutoRun initial scan, four drives, live notify, rollback and restore PASS");
    return 0;
}
