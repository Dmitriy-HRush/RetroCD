#ifndef RCD_NT_POOL_H
#define RCD_NT_POOL_H
/* NT4 pool policy: never persist CdRomN or a letter in SYSTEM\DISK.
 * At boot a privileged helper hides only live verified RetroCD CD-ROMs.
 * Runtime add/remove changes DOS aliases, never class topology. */
#include <stddef.h>
#include "NT_POOL_POLICY.H"
#include "../BUSNT/DRIVES/LETTER_POLICY.H"
#include "../BUSNT/DRIVES/ADAPTER_CONTROL.H"
#include "../BUSNT/SCSI/SPT_TRANSPORT.H"

#include "NT_POOL_SESSION.H"
#define RCD_NT_LINK_BYTES 1024
typedef struct RCD_NT_POOL_US { USHORT Length,MaximumLength; WCHAR *Buffer; } RCD_NT_POOL_US;
typedef struct RCD_NT_POOL_OA {
    ULONG Length; HANDLE RootDirectory; RCD_NT_POOL_US *ObjectName; ULONG Attributes;
    PVOID SecurityDescriptor,SecurityQualityOfService;
} RCD_NT_POOL_OA;
typedef struct RCD_NT_POOL_IOS { LONG Status; ULONG Information; } RCD_NT_POOL_IOS;
typedef LONG (WINAPI *RCD_NT_POOL_OPEN)(HANDLE *,ULONG,RCD_NT_POOL_OA *,RCD_NT_POOL_IOS *,ULONG,ULONG);
typedef DWORD (WINAPI *RCD_NT_POOL_QUERY)(LPCSTR,LPSTR,DWORD);
typedef BOOL (WINAPI *RCD_NT_POOL_DEFINE)(DWORD,LPCSTR,LPCSTR);
typedef struct RCD_NT_POOL_LINK {
    char Name[RCD_NT_LINK_BYTES];
    DWORD Bytes;
    int Bit,Single;
} RCD_NT_POOL_LINK;
typedef struct RCD_NT_POOL_STATE {
    char Native[RCD04_SLOT_COUNT][48];
    int SlotAtLetter[26],LetterAtSlot[RCD04_SLOT_COUNT];
    RCD_NT_POOL_LINK Links[26];
} RCD_NT_POOL_STATE;
static RCD_NT_POOL_OPEN RcdPoolNativeOpen;
static LONG RcdPoolLastOpenStatus;
static RCD_NT_POOL_QUERY RcdPoolQuery;
static RCD_NT_POOL_DEFINE RcdPoolDefine;
static RCD_NT_POOL_STATE RcdPoolBefore,RcdPoolAfter;

