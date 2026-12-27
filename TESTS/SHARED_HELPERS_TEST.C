/* C89 checks of the code shared by the Win9x buses, NT/Win9x image
 * parsers, CLI and setup. No Windows API or real I/O on the host. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _MSC_VER
#include <windows.h>
#else
typedef unsigned int ULONG, DWORD, UINT;
typedef unsigned short WCHAR;
typedef unsigned char UCHAR, BOOLEAN, *PUCHAR;
typedef void VOID;
typedef void *HMODULE;
typedef void (*FARPROC)(void);
#define TRUE 1
#define FALSE 0
static int lstrlenA(const char *s) { return (int)strlen(s); }
static char *lstrcpyA(char *d,const char *s) { return strcpy(d,s); }
static char *lstrcatA(char *d,const char *s) { return strcat(d,s); }
static UINT GetWindowsDirectoryA(char *d,UINT cap)
{
    if(cap<4)return 4;
    strcpy(d,"WIN");
    return 3;
}
static void Found(void) {}
static FARPROC GetProcAddress(HMODULE mod,const char *name)
{
    (void)mod;
    return !strcmp(name,"found") ? Found : NULL;
}
#endif
#include "../FORMATS/MDX/BYTES.H"
#include "../GENERAL/RCDDISC.H"
#include "../GENERAL/UNIT_DISPLAY_LETTER.H"
#include "../SETUP/SETUP_COMMON.H"
#include "../GENERAL/BUS_PROFILE_COUNT.H"

typedef struct {
    ULONG MediaPresent, SectorCount, MountedImageType, DiscMapBytes;
    void *DiscMap;
    ULONG Handles[RCD_DISC_MAP_MAX_FILES];
} UNIT_STATE, *PRCD_UNIT_STATE;
#define RCD_RAW_HANDLE_FIELD Handles
#include "../GENERAL/BUS_RAW_BLOCK_AVAILABLE.H"
#undef RCD_RAW_HANDLE_FIELD

typedef unsigned int KIRQL;
static unsigned int testLock;
static void KeAcquireSpinLock(unsigned int *lock,KIRQL *irq)
{
    assert(!*lock);*irq=0;*lock=1;
}
static void KeReleaseSpinLock(unsigned int *lock,KIRQL irq)
{
    assert(*lock && !irq);*lock=0;
}
typedef struct {
    ULONG ProfileTracked,ProfileUsedMask,StartLba;
} PROFILE_WINDOW;
#define RCD_DT_UNIT_COUNT 2
static RCD_CCD_PROFILE gRcdCcdProfiles[RCD_DT_UNIT_COUNT];
#define RCD_CCD_PROFILE_WINDOW PROFILE_WINDOW *
#define RCD_CCD_PROFILE_LOCK testLock
#define RCD_CCD_PROFILE_ENABLED(Target) gRcdCcdProfiles[(Target)].Enabled
#include "../GENERAL/BUS_CCD_PROFILE.H"
#undef RCD_CCD_PROFILE_ENABLED
#undef RCD_CCD_PROFILE_LOCK
#undef RCD_CCD_PROFILE_WINDOW

static void Profile(void)
{
    PROFILE_WINDOW w;
    KIRQL irq;
    memset(&w,0,sizeof(w));w.ProfileTracked=1;w.StartLba=100;
    RcdCcdProfileFallback(0);RcdCcdProfileFileRead(0,4096);
    assert(!gRcdCcdProfiles[0].Fallbacks && !gRcdCcdProfiles[0].FileReadCalls);
    gRcdCcdProfiles[0].Enabled=1;
    KeAcquireSpinLock(&testLock,&irq);
    RcdCcdProfileHitLocked(0,&w,100);
    RcdCcdProfileHitLocked(0,&w,100);
    RcdCcdProfileHitLocked(0,&w,131);
    RcdCcdProfileHitLocked(0,&w,132);
    assert(testLock);
    KeReleaseSpinLock(&testLock,irq);
    assert(gRcdCcdProfiles[0].Hits==4 && gRcdCcdProfiles[0].WindowUsed==2);
    assert(w.ProfileUsedMask==0x80000001UL);
    RcdCcdProfileFallback(0);RcdCcdProfileFileRead(0,4096);
    assert(!testLock && gRcdCcdProfiles[0].Fallbacks==1);
    assert(gRcdCcdProfiles[0].FileReadCalls==1 &&
           gRcdCcdProfiles[0].FileReadBytes==4096);
    RcdCcdProfileFallback(2);RcdCcdProfileFileRead(2,4096);
    assert(!testLock);
}

static void Bytes(void)
{
    RCD_MDX_U8 p[6]={0xaa,0,0,0,0,0xbb};
    RCD_MDX_U32 values[]={0U,1U,0x12345678U,0x80000000U,0xffffffffU};
    unsigned int i;
    for(i=0;i<sizeof(values)/sizeof(values[0]);++i){
        RcdMdxPutLe32(p+1,values[i]);
        assert(RcdMdxLe32(p+1)==values[i]);
        assert(RcdMdxLe16(p+1)==(values[i]&0xffffU));
        assert(p[0]==0xaa && p[5]==0xbb);
    }
    assert(RcdCcdProfileCountUsed(0)==0);
    assert(RcdCcdProfileCountUsed(0x80000001UL)==2);
    assert(RcdCcdProfileCountUsed(0xffffffffUL)==32);
}
static void Letters(void)
{
    RCD_UNIT_INFO u;
    memset(&u,0,sizeof(u));
    assert(RcdUnitDisplayLetter(NULL)==RCD_LETTER_AUTO);
    u.ActualLetter=4;u.DesiredLetter=6;
    assert(RcdUnitDisplayLetter(&u)==4);
    u.ActualLetter=RCD_LETTER_AUTO;
    assert(RcdUnitDisplayLetter(&u)==6);
    u.DesiredLetter=26;
    assert(RcdUnitDisplayLetter(&u)==RCD_LETTER_AUTO);
}
static void Paths(void)
{
    char path[16]="unchanged";
    assert(!JoinPath(path,5,"D:","abc"));
    assert(!strcmp(path,"unchanged"));
    assert(JoinPath(path,7,"D:","abc"));
    assert(!strcmp(path,"D:abc"));
#ifndef _MSC_VER
    assert(!RcdGetWindowsDirectory(path,3));
    assert(RcdGetWindowsDirectory(path,4));
    assert(!strcmp(path,"WIN"));
    assert(RcdGetProc2(NULL,"found",NULL)==Found);
    assert(RcdGetProc2(NULL,"missing","found")==Found);
    assert(!RcdGetProc2(NULL,"missing",NULL));
#else
    /* Real API checks on Windows, without assuming its installation path. */
    { char win[MAX_PATH]; HMODULE kernel=GetModuleHandleA("KERNEL32.DLL");
      assert(RcdGetWindowsDirectory(win,sizeof(win)));
      assert(!RcdGetWindowsDirectory(win,1));
      assert(kernel && RcdGetProc2(kernel,"GetVersion",NULL));
      assert(RcdGetProc2(kernel,"RcdMissingExport","GetVersion"));
    }
