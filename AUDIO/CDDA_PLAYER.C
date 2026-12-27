/* RetroCD 0.70 CDDA engine (proven legacy DirectSound ring implementation).
   This module DOES NOT access driver memory or use DAEMON Tools internals.
   Dynamic DirectSound loading avoids dependency on dsound.h / dsound.lib.
   Only Win32 SDK headers (windows.h and mmsystem.h) are required.

   IMPORTANT: Interface/vtable layout and DirectSound behavior must be
   verified on the target Windows 95 + DirectX installation. */

#include "..\RCD_RELEASE.H"
#include "CDDA_PLAYER.H"
#include "..\FORMATS\MDX\CDDA_SOURCE.H"
#include "..\FORMATS\MDX\AUDIO_CACHE.H"
#include "..\FORMATS\MDX\CRYPTO.H"
#include "..\FORMATS\MDX\INFLATE.H"
#include "..\FORMATS\MDX\FAST_INFLATE.H"
#include <mmsystem.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* DirectSound 1-7 COM interface subset, in ABI-defined vtable order. */
typedef struct RCD_DS RCD_DS;
typedef struct RCD_DSB RCD_DSB;

/* DirectX 5-compatible 20-byte DSBUFFERDESC. DirectX 7 added
 * guid3DAlgorithm (36-byte descriptor); we do not use 3D audio.
 * All DirectSound versions 5-7 accept the original layout. */
typedef struct RCD_DS_DESC {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwBufferBytes;
    DWORD dwReserved;
    WAVEFORMATEX *lpwfxFormat;
} RCD_DS_DESC;

typedef struct RCD_DS_VTBL {
    void *QueryInterface;
    void *AddRef;
    ULONG (WINAPI *Release)(RCD_DS *);
    HRESULT (WINAPI *CreateSoundBuffer)(RCD_DS *, RCD_DS_DESC *, RCD_DSB **, void *);
    void *GetCaps;
    void *DuplicateSoundBuffer;
    HRESULT (WINAPI *SetCooperativeLevel)(RCD_DS *, HWND, DWORD);
    void *Compact;
    void *GetSpeakerConfig;
    void *SetSpeakerConfig;
    void *Initialize;
} RCD_DS_VTBL;

struct RCD_DS { RCD_DS_VTBL *lpVtbl; };

typedef struct RCD_DSB_VTBL {
    void *QueryInterface;
    void *AddRef;
    ULONG (WINAPI *Release)(RCD_DSB *);
    void *GetCaps;
    HRESULT (WINAPI *GetCurrentPosition)(RCD_DSB *, DWORD *, DWORD *);
    HRESULT (WINAPI *GetFormat)(RCD_DSB *, WAVEFORMATEX *, DWORD, DWORD *);
    void *GetVolume;
    void *GetPan;
    void *GetFrequency;
    void *GetStatus;
    void *Initialize;
    HRESULT (WINAPI *Lock)(RCD_DSB *, DWORD, DWORD, void **, DWORD *, void **, DWORD *, DWORD);
    HRESULT (WINAPI *Play)(RCD_DSB *, DWORD, DWORD, DWORD);
    HRESULT (WINAPI *SetCurrentPosition)(RCD_DSB *, DWORD);
    HRESULT (WINAPI *SetFormat)(RCD_DSB *, const WAVEFORMATEX *);
    HRESULT (WINAPI *SetVolume)(RCD_DSB *, LONG);
    HRESULT (WINAPI *SetPan)(RCD_DSB *, LONG);
    void *SetFrequency;
    HRESULT (WINAPI *Stop)(RCD_DSB *);
    HRESULT (WINAPI *Unlock)(RCD_DSB *, void *, DWORD, void *, DWORD);
    HRESULT (WINAPI *Restore)(RCD_DSB *);
} RCD_DSB_VTBL;

struct RCD_DSB { RCD_DSB_VTBL *lpVtbl; };

typedef HRESULT (WINAPI *RCD_DS_CREATE)(const GUID *, RCD_DS **, void *);

#define RCD_DSSCL_PRIORITY 2UL
#define RCD_DSBCAPS_PRIMARYBUFFER 0x00000001UL
#define RCD_DSBCAPS_CTRLPAN 0x00000040UL
#define RCD_DSBCAPS_CTRLVOLUME 0x00000080UL
#define RCD_DSBCAPS_CTRLPOSITIONNOTIFY 0x00000100UL
#define RCD_DSBCAPS_GLOBALFOCUS 0x00008000UL
#define RCD_DSBCAPS_GETCURRENTPOSITION2 0x00010000UL
#define RCD_DSBPLAY_LOOPING 1UL

/* Used only to supply an actual HWND to SetCooperativeLevel. */
static LRESULT CALLBACK RcdAudioWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcA(hwnd, msg, wp, lp);
}


/* D5 audio worker runs in user mode. No kernel memory or SCSI callbacks. */
#define RCD_DS_ERROR 0x14UL
#define RCD_DS_PLAYING 0x11UL
#define RCD_DS_PAUSED 0x12UL
#define RCD_DS_COMPLETE 0x13UL
#define RCD_DS_IDLE 0x15UL

typedef struct RCD_PLAYER {
    HANDLE file;
    DWORD openFileIndex;
    DWORD lastRun;
    RCD_CDDA_SOURCE *source;
    RCD_PLAYER_MDX *mdx;
    HMODULE dll;
    RCD_DS *ds;
    int cooperativeLevelSet; /* DEV13: defer SetCooperativeLevel until PLAY */
    RCD_DSB *buffer;
    RCD_DSB *primary; /* Shared 44.1 kHz / 16-bit output for Win95/98/ME */
    HWND window;
    int classRegistered;
    DWORD firstSector;
    DWORD totalSectors;
    DWORD nextSector;
    DWORD remaining;
    DWORD playedBytes;
    DWORD ringBasePlayedBytes; /* absolute timeline position at last ring refill */
    DWORD oldCursor;
    DWORD servicedBlocks;
    int bufferNeedsRefill; /* DSERR_BUFFERLOST: restart entire ring, not one block */
    DWORD status;
    BYTE channels[4];
    BYTE volumes[4];
} RCD_PLAYER;
static RCD_PLAYER gp;
#if !RCD_RELEASE_BUILD
static RCD_PLAYER_DIAG gpd;
#endif
static DWORD gpdLastPumpTick;

/* NT4 has a verified waveOut path. Do not select it for Win9x or
 * unvalidated later NT versions. No environment override in release. */
static int gNtWaveOut;
#if !RCD_RELEASE_BUILD
static char gWaveTracePath[MAX_PATH];
static DWORD gWaveLastLogTick;
#endif
static void RcdSelectAudioOutput(void)
{
    DWORD version=GetVersion();
    gNtWaveOut=!(version&0x80000000UL) && LOBYTE(LOWORD(version))==4;
#if !RCD_RELEASE_BUILD
    gWaveTracePath[0]=0;gWaveLastLogTick=0;
    if(gNtWaveOut){
        const char *path=getenv("RCD_NT_AUDIO_TRACE");
        if(path && strlen(path)<sizeof(gWaveTracePath))strcpy(gWaveTracePath,path);
    }
#endif
}