static int RcdPoolInit(void)
{
    HMODULE n=GetModuleHandleA("ntdll.dll"),k=GetModuleHandleA("kernel32.dll");
    if(!n || !k)return 0;
    RcdPoolNativeOpen=(RCD_NT_POOL_OPEN)GetProcAddress(n,"NtOpenFile");
    RcdPoolQuery=(RCD_NT_POOL_QUERY)GetProcAddress(k,"QueryDosDeviceA");
    RcdPoolDefine=(RCD_NT_POOL_DEFINE)GetProcAddress(k,"DefineDosDeviceA");
    return RcdPoolNativeOpen && RcdPoolQuery && RcdPoolDefine;
}
static HANDLE RcdPoolOpenNative(const char *name,DWORD access,DWORD share)
{
    WCHAR path[48];RCD_NT_POOL_US us;RCD_NT_POOL_OA oa;RCD_NT_POOL_IOS ios;
    unsigned int i,len=(unsigned int)strlen(name);HANDLE h=(HANDLE)0;
    RcdPoolLastOpenStatus=(LONG)0xC000000DUL; /* invalid parameter */
    if(len>=sizeof(path)/sizeof(path[0]))return INVALID_HANDLE_VALUE;
    for(i=0;i<=len;++i)path[i]=(WCHAR)(unsigned char)name[i];
    us.Length=(USHORT)(len*2);us.MaximumLength=(USHORT)((len+1)*2);us.Buffer=path;
    ZeroMemory(&oa,sizeof(oa));oa.Length=sizeof(oa);oa.ObjectName=&us;oa.Attributes=0x40;
    RcdPoolLastOpenStatus=RcdPoolNativeOpen(&h,access|SYNCHRONIZE,&oa,&ios,share,0x20);
    if(RcdPoolLastOpenStatus<0 || !h)
        return INVALID_HANDLE_VALUE;
    return h;
}
static int RcdPoolReadLink(unsigned int i,DWORD mask,RCD_NT_POOL_LINK *s)
{
    char letter[]="A:";DWORD n;size_t first;
    ZeroMemory(s,sizeof(*s));letter[0]=(char)('A'+i);s->Bit=(mask&(1UL<<i))!=0;
    n=RcdPoolQuery(letter,s->Name,sizeof(s->Name));
    if(!n)return GetLastError()==ERROR_FILE_NOT_FOUND;
    if(n<2 || n>sizeof(s->Name) || s->Name[n-1]!=0 || !s->Name[0])return 0;
    first=strlen(s->Name);if(first>=n)return 0;
    s->Bytes=n;s->Single=first+1==n || (first+2==n && !s->Name[first+1]);
    return 1;
}
static int RcdPoolSameLink(const RCD_NT_POOL_LINK *a,const RCD_NT_POOL_LINK *b)
{
    return a->Bit==b->Bit && a->Bytes==b->Bytes &&
           (!a->Bytes || !memcmp(a->Name,b->Name,a->Bytes));
}
static int RcdPoolReadLinks(RCD_NT_POOL_STATE *s)
{
    DWORD mask=GetLogicalDrives();unsigned int i,t;int target;
    if(!mask)return 0;
    for(t=0;t<RCD04_SLOT_COUNT;++t)s->LetterAtSlot[t]=-1;
    for(i=0;i<26;++i){
        RCD_NT_POOL_LINK *l=&s->Links[i];
        if(!RcdPoolReadLink(i,mask,l))return 0;
        s->SlotAtLetter[i]=-1;target=-1;
        if(l->Bytes){
            DWORD offset=0;
            while(offset<l->Bytes && l->Name[offset]){
                for(t=0;t<RCD04_SLOT_COUNT;++t)if(!lstrcmpiA(l->Name+offset,s->Native[t])){
                    if(offset || !l->Single)return 0; /* never change a stacked link */
                    target=(int)t;
                }
                offset+=(DWORD)strlen(l->Name+offset)+1;
            }
        }
        if(l->Bit){
            int actual=RcdNtTargetOfDrive(i);
            if(actual>=0 && target!=actual)return 0;
        }
        if(target>=0){
            if(!l->Bit || !l->Single || s->LetterAtSlot[target]>=0 ||
               RcdNtTargetOfDrive(i)!=target)return 0;
            s->SlotAtLetter[i]=target;s->LetterAtSlot[target]=(int)i;
        }
    }
    return 1;
}
static int RcdPoolSnapshot(RCD_NT_POOL_STATE *s)
{
    unsigned int i,t;char name[48];HANDLE h;int target;
    ZeroMemory(s,sizeof(*s));
    for(i=0;i<256;++i){
        sprintf(name,"\\Device\\CdRom%u",i);
        h=RcdPoolOpenNative(name,0,FILE_SHARE_READ|FILE_SHARE_WRITE);
        if(h==INVALID_HANDLE_VALUE)continue;
        target=RcdNtTargetOfHandle(h);CloseHandle(h);
        if(target<0)continue;
        if((unsigned int)target>=RCD04_SLOT_COUNT || s->Native[target][0])return 0;
        strcpy(s->Native[target],name);
    }
    for(t=0;t<RCD04_SLOT_COUNT;++t)if(!s->Native[t][0])return 0;
    return RcdPoolReadLinks(s);
}
static int RcdPoolLinksUnchanged(const RCD_NT_POOL_STATE *s)
{
    DWORD mask=GetLogicalDrives();unsigned int i;RCD_NT_POOL_LINK now;
    if(!mask)return 0;
    for(i=0;i<26;++i)if(!RcdPoolReadLink(i,mask,&now) || !RcdPoolSameLink(&s->Links[i],&now))return 0;
    return 1;
}
static int RcdPoolEmpty(HANDLE h,unsigned int target)
{
    static const char *ids[RCD04_SLOT_COUNT]={RCD09_PRIMARY_ID,RCD09_SECOND_ID,RCD09_THIRD_ID,RCD09_FOURTH_ID};
    if(RcdNtTargetOfHandle(h)!=(int)target)return 0;
    Init(6,36);p.Spt.TargetId=(UCHAR)target;p.Spt.Cdb[0]=0x12;p.Spt.Cdb[4]=36;
    if(!SendSpt(h,36,0) || (p.Data[0]&31)!=5 || memcmp(p.Data+8,ids[target],24))return 0;
    Init(6,0);p.Spt.TargetId=(UCHAR)target;SptExchange(h,0);
    if(sptIo && sptGot>=offsetof(PACKET,Sense)+18 && p.Spt.ScsiStatus==2 && (p.Sense[2]&15)==6){
        Init(6,0);p.Spt.TargetId=(UCHAR)target;SptExchange(h,0);
    }
    return sptIo && sptGot>=offsetof(PACKET,Sense)+18 && p.Spt.ScsiStatus==2 &&
           (p.Sense[2]&15)==2 && p.Sense[12]==0x3A && !p.Sense[13];
}
static int RcdPoolStatus(DWORD target,RCD04_REPLY *reply)
{
    HANDLE h;RCD04_REQUEST request;int rc;
    h=CreateFileA(RcdNtControlPath(target),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE)return 0;
    ZeroMemory(&request,sizeof(request));request.Abi=RCD04_ABI;request.Operation=RCD04_STATUS;
    rc=RcdNtExchange(h,&request,reply,NULL);CloseHandle(h);return rc==0;
}
/* Compare only the letter under operation differently. Native identities
 * and every other DOS alias must stay unchanged, even during repair. */