#endif
}
static void Raw(void)
{
    struct {
        RCD_DISC_MAP_HEADER h;
        RCD_DISC_FILE_DESC f;
        RCD_DISC_TRACK_DESC t[2];
    } map;
    UNIT_STATE u;
    memset(&map,0,sizeof(map));memset(&u,0,sizeof(u));
    map.h.Signature=RCD_DISC_MAP_SIGNATURE;
    map.h.TotalBytes=sizeof(map);
    map.h.FileCount=1;map.h.TrackCount=2;map.h.LeadOutLba=20;
    map.f.SectorSize=2352;
    map.t[0].Mode=RCD_TRACK_MODE_MODE1_2352;
    map.t[0].SectorSize=2352;
    map.t[1].DiscStartLba=10;map.t[1].Mode=RCD_TRACK_MODE_AUDIO;
    map.t[1].SectorSize=2352;
    u.MediaPresent=1;u.MountedImageType=RCD_IMAGE_TYPE_CUE_BIN;
    u.SectorCount=10;u.DiscMap=&map;u.DiscMapBytes=sizeof(map);
    u.Handles[0]=1;
    assert(!RcdRawBlockAvailable(NULL));
    assert(RcdRawBlockAvailable(&u)); /* DATA extent ends before audio */
    u.SectorCount=11;assert(!RcdRawBlockAvailable(&u));
    u.SectorCount=10;u.Handles[0]=0;assert(!RcdRawBlockAvailable(&u));
    u.Handles[0]=1;map.t[0].SectorSize=2448;
    assert(!RcdRawBlockAvailable(&u));
    map.f.SectorSize=2448;map.t[0].Mode=RCD_TRACK_MODE_MODE2_2352;
    assert(RcdRawBlockAvailable(&u));
    map.t[0].FileIndex=1;assert(!RcdRawBlockAvailable(&u));
    map.t[0].FileIndex=0;map.h.TotalBytes--;
    assert(!RcdRawBlockAvailable(&u));
    map.h.TotalBytes++;u.DiscMapBytes=sizeof(map.h);
    assert(!RcdRawBlockAvailable(&u));
    u.DiscMapBytes=sizeof(map);u.MountedImageType=RCD_IMAGE_TYPE_ISO;
    assert(!RcdRawBlockAvailable(&u));
}
int main(void)
{
    Bytes();Letters();Paths();Raw();Profile();
    puts("SHARED HELPERS PASS");
    return 0;
}