/* CD-DA timing/counters are developer diagnostics, not playback control.
 * Release builds retain only gpdLastPumpTick, which feeds the real ring
 * recovery-gap calculation. No diagnostic timing samples or gpd writes
 * are performed in the release build. */
#if RCD_RELEASE_BUILD
#define RcdDiagTick() 0UL
#define RcdDiagElapsed(tick) ((void)(tick),0UL)
#define RcdDiagSet(field,value) ((void)(value))
#define RcdDiagInc(field) ((void)0)
#define RcdDiagAdd(field,value) ((void)(value))
#define RcdDiagMax(field,value) ((void)(value))
#define RcdDiagFatal(stage,hr,winerr) ((void)0)
#define RcdDiagWarning(stage,hr) ((void)0)
#else
#define RcdDiagTick() GetTickCount()
#define RcdDiagElapsed(tick) (GetTickCount()-(tick))
#define RcdDiagSet(field,value) (gpd.field=(value))
#define RcdDiagInc(field) (++gpd.field)
#define RcdDiagAdd(field,value) (gpd.field+=(value))
#define RcdDiagMax(field,value) do { DWORD rcdDiagValue=(DWORD)(value); if (rcdDiagValue>gpd.field) gpd.field=rcdDiagValue; } while (0)
#endif

#if !RCD_RELEASE_BUILD
static void RcdDiagFatal(DWORD stage, HRESULT hr, DWORD winerr)
{
    if (gpd.ErrorStage != RCD_PFAIL_NONE) return;
    gpd.ErrorStage = stage;
    gpd.HResult = (DWORD)hr;
    gpd.Win32Error = winerr;
}
static void RcdDiagWarning(DWORD stage, HRESULT hr)
{
    gpd.WarningStage = stage;
    gpd.WarningHResult = (DWORD)hr;
}
#endif /* !RCD_RELEASE_BUILD */
#if !RCD_RELEASE_BUILD
const char *RcdPlayerStageName(DWORD code)
{
    switch (code) {
    case RCD_PFAIL_NONE: return "NONE";
    case RCD_PFAIL_ARGS: return "ARGS";
    case RCD_PFAIL_RANGE: return "INVALID_RANGE";
    case RCD_PFAIL_OPEN_BIN: return "OPEN_BIN";
    case RCD_PFAIL_LOAD_DS: return "LOAD_DSOUND";
    case RCD_PFAIL_DS_EXPORT: return "DIRECTSOUND_EXPORT";
    case RCD_PFAIL_WND_CLASS: return "REGISTER_WINDOW_CLASS";
    case RCD_PFAIL_WND_CREATE: return "CREATE_WINDOW";
    case RCD_PFAIL_DS_CREATE: return "DIRECTSOUND_CREATE";
    case RCD_PFAIL_COOPERATIVE: return "SET_COOPERATIVE_LEVEL";
    case RCD_PFAIL_CREATE_BUF: return "CREATE_SOUND_BUFFER";
    case RCD_PFAIL_LOCK: return "BUFFER_LOCK";
    case RCD_PFAIL_LOCK_SHAPE: return "BUFFER_LOCK_LENGTH";
    case RCD_PFAIL_SEEK_BIN: return "SEEK_BIN";
    case RCD_PFAIL_READ_BIN: return "READ_BIN";
    case RCD_PFAIL_UNLOCK: return "BUFFER_UNLOCK";
    case RCD_PFAIL_SET_POS: return "SET_CURRENT_POSITION";
    case RCD_PFAIL_PLAY: return "BUFFER_PLAY";
    case RCD_PFAIL_GET_POS: return "GET_CURRENT_POSITION";
    case RCD_PFAIL_BAD_CURSOR: return "INVALID_PLAY_CURSOR";
    case RCD_PFAIL_BYTE_WRAP: return "PLAYED_BYTES_WRAP";
    case RCD_PFAIL_RING_LATE: return "RING_OVERRUN";
    case RCD_PFAIL_RECOVER_STOP: return "RECOVERY_BUFFER_STOP";
    case RCD_PFAIL_RECOVER_POS: return "RECOVERY_SET_POSITION";
    case RCD_PFAIL_RECOVER_PLAY: return "RECOVERY_BUFFER_PLAY";
    case RCD_PFAIL_RESTORE: return "BUFFER_RESTORE";
    case RCD_PFAIL_PRIMARY_BUF: return "CREATE_PRIMARY_BUFFER";
    case RCD_PFAIL_PRIMARY_FMT: return "SET_PRIMARY_FORMAT";
    case RCD_PFAIL_PRIMARY_VERIFY: return "VERIFY_PRIMARY_FORMAT";
    case RCD_PWARN_VOLUME: return "SET_VOLUME_WARNING";
    case RCD_PWARN_PAN: return "SET_PAN_WARNING";
    case RCD_PWARN_PAUSE: return "PAUSE_STOP_WARNING";
    case RCD_PWARN_RESUME: return "RESUME_PLAY_WARNING";
    case RCD_PWARN_RING_RECOVERED: return "RING_RECOVERED";
    case RCD_PWARN_BUFFER_RESTORED: return "BUFFER_RESTORED";
    default: return "UNKNOWN";
    }
}
void RcdPlayerGetDiag(RCD_PLAYER_DIAG *out)
{
    if (!out) return;
    *out = gpd;
    out->ServicedBlocks = gp.servicedBlocks;
    out->PlayedSectors = gp.playedBytes / RCD_CDDA_SECTOR_BYTES;
}


#endif /* !RCD_RELEASE_BUILD */

/* DirectSound uses hundredths of a decibel. Precomputed so Win95
 * on a 486 does not need floating-point logarithms in the audio worker. */
static const short rcdAudioDb[256] = {
    -10000, -4813, -4211, -3859, -3609, -3415, -3257, -3123, -3007, -2905, -2813, -2730,
    -2655, -2585, -2521, -2461, -2405, -2352, -2303, -2256, -2211, -2169, -2128, -2090,
    -2053, -2017, -1983, -1950, -1919, -1888, -1859, -1830, -1803, -1776, -1750, -1725,
    -1700, -1677, -1654, -1631, -1609, -1588, -1567, -1546, -1526, -1507, -1488, -1469,
    -1451, -1433, -1415, -1398, -1381, -1365, -1348, -1332, -1317, -1301, -1286, -1271,
    -1257, -1242, -1228, -1214, -1201, -1187, -1174, -1161, -1148, -1135, -1123, -1111,
    -1098, -1086, -1075, -1063, -1051, -1040, -1029, -1018, -1007, -996, -985, -975,
    -965, -954, -944, -934, -924, -914, -905, -895, -886, -876, -867, -858,
    -849, -840, -831, -822, -813, -804, -796, -787, -779, -771, -762, -754,
    -746, -738, -730, -722, -715, -707, -699, -692, -684, -677, -669, -662,
    -655, -648, -640, -633, -626, -619, -612, -605, -599, -592, -585, -579,
    -572, -565, -559, -552, -546, -540, -533, -527, -521, -515, -509, -502,
    -496, -490, -484, -478, -473, -467, -461, -455, -449, -444, -438, -432,
    -427, -421, -416, -410, -405, -399, -394, -389, -383, -378, -373, -368,
    -362, -357, -352, -347, -342, -337, -332, -327, -322, -317, -312, -307,
    -303, -298, -293, -288, -283, -279, -274, -269, -265, -260, -256, -251,
    -246, -242, -237, -233, -229, -224, -220, -215, -211, -207, -202, -198,
    -194, -190, -185, -181, -177, -173, -169, -165, -160, -156, -152, -148,
    -144, -140, -136, -132, -128, -124, -120, -116, -113, -109, -105, -101,
    -97, -93, -90, -86, -82, -78, -75, -71, -67, -64, -60, -56,
    -53, -49, -45, -42, -38, -35, -31, -28, -24, -21, -17, -14,
    -10, -7, -3, 0
};
/* CDDA output ports 0 and 1 are the stereo speakers; ports 2/3
 * are stored in the SCSI mode page for compatibility but not audible. */