static int RcdPoolOtherLinksSame(const RCD_NT_POOL_STATE *a,const RCD_NT_POOL_STATE *b,unsigned int i)
{
    unsigned int j;
    for(j=0;j<RCD04_SLOT_COUNT;++j)if(lstrcmpiA(a->Native[j],b->Native[j]))return 0;
    for(j=0;j<26;++j)if(j!=i && !RcdPoolSameLink(&a->Links[j],&b->Links[j]))return 0;
    return 1;
}
/* NT4 can leave a CD-ROM bit after deleting a boot-assigned DOS link.
 * Only repair a ghost caused by OUR immediately preceding exact removal:
 * recreate the SAME verified empty slot's alias, then delete the new link.
 * Never adopt an unknown pre-existing phantom, or clear a kernel bitmap.
 * One retry only. On failure retain whatever valid mapping was restored. */
static int RcdPoolRepairRemovedBit(unsigned int target,unsigned int i)
{
    RCD_NT_POOL_STATE *s=&RcdPoolBefore,*v=&RcdPoolAfter;
    HANDLE h;char letter[]="A:";const char *name=s->Native[target];
    letter[0]=(char)('A'+i);
    if(!RcdPoolOtherLinksSame(s,v,i) || s->SlotAtLetter[i]!=(int)target ||
       v->Links[i].Bytes || !v->Links[i].Bit || v->LetterAtSlot[target]>=0)return 0;
    printf("NT4 stale CD-ROM bit %s after exact removal; recreating %s once.\n",letter,name);
    h=RcdPoolOpenNative(name,GENERIC_READ|GENERIC_WRITE,0);
    if(h==INVALID_HANDLE_VALUE)return 0;
    if(!RcdPoolEmpty(h,target) || !RcdPoolLinksUnchanged(v)){
        CloseHandle(h);return 0;
    }
    if(!RcdPoolDefine(DDD_RAW_TARGET_PATH,letter,name)){
        printf("Recreate %s failed: %lu\n",letter,GetLastError());CloseHandle(h);return 0;
    }
    CloseHandle(h);
    if(!RcdPoolSnapshot(v) || !RcdPoolOtherLinksSame(s,v,i) ||
       v->SlotAtLetter[i]!=(int)target || v->LetterAtSlot[target]!=(int)i ||
       !v->Links[i].Single || strcmp(v->Links[i].Name,name)){
        puts("Recreated alias not verified; no further mutation.");return 0;
    }
    h=RcdPoolOpenNative(name,GENERIC_READ|GENERIC_WRITE,0);
    if(h==INVALID_HANDLE_VALUE)return 0;
    if(!RcdPoolEmpty(h,target) || !RcdPoolLinksUnchanged(v)){
        CloseHandle(h);return 0;
    }
    if(!RcdPoolDefine(DDD_RAW_TARGET_PATH|DDD_REMOVE_DEFINITION|DDD_EXACT_MATCH_ON_REMOVE,letter,name)){
        printf("Retry remove %s failed: %lu\n",letter,GetLastError());CloseHandle(h);return 0;
    }
    CloseHandle(h);
    if(!RcdPoolSnapshot(v) || !RcdPoolOtherLinksSame(s,v,i) ||
       v->Links[i].Bytes || v->Links[i].Bit || v->LetterAtSlot[target]>=0){
        puts("NT4 stale bit not cleared; no further repair attempted.");return 0;
    }
    printf("NT4 stale CD-ROM bit %s cleared.\n",letter);
    return 1;
}
/* Preflight live identity, exact single link, media absence, exclusive handle.
 * Rollback only when our own exact mutation remains safe. */
