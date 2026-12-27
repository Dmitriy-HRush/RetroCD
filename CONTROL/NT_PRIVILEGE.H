#ifndef RCD_NT_PRIVILEGE_H
#define RCD_NT_PRIVILEGE_H
typedef BOOL (WINAPI *RCD_NT_OPEN_TOKEN)(HANDLE, DWORD, PHANDLE);
typedef BOOL (WINAPI *RCD_NT_LOOKUP_PRIVILEGE)(LPCSTR, LPCSTR, PLUID);
typedef BOOL (WINAPI *RCD_NT_ADJUST_PRIVILEGES)(HANDLE, BOOL,
    PTOKEN_PRIVILEGES, DWORD, PTOKEN_PRIVILEGES, PDWORD);

/* Resolve token APIs only on NT, keeping them out of Win9x's import table. */
static int RcdNtEnableLoadPrivilege(void)
{
    HMODULE advapi;
    RCD_NT_OPEN_TOKEN openToken;
    RCD_NT_LOOKUP_PRIVILEGE lookup;
    RCD_NT_ADJUST_PRIVILEGES adjust;
    TOKEN_PRIVILEGES privileges;
    HANDLE token;
    DWORD error;

    advapi = GetModuleHandleA("ADVAPI32.DLL");
    if (!advapi) return 0;
    openToken = (RCD_NT_OPEN_TOKEN)GetProcAddress(advapi, "OpenProcessToken");
    lookup = (RCD_NT_LOOKUP_PRIVILEGE)GetProcAddress(advapi, "LookupPrivilegeValueA");
    adjust = (RCD_NT_ADJUST_PRIVILEGES)GetProcAddress(advapi, "AdjustTokenPrivileges");
    if (!openToken || !lookup || !adjust) return 0;
    if (!lookup(NULL, "SeLoadDriverPrivilege", &privileges.Privileges[0].Luid) ||
        !openToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return 0;

    privileges.PrivilegeCount = 1;
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    SetLastError(ERROR_SUCCESS);
    if (adjust(token, FALSE, &privileges, 0, NULL, NULL))
        error = GetLastError();
    else
        error = ERROR_ACCESS_DENIED;
    CloseHandle(token);
    return error == ERROR_SUCCESS;
}

#endif