static int RcdAudioSample(SHORT l, SHORT r, BYTE selection)
{
    if (selection == 1) return (int)l;
    if (selection == 2) return (int)r;
    if (selection == 3) return ((int)l+(int)r)/2;
    return 0;
}
static void RcdAudioRoute(void *data, DWORD bytes)
{
    DWORD k, frames;
    SHORT *p = (SHORT *)data;
    BYTE ch0=gp.channels[0], ch1=gp.channels[1];
    if (ch0==1 && ch1==2) return;
    frames=bytes/4UL;
    for (k=0; k<frames; ++k) {
        SHORT l=p[k*2],r=p[k*2+1];
        p[k*2]=(SHORT)RcdAudioSample(l,r,ch0);
        p[k*2+1]=(SHORT)RcdAudioSample(l,r,ch1);
    }
}
/* Immediate volume / balance changes also affect audio that is already
 * buffered (up to 3.84 seconds), unlike modifying only the PCM on refill. */
static void RcdAudioApplyVolume(void)
{
    LONG left,right,master,pan;
    BYTE v0=gp.channels[0] ? gp.volumes[0] : 0;
    BYTE v1=gp.channels[1] ? gp.volumes[1] : 0;
    if (!gp.buffer) return;
    left=rcdAudioDb[v0];
    right=rcdAudioDb[v1];
    master = (left > right) ? left : right;
    pan = right-left; /* DS pan positive attenuates left channel */
    if (pan>10000) pan=10000;
    if (pan< -10000) pan= -10000;
    if (!v0 && !v1) pan=0;
    {
        HRESULT hr;
        hr=gp.buffer->lpVtbl->SetVolume(gp.buffer, master);
        if (FAILED(hr)) RcdDiagWarning(RCD_PWARN_VOLUME,hr);
        hr=gp.buffer->lpVtbl->SetPan(gp.buffer, pan);
        if (FAILED(hr)) RcdDiagWarning(RCD_PWARN_PAN,hr);
    }
}
void RcdPlayerSetAudioPorts(const BYTE *channels, const BYTE *volumes)
{
    if (!channels || !volumes) return;
    memcpy(gp.channels,channels,4);
    memcpy(gp.volumes,volumes,4);
    RcdAudioApplyVolume();
}

/* D20: map every logical CDDA sector to a physical BINARY file or a
 * synthetic silence span. A source run never crosses a FILE boundary.
 * Retain the last run to avoid a linear scan for every refill on a 486. */