#define RCD_POOL_REMOVE_RETRIES 30
#define RCD_POOL_REMOVE_INTERVAL 100
/* Only retry contention before any DOS namespace mutation. */
static int RcdPoolRetryableOpen(LONG status)
{
    return (ULONG)status==0xC0000043UL || /* STATUS_SHARING_VIOLATION */
           (ULONG)status==0x80000011UL || /* STATUS_DEVICE_BUSY */
           (ULONG)status==0xC0000098UL;   /* STATUS_FILE_INVALID: transient after unmount */
}
static int RcdPoolChangeEx(int show,unsigned int target,unsigned int i,int settleRemove)
{
    RCD_NT_POOL_STATE *s=&RcdPoolBefore,*v=&RcdPoolAfter;
    HANDLE h;char letter[]="A:";const char *name;int ok;
    unsigned int attempt;RCD04_REPLY reply;
    RCD_NT_POOL_LINK *l;
    if(target>=RCD04_SLOT_COUNT || i>=26 || !RcdPoolSnapshot(s))return 0;
    name=s->Native[target];l=&s->Links[i];letter[0]=(char)('A'+i);
    if(!Rcd09LetterAllowed(show,l->Bytes!=0,l->Bit,l->Bytes && !lstrcmpiA(l->Name,name),
        l->Single,s->SlotAtLetter[i]==(int)target,s->LetterAtSlot[target]>=0?1:0))return 0;
    for(attempt=0;;++attempt){
        if(!RcdPoolLinksUnchanged(s))return 0;
        if(!show && settleRemove){
            if(!RcdPoolStatus(target,&reply))return 0;
            if(reply.Mounted){
                if(attempt>=RCD_POOL_REMOVE_RETRIES){
                    puts("RetroCD drive is busy; close all open files and retry.");
                    puts("Timed out waiting for unmount completion.");
                    return 0;
                }
                Sleep(RCD_POOL_REMOVE_INTERVAL);
                continue;
            }
        }
        h=RcdPoolOpenNative(name,GENERIC_READ|GENERIC_WRITE,0);
        if(h!=INVALID_HANDLE_VALUE)break;
        if(show || !settleRemove || !RcdPoolRetryableOpen(RcdPoolLastOpenStatus) ||
           attempt>=RCD_POOL_REMOVE_RETRIES){
            if(RcdPoolRetryableOpen(RcdPoolLastOpenStatus))
                puts("RetroCD drive is busy; close all open files and retry.");
            printf("Exclusive NtOpenFile %s %s: NTSTATUS=0x%08lX (retry %u)\n",letter,name,
                   (unsigned long)(ULONG)RcdPoolLastOpenStatus,attempt);
            return 0;
        }
        Sleep(RCD_POOL_REMOVE_INTERVAL);
    }
    if(attempt)printf("Exclusive CD-ROM access settled after %u retries.\n",attempt);
    if(!RcdPoolEmpty(h,target) || !RcdPoolLinksUnchanged(s)){CloseHandle(h);return 0;}
    /* Keep exclusive handle across DefineDosDevice as in NT09a. */
    ok=RcdPoolDefine(show?DDD_RAW_TARGET_PATH:
        DDD_RAW_TARGET_PATH|DDD_REMOVE_DEFINITION|DDD_EXACT_MATCH_ON_REMOVE,letter,show?name:l->Name);
    CloseHandle(h);if(!ok)return 0;
    ok=RcdPoolSnapshot(v);
    if(ok)ok=RcdPoolOtherLinksSame(s,v,i);
    if(ok && !show && !v->Links[i].Bytes && v->Links[i].Bit && v->LetterAtSlot[target]<0){
        /* Return failure directly: repair may have restored the original
         * valid link. Do not run generic rollback on an unverified state. */
        if(!RcdPoolRepairRemovedBit(target,i))return 0;
    }
    if(ok){
        if(show)ok=v->SlotAtLetter[i]==(int)target && v->LetterAtSlot[target]==(int)i;
        else ok=!v->Links[i].Bytes && !v->Links[i].Bit && v->LetterAtSlot[target]<0;
    }
    if(ok){
        h=RcdPoolOpenNative(name,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE);
        if(h==INVALID_HANDLE_VALUE)ok=0;
        else{ok=RcdPoolEmpty(h,target);CloseHandle(h);}
    }
    if(!ok){
        RCD_NT_POOL_LINK now;DWORD mask=GetLogicalDrives();
        h=RcdPoolOpenNative(name,GENERIC_READ|GENERIC_WRITE,0);
        if(h!=INVALID_HANDLE_VALUE){
            if(mask && RcdPoolEmpty(h,target) && RcdPoolReadLink(i,mask,&now)){
                if(show && now.Bytes && now.Single && !strcmp(now.Name,name))
                    RcdPoolDefine(DDD_RAW_TARGET_PATH|DDD_REMOVE_DEFINITION|DDD_EXACT_MATCH_ON_REMOVE,letter,name);
                else if(!show && !now.Bytes && !now.Bit)
                    RcdPoolDefine(DDD_RAW_TARGET_PATH,letter,l->Name);
            }
            CloseHandle(h);
        }
        puts("Letter verification failed; stop and inspect status.");
        return 0;
    }
    return 1;
}
static int RcdPoolChange(int show,unsigned int target,unsigned int i)
{
    return RcdPoolChangeEx(show,target,i,0);
}
static HANDLE RcdPoolLock(void)
{
    HANDLE h=CreateMutexA(NULL,FALSE,RCD_NT_POOL_MUTEX);DWORD w;
    if(!h)return (HANDLE)0;
    w=WaitForSingleObject(h,30000);
    if(w==WAIT_OBJECT_0 || w==WAIT_ABANDONED)return h;
    CloseHandle(h);return (HANDLE)0;
}
static void RcdPoolUnlock(HANDLE h){ReleaseMutex(h);CloseHandle(h);}
static int RcdPoolMarkReady(void)
{
    HKEY key;DWORD value=1,disposition;LONG rc;
    rc=RegCreateKeyExA(HKEY_LOCAL_MACHINE,RCD_NT_POOL_KEY,0,NULL,REG_OPTION_VOLATILE,KEY_SET_VALUE,NULL,&key,&disposition);
    if(rc!=ERROR_SUCCESS)return 0;
    rc=RegSetValueExA(key,"Ready",0,REG_DWORD,(LPBYTE)&value,sizeof(value));RegCloseKey(key);
    return rc==ERROR_SUCCESS;
}
/* A previous failed reset must not be silently accepted by a later
 * service retry. An unowned ghost is not evidence of a free letter. */
