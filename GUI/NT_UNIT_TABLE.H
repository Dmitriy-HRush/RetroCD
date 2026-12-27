#ifndef RCD_GUI_NT_UNIT_TABLE_H
#define RCD_GUI_NT_UNIT_TABLE_H
/* Read-only NT4 adapter for the existing tray unit-table view. No new
 * driver ABI or mutation path; all commands still run RetroCD.exe. */
#include "../BUSNT/DRIVER/CONTROL_ABI.H"
#include "../CONTROL/NT_POOL_SESSION.H"
#include "../CONTROL/NT_DRIVE_ID.H"

typedef DWORD (WINAPI *RCD_GUI_NT_QUERY)(LPCSTR,LPSTR,DWORD);

static BOOL RcdGuiNtStatus(DWORD target,RCD04_REPLY *reply)
{
    RCD04_REQUEST request;
    HANDLE h;
    DWORD size;
    BOOL ok;
    h=CreateFileA(RcdNtControlPath(target),GENERIC_READ|GENERIC_WRITE,
                  FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE)return FALSE;
    ClearMemory(&request,sizeof(request));
    request.Abi=RCD04_ABI;request.Operation=RCD04_STATUS;
    ok=DeviceIoControl(h,RCD04_IOCTL,&request,sizeof(request),reply,sizeof(*reply),&size,NULL);
    CloseHandle(h);
    return ok && size==sizeof(*reply) && reply->Abi==RCD04_ABI &&
           !reply->NativeStatus && reply->Mounted<=1;
}

static BOOL RcdGuiNtReadLocked(RCD_UNIT_TABLE *table,DWORD *occupied)
{
    HMODULE kernel;
    RCD_GUI_NT_QUERY query;
    RCD04_REPLY reply;
    RCD_UNIT_INFO *unit;
    DWORD mask,t,i,n,j;
    int target;
    int letters[RCD04_SLOT_COUNT];
    char link[1024],name[]="A:";

    if(!RcdPoolReady())return FALSE;
    kernel=GetModuleHandleA("kernel32.dll");
    if(!kernel)return FALSE;
    query=(RCD_GUI_NT_QUERY)GetProcAddress(kernel,"QueryDosDeviceA");
    if(!query)return FALSE;
    mask=GetLogicalDrives();
    if(!mask)return FALSE;
    *occupied=mask;
    for(t=0;t<RCD04_SLOT_COUNT;++t)letters[t]=-1;
    for(i=0;i<26;++i){
        name[0]=(char)('A'+i);
        n=query(name,link,sizeof(link));
        if(!n){
            if(GetLastError()!=ERROR_FILE_NOT_FOUND)return FALSE;
            continue; /* stale logical bit is still occupied, never a unit */
        }
        *occupied|=1UL<<i; /* even an alias without a logical bit is taken */
        if(!(mask&(1UL<<i)))continue;
        target=RcdNtTargetOfDrive(i);
        if(target<0)continue; /* not a verified RetroCD SCSI port/target */
        if((DWORD)target>=RCD04_SLOT_COUNT || letters[target]>=0 ||
           n<2 || n>sizeof(link) || link[n-1]!=0 || !link[0])return FALSE;
        for(j=0;j<n && link[j];++j){}
        if(j+1!=n && (j+2!=n || link[j+1]))return FALSE; /* stacked alias */
        letters[target]=(int)i;
    }
    ClearMemory(table,sizeof(*table));
    for(t=0;t<RCD04_SLOT_COUNT;++t){
        /* Check all four endpoints even when there are no visible drives. */
        if(!RcdGuiNtStatus(t,&reply))return FALSE;
        if(letters[t]<0){
            if(reply.Mounted)return FALSE;
            continue;
        }
        unit=&table->Units[t];
        unit->Target=t;unit->Active=1;
        unit->ActualLetter=unit->DesiredLetter=(DWORD)letters[t];
        unit->Present=reply.Mounted;unit->SectorCount=reply.Sectors;
        unit->ReadCount=reply.Reads;
        for(i=0;i<RCD_MAX_PATH-1 && i<RCD04_PATH_CHARS && reply.Path[i];++i)
            unit->Path[i]=reply.Path[i];
        unit->Path[i]=0;
        ++table->ActiveUnits;
    }
    return GetLogicalDrives()==mask;
}

/* Never wait behind a concurrent CLI operation on the GUI thread.
 * A failed activity sample preserves the previous animation state. */
static BOOL RcdGuiNtReadUnits(RCD_UNIT_TABLE *table,DWORD *occupied)
{
    HANDLE mutex;
    DWORD wait;
    BOOL ok=FALSE;
    mutex=CreateMutexA(NULL,FALSE,RCD_NT_POOL_MUTEX);
    if(!mutex)return FALSE;
    wait=WaitForSingleObject(mutex,0);
    if(wait==WAIT_OBJECT_0 || wait==WAIT_ABANDONED){
        ok=RcdGuiNtReadLocked(table,occupied);
        ReleaseMutex(mutex);
    }
    CloseHandle(mutex);
    return ok;
}
#endif
