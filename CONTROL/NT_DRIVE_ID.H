#ifndef RCD_NT_DRIVE_ID_H
#define RCD_NT_DRIVE_ID_H
/* NT4 legacy SCSI address + hardware map. Reused by CLI and probes. */
#define RCD_NT_GET_SCSI_ADDRESS \
    CTL_CODE(FILE_DEVICE_CONTROLLER,0x0406,METHOD_BUFFERED,FILE_ANY_ACCESS)
typedef struct RCD_NT_SCSI_ADDRESS {
    ULONG Length;
    UCHAR PortNumber,PathId,TargetId,Lun;
} RCD_NT_SCSI_ADDRESS;
/* No CRT dependency: the port number is one unsigned byte. */
static void RcdNtPortKey(char *key,UCHAR port)
{
    const char *prefix="HARDWARE\\DEVICEMAP\\Scsi\\Scsi Port ";
    char *end=key;
    while(*prefix)*end++=*prefix++;
    if(port>=100)*end++=(char)('0'+port/100);
    if(port>=10)*end++=(char)('0'+(port/10)%10);
    *end++=(char)('0'+port%10);*end=0;
}
static int RcdNtTargetOfHandle(HANDLE cdrom)
{
    char key[64],driver[64];
    DWORD got,type;
    RCD_NT_SCSI_ADDRESS address;
    HKEY port;
    LONG result;
    BOOL ok;
    ok=DeviceIoControl(cdrom,RCD_NT_GET_SCSI_ADDRESS,NULL,0,
                       &address,sizeof(address),&got,NULL);
    if(!ok || got<sizeof(address) || address.Length!=sizeof(address) ||
       address.PathId || address.TargetId>=4 || address.Lun)return -1;
    RcdNtPortKey(key,address.PortNumber);
    if(RegOpenKeyExA(HKEY_LOCAL_MACHINE,key,0,KEY_QUERY_VALUE,&port)!=ERROR_SUCCESS)return -1;
    got=sizeof(driver)-1;
    result=RegQueryValueExA(port,"Driver",NULL,&type,(LPBYTE)driver,&got);
    RegCloseKey(port);
    if(result!=ERROR_SUCCESS || type!=REG_SZ || got>=sizeof(driver))return -1;
    driver[got]=0;
    return lstrcmpiA(driver,"RcdNt")==0?(int)address.TargetId:-1;
}
static int RcdNtTargetOfDrive(DWORD letter)
{
    char root[]="A:\\",device[]="\\\\.\\A:";
    HANDLE h;
    int ok;
    if(letter>=26)return -1;
    root[0]=device[4]=(char)('A'+letter);
    if(GetDriveTypeA(root)!=DRIVE_CDROM)return -1;
    h=CreateFileA(device,0,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE)return -1;
    ok=RcdNtTargetOfHandle(h);CloseHandle(h);return ok;
}
/* Existing single-drive diagnostics intentionally remain Target 0 only. */
static int RcdNtOwnsDrive(DWORD letter){return RcdNtTargetOfDrive(letter)==0;}
#endif