static int RcdPoolNoUnknownCdGhost(const RCD_NT_POOL_STATE *s)
{
    unsigned int i;char root[]="A:\\";
    for(i=0;i<26;++i)if(s->Links[i].Bit && !s->Links[i].Bytes){
        root[0]=(char)('A'+i);
        if(GetDriveTypeA(root)==DRIVE_CDROM){
            printf("Unresolved CD-ROM logical bit %c: without DOS link; reboot before retry.\n",root[0]);
            return 0;
        }
    }
    return 1;
}
/* Called under the shared CLI lock. Only empty slots at boot are eligible.
 * A manual recovery can finish a partial reset, never hide mounted images. */
static int RcdPoolReset(void)
{
    unsigned int t;int letter;RCD04_REPLY reply;
    if(RcdPoolReady())return 1;
    if(!RcdPoolInit() || !RcdPoolSnapshot(&RcdPoolBefore) || !RcdPoolNoUnknownCdGhost(&RcdPoolBefore))return 0;
    for(t=0;t<RCD04_SLOT_COUNT;++t)if(!RcdPoolStatus(t,&reply) || reply.Mounted)return 0;
    for(t=0;t<RCD04_SLOT_COUNT;++t){
        if(!RcdPoolSnapshot(&RcdPoolBefore))return 0;
        letter=RcdPoolBefore.LetterAtSlot[t];
        if(letter>=0){
            printf("Reset Target %u letter %c: (%s)\n",t,'A'+letter,RcdPoolBefore.Native[t]);
            if(!RcdPoolChange(0,t,(unsigned int)letter))return 0;
        }
    }
    if(!RcdPoolSnapshot(&RcdPoolBefore) || !RcdPoolNoUnknownCdGhost(&RcdPoolBefore))return 0;
    for(t=0;t<RCD04_SLOT_COUNT;++t)if(RcdPoolBefore.LetterAtSlot[t]>=0)return 0;
    return RcdPoolMarkReady();
}
#endif
