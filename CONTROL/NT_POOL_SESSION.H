#ifndef RCD_NT_POOL_SESSION_H
#define RCD_NT_POOL_SESSION_H
/* Shared read-only session contract for the CLI and tray. */
#define RCD_NT_POOL_KEY "SYSTEM\\CurrentControlSet\\Services\\RcdNtCtl\\PoolSession"
#define RCD_NT_POOL_MUTEX "RetroCD_NT_Pool"
static const char *RcdNtControlPath(DWORD target)
{
    static const char *paths[RCD04_SLOT_COUNT]={RCD04_WIN32,RCD04_WIN32_SECOND,RCD04_WIN32_THIRD,RCD04_WIN32_FOURTH};
    return target<RCD04_SLOT_COUNT?paths[target]:NULL;
}
static int RcdPoolReady(void)
{
    HKEY key;DWORD value=0,type=0,size=sizeof(value);LONG rc;
    if(RegOpenKeyExA(HKEY_LOCAL_MACHINE,RCD_NT_POOL_KEY,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS)return 0;
    rc=RegQueryValueExA(key,"Ready",NULL,&type,(LPBYTE)&value,&size);RegCloseKey(key);
    return rc==ERROR_SUCCESS && type==REG_DWORD && size==sizeof(value) && value==1;
}
#endif
