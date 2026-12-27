#ifndef RCD_NT_POOL_BOOT_H
#define RCD_NT_POOL_BOOT_H
/* NT4-only one-shot boot service. All SCM functions are dynamically
 * resolved to preserve the Win9x EXE import table. */
#include <winsvc.h>
#define RCD_NT_BOOT_SERVICE "RcdNtBoot"
#define RCD_NT_BOOT_EXE "RcdNtBoot.exe"
typedef SERVICE_STATUS_HANDLE (WINAPI *RCD_POOL_REGISTER)(LPCSTR,LPHANDLER_FUNCTION);
typedef BOOL (WINAPI *RCD_POOL_SETSTATUS)(SERVICE_STATUS_HANDLE,LPSERVICE_STATUS);
typedef BOOL (WINAPI *RCD_POOL_DISPATCH)(const SERVICE_TABLE_ENTRYA *);
typedef SC_HANDLE (WINAPI *RCD_POOL_OPENSCM)(LPCSTR,LPCSTR,DWORD);
typedef BOOL (WINAPI *RCD_POOL_CLOSESCM)(SC_HANDLE);
typedef SC_HANDLE (WINAPI *RCD_POOL_CREATE)(SC_HANDLE,LPCSTR,LPCSTR,DWORD,DWORD,DWORD,DWORD,LPCSTR,LPCSTR,LPDWORD,LPCSTR,LPCSTR,LPCSTR);
typedef SC_HANDLE (WINAPI *RCD_POOL_OPENSVC)(SC_HANDLE,LPCSTR,DWORD);
static RCD_POOL_SETSTATUS RcdPoolSetStatus;
static SERVICE_STATUS_HANDLE RcdPoolServiceHandle;
static SERVICE_STATUS RcdPoolServiceStatus;
static VOID WINAPI RcdPoolServiceHandler(DWORD code)
{
    if(code==SERVICE_CONTROL_INTERROGATE && RcdPoolServiceHandle)
        RcdPoolSetStatus(RcdPoolServiceHandle,&RcdPoolServiceStatus);
}
static VOID WINAPI RcdPoolServiceMain(DWORD argc,LPSTR *argv)
{
    HMODULE a=GetModuleHandleA("advapi32.dll");RCD_POOL_REGISTER reg;
    HANDLE mutex;DWORD tries;int ok=0;
    (void)argc;(void)argv;
    if(!a)return;
    reg=(RCD_POOL_REGISTER)GetProcAddress(a,"RegisterServiceCtrlHandlerA");
    RcdPoolSetStatus=(RCD_POOL_SETSTATUS)GetProcAddress(a,"SetServiceStatus");
    if(!reg || !RcdPoolSetStatus)return;
    RcdPoolServiceHandle=reg(RCD_NT_BOOT_SERVICE,RcdPoolServiceHandler);
    if(!RcdPoolServiceHandle)return;
    ZeroMemory(&RcdPoolServiceStatus,sizeof(RcdPoolServiceStatus));
    RcdPoolServiceStatus.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
    RcdPoolServiceStatus.dwCurrentState=SERVICE_START_PENDING;
    RcdPoolServiceStatus.dwWaitHint=10000;
    RcdPoolServiceStatus.dwCheckPoint=1;
    RcdPoolSetStatus(RcdPoolServiceHandle,&RcdPoolServiceStatus);
    if(RcdNtEnableLoadPrivilege()){
        for(tries=0;tries<20;++tries){
            mutex=RcdPoolLock();
            if(mutex){ok=RcdPoolReset();RcdPoolUnlock(mutex);}
            if(ok)break;
            ++RcdPoolServiceStatus.dwCheckPoint;
            RcdPoolSetStatus(RcdPoolServiceHandle,&RcdPoolServiceStatus);Sleep(1000);
        }
    }
    if(ok){
        RcdPoolServiceStatus.dwCurrentState=SERVICE_RUNNING;
        RcdPoolServiceStatus.dwCheckPoint=0;RcdPoolServiceStatus.dwWaitHint=0;
        RcdPoolSetStatus(RcdPoolServiceHandle,&RcdPoolServiceStatus);
    }
    RcdPoolServiceStatus.dwCurrentState=SERVICE_STOPPED;
    RcdPoolServiceStatus.dwCheckPoint=0;RcdPoolServiceStatus.dwWaitHint=0;
    RcdPoolServiceStatus.dwWin32ExitCode=ok?ERROR_SUCCESS:ERROR_GEN_FAILURE;
    RcdPoolSetStatus(RcdPoolServiceHandle,&RcdPoolServiceStatus);
}
static int RcdNtBootService(void)
{
    HMODULE a=GetModuleHandleA("advapi32.dll");RCD_POOL_DISPATCH dispatch;
    SERVICE_TABLE_ENTRYA table[2];
    if(!a)return 3;
    dispatch=(RCD_POOL_DISPATCH)GetProcAddress(a,"StartServiceCtrlDispatcherA");
    if(!dispatch)return 3;
    table[0].lpServiceName=RCD_NT_BOOT_SERVICE;table[0].lpServiceProc=RcdPoolServiceMain;
    table[1].lpServiceName=NULL;table[1].lpServiceProc=NULL;
    return dispatch(table)?0:3;
}
/* Upgrade/test VM: copy only from this executable to a stable location
 * and create/update the dedicated one-shot service; no driver registry edits.
 * A fresh setup registers the same service as part of installation. */
