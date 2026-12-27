/* Win9x ASPI wire ABI (32-bit), loaded dynamically: no ASPI SDK/import lib.
 * Adaptec ASPI for Win32 (2001-11-06), pp. 4, 9, 11-16 and 35.
 * Explicit adapter:target:lun is required: Win9x drive letters are not SPT
 * handles and the Generic CD-ROM inquiry is not a unique identifier. */
#pragma pack(push,1)
typedef struct _DPM_ASPI_EXEC {
    UCHAR Cmd;volatile UCHAR Status;UCHAR Ha,Flags;
    ULONG Reserved;
    UCHAR Target,Lun;USHORT Reserved2;
    ULONG BufLen;UCHAR *Buf;
    UCHAR SenseLen,CdbLen,HaStatus,TargStatus;
    void *PostProc;
    UCHAR Reserved3[20],Cdb[16],Sense[32];
} DPM_ASPI_EXEC;
typedef struct _DPM_ASPI_HA {
    UCHAR Cmd,Status,Ha,Flags;
    ULONG Reserved;
    UCHAR Count,ScsiId,Manager[16],Identifier[16],Unique[16];
    USHORT Reserved2;
} DPM_ASPI_HA;
typedef struct _DPM_ASPI_TYPE {
    UCHAR Cmd,Status,Ha,Flags;
    ULONG Reserved;
    UCHAR Target,Lun,DeviceType,Reserved2;
} DPM_ASPI_TYPE;
#pragma pack(pop)
/* ASPI exports use C calling convention, NOT WINAPI/__stdcall.
 * Using WINAPI for SendASPI32Command leaves an argument on the stack. */
typedef DWORD (__cdecl *DPM_ASPI_SEND)(void *);
typedef DWORD (__cdecl *DPM_ASPI_INFO)(void);
static HMODULE aspiModule;
static DPM_ASPI_SEND aspiSend;
static UCHAR aspiHa,aspiTarget,aspiLun;
static unsigned aspiCount;
static DPM_ASPI_EXEC aspiRequest;
/* Honor the adapter's alignment mask without depending on optional newer
 * GetASPI32Buffer exports. At most one command is in flight. */
static UCHAR aspiStorage[sizeof(p.Data)+65535UL];
static DWORD aspiResult;
static int aspiVirtualHost;
static UCHAR *aspiData;
static void CloseAspi(void)
{
    if(aspiModule){
        puts("ASPI unloading DLL");fflush(stdout);FreeLibrary(aspiModule);
    }
    aspiModule=NULL;aspiSend=NULL;aspiData=NULL;aspiCount=0;aspiVirtualHost=0;
}
static void AspiTrace(const char *stage)
{
    printf("ASPI %s\n",stage);fflush(stdout);
}
static int OpenAspi(void)
{
    DPM_ASPI_INFO info;
    DWORD result;
    char path[MAX_PATH];
    DWORD n;
    if(sizeof(void*)!=4 || offsetof(DPM_ASPI_EXEC,Cdb)!=48 ||
       offsetof(DPM_ASPI_EXEC,Sense)!=64 || sizeof(DPM_ASPI_HA)!=60 ||
       sizeof(DPM_ASPI_TYPE)!=12){
        puts("ASPI needs the Win32 x86 ABI.");return 0;
    }
    AspiTrace("loading WNASPI32.DLL (cdecl, polling)");
    aspiModule=LoadLibraryA("WNASPI32.DLL");
    if(!aspiModule){printf("LoadLibrary failed: %lu\n",GetLastError());return 0;}
    n=GetModuleFileNameA(aspiModule,path,sizeof(path));
    if(n && n<sizeof(path))printf("ASPI DLL: %s\n",path);
    AspiTrace("resolving exports");
    info=(DPM_ASPI_INFO)GetProcAddress(aspiModule,"GetASPI32SupportInfo");
    aspiSend=(DPM_ASPI_SEND)GetProcAddress(aspiModule,"SendASPI32Command");
    if(!info || !aspiSend){puts("ASPI exports missing.");CloseAspi();return 0;}
    AspiTrace("calling GetASPI32SupportInfo");
    result=info();aspiCount=(unsigned)(result&255);
    printf("ASPI support=%08lX adapters=%u\n",result,aspiCount);fflush(stdout);
    if(((result>>8)&255)!=1 || !aspiCount){CloseAspi();return 0;}
    return 1;
}
static int AspiHost(unsigned h,DPM_ASPI_HA *ha)
{
    DWORD result;
    memset(ha,0,sizeof(*ha));ha->Ha=(UCHAR)h;
    printf("ASPI SC_HA_INQUIRY HA=%u\n",h);fflush(stdout);
    result=aspiSend(ha);
    if(result!=1 || ha->Status!=1){
        printf("ASPI host result=%08lX status=%02X\n",result,(unsigned)ha->Status);
        fflush(stdout);return 0;
    }
    printf("ASPI HA=%u %.16s / %.16s\n",h,ha->Manager,ha->Identifier);
    fflush(stdout);return 1;
}
static unsigned AspiTargets(const DPM_ASPI_HA *ha)
{
    return ha->Unique[3]==16?16:8;
}
static int AspiDeviceType(void)
{
    DPM_ASPI_TYPE d;
    DWORD result;
    memset(&d,0,sizeof(d));d.Cmd=1;d.Ha=aspiHa;
    d.Target=aspiTarget;d.Lun=aspiLun;
    printf("ASPI SC_GET_DEV_TYPE %u:%u:%u\n",(unsigned)aspiHa,
           (unsigned)aspiTarget,(unsigned)aspiLun);fflush(stdout);
    result=aspiSend(&d);
    return result==1 && d.Status==1 && (d.DeviceType&31)==5;
}
static int AspiSelect(void)
{
    DPM_ASPI_HA ha;
    ULONG mask,addr;
    if(aspiHa>=aspiCount || !AspiHost(aspiHa,&ha) ||
       aspiTarget>=AspiTargets(&ha) || !AspiDeviceType()){
        puts("Selected ASPI target is not an enumerated CD-ROM.");return 0;
    }
    aspiVirtualHost=(!memcmp(ha.Identifier,"RCDPRT",6));
    mask=(ULONG)ha.Unique[0]|((ULONG)ha.Unique[1]<<8);
    if(mask&(mask+1)){puts("Invalid ASPI buffer alignment mask.");return 0;}
    addr=((ULONG)aspiStorage+mask)&~mask;
    aspiData=(UCHAR*)addr;
    return 1;
}
/* One command, no UA retry. Direction matches SPT: OUT=0, IN=1,
 * NONE=2. ASPI residuals are deliberately not interpreted. */