static const RCD_CDDA_SOURCE_RUN *RcdAudioFindRun(DWORD lba)
{
    DWORD i;
    const RCD_CDDA_SOURCE_RUN *r;
    if (!gp.source) return NULL;
    i=gp.lastRun;
    if (i<gp.source->RunCount) {
        r=&gp.source->Runs[i];
        if (lba>=r->DiscBegin && lba<r->DiscEnd) return r;
    }
    for (i=0;i<gp.source->RunCount;i++) {
        r=&gp.source->Runs[i];
        if (lba>=r->DiscBegin && lba<r->DiscEnd) {
            gp.lastRun=i;
            return r;
        }
    }
    return NULL;
}
static int RcdAudioReadRegion(void *dest, DWORD bytes)
{
    DWORD sectors,done;
    BYTE *out;
    if ((bytes%RCD_CDDA_SECTOR_BYTES)!=0) {
        RcdDiagFatal(RCD_PFAIL_ARGS,0,0); return 0;
    }
    sectors=bytes/RCD_CDDA_SECTOR_BYTES;
    out=(BYTE*)dest;
    done=0;
    if (gp.source && gp.source->Kind==RCD_CDDA_SOURCE_KIND_MDX_MULTI) {
        DWORD take=sectors;
        DWORD start=RcdDiagTick(),elapsed;
        if (!gp.mdx) {
            RcdDiagFatal(RCD_PFAIL_OPEN_BIN,0,0);
            return 0;
        }
        if (take>gp.remaining) take=gp.remaining;
        if (take && !RcdPlayerMdxRead(gp.mdx,gp.nextSector,take,out,
                                       take*RCD_CDDA_SECTOR_BYTES)) {
            RcdDiagInc(ReadFailures);
            RcdDiagFatal(RCD_PFAIL_READ_BIN,0,ERROR_INVALID_DATA);
            return 0;
        }
        elapsed=RcdDiagElapsed(start);
        RcdDiagMax(MaxReadMs,elapsed);
        RcdDiagAdd(TotalReadMs,elapsed);
        RcdDiagInc(ReadCalls);
        RcdDiagSet(LastReadSector,gp.nextSector);
        gp.nextSector+=take;
        gp.remaining-=take;
        if (take<sectors)
            memset(out+take*RCD_CDDA_SECTOR_BYTES,0,
                   (sectors-take)*RCD_CDDA_SECTOR_BYTES);
        return 1;
    }
    while (done<sectors) {
        const RCD_CDDA_SOURCE_RUN *r;
        DWORD take,remaining,bytesNow,phys;
        DWORD fileIndex;
        if (!gp.remaining) {
            memset(out,0,(size_t)((sectors-done)*RCD_CDDA_SECTOR_BYTES));
            break;
        }
        r=RcdAudioFindRun(gp.nextSector);
        if (!r) { RcdDiagFatal(RCD_PFAIL_RANGE,0,0); return 0; }
        remaining=sectors-done;
        take=r->DiscEnd-gp.nextSector;
        if (take>remaining) take=remaining;
        if (take>gp.remaining) take=gp.remaining;
        if (!take) { RcdDiagFatal(RCD_PFAIL_RANGE,0,0); return 0; }
        bytesNow=take*RCD_CDDA_SECTOR_BYTES;
        fileIndex=r->FileIndex;
        if (fileIndex==RCD_CDDA_SOURCE_GAP) {
            memset(out,0,(size_t)bytesNow);
        } else {
            DWORD moved,offset,t,ms,pos,k,physicalBytes;
            BYTE sectorWithSubcode[2448];
            int okRead;
            DWORD readErr;
            const RCD_CDDA_SOURCE_FILE *f;
            if (fileIndex>=gp.source->FileCount) {
                RcdDiagFatal(RCD_PFAIL_RANGE,0,0); return 0;
            }
            f=&gp.source->Files[fileIndex];
            if (gp.source->Kind==RCD_CDDA_SOURCE_KIND_NRG ||
                gp.source->Kind==RCD_CDDA_SOURCE_KIND_MDS_V2) {
                /* NRG and MDS v2 may switch strides mid-file. FileBegin
                 * is the EXACT byte offset of this run's first PCM sector.
                 * Frames contains the backing payload size in bytes here. */
                DWORD delta=gp.nextSector-r->DiscBegin;
                if ((f->SectorSize!=RCD_CDDA_SECTOR_BYTES &&
                     f->SectorSize!=2448UL) ||
                    r->FileBegin>0x7FFFFFFFUL ||
                    delta>(0x7FFFFFFFUL-r->FileBegin)/f->SectorSize) {
                    RcdDiagFatal(RCD_PFAIL_RANGE,0,0); return 0;
                }
                offset=r->FileBegin+delta*f->SectorSize;
                if (offset>f->Frames ||
                    take>(f->Frames-offset)/f->SectorSize) {
                    RcdDiagFatal(RCD_PFAIL_RANGE,0,0); return 0;
                }
                phys=gp.nextSector;
            } else {
                phys=r->FileBegin+(gp.nextSector-r->DiscBegin);
                if ((f->SectorSize!=RCD_CDDA_SECTOR_BYTES &&
                     f->SectorSize!=2448UL) ||
                    phys>f->Frames || take>f->Frames-phys ||
                    phys>0x7FFFFFFFUL/f->SectorSize ||
                    take>0x7FFFFFFFUL/f->SectorSize-phys) {
                    RcdDiagFatal(RCD_PFAIL_RANGE,0,0); return 0;
                }
                offset=phys*f->SectorSize;
            }
            if (gp.openFileIndex!=fileIndex ||
                !gp.file || gp.file==INVALID_HANDLE_VALUE) {
                if (gp.file && gp.file!=INVALID_HANDLE_VALUE) CloseHandle(gp.file);
                gp.file=NULL;
                gp.openFileIndex=RCD_CDDA_SOURCE_GAP;
                gp.file=CreateFileA(f->Path,GENERIC_READ,FILE_SHARE_READ,
                        NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
                if (gp.file==INVALID_HANDLE_VALUE) {
                    gp.file=NULL;
                    RcdDiagFatal(RCD_PFAIL_OPEN_BIN,0,GetLastError());
                    return 0;
                }
                gp.openFileIndex=fileIndex;
            }
            RcdDiagSet(LastReadSector,phys);
            t=RcdDiagTick();
            pos=SetFilePointer(gp.file,(LONG)offset,NULL,FILE_BEGIN);
            ms=RcdDiagElapsed(t);
            RcdDiagMax(MaxSeekMs,ms);
            if (pos==0xFFFFFFFFUL) {
                RcdDiagInc(ReadFailures);
                RcdDiagFatal(RCD_PFAIL_SEEK_BIN,0,GetLastError());
                return 0;
            }
            /* Alcohol MDF with PW96 subchannel: physical 2448-byte frames
             * contain exactly 2352 bytes of audio followed by 96 bytes of
             * subcode. Leave the established 2352-byte bulk path untouched. */
            for (k=0;k<(f->SectorSize==2448UL ? take : 1);++k) {
                physicalBytes=(f->SectorSize==2448UL) ? 2448UL : bytesNow;
                moved=0;
                t=RcdDiagTick();
                okRead=ReadFile(gp.file,
                       (f->SectorSize==2448UL) ? sectorWithSubcode : out,
                       physicalBytes,&moved,NULL);
                readErr=okRead ? 0 : GetLastError();
                ms=RcdDiagElapsed(t);
                RcdDiagMax(MaxReadMs,ms);
                RcdDiagAdd(TotalReadMs,ms);
                RcdDiagInc(ReadCalls);
                if (!okRead || moved!=physicalBytes) {
                    RcdDiagInc(ReadFailures);
                    RcdDiagFatal(RCD_PFAIL_READ_BIN,0,
                                 !okRead ? readErr : ERROR_HANDLE_EOF);
                    return 0;
                }
                if (f->SectorSize==2448UL)
                    memcpy(out+k*RCD_CDDA_SECTOR_BYTES,
                           sectorWithSubcode,RCD_CDDA_SECTOR_BYTES);
            }
        }
        gp.nextSector+=take;
        gp.remaining-=take;
        done+=take;
        out+=bytesNow;
    }
    return 1;
}

static int RcdAudioFill(DWORD index)
{
    void *a,*b;
    DWORD na,nb,t,ms,fillTick;
    HRESULT hr;
    int ok;
    fillTick=RcdDiagTick();
    a=b=NULL;na=nb=0;
    t=RcdDiagTick();
    hr=gp.buffer->lpVtbl->Lock(gp.buffer,index*RCD_CDDA_BLOCK_BYTES,
          RCD_CDDA_BLOCK_BYTES,&a,&na,&b,&nb,0);
    ms=RcdDiagElapsed(t);
    RcdDiagMax(MaxLockMs,ms);
    if (FAILED(hr)) {
        if ((DWORD)hr==0x88780096UL) {
            /* DirectSound invalidated the ENTIRE buffer. Calling Restore
             * for just this one fragment would leave others undefined.
             * Ask the Pump to stop, restore and refill all sixteen blocks. */
            gp.bufferNeedsRefill=1;
            RcdDiagWarning(RCD_PWARN_BUFFER_RESTORED,hr);
            return 0;
        }
        RcdDiagFatal(RCD_PFAIL_LOCK,hr,0);
        return 0;
    }
    ok=(na+nb==RCD_CDDA_BLOCK_BYTES &&
        (na%RCD_CDDA_SECTOR_BYTES)==0 && (nb%RCD_CDDA_SECTOR_BYTES)==0);
    if (!ok) RcdDiagFatal(RCD_PFAIL_LOCK_SHAPE,0,0);
    if (ok) ok=RcdAudioReadRegion(a,na);
    if (ok && nb) ok=RcdAudioReadRegion(b,nb);
    if (ok) {
        RcdAudioRoute(a,na);
        if (nb) RcdAudioRoute(b,nb);
    }
    t=RcdDiagTick();
    hr=gp.buffer->lpVtbl->Unlock(gp.buffer,a,na,b,nb);
    ms=RcdDiagElapsed(t);
    RcdDiagMax(MaxUnlockMs,ms);
    if (FAILED(hr)) RcdDiagFatal(RCD_PFAIL_UNLOCK,hr,0);
    ms=RcdDiagElapsed(fillTick);
    RcdDiagMax(MaxFillMs,ms);
    return ok && SUCCEEDED(hr);
}

/* Reset the existing 16x18-sector ring at an estimated CDDA timeline
 * position. The hardware cursor alone cannot reveal full buffer laps.
 * Thus, after a long stall we estimate extra laps using elapsed ticks.
 * This may skip a small amount of audio; it avoids endless repeat/FAILED.
 * The buffer is stopped while re-filled, never rewritten under playback. */
static int RcdPlayerRecover(DWORD gap)
{
    DWORD baseSector,i,t,ms;
    HRESULT hr;
    t=RcdDiagTick();
    RcdDiagInc(Recoveries);
    RcdDiagSet(LastRecoveryGapMs,gap);
    hr=gp.buffer->lpVtbl->Stop(gp.buffer);
    if ((DWORD)hr==0x88780096UL) gp.bufferNeedsRefill=1;
    else if (FAILED(hr)) {
        RcdDiagFatal(RCD_PFAIL_RECOVER_STOP,hr,0);
        goto fail;
    }
    /* Restore only if a buffer was actually lost. All blocks will be
     * rewritten below, since Restore never preserves old PCM contents. */
    if (gp.bufferNeedsRefill) {
        if (!gp.buffer->lpVtbl->Restore) {
            RcdDiagFatal(RCD_PFAIL_RESTORE,0,0); goto fail;
        }
        hr=gp.buffer->lpVtbl->Restore(gp.buffer);
        if (FAILED(hr)) {
            RcdDiagFatal(RCD_PFAIL_RESTORE,hr,0); goto fail;
        }
        gp.bufferNeedsRefill=0;
        RcdDiagInc(BufferRestores);
    }
    /* Align to raw CD sectors. Reset local ring indices to zero. */
    baseSector=gp.playedBytes/RCD_CDDA_SECTOR_BYTES;
    if (baseSector>gp.totalSectors) baseSector=gp.totalSectors;
    gp.playedBytes=baseSector*RCD_CDDA_SECTOR_BYTES;
    gp.ringBasePlayedBytes=gp.playedBytes;
    gp.oldCursor=0;
    gp.servicedBlocks=0;
    gp.nextSector=gp.firstSector+baseSector;
    gp.remaining=gp.totalSectors-baseSector;
    for (i=0;i<RCD_CDDA_RING_BLOCKS;++i)
        if (!RcdAudioFill(i)) goto fail;
    hr=gp.buffer->lpVtbl->SetCurrentPosition(gp.buffer,0);
    if (FAILED(hr)) {
        RcdDiagFatal(RCD_PFAIL_RECOVER_POS,hr,0);
        goto fail;
    }
    hr=gp.buffer->lpVtbl->Play(gp.buffer,0,0,RCD_DSBPLAY_LOOPING);
    if (FAILED(hr)) {
        RcdDiagFatal(RCD_PFAIL_RECOVER_PLAY,hr,0);
        goto fail;
    }
    /* Refill can itself take seconds on a 486: do not treat that period
     * as actual playback. Next pump starts a new cursor epoch. */
    gpdLastPumpTick=GetTickCount();
    ms=gpdLastPumpTick-t;
    RcdDiagSet(LastRecoveryMs,ms);
    RcdDiagMax(MaxRecoveryMs,ms);
    RcdDiagWarning(RCD_PWARN_RING_RECOVERED,0);
    return 1;
fail:
    RcdDiagInc(RecoveryFailures);
    ms=RcdDiagElapsed(t);
    RcdDiagSet(LastRecoveryMs,ms);
    RcdDiagMax(MaxRecoveryMs,ms);
    return 0;
}

/* D21: Separate logical STOP from shutdown. The worker may receive PLAY
 * immediately after SEEK/STOP while Win95 is in a full-screen DOS session.
 * Releasing the DirectSound COM object at every PLAY makes it possible for
 * subsequent DirectSoundCreate calls to return DSERR_ALLOCATED. The working
 * DS object/secondary buffer are therefore retained until media removal or
 * worker termination; D22 optionally opens it before the first PLAY. */
#include "WAVE_OUTPUT.H"

void RcdPlayerStop(void)
{
    if(gw.dll || gw.handle || gw.data)RcdWaveClose();
    if (gp.buffer) gp.buffer->lpVtbl->Stop(gp.buffer);
    if (gp.file && gp.file!=INVALID_HANDLE_VALUE) CloseHandle(gp.file);
    if (gp.mdx) RcdPlayerMdxClose(gp.mdx);
    gp.mdx=NULL;
    if (gp.source) free(gp.source);
    gp.file=NULL;
    gp.source=NULL;
    gp.openFileIndex=RCD_CDDA_SOURCE_GAP;
    gp.lastRun=RCD_CDDA_SOURCE_MAX_RUNS;
    gp.firstSector=0;
    gp.totalSectors=0;
    gp.nextSector=0;
    gp.remaining=0;
    gp.playedBytes=0;
    gp.ringBasePlayedBytes=0;
    gp.oldCursor=0;
    gp.servicedBlocks=0;
    gp.bufferNeedsRefill=0;
    gp.status=RCD_DS_IDLE;
    gpdLastPumpTick=0;
}

void RcdPlayerShutdown(void)
{
    RcdPlayerStop();
    if (gp.buffer) gp.buffer->lpVtbl->Release(gp.buffer);
    if (gp.primary) gp.primary->lpVtbl->Release(gp.primary);
    if (gp.ds) gp.ds->lpVtbl->Release(gp.ds);
    if (gp.window) DestroyWindow(gp.window);
    if (gp.classRegistered) UnregisterClassA("RetroCD_CDDA_Service",GetModuleHandleA(NULL));
    if (gp.dll) FreeLibrary(gp.dll);
    memset(&gp,0,sizeof(gp));
    gp.status=RCD_DS_IDLE;
}

/* DEV13: preserve DEV11's split prewarm. On Win98/ME acquire only the
 * DirectSound COM object before DOS starts; cooperative level and the
 * GLOBALFOCUS secondary buffer are deferred until an actual PLAY.
 * Win95 keeps the proven full prewarm. No PCM is played here. */
static int RcdPlayerEnsureDevice(int CreateBuffer)
{
    RCD_DS_CREATE create;
    WNDCLASSA wc;
    WAVEFORMATEX fmt;
    WAVEFORMATEX actual;
    RCD_DS_DESC desc;
    HRESULT hr;
    DWORD required;
    DWORD t;
    if (!gp.dll) {
        t=RcdDiagTick();
        gp.dll=LoadLibraryA("DSOUND.DLL");
        RcdDiagSet(D21LoadDllMs,RcdDiagElapsed(t));
        if (!gp.dll) {RcdDiagFatal(RCD_PFAIL_LOAD_DS,0,GetLastError()); goto device_fail;}
    }
    if (!gp.window) {
        t=RcdDiagTick();
        memset(&wc,0,sizeof(wc));
        wc.lpfnWndProc=RcdAudioWndProc;
        wc.hInstance=GetModuleHandleA(NULL);
        wc.lpszClassName="RetroCD_CDDA_Service";
        if (!gp.classRegistered) {
            if (!RegisterClassA(&wc)) {
                RcdDiagSet(D21WindowMs,RcdDiagElapsed(t));
                RcdDiagFatal(RCD_PFAIL_WND_CLASS,0,GetLastError()); goto device_fail;
            }
            gp.classRegistered=1;
        }
        gp.window=CreateWindowExA(0,wc.lpszClassName,"RetroCD Audio",
                        WS_OVERLAPPEDWINDOW,0,0,32,32,NULL,NULL,wc.hInstance,NULL);
        RcdDiagSet(D21WindowMs,RcdDiagElapsed(t));
        if (!gp.window) {RcdDiagFatal(RCD_PFAIL_WND_CREATE,0,GetLastError()); goto device_fail;}
    }
    if (!gp.ds) {
        create=(RCD_DS_CREATE)GetProcAddress(gp.dll,"DirectSoundCreate");
        if (!create) {RcdDiagFatal(RCD_PFAIL_DS_EXPORT,0,GetLastError()); goto device_fail;}
        t=RcdDiagTick();
        hr=create(NULL,&gp.ds,NULL);
        RcdDiagSet(D21CreateDsMs,RcdDiagElapsed(t));
        if (FAILED(hr)||!gp.ds) {
            RcdDiagFatal(RCD_PFAIL_DS_CREATE,hr,0); goto device_fail;
        }
    }
    if (CreateBuffer && !gp.cooperativeLevelSet) {
        t=RcdDiagTick();
        hr=gp.ds->lpVtbl->SetCooperativeLevel(gp.ds,gp.window,RCD_DSSCL_PRIORITY);
        RcdDiagSet(D21CoopMs,RcdDiagElapsed(t));
        if (FAILED(hr)) {
            RcdDiagFatal(RCD_PFAIL_COOPERATIVE,hr,0); goto device_fail;
        }
        gp.cooperativeLevelSet=1;
    }
    /* Set the primary buffer to true CD-DA quality BEFORE allocating the
     * secondary ring. Do not silently fall back to 22050 Hz / 8-bit output.
     * Shared user-mode Audio Worker: same policy on Win95, Win98 and WinME. */
    if (CreateBuffer && !gp.primary) {
        memset(&desc,0,sizeof(desc));
        desc.dwSize=sizeof(desc);
        desc.dwFlags=RCD_DSBCAPS_PRIMARYBUFFER;
        /* A primary-buffer descriptor has no PCM format or byte count. */
        hr=gp.ds->lpVtbl->CreateSoundBuffer(gp.ds,&desc,&gp.primary,NULL);
        if (FAILED(hr) || !gp.primary) {
            RcdDiagFatal(RCD_PFAIL_PRIMARY_BUF,hr,0); goto device_fail;
        }
        memset(&fmt,0,sizeof(fmt));
        fmt.wFormatTag=WAVE_FORMAT_PCM;
        fmt.nChannels=2;
        fmt.nSamplesPerSec=44100UL;
        fmt.nAvgBytesPerSec=176400UL;
        fmt.nBlockAlign=4;
        fmt.wBitsPerSample=16;
        hr=gp.primary->lpVtbl->SetFormat(gp.primary,&fmt);
        if (FAILED(hr)) {
            RcdDiagFatal(RCD_PFAIL_PRIMARY_FMT,hr,0); goto device_fail;
        }
        memset(&actual,0,sizeof(actual));
        required=0;
        hr=gp.primary->lpVtbl->GetFormat(gp.primary,&actual,sizeof(actual),&required);
        if (FAILED(hr)) {
            RcdDiagFatal(RCD_PFAIL_PRIMARY_VERIFY,hr,0); goto device_fail;
        }
        if (actual.wFormatTag!=WAVE_FORMAT_PCM ||
            actual.nSamplesPerSec!=44100UL ||
            actual.wBitsPerSample!=16 || actual.nChannels!=2) {
            RcdDiagFatal(RCD_PFAIL_PRIMARY_VERIFY,(HRESULT)0x80004005UL,0);
            goto device_fail;
        }
    }
    if (CreateBuffer && !gp.buffer) {
        memset(&fmt,0,sizeof(fmt));
        fmt.wFormatTag=WAVE_FORMAT_PCM;
        fmt.nChannels=2;
        fmt.nSamplesPerSec=44100UL;
        fmt.nAvgBytesPerSec=176400UL;
        fmt.nBlockAlign=4;
        fmt.wBitsPerSample=16;
        memset(&desc,0,sizeof(desc));
        desc.dwSize=sizeof(desc);
        desc.dwFlags=RCD_DSBCAPS_CTRLPAN|RCD_DSBCAPS_CTRLVOLUME|RCD_DSBCAPS_CTRLPOSITIONNOTIFY|
                     RCD_DSBCAPS_GLOBALFOCUS|RCD_DSBCAPS_GETCURRENTPOSITION2;
        desc.dwBufferBytes=RCD_CDDA_BUFFER_BYTES;
        desc.lpwfxFormat=&fmt;
        t=RcdDiagTick();
        hr=gp.ds->lpVtbl->CreateSoundBuffer(gp.ds,&desc,&gp.buffer,NULL);
        RcdDiagSet(D21CreateBufferMs,RcdDiagElapsed(t));
        if (FAILED(hr)||!gp.buffer) {
            RcdDiagFatal(RCD_PFAIL_CREATE_BUF,hr,0); goto device_fail;
        }
    }
    return 1;
device_fail:
    return 0;
}

int RcdPlayerPrewarm(void)
{
    #if !RCD_RELEASE_BUILD
    memset(&gpd,0,sizeof(gpd));
    #endif
    RcdDiagSet(StartTick,RcdDiagTick());
    gpdLastPumpTick=0;
    if (!RcdPlayerEnsureDevice(1)) {
        #if !RCD_RELEASE_BUILD
        if (!gpd.ErrorStage) RcdDiagFatal(RCD_PFAIL_OTHER,0,0);
        #endif
        /* Failed initializations must not retain partial COM interfaces. */
        RcdPlayerShutdown();
        return 0;
    }
    gp.status=RCD_DS_IDLE;
    /* The secondary buffer is only allocated, NEVER played. */
    return 1;
}

/* Win98/ME: create the COM interface before DOS takes the audio device.
 * Does not request cooperative level, allocate PCM or start playback. */
int RcdPlayerPrewarmDevice(void)
{
    #if !RCD_RELEASE_BUILD
    memset(&gpd,0,sizeof(gpd));
    #endif
    RcdDiagSet(StartTick,RcdDiagTick());
    gpdLastPumpTick=0;
    if (!RcdPlayerEnsureDevice(0)) {
        #if !RCD_RELEASE_BUILD
        if (!gpd.ErrorStage) RcdDiagFatal(RCD_PFAIL_OTHER,0,0);
        #endif
        RcdPlayerShutdown();
        return 0;
    }
    gp.status=RCD_DS_IDLE;
    return 1;
}

int RcdPlayerStart(const RCD_CDDA_SOURCE *source,DWORD startDiscSector,DWORD sectorCount,
                   const BYTE *channels,const BYTE *volumes)
{
    HRESULT hr;
    DWORD i,t;
    int filled;
    /* RcdPlayerStop retains DS and its buffer, even across transport STOP. */
    RcdPlayerStop();
    RcdSelectAudioOutput();
    if(gw.handle)return 0; /* previous waveOut cleanup failed */
    #if !RCD_RELEASE_BUILD
    memset(&gpd,0,sizeof(gpd));
    #endif
    RcdDiagSet(StartTick,RcdDiagTick());
    gpdLastPumpTick=0;
    if (!source || !channels || !volumes || !source->RunCount) {
        RcdDiagFatal(RCD_PFAIL_ARGS,0,0);
        return 0;
    }
    memcpy(gp.channels,channels,4);
    memcpy(gp.volumes,volumes,4);
    if (!sectorCount || startDiscSector>source->LeadOutLba ||
        sectorCount>source->LeadOutLba-startDiscSector ||
        sectorCount>0x7FFFFFFFUL/RCD_CDDA_SECTOR_BYTES) {
        RcdDiagFatal(RCD_PFAIL_RANGE,0,0);
        return 0;
    }
    gp.source=(RCD_CDDA_SOURCE*)malloc(sizeof(*source));
    if (!gp.source) {
        RcdDiagFatal(RCD_PFAIL_ARGS,0,ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    memcpy(gp.source,source,sizeof(*source));
    if (source->Kind==RCD_CDDA_SOURCE_KIND_MDX_MULTI) {
        if (source->FileCount!=1) {
            RcdDiagFatal(RCD_PFAIL_ARGS,0,0);
            goto fail;
        }
        t=RcdDiagTick();
        gp.mdx=RcdPlayerMdxOpen(source->Files[0].Path,
                                 source->LeadOutLba);
        RcdDiagSet(D75MdxOpenMs,RcdDiagElapsed(t));
        if (!gp.mdx) {
            RcdDiagFatal(RCD_PFAIL_OPEN_BIN,0,GetLastError());
            goto fail;
        }
    } else if (source->Kind!=RCD_CDDA_SOURCE_KIND_CUE &&
               source->Kind!=RCD_CDDA_SOURCE_KIND_NRG &&
               source->Kind!=RCD_CDDA_SOURCE_KIND_MDS_V2) {
        RcdDiagFatal(RCD_PFAIL_ARGS,0,0);
        goto fail;
    }
    gp.openFileIndex=RCD_CDDA_SOURCE_GAP;
    gp.lastRun=RCD_CDDA_SOURCE_MAX_RUNS;
    gp.firstSector=startDiscSector;
    gp.nextSector=startDiscSector;
    gp.totalSectors=sectorCount;
    gp.remaining=sectorCount;
    if(gNtWaveOut){
        if(!RcdWaveStart())goto fail;
        return 1;
    }
    RcdDiagSet(D21ReuseDevice,gp.ds ? 1UL : 0UL);
    RcdDiagSet(D21ReuseBuffer,gp.buffer ? 1UL : 0UL);
    if (!RcdPlayerEnsureDevice(1)) goto fail;
    RcdAudioApplyVolume();
    /* DSERR_BUFFERLOST may be reported on a retained buffer after a DOS
     * full-screen transition. Restore, rewind logical LBA and fill the
     * ENTIRE 288-sector ring; partial restoration is unsafe. */
    t=RcdDiagTick();
    filled=1;
    for (i=0;i<RCD_CDDA_RING_BLOCKS;i++) {
        if (!RcdAudioFill(i)) {filled=0;break;}
    }
    if (!filled && gp.bufferNeedsRefill && gp.buffer->lpVtbl->Restore) {
        hr=gp.buffer->lpVtbl->Restore(gp.buffer);
        if (SUCCEEDED(hr)) {
            gp.bufferNeedsRefill=0;
            RcdDiagInc(BufferRestores);
            gp.nextSector=gp.firstSector;
            gp.remaining=gp.totalSectors;
            gp.lastRun=RCD_CDDA_SOURCE_MAX_RUNS;
            filled=1;
            for (i=0;i<RCD_CDDA_RING_BLOCKS;i++) {
                if (!RcdAudioFill(i)) {filled=0;break;}
            }
        } else {
            RcdDiagFatal(RCD_PFAIL_RESTORE,hr,0);
        }
    }
    RcdDiagSet(D21InitialFillMs,RcdDiagElapsed(t));
    if (!filled) goto fail;
    t=RcdDiagTick();
    hr=gp.buffer->lpVtbl->SetCurrentPosition(gp.buffer,0);
    RcdDiagSet(D21SetPositionMs,RcdDiagElapsed(t));
    if (FAILED(hr)) {
        RcdDiagFatal(RCD_PFAIL_SET_POS,hr,0); goto fail;
    }
    t=RcdDiagTick();
    hr=gp.buffer->lpVtbl->Play(gp.buffer,0,0,RCD_DSBPLAY_LOOPING);
    RcdDiagSet(D21PlayMs,RcdDiagElapsed(t));
    if (FAILED(hr)) {
        RcdDiagFatal(RCD_PFAIL_PLAY,hr,0); goto fail;
    }
    gp.status=RCD_DS_PLAYING;
    return 1;
fail:
    #if !RCD_RELEASE_BUILD
    if (!gpd.ErrorStage) RcdDiagFatal(RCD_PFAIL_OTHER,0,0);
    #endif
    /* A failed attempt must not poison subsequent attempts with a partial
     * COM object; the next PLAY will retry from a clean state. */
    RcdPlayerShutdown();
    return 0;
}

/* Elapsed-time correction is an estimate only. At/above one full
 * 3.84-second ring, cursor modulo cannot distinguish lap counts. */
static DWORD RcdExtraFullLoops(DWORD gap,DWORD delta)
{
    DWORD clamped,secs,estimate,remain,rounds;
    if (gap<RCD_CDDA_RING_MS) return 0;
    /* Bounds preserve 32-bit C89 arithmetic even if the clock jumps. */
    clamped=(gap>60000UL)?60000UL:gap;
    secs=clamped/1000UL;
    estimate=secs*176400UL+((clamped%1000UL)*176400UL)/1000UL;
    if (estimate<=delta+RCD_CDDA_BUFFER_BYTES/2UL) return 0;
    remain=estimate-delta;
    rounds=(remain+RCD_CDDA_BUFFER_BYTES/2UL)/RCD_CDDA_BUFFER_BYTES;
    return rounds;
}

#if !RCD_RELEASE_BUILD
static void RcdDiagPumpEnd(DWORD tick)
{
    DWORD elapsed=RcdDiagElapsed(tick);
    RcdDiagSet(LastPumpWorkMs,elapsed);
    RcdDiagMax(MaxPumpWorkMs,elapsed);
}

#else
#define RcdDiagPumpEnd(tick) ((void)0)
#endif

DWORD RcdPlayerPump(DWORD *playedSectors)
{
    DWORD cursor,writeCursor,delta,passed,now,gap=0;
    DWORD extraLoops=0,needRecovery=0,begin,remainingBytes;
    HRESULT hr;
    begin=GetTickCount();
    now=begin;
    RcdDiagInc(PumpCalls);
    if (gpdLastPumpTick) {
        gap=now-gpdLastPumpTick;
        RcdDiagSet(LastPumpGapMs,gap);
        RcdDiagMax(MaxPumpGapMs,gap);
        if (gap>500UL) RcdDiagInc(LatePumpCount);
    }
    gpdLastPumpTick=now;
    if (playedSectors) *playedSectors=gp.playedBytes/RCD_CDDA_SECTOR_BYTES;
    if (gp.status!=RCD_DS_PLAYING) {
        RcdDiagPumpEnd(begin); return gp.status;
    }
    if(gNtWaveOut){DWORD result=RcdWavePump(playedSectors);RcdDiagPumpEnd(begin);return result;}
    hr=gp.buffer->lpVtbl->GetCurrentPosition(gp.buffer,&cursor,&writeCursor);
    if (FAILED(hr)) {
        if ((DWORD)hr==0x88780096UL) {
            /* DSERR_BUFFERLOST: refill the same timeline from scratch. */
            gp.bufferNeedsRefill=1;
            if (!RcdPlayerRecover(gap)) goto error;
            if (playedSectors) *playedSectors=gp.playedBytes/RCD_CDDA_SECTOR_BYTES;
            RcdDiagPumpEnd(begin); return gp.status;
        }
        RcdDiagFatal(RCD_PFAIL_GET_POS,hr,0); goto error;
    }
    RcdDiagSet(LastPlayCursor,cursor);
    RcdDiagSet(LastWriteCursor,writeCursor);
    if (cursor>=RCD_CDDA_BUFFER_BYTES) {
        RcdDiagFatal(RCD_PFAIL_BAD_CURSOR,0,0); goto error;
    }
    delta=(cursor+RCD_CDDA_BUFFER_BYTES-gp.oldCursor)%RCD_CDDA_BUFFER_BYTES;
    gp.oldCursor=cursor;
    extraLoops=RcdExtraFullLoops(gap,delta);
    if (extraLoops) {
        RcdDiagInc(InferredFullLoops); /* count correction events, not exact laps */
        if (extraLoops>(0xFFFFFFFFUL-delta)/RCD_CDDA_BUFFER_BYTES) {
            RcdDiagFatal(RCD_PFAIL_BYTE_WRAP,0,0); goto error;
        }
        delta+=extraLoops*RCD_CDDA_BUFFER_BYTES;
    }
    /* Preserve bounded monotonic sector progress and recognize end-of-track. */
    remainingBytes=gp.totalSectors*RCD_CDDA_SECTOR_BYTES-gp.playedBytes;
    if (delta>remainingBytes) delta=remainingBytes;
    if (gp.playedBytes>0xFFFFFFFFUL-delta) {
        RcdDiagFatal(RCD_PFAIL_BYTE_WRAP,0,0); goto error;
    }
    gp.playedBytes+=delta;
    if (playedSectors) *playedSectors=gp.playedBytes/RCD_CDDA_SECTOR_BYTES;
    if (gp.playedBytes>=gp.totalSectors*RCD_CDDA_SECTOR_BYTES) {
        gp.buffer->lpVtbl->Stop(gp.buffer);
        gp.status=RCD_DS_COMPLETE;
        if (playedSectors) *playedSectors=gp.totalSectors;
        RcdDiagPumpEnd(begin); return gp.status;
    }
    passed=(gp.playedBytes-gp.ringBasePlayedBytes)/RCD_CDDA_BLOCK_BYTES;
    RcdDiagSet(LastPassedBlocks,passed);
    /* Do not chase an unsafe cursor for 16 refills: stop and rebase early.
     * A 2.88s scheduling hole is also suspicious even if modulo masks it. */
    if (gap>=RCD_CDDA_RECOVERY_GAP_MS ||
        passed-gp.servicedBlocks>=RCD_CDDA_RECOVERY_BLOCKS)
        needRecovery=1;
    if (needRecovery) {
        RcdDiagAdd(TotalResyncSectors,delta/RCD_CDDA_SECTOR_BYTES);
        if (!RcdPlayerRecover(gap)) goto error;
        if (playedSectors) *playedSectors=gp.playedBytes/RCD_CDDA_SECTOR_BYTES;
        RcdDiagPumpEnd(begin); return gp.status;
    }
    while (gp.servicedBlocks<passed) {
        if (!RcdAudioFill(gp.servicedBlocks%RCD_CDDA_RING_BLOCKS)) {
            if (gp.bufferNeedsRefill) {
                if (!RcdPlayerRecover(gap)) goto error;
                if (playedSectors)
                    *playedSectors=gp.playedBytes/RCD_CDDA_SECTOR_BYTES;
                RcdDiagPumpEnd(begin); return gp.status;
            }
            goto error;
        }
        ++gp.servicedBlocks;
    }
    RcdDiagPumpEnd(begin);
    return gp.status;
error:
    #if !RCD_RELEASE_BUILD
    if (!gpd.ErrorStage) RcdDiagFatal(RCD_PFAIL_OTHER,0,0);
    #endif
    gp.buffer->lpVtbl->Stop(gp.buffer);
    gp.status=RCD_DS_ERROR;
    RcdDiagPumpEnd(begin);
    return gp.status;
}

void RcdPlayerPause(void)
{
    if(gNtWaveOut && gw.handle){
        if(gp.status==RCD_DS_PLAYING){
            MMRESULT rc=gw.pause(gw.handle);
            if(!rc)gp.status=RCD_DS_PAUSED;
            else RcdWaveLog("PAUSE_FAIL",rc);
        }
        return;
    }
    if (gp.status==RCD_DS_PLAYING && gp.buffer) {
        HRESULT hr;
        hr=gp.buffer->lpVtbl->Stop(gp.buffer);
        if (FAILED(hr)) RcdDiagWarning(RCD_PWARN_PAUSE,hr);
        gp.status=RCD_DS_PAUSED;
        gpdLastPumpTick=0;
    }
}
void RcdPlayerResume(void)
{
    if(gNtWaveOut && gw.handle){
        if(gp.status==RCD_DS_PAUSED){
            MMRESULT rc=gw.restart(gw.handle);
            if(!rc)gp.status=RCD_DS_PLAYING;
            else RcdWaveLog("RESTART_FAIL",rc);
        }
        return;
    }
    if (gp.status==RCD_DS_PAUSED && gp.buffer) {
        HRESULT hr;
        hr=gp.buffer->lpVtbl->Play(gp.buffer,0,0,RCD_DSBPLAY_LOOPING);
        if (SUCCEEDED(hr)) {
            gp.status=RCD_DS_PLAYING;
            gpdLastPumpTick=0;
        }
        else RcdDiagWarning(RCD_PWARN_RESUME,hr);
    }
}

/* Same single-object RCDPLAYER.OBJ build command as working 0.75. */
#include "..\FORMATS\MDX\CDDA_SOURCE.C"
