#ifndef RCD_NT_SETUP_H
#define RCD_NT_SETUP_H

#include <winsvc.h>

#define RCD_NT_SERVICE_ROOT "SYSTEM\\CurrentControlSet\\Services\\"
#define RCD_NT_BUS_SERVICE "RcdNt"
#define RCD_NT_CTL_SERVICE "RcdNtCtl"
#define RCD_NT_BOOT_SERVICE "RcdNtBoot"
#define RCD_NT_BOOT_EXE "RcdNtBoot.exe"

static const char *const RcdNtDriverNames[] = {
    "rcdfile.sys", "rcdnt.sys", "rcdntctl.sys"
};
#define RCD_NT_DRIVER_COUNT (sizeof(RcdNtDriverNames) / sizeof(RcdNtDriverNames[0]))

typedef SC_HANDLE (WINAPI *RCD_NT_OPEN_SCM)(LPCSTR, LPCSTR, DWORD);
typedef BOOL (WINAPI *RCD_NT_CLOSE_SERVICE)(SC_HANDLE);
typedef BOOL (WINAPI *RCD_NT_DELETE_SERVICE)(SC_HANDLE);
typedef DWORD (WINAPI *RCD_NT_QUERY_DOS_DEVICE)(LPCSTR, LPSTR, DWORD);

typedef struct RCD_NT_SCM {
    SC_HANDLE Handle;
    HMODULE Advapi;
    RCD_NT_CLOSE_SERVICE Close;
    RCD_NT_DELETE_SERVICE Delete;
} RCD_NT_SCM;

/* NT-only APIs are resolved at runtime so all three EXEs still load on Win95. */
static DWORD RcdNtOpenScm(RCD_NT_SCM *scm, DWORD access)
{
    RCD_NT_OPEN_SCM open;

    scm->Advapi = GetModuleHandleA("ADVAPI32.DLL");
    if (!scm->Advapi) return GetLastError();
    open = (RCD_NT_OPEN_SCM)GetProcAddress(scm->Advapi, "OpenSCManagerA");
    scm->Close = (RCD_NT_CLOSE_SERVICE)GetProcAddress(scm->Advapi, "CloseServiceHandle");
    scm->Delete = (RCD_NT_DELETE_SERVICE)GetProcAddress(scm->Advapi, "DeleteService");
    if (!open || !scm->Close || !scm->Delete) return ERROR_PROC_NOT_FOUND;
    scm->Handle = open(NULL, NULL, access);
    return scm->Handle ? ERROR_SUCCESS : GetLastError();
}

static int RcdNtSetupMissing(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static DWORD RcdNtDriverPaths(char paths[RCD_NT_DRIVER_COUNT][MAX_PATH])
{
    char system[MAX_PATH];
    UINT length;
    unsigned i;

    length = GetSystemDirectoryA(system, sizeof(system));
    if (!length) return GetLastError();
    if (length >= sizeof(system)) return ERROR_FILENAME_EXCED_RANGE;
    for (i = 0; i < RCD_NT_DRIVER_COUNT; ++i) {
        if (length + sizeof("\\drivers\\") + strlen(RcdNtDriverNames[i]) >
            sizeof(paths[i]))
            return ERROR_FILENAME_EXCED_RANGE;
        sprintf(paths[i], "%s\\drivers\\%s", system, RcdNtDriverNames[i]);
    }
    return ERROR_SUCCESS;
}

static DWORD RcdNtBootPath(char *path)
{
    UINT n=GetSystemDirectoryA(path,MAX_PATH);
    if(!n)return GetLastError();
    if(n+sizeof("\\" RCD_NT_BOOT_EXE)>MAX_PATH)return ERROR_FILENAME_EXCED_RANGE;
    strcat(path,"\\" RCD_NT_BOOT_EXE);return ERROR_SUCCESS;
}

/* Return 1 for remnants, 0 for clean, -1 if absence could not be verified. */
static int RcdNtSetupPresence(char paths[RCD_NT_DRIVER_COUNT][MAX_PATH], int verbose)
{
    static const char *const keys[] = {
        RCD_NT_SERVICE_ROOT RCD_NT_BUS_SERVICE,
        RCD_NT_SERVICE_ROOT RCD_NT_CTL_SERVICE,
        RCD_NT_SERVICE_ROOT RCD_NT_BOOT_SERVICE
    };
    RCD_NT_QUERY_DOS_DEVICE query;
    HMODULE kernel;
    HKEY key;
    LONG result;
    DWORD error;
    unsigned i;
    char target[MAX_PATH];
    int present = 0, failed = 0;

    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        result = RegOpenKeyExA(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_QUERY_VALUE, &key);
        if (result == ERROR_SUCCESS) {
            RegCloseKey(key);
            if (verbose) printf("Service remains: %s\n", keys[i]);
            present = 1;
        } else if (!RcdNtSetupMissing((DWORD)result)) {
            printf("Cannot check %s (error %ld).\n", keys[i], result);
            failed = 1;
        }
    }

    for (i = 0; i < RCD_NT_DRIVER_COUNT; ++i) {
        if (GetFileAttributesA(paths[i]) != 0xFFFFFFFFUL) {
            if (verbose) printf("File remains: %s\n", paths[i]);
            present = 1;
        } else if (!RcdNtSetupMissing(error = GetLastError())) {
            printf("Cannot check %s (error %lu).\n", paths[i], error);
            failed = 1;
        }
    }

    if(RcdNtBootPath(target)!=ERROR_SUCCESS)failed=1;
    else if(GetFileAttributesA(target)!=0xFFFFFFFFUL){
        if(verbose)printf("File remains: %s\n",target);present=1;
    }else if(!RcdNtSetupMissing(GetLastError()))failed=1;

    kernel = GetModuleHandleA("KERNEL32.DLL");
    query = kernel ? (RCD_NT_QUERY_DOS_DEVICE)GetProcAddress(kernel, "QueryDosDeviceA") : NULL;
    if (!query) {
        puts("Cannot check the RetroCD NT control device.");
        failed = 1;
    } else if (query("RetroCDNT", target, sizeof(target))) {
        if (verbose) puts("RetroCD NT control device is still present.");
        present = 1;
    } else if (!RcdNtSetupMissing(error = GetLastError())) {
        printf("Cannot check the RetroCD NT control device (error %lu).\n", error);
        failed = 1;
    }

    return failed ? -1 : present;
}

static HANDLE RcdNtLockSetup(void)
{
    HANDLE mutex;
    DWORD wait;

    mutex = CreateMutexA(NULL, FALSE, "RetroCD_NT_Driver_Setup");
    if (!mutex) return NULL;
    wait = WaitForSingleObject(mutex, 0);
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED)
        return mutex;
    CloseHandle(mutex);
    return NULL;
}

static void RcdNtUnlockSetup(HANDLE mutex)
{
    ReleaseMutex(mutex);
    CloseHandle(mutex);
}

#endif