static int AspiExchange(ULONG bytes,unsigned direction,UCHAR fill)
{
    DWORD begin;
    int warned;
    DPM_ASPI_EXEC *r=&aspiRequest;
    memset(r,0,sizeof(*r));aspiResult=0xFFFFFFFFUL;
    if(!aspiData || !aspiSend || bytes>sizeof(p.Data) ||
       !p.Spt.CdbLength || p.Spt.CdbLength>sizeof(r->Cdb) ||
       direction>2 || (bytes && direction==2))return 0;
    if(bytes && direction==0)memcpy(aspiData,p.Data,bytes);
    else if(bytes)memset(aspiData,fill,bytes);
    r->Cmd=2;r->Ha=aspiHa;r->Target=aspiTarget;r->Lun=aspiLun;
    r->Flags=(UCHAR)(bytes?(direction==0?0x10:0x08):0);
    r->BufLen=bytes;r->Buf=bytes?aspiData:NULL;r->SenseLen=14;
    r->CdbLen=p.Spt.CdbLength;
    memcpy(r->Cdb,p.Spt.Cdb,r->CdbLen);
    aspiResult=aspiSend(r);
    /* Preserve the tested polling lifecycle. Do not release a live SRB. */
    if(aspiResult==0){
        begin=GetTickCount();warned=0;
        while(r->Status==0){
            if(!warned && GetTickCount()-begin>=30000UL){
                AspiTrace("request still pending after 30 s; waiting for manager");
                warned=1;
            }
            Sleep(warned?1:0);
        }
    }
    if(bytes && direction==1)memcpy(p.Data,aspiData,bytes);
    return r->Status==1 && !r->HaStatus && !r->TargStatus &&
           (aspiResult==0 || aspiResult==1);
}
static int SendAspi(ULONG bytes,int retryUa,int quiet)
{
    DWORD attempt;
    DPM_ASPI_EXEC *r=&aspiRequest;
    for(attempt=0;attempt<(retryUa?2UL:1UL);++attempt){
        if(AspiExchange(bytes,bytes?1:2,0))return 1;
        if(r->TargStatus!=2 || (r->Sense[2]&15)!=6)break;
    }
    if(!quiet)printf("ASPI %02X result=%08lX status=%02X host=%02X target=%02X sense=%02X/%02X/%02X\n",
        (unsigned)p.Spt.Cdb[0],aspiResult,(unsigned)r->Status,(unsigned)r->HaStatus,
        (unsigned)r->TargStatus,(unsigned)(r->Sense[2]&15),
        (unsigned)r->Sense[12],(unsigned)r->Sense[13]);
    return 0;
}
static int AspiInquiry(int quiet)
{
    Init(6,36);p.Spt.Cdb[0]=0x12;p.Spt.Cdb[4]=36;
    AspiTrace("sending INQUIRY (polling)");
    if(!SendAspi(36,1,quiet) || (p.Data[0]&31)!=5)return 0;
    printf("ASPI %u:%u:%u %.8s %.16s %.4s\n",(unsigned)aspiHa,
        (unsigned)aspiTarget,(unsigned)aspiLun,p.Data+8,p.Data+16,p.Data+32);
    fflush(stdout);return 1;
}
static int AspiInfo(void)
{
    if(!OpenAspi())return 2;
    CloseAspi();AspiTrace("INFO PASS");return 0;
}
static int ListAspi(void)
{
    unsigned h,t,found=0;
    DPM_ASPI_HA ha;
    if(!OpenAspi())return 2;
    puts("CD-ROM candidates (LUN 0); confirm the virtual target before testing:");
    for(h=0;h<aspiCount;++h){
        if(!AspiHost(h,&ha))continue;
        for(t=0;t<AspiTargets(&ha);++t){
            aspiHa=(UCHAR)h;aspiTarget=(UCHAR)t;aspiLun=0;
            if(AspiDeviceType()){
                printf("CD-ROM %u:%u:0\n",h,t);fflush(stdout);++found;
            }
        }
    }
    CloseAspi();printf("ASPI LIST complete, CD-ROMs=%u\n",found);
    return found?0:1;
}