static int RcdNtBootInstallCurrent(void)
{
    HMODULE a=GetModuleHandleA("advapi32.dll");
    RCD_POOL_OPENSCM open;RCD_POOL_CLOSESCM close;RCD_POOL_CREATE create;
    RCD_POOL_OPENSVC openSvc;
    SC_HANDLE scm,svc;char src[MAX_PATH],dest[MAX_PATH],cmd[MAX_PATH+40];
    static const char deps[]="RcdNtCtl\0Cdrom\0";
    UINT n;DWORD error;int ok=0;
    if(!a)return 3;
    open=(RCD_POOL_OPENSCM)GetProcAddress(a,"OpenSCManagerA");close=(RCD_POOL_CLOSESCM)GetProcAddress(a,"CloseServiceHandle");
    create=(RCD_POOL_CREATE)GetProcAddress(a,"CreateServiceA");openSvc=(RCD_POOL_OPENSVC)GetProcAddress(a,"OpenServiceA");
    if(!open || !close || !create || !openSvc )return 3;
    n=GetSystemDirectoryA(dest,sizeof(dest));if(!n || n+sizeof("\\" RCD_NT_BOOT_EXE)>sizeof(dest))return 3;
    strcat(dest,"\\" RCD_NT_BOOT_EXE);
    n=GetModuleFileNameA(NULL,src,sizeof(src));if(!n || n>=sizeof(src))return 3;
    scm=open(NULL,NULL,SC_MANAGER_CREATE_SERVICE|SC_MANAGER_CONNECT);if(!scm)return 3;
    /* Do not overwrite any unrelated existing service binary. Copy only on
     * first registration; upgrade through uninstall/reinstall if it exists. */
    svc=openSvc(scm,RCD_NT_BOOT_SERVICE,SERVICE_CHANGE_CONFIG);
    if(svc){puts("RcdNtBoot already installed. No file or service changed.");close(svc);close(scm);return 0;}
    error=GetLastError();if(error!=ERROR_SERVICE_DOES_NOT_EXIST){close(scm);return 3;}
    if(!CopyFileA(src,dest,TRUE)){printf("Cannot copy boot helper: %lu\n",GetLastError());close(scm);return 3;}
    sprintf(cmd,"\"%s\" nt-boot-service",dest);
    svc=create(scm,RCD_NT_BOOT_SERVICE,"RetroCD NT boot drive reset",DELETE,SERVICE_WIN32_OWN_PROCESS,
               SERVICE_AUTO_START,SERVICE_ERROR_NORMAL,cmd,NULL,NULL,deps,NULL,NULL);
    if(svc){close(svc);ok=1;}
    else{error=GetLastError();DeleteFileA(dest);printf("Cannot register boot helper: %lu\n",error);}
    close(scm);if(ok)puts("NT boot helper installed. Restart Windows.");
    return ok?0:3;
}
#endif
