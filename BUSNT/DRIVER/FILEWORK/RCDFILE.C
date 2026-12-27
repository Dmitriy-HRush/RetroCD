/* NT09b: independent per-target file workers using the existing image core. */
#include <ntddk.h>
#define RCD04_WORKER
#include "..\WORKER_MAILBOX.H"
#include "../../../GENERAL/ISO_READ_SPAN.H"
#include "../../../GENERAL/BUS_PVD_VALIDATE.H"
#include "../../FORMATS/CUE_CONTROL.H"
#include "../../SCSI/RAW_MAP.H"
#include "../../../GENERAL/TOC_ADDRESS.H"
#include "../../FORMATS/MDX_CONTROL.H"
#include "../../../FORMATS/MDX/INFLATE.H"
#include "../../../FORMATS/MDX/MULTITRACK_RUNTIME.H"
#include "../../../SECTOR/SECTOR_ERROR.H"
#include "../../../GENERAL/DPM_PROFILE.H"
#include "../../../FORMATS/NRG/NRG_FOOTER.H"
#include "../../../SECTOR/XA_HEADER.H"
#include "../../../SECTOR/SUB96.H"
#include "../../../RCD_RELEASE.H"
#include "../../../GENERAL/RCD_CONTROL_CODES.H"
#include "../AUDIO_BRIDGE.H"
#include "../../../GENERAL/AUDIO_MESSAGE_CORE.H"
#define RCD06_OPEN_CUE 4UL
#define RCD06_OPEN_MDX 6UL
#define RCD06_OPEN_MDX_MULTI 7UL
#define RCD06_RAW_BATCH 8UL
/* Same buffered-request lifetime as PendingCue; worker owns runtime. */
typedef struct _RCD06_MDX_RUNTIME {
    RCD_MDX_IMAGE Image;
    RCD_MDX_MULTI_RUNTIME *Multi;
    RCD_MDX_GROUP *Groups;
    RCD_MDX_U8 *Buffers;
    PRCD_DPM_PROFILE Dpm;
    ULONG DpmBytes;
} RCD06_MDX_RUNTIME;
/* Borrow the validated profile from the mounted MDS or MDX runtime.
 * Only the file worker mutates phase/admission state. The Gate protects
 * publication and the REQUESTED slot prevents replacement during reads. */
typedef struct _RCD_UNIT_STATE {
    PRCD_DPM_PROFILE DpmProfile,DpmOwnedProfile;
    ULONG SectorCount,ReadSpeedKbps;
    ULONG DpmPhaseOriginMs,DpmPhaseOriginAngle256;
    ULONG DpmReadLastEndLba,DpmReadLinearStreak;
    BOOLEAN DpmEnabled,DpmPositionValid,DpmReadSeen;
} RCD_UNIT_STATE,*PRCD_UNIT_STATE;
typedef struct _RCD04_SLOT {
    ULONG Target;
volatile RCD04_MAIL Mail;
volatile ULONG Gate,Mounted,Generation;
/* Current geometry is owned by the worker. Readers hold the existing Gate;
 * no map pointer is exported and no separate sector-count cache exists. */
RCD_ISO_DISC_MAP CurrentMap;
ULONG CurrentDataSectors; /* PVD volume, or ISO physical capacity */
WCHAR CurrentPath[RCD04_PATH_CHARS];
/* Synchronous buffered IOCTL owns PendingCue until ControlDone. */
const RCD06_CUE_REQUEST *PendingCue;
RCD06_CUE_REQUEST *CurrentRequest;
const RCD06_CCD_META *PendingCcd;
RCD06_CCD_META *CurrentCcd;
const RCD06_MDS_META *PendingMds;
RCD06_MDS_META *CurrentMds;
const RCD_MDX_MOUNT *PendingMdx;
ULONG PendingMdxBytes;
const RCD_MDX_MULTI_MOUNT *PendingMdxMulti;
RCD06_MDX_RUNTIME *CurrentMdx;
RCD_UNIT_STATE DpmUnit;
ULONG DpmRequestMs;
UCHAR RawBatch[RCD06_RAW_BATCH*2448UL];
volatile ULONG Opens,Closes,Reads,Signals,Wakes,Processed,Unexpected,Rejected;
BOOLEAN Started;
HANDLE Images[2][RCD_DISC_MAP_MAX_FILES];
HANDLE SubFiles[2];
ULONG ActiveBank;
KEVENT RequestEvent,ControlDone;
KSPIN_LOCK AudioLock;
PVOID AudioOwner;
RCD_AUDIO_MESSAGE Audio;

#if !RCD_RELEASE_BUILD
RCD_Q_STATUS QStats;
ULONG QGeneration;
#endif
} RCD04_SLOT,*PRCD04_SLOT;
/* Nonpaged static storage: each worker permanently owns its slot. */
static RCD04_SLOT Slots[RCD04_SLOT_COUNT];
static BOOLEAN InflateReady;
#include "../../../GENERAL/DPM_UNIT_STATE.H"
#include "../../../GENERAL/DPM_PHASE_CORE.H"

/* KeQueryPerformanceCounter is callable at the submitter's IRQL on NT4.
 * Express the monotonic counter as wrap-safe 32-bit milliseconds. */
static ULONG RcdDpmGetTimeMs(VOID)
{
    LARGE_INTEGER freq,now;
    ULONGLONG ticks,hz;
    now=KeQueryPerformanceCounter(&freq);
    ticks=(ULONGLONG)now.QuadPart;hz=(ULONGLONG)freq.QuadPart;
    if(!hz){
        KeQueryTickCount(&now);
        return (ULONG)(((ULONGLONG)now.QuadPart*KeQueryTimeIncrement())/10000UL);
    }
    return (ULONG)((ticks/hz)*1000UL+((ticks%hz)*1000UL)/hz);
}
static VOID RcdDpmWaitTicks(ULONG nowMs,ULONG ticks)
{
    ULONG deadline,current,remaining,tailMs;
    LARGE_INTEGER interval;
    if(!ticks)return;
    deadline=nowMs+(ticks+RCD_DPM_TICKS_PER_MS-1UL)/RCD_DPM_TICKS_PER_MS;
    tailMs=KeQueryTimeIncrement()/10000UL+2UL;
    if(tailMs>20UL)tailMs=20UL;
    /* Only worker/PASSIVE_LEVEL: leave a bounded precision tail because
     * NT4's periodic scheduler clock may be considerably coarser than QPC. */
    for(;;){
        current=RcdDpmGetTimeMs();
        if((LONG)(deadline-current)<=0)break;
        remaining=deadline-current;
        if(remaining>tailMs){
            interval.QuadPart=-((LONGLONG)(remaining-tailMs)*10000);
            KeDelayExecutionThread(KernelMode,FALSE,&interval);
        }
    }
}
#define RCD_DPM_PLATFORM_CLOCK
#include "../../../GENERAL/DPM_TIMING.H"
#undef RCD_DPM_PLATFORM_CLOCK
static ULONG DpmReadBlocks(ULONG op,ULONG bytes)
{
    if(op==RCD04_READ)return bytes/2048UL;
    if(op==RCD04_READ_RAW_MODE1 || op==RCD04_READ_RAW_XA1 ||
       op==RCD04_READ_RAW_XA2 || op==RCD04_READ_RAW_BLOCK)return bytes/2352UL;
    return 0;
}
/* Worker-owned scratch, no large kernel stack allocation. */
static ULONG SlotAcquire(PRCD04_SLOT ctx)
{
    ULONG previous;volatile ULONG *gate=&ctx->Gate;
    if(!ctx->Started || KeGetCurrentIrql()>DISPATCH_LEVEL)return 0;
    __asm {
        mov eax,1
        mov edx,gate
        xchg dword ptr [edx],eax
        mov previous,eax
    }
    return previous==0;
}
static VOID SlotRelease(PRCD04_SLOT ctx)
{
    Rcd04Publish(&ctx->Gate,0);
}
static VOID Rcd06MdxTrack(const RCD_MDX_MULTI_RUNTIME *rt,ULONG i,
                          RCD_DISC_TRACK_DESC *out)
{
    const RCD_MDX_MULTI_TRACK *t=&rt->Disc->Tracks[i];
    ULONG start=RcdMultiLogicalStart(rt,i);
    RtlZeroMemory(out,sizeof(*out));
    out->Number=t->Number;
    out->DiscStartLba=t->Index01Lba;
    out->Index00=start<t->Index01Lba?start:RCD_DISC_TIME_NONE;
    out->Mode=t->Audio?RCD_TRACK_MODE_AUDIO:t->Image.PayloadOffset?
        RCD_TRACK_MODE_MODE2_2352:RCD_TRACK_MODE_MODE1_2048;
    out->Flags=t->Audio?RCD_TRACK_FLAG_AUDIO:RCD_TRACK_FLAG_DATA;
    if(t->Image.RawSectorBytes==2144U || t->Image.RawSectorBytes==2432U ||
       t->Image.RawSectorBytes==2448U)out->Flags|=RCD_TRACK_FLAG_SUBCHANNEL;
    out->SectorSize=t->Image.RawSectorBytes;
    out->PayloadOffset=t->Image.PayloadOffset;out->PayloadSize=t->Image.SectorBytes;
}
static ULONG SlotObserve(PRCD04_SLOT ctx,ULONG selector)
{
    LARGE_INTEGER tick;
    switch(selector){
    case 6:KeQueryTickCount(&tick);return tick.LowPart;
    case 7:return KeQueryTimeIncrement();
    case 8:return ctx->Mounted;
    case 9:return ctx->Generation;
    case 10:return ctx->CurrentMap.LeadOutLba; /* caller holds Gate */
    case 11:return ctx->Mounted?ctx->CurrentMap.TrackCount:0;
    case RCD04_OBSERVE_DATA_SECTORS:return ctx->Mounted?ctx->CurrentDataSectors:0;
    case RCD04_OBSERVE_HAS_SUB:
        return ctx->Mounted && ctx->CurrentCcd && ctx->SubFiles[ctx->ActiveBank]!=NULL;
    case RCD04_OBSERVE_IS_CCD:
        return ctx->Mounted && ctx->CurrentRequest && !ctx->CurrentMdx &&
            ctx->CurrentMap.ImageType==RCD_IMAGE_TYPE_CUE_BIN &&
            (ctx->CurrentRequest->Geometry).Layout==RCD06_LAYOUT_CCD;
    case RCD04_OBSERVE_RAW_BLOCK:
        return ctx->Mounted && ctx->CurrentRequest && !ctx->CurrentMdx &&
            ctx->CurrentMap.ImageType==RCD_IMAGE_TYPE_CUE_BIN &&
            Rcd08RawBlockAvailable(&(ctx->CurrentRequest->Geometry),ctx->CurrentDataSectors);
    }
    if((selector&0xC0000000UL)==RCD04_OBSERVE_SUB_AT){
        ULONG lba=selector&RCD04_OBSERVE_SUB_LBA_MASK,off,fi;
        if(!ctx->Mounted || lba>=ctx->CurrentMap.LeadOutLba)return 0;
        if(ctx->CurrentCcd && ctx->SubFiles[ctx->ActiveBank])
            return lba<ctx->CurrentCcd->SubBytes/96UL;
        if(ctx->CurrentMdx){
            if(!ctx->Images[ctx->ActiveBank][0])return 0;
            if(ctx->CurrentMdx->Multi)
                return RcdMultiHasSub(ctx->CurrentMdx->Multi,lba);
            return lba<ctx->CurrentMdx->Image.SectorCount &&
                   RcdMdxImageHasSub(&ctx->CurrentMdx->Image);
        }
        if(!ctx->CurrentRequest ||
           ctx->CurrentMap.ImageType!=RCD_IMAGE_TYPE_CUE_BIN)return 0;
        return Rcd06MdsSubOffset(&(ctx->CurrentRequest->Geometry),lba,&off,&fi) &&
               ctx->Images[ctx->ActiveBank][fi]!=NULL;
    }
    if(selector&RCD04_OBSERVE_CCD_INDEX){
        ULONG track=(selector>>21)&127UL,lba=selector&0x1FFFFFUL;
        if(!ctx->Mounted || !ctx->CurrentCcd || !track || track>ctx->CurrentMap.TrackCount ||
           lba>=ctx->CurrentMap.LeadOutLba)return 0xFFFFFFFFUL;
        return RcdCcdIndexRecordsAt((const RCD_DISC_CCD_INDEX*)(ctx->CurrentCcd+1),
                                   ctx->CurrentCcd->IndexCount,track,lba,255);
    }
    /* Logical INDEX00 for current-position reporting, not read mapping. */
    if(ctx->Mounted && selector>=RCD04_OBSERVE_INDEX00 &&
       selector<RCD04_OBSERVE_INDEX00+ctx->CurrentMap.TrackCount){
        ULONG i=selector-RCD04_OBSERVE_INDEX00,start,delta=0;
        const RCD_DISC_TRACK_DESC *t;
        if(ctx->CurrentMdx && ctx->CurrentMdx->Multi){
            const RCD_MDX_MULTI_TRACK *m=&ctx->CurrentMdx->Multi->Disc->Tracks[i];
            ULONG start=RcdMultiLogicalStart(ctx->CurrentMdx->Multi,i);
            return start<m->Index01Lba?start:RCD_DISC_TIME_NONE;
        }
        if(!ctx->CurrentRequest || ctx->CurrentMap.ImageType!=RCD_IMAGE_TYPE_CUE_BIN)
            return RCD_DISC_TIME_NONE;
        t=&(ctx->CurrentRequest->Geometry).Tracks[i];start=t->DiscStartLba;
        if((ctx->CurrentRequest->Geometry).Layout==RCD06_LAYOUT_MDS_ABS)
            return t->Pregap?start:RCD_DISC_TIME_NONE;
        if((ctx->CurrentRequest->Geometry).Layout==RCD06_LAYOUT_NRG_ABS)return t->Index00;
        /* Relative CUE/CCD/MDS: file-relative INDEX00 plus virtual gap. */
        if(t->Index00!=RCD_DISC_TIME_NONE && t->Index00<t->Index01)
            delta=t->Index01-t->Index00;
        if(delta>start || t->Pregap>start-delta)return RCD_DISC_TIME_NONE;
        delta+=t->Pregap;
        return delta?start-delta:RCD_DISC_TIME_NONE;
    }
    /* INDEX01 for TOC only. Existing 0x100 selectors retain their
     * historical storage/address semantics for other commands. */
    if(ctx->Mounted && selector>=RCD04_OBSERVE_TOC_LBA &&
       selector<RCD04_OBSERVE_TOC_LBA+ctx->CurrentMap.TrackCount){
        ULONG i=selector-RCD04_OBSERVE_TOC_LBA;
        if(ctx->CurrentMdx && ctx->CurrentMdx->Multi)
            return ctx->CurrentMdx->Multi->Disc->Tracks[i].Index01Lba;
        if(ctx->CurrentRequest && ctx->CurrentMap.ImageType==RCD_IMAGE_TYPE_CUE_BIN){
            const RCD_DISC_TRACK_DESC *t=&(ctx->CurrentRequest->Geometry).Tracks[i];
            return RcdTocIndex01Lba(t->DiscStartLba,t->Pregap,
                                  (ctx->CurrentRequest->Geometry).Layout==RCD06_LAYOUT_MDS_ABS);
        }
        return 0;
    }
    if(ctx->Mounted && ctx->CurrentMdx && ctx->CurrentMdx->Multi){
        ULONG base=selector&0xFFFFFF00UL,i=selector&255UL;
        RCD_DISC_TRACK_DESC t;
        if(i<ctx->CurrentMap.TrackCount && (base==0x100 || base==0x200 || base==0x300)){
            Rcd06MdxTrack(ctx->CurrentMdx->Multi,i,&t);
            return base==0x100?t.DiscStartLba:base==0x200?t.Flags:t.Mode;
        }
    }
    if(ctx->Mounted && selector>=0x100 && selector<0x100+ctx->CurrentMap.TrackCount)
        return ctx->CurrentMap.ImageType==RCD_IMAGE_TYPE_CUE_BIN?
            (ctx->CurrentRequest->Geometry).Tracks[selector-0x100].DiscStartLba:0;
    if(ctx->Mounted && selector>=0x200 && selector<0x200+ctx->CurrentMap.TrackCount)
        return ctx->CurrentMap.ImageType==RCD_IMAGE_TYPE_CUE_BIN?
            (ctx->CurrentRequest->Geometry).Tracks[selector-0x200].Flags:ctx->CurrentMap.Track.Flags;
    if(ctx->Mounted && selector>=0x300 && selector<0x300+ctx->CurrentMap.TrackCount)
        return ctx->CurrentMap.ImageType==RCD_IMAGE_TYPE_CUE_BIN?
            (ctx->CurrentRequest->Geometry).Tracks[selector-0x300].Mode:ctx->CurrentMap.Track.Mode;
    return 0xFFFFFFFFUL;
}
/* Q counters belong to the existing Gate, never to the worker or a
 * second spinlock. Record is called by the miniport while it owns Gate.
 * Snapshot/clear acquire the same lease at PASSIVE_LEVEL. */
#if !RCD_RELEASE_BUILD
static VOID QSync(PRCD04_SLOT ctx)
{
    if(ctx->QStats.Version!=RCD_Q_STATUS_VERSION || ctx->QGeneration!=ctx->Generation){
        RtlZeroMemory(&ctx->QStats,sizeof(ctx->QStats));
        ctx->QStats.Version=RCD_Q_STATUS_VERSION;ctx->QStats.Target=ctx->Target;
        ctx->QGeneration=ctx->Generation;
    }
}
static ULONG QHasMediaSub(PRCD04_SLOT ctx)
{
    ULONG i,lba;
    if(!ctx->Mounted)return 0;
    for(i=0;i<ctx->CurrentMap.TrackCount;++i){
        lba=SlotObserve(ctx,RCD04_OBSERVE_TOC_LBA+i);
        if(lba<=RCD04_OBSERVE_SUB_LBA_MASK &&
           SlotObserve(ctx,RCD04_OBSERVE_SUB_AT|lba))return 1;
    }
    return 0;
}
#endif

static VOID SlotQRecord(PRCD04_SLOT ctx,ULONG kind,ULONG lba,ULONG status,int result,const UCHAR *reply)
{
#if !RCD_RELEASE_BUILD
    if(!ctx->Gate)return;
    QSync(ctx);
    if(kind==1){++ctx->QStats.PositionRequests;return;}
    ctx->QStats.LastLba=lba;
    if(reply){ctx->QStats.LastTrack=reply[6];ctx->QStats.LastIndex=reply[7];}
    if(kind==0){
        ++ctx->QStats.PositionRequests;++ctx->QStats.CcdFallbacks;
        ctx->QStats.LastSource=RCD_Q_SOURCE_CCD;
    }else if(kind==2){
        ++ctx->QStats.SubReadAttempts;
        if(status){
            ++ctx->QStats.SubReadFailures;ctx->QStats.LastSource=RCD_Q_SOURCE_NONE;
        }else if(result==RCD_SUB_Q_VALID){
            ++ctx->QStats.ValidQ;ctx->QStats.LastSource=RCD_Q_SOURCE_SUB;
        }else{
            ++ctx->QStats.CcdFallbacks;ctx->QStats.LastSource=RCD_Q_SOURCE_CCD;
            if(result==RCD_SUB_Q_BAD_CRC)++ctx->QStats.CrcErrors;
            else if(result==RCD_SUB_Q_BAD_TIME)++ctx->QStats.PositionErrors;
            else ++ctx->QStats.OtherQErrors;
        }
    }
#else
    (void)kind;(void)lba;(void)status;(void)result;(void)reply;
#endif
}

static ULONG SlotQControl(PRCD04_SLOT ctx,ULONG code,RCD_Q_STATUS *q)
{
#if !RCD_RELEASE_BUILD
    if(!q || q->Target!=ctx->Target || q->Version!=RCD_Q_STATUS_VERSION ||
       (code!=IOCTL_RCD_Q_STATUS && code!=IOCTL_RCD_Q_CLEAR))
        return STATUS_INVALID_PARAMETER;
    if(!SlotAcquire(ctx))return STATUS_DEVICE_BUSY;
    if(ctx->Mail.State==RCD04_REQUESTED){
        SlotRelease(ctx);return STATUS_DEVICE_BUSY;
    }
    QSync(ctx);
    if(code==IOCTL_RCD_Q_CLEAR){
        RtlZeroMemory(&ctx->QStats,sizeof(ctx->QStats));
        ctx->QStats.Version=RCD_Q_STATUS_VERSION;ctx->QStats.Target=ctx->Target;
    }else{
        ctx->QStats.CcdMounted=SlotObserve(ctx,RCD04_OBSERVE_IS_CCD)!=0;
        ctx->QStats.SubPresent=QHasMediaSub(ctx);
        RtlCopyMemory(q,&ctx->QStats,sizeof(*q));
    }
    SlotRelease(ctx);return STATUS_SUCCESS;
#else
    (void)code;(void)q;return STATUS_INVALID_DEVICE_REQUEST;
#endif
}

static ULONG SlotSubmit(PRCD04_SLOT ctx)
{
    if(!ctx->Started || !ctx->Gate || KeGetCurrentIrql()>DISPATCH_LEVEL ||
       ctx->Mail.Abi!=RCD04_MAIL_ABI || ctx->Mail.State!=RCD04_FREE){
        ++ctx->Rejected;return 0;
    }
    if(ctx->DpmUnit.DpmEnabled && DpmReadBlocks(ctx->Mail.Operation,ctx->Mail.Length))
        ctx->DpmRequestMs=RcdDpmGetTimeMs();
    ++ctx->Signals;
    Rcd04Publish(&ctx->Mail.State,RCD04_REQUESTED);
    KeSetEvent(&ctx->RequestEvent,0,FALSE);
    return 1;
}
/* Lock order is Gate -> AudioLock. Poll/report and cleanup take only
 * AudioLock, never a read lease. Owner is an opaque FILE_OBJECT identity,
 * cleared at CLEANUP, never dereferenced or exported. */
static VOID AudioMediaChanged(PRCD04_SLOT ctx)
{
    KIRQL irql;
    KeAcquireSpinLock(&ctx->AudioLock,&irql);
    RcdAudioMessageReset(&ctx->Audio);ctx->Audio.Target=ctx->Target;
    ctx->Audio.Version=RCD_AUDIO_BRIDGE_VERSION;ctx->Audio.Target=ctx->Target;
    ctx->Audio.MediaPresent=ctx->Mounted;
    KeReleaseSpinLock(&ctx->AudioLock,irql);
}
static BOOLEAN AudioArea(PRCD04_SLOT ctx,ULONG start,ULONG end)
{
    ULONG i,limit;
    if(!ctx->Mounted || start>=end || end>ctx->CurrentMap.LeadOutLba)return FALSE;
    if(ctx->CurrentMdx && ctx->CurrentMdx->Multi){
        const RCD_MDX_MULTI_DISC *d=ctx->CurrentMdx->Multi->Disc;
        BOOLEAN found=FALSE;
        if(ctx->CurrentMdx->Multi->AudioMap.Disc)return TRUE;
        for(i=0;i<d->TrackCount;++i){
            const RCD_MDX_MULTI_TRACK *t=&d->Tracks[i];
            limit=i+1<d->TrackCount?d->Tracks[i+1].Index01Lba:d->LeadOutLba;
            if(start<limit && end>t->Index01Lba && !t->Audio)return FALSE;
            if(t->Audio && start>=t->Index01Lba && start<limit)found=TRUE;
        }
        return found;
    }
    if(ctx->CurrentMap.ImageType!=RCD_IMAGE_TYPE_CUE_BIN)return FALSE;
    for(i=0;i<(ctx->CurrentRequest->Geometry).TrackCount;++i){
        limit=i+1<(ctx->CurrentRequest->Geometry).TrackCount?(ctx->CurrentRequest->Geometry).Tracks[i+1].DiscStartLba:(ctx->CurrentRequest->Geometry).LeadOutLba;
        if(start<limit && end>(ctx->CurrentRequest->Geometry).Tracks[i].DiscStartLba &&
           !((ctx->CurrentRequest->Geometry).Tracks[i].Flags&RCD_TRACK_FLAG_AUDIO))return FALSE;
    }
    return start>=(ctx->CurrentRequest->Geometry).Tracks[0].DiscStartLba;
}
/* SCSI caller holds Gate; cannot open, wait or allocate here. */
static ULONG SlotAudioScsi(PRCD04_SLOT ctx,ULONG command,ULONG start,ULONG end,RCD_AUDIO_MESSAGE *message)
{
    KIRQL irql;
    ULONG ok=1;
    BOOLEAN detailed=(command==RCD06_AUDIO_PLAY_RESULT);
    if(detailed)command=RCD_AUDIO_CMD_PLAY;
    if(!ctx->Started || !ctx->Gate)return detailed?RCD06_AUDIO_NOT_READY:0;
    if(command==RCD_AUDIO_CMD_PLAY && !AudioArea(ctx,start,end))return 0;
    KeAcquireSpinLock(&ctx->AudioLock,&irql);
    if(command==RCD06_AUDIO_SNAPSHOT){
        if(message)RtlCopyMemory(message,&ctx->Audio,sizeof(ctx->Audio));
        else ok=0;
    }else if(command==RCD06_AUDIO_PORTS && message){
        UCHAR page[16];ULONG i;
        for(i=0;i<4;++i){page[8+2*i]=message->AudioChannel[i];page[9+2*i]=message->AudioVolume[i];}
        RcdAudioMessagePorts(&ctx->Audio,page);
    }else if(command>=RCD_AUDIO_CMD_PLAY && command<=RCD_AUDIO_CMD_STOP){
        if(!ctx->AudioOwner)ok=detailed?RCD06_AUDIO_NOT_READY:0;
        else{
            RcdAudioMessageCommand(&ctx->Audio,command,start,end);
        }
    }else ok=0;
    KeReleaseSpinLock(&ctx->AudioLock,irql);
    return ok;
}
static ULONG SlotAudioControl(PRCD04_SLOT ctx,ULONG code,PVOID owner,RCD_AUDIO_MESSAGE *message)
{
    KIRQL irql;
    NTSTATUS st=STATUS_SUCCESS;
    if(!ctx->Started)return STATUS_DEVICE_NOT_READY;
    KeAcquireSpinLock(&ctx->AudioLock,&irql);
    if(code==0){ /* CLEANUP */
        if(ctx->AudioOwner==owner){ctx->AudioOwner=NULL;RcdAudioMessageReset(&ctx->Audio);ctx->Audio.Target=ctx->Target;}
    }else if(!message || message->Version!=RCD_AUDIO_BRIDGE_VERSION ||
             message->Target!=ctx->Target || !owner)st=STATUS_INVALID_PARAMETER;
    else if(code==IOCTL_RCD_AUDIO_REGISTER){
        if(ctx->AudioOwner && ctx->AudioOwner!=owner)st=STATUS_DEVICE_BUSY;
        else if(!ctx->AudioOwner){ctx->AudioOwner=owner;RcdAudioMessageReset(&ctx->Audio);ctx->Audio.Target=ctx->Target;}
    }else if(ctx->AudioOwner!=owner)st=STATUS_ACCESS_DENIED;
    else if(code==IOCTL_RCD_AUDIO_POLL)
        RtlCopyMemory(message,&ctx->Audio,sizeof(ctx->Audio));
    else if(code==IOCTL_RCD_AUDIO_REPORT)
        RcdAudioMessageReport(&ctx->Audio,message);
    else st=STATUS_INVALID_DEVICE_REQUEST;
    KeReleaseSpinLock(&ctx->AudioLock,irql);
    return (ULONG)st;
}
static ULONG SlotAudioMap(PRCD04_SLOT ctx,PVOID owner,const RCD_AUDIO_MESSAGE *message,PVOID out)
{
    RCD06_CUE_REQUEST *r=(RCD06_CUE_REQUEST*)out;
    KIRQL irql;
    BOOLEAN valid;
    ULONG seq,start,end;
    if(!message || !out || message->Version!=RCD_AUDIO_BRIDGE_VERSION ||
       message->Target!=ctx->Target || !owner)return STATUS_INVALID_PARAMETER;
    seq=message->Sequence;start=message->StartLba;end=message->EndLba;
    if(!SlotAcquire(ctx))return STATUS_DEVICE_BUSY;
    /* Check the requested PLAY while both the geometry and audio state
     * are stable. A new command/media invalidates this snapshot. */
    KeAcquireSpinLock(&ctx->AudioLock,&irql);
    valid=ctx->AudioOwner==owner && ctx->Audio.Sequence==seq &&
          ctx->Audio.Command==RCD_AUDIO_CMD_PLAY && ctx->Audio.StartLba==start &&
          ctx->Audio.EndLba==end && AudioArea(ctx,start,end);
    KeReleaseSpinLock(&ctx->AudioLock,irql);
    if(valid){
        RtlZeroMemory(r,sizeof(*r));
        if(ctx->CurrentMdx && ctx->CurrentMdx->Multi){
            ULONG i;
            const RCD_MDX_MULTI_DISC *d=ctx->CurrentMdx->Multi->Disc;
            r->Abi=RCD06_CUE_ABI;r->TotalBytes=sizeof(*r);
            r->Geometry.Layout=RCD06_AUDIO_MDX_MULTI;
            r->Geometry.LeadOutLba=d->LeadOutLba;
            r->Geometry.TrackCount=d->TrackCount;
            RtlCopyMemory(r->DescriptorPath,ctx->CurrentPath,sizeof(ctx->CurrentPath));
            for(i=0;i<d->TrackCount;++i)
                Rcd06MdxTrack(ctx->CurrentMdx->Multi,i,&r->Geometry.Tracks[i]);
        }else RtlCopyMemory(r,ctx->CurrentRequest,RCD06_CUE_USED_BYTES((ctx->CurrentRequest->Geometry).FileCount));
    }
    SlotRelease(ctx);
    return valid?STATUS_SUCCESS:STATUS_INVALID_PARAMETER;
}
static NTSTATUS ReadExact(HANDLE file,ULONG byteOffset,ULONG bytes,
                          PVOID buffer,PULONG actual)
{
    IO_STATUS_BLOCK ios;
    LARGE_INTEGER off;
    NTSTATUS st;
    off.LowPart=byteOffset;off.HighPart=0;
    ios.Information=0;
    st=ZwReadFile(file,NULL,NULL,NULL,&ios,buffer,bytes,&off,NULL);
    *actual=(ULONG)ios.Information;
    if(st==STATUS_SUCCESS && *actual!=bytes)st=STATUS_END_OF_FILE;
    return st;
}
static NTSTATUS ReadAt(PRCD04_SLOT ctx,HANDLE file,ULONG byteOffset,ULONG bytes)
{
    ULONG actual;
    NTSTATUS st=ReadExact(file,byteOffset,bytes,(PVOID)ctx->Mail.Data,&actual);
    ctx->Mail.Bytes=actual;
    return st;
}
static ULONG Le32(volatile UCHAR *p);
/* Set only by confirmed DATA integrity failures. Host I/O errors must
 * never call this helper, even if ZwReadFile itself returns CRC_ERROR. */
static NTSTATUS ReadMediumError(PRCD04_SLOT ctx,ULONG lba)
{
    ctx->Mail.Bytes=0;
    ctx->Mail.FailureKind=RCD08_FAILURE_MEDIUM;
    ctx->Mail.FailureLba=lba;
    return (NTSTATUS)RCD08_MEDIA_STATUS;
}

#include "../../FORMATS/MDX_RUNTIME.H"

/* An explicit list is authoritative, like the Win9x policy.
 * No list means ordinary recorded-sector integrity verification. */
static int CheckRecordedIntegrity(const RCD06_MULTI_GEOMETRY *cue,
                                   const RCD06_MDS_META *mds)
{
    return cue && (!mds || !mds->ErrorCount);
}
static int MdsBadSpan(const RCD06_MDS_META *mds,ULONG lba,ULONG count,ULONG *failed)
{
    return mds && RcdMdsFirstBadLba((const ULONG*)(mds+1),mds->ErrorCount,
                                    lba,count,failed);
}
/* Geometry already validated. Only used for a cooked 2144-byte MDS span. */
static const RCD_DISC_TRACK_DESC *MdsTrackAt(const RCD06_MULTI_GEOMETRY *g,
                                            ULONG lba)
{
    ULONG i,end;
    for(i=0;i<g->TrackCount;++i){
        end=i+1<g->TrackCount?g->Tracks[i+1].DiscStartLba:g->LeadOutLba;
        if(lba>=g->Tracks[i].DiscStartLba && lba<end)return &g->Tracks[i];
    }
    return NULL;
}

/* Cooked data contract stays 2048 bytes per logical block.
 * Keep structural admission unchanged; check EDC only for DATA reads.
 * Mount PVD probing uses the existing structural-only path. */
static NTSTATUS ReadCooked(PRCD04_SLOT ctx,HANDLE *files,const RCD_ISO_DISC_MAP *map,
                           const RCD06_MULTI_GEOMETRY *cue,ULONG lba,ULONG bytes,
                           int checkIntegrity,const RCD06_MDS_META *mds)
{
    ULONG off,blocks,batch,i,j,actual,done=0,available,stride,mode,payload,fi,failed;
    const RCD_DISC_TRACK_DESC *markerTrack;
    HANDLE file;
    NTSTATUS st;
    UCHAR *p;
    ctx->Mail.Bytes=0;
    if(map->ImageType==RCD_IMAGE_TYPE_ISO){
        if(!RcdIsoReadSpan(map,lba,bytes,RCD04_BYTES,&off))
            return STATUS_INVALID_PARAMETER;
        return ReadAt(ctx,files[0],off,bytes);
    }
    if(!cue || map->ImageType!=RCD_IMAGE_TYPE_CUE_BIN || !bytes ||
       bytes>RCD04_BYTES || (bytes&2047UL))return STATUS_INVALID_PARAMETER;
    blocks=bytes>>11;
    if(lba>=map->LeadOutLba || blocks>map->LeadOutLba-lba)
        return STATUS_INVALID_PARAMETER;
    while(blocks){
        if(!Rcd06MultiDataSpan(cue,lba,&off,&available,&stride,&mode,&fi))
            return STATUS_INVALID_PARAMETER;
        file=files[fi];if(!file)return STATUS_INVALID_HANDLE;
        batch=blocks<available?blocks:available;
        if(MdsBadSpan(mds,lba,batch,&failed))return ReadMediumError(ctx,failed);
        if(stride==2048){
            st=ReadExact(file,off,batch*2048UL,(PVOID)(ctx->Mail.Data+done),&actual);
            if(st!=STATUS_SUCCESS)return st;
            done+=batch*2048UL;
        }else{
            if(batch>RCD06_RAW_BATCH)batch=RCD06_RAW_BATCH;
            st=ReadExact(file,off,batch*stride,ctx->RawBatch,&actual);
            if(st!=STATUS_SUCCESS)return st;
            markerTrack=mds && stride==2144UL?MdsTrackAt(cue,lba):NULL;
            for(i=0;i<batch;++i){
                p=ctx->RawBatch+i*stride;
                if(markerTrack && RcdSectorErrorMdsV2CookedVersion(
                          mds->SourceVersion,markerTrack,p))
                    return ReadMediumError(ctx,lba+i);
                if(mode==RCD_TRACK_MODE_MODE1_2048)continue;
                if(p[0] || p[11])return STATUS_INVALID_PARAMETER;
                for(j=1;j<11;++j)if(p[j]!=0xFF)return STATUS_INVALID_PARAMETER;
                if(mode==RCD_TRACK_MODE_MODE2_2352){
                    int form=RcdXaHeaderForm(p);
                    if(!form)return STATUS_INVALID_PARAMETER;
                    if(form==2)return STATUS_NOT_SUPPORTED;
                }else if(mode!=RCD_TRACK_MODE_MODE1_2352 || p[15]!=1)
                    return STATUS_INVALID_PARAMETER;
                if(checkIntegrity && (stride==2352UL || stride==2448UL) &&
                   RcdSectorErrorRejectRaw(RcdSectorErrorRawIntegrity(NULL,p,
                       mode==RCD_TRACK_MODE_MODE2_2352,0),0))
                    return ReadMediumError(ctx,lba+i);
            }
            payload=mode==RCD_TRACK_MODE_MODE1_2048?0:
                    mode==RCD_TRACK_MODE_MODE2_2352?24:16;
            for(i=0;i<batch;++i){
                RtlCopyMemory((PVOID)(ctx->Mail.Data+done),ctx->RawBatch+i*stride+payload,2048);
                done+=2048;
            }
        }
        lba+=batch;blocks-=batch;
    }
    ctx->Mail.Bytes=done;
    return STATUS_SUCCESS;
}
static BOOLEAN SameBytes(const UCHAR *a,const UCHAR *b,ULONG n)
{
    ULONG i;
    for(i=0;i<n;++i)if(a[i]!=b[i])return FALSE;
    return TRUE;
}
static BOOLEAN SameCue(PRCD04_SLOT ctx,const RCD06_CUE_REQUEST *a,const RCD06_CUE_REQUEST *b)
{
    const RCD06_MULTI_GEOMETRY *x=&a->Geometry,*y=&b->Geometry;
    UNICODE_STRING p,q;
    ULONG i;
    if((ctx->CurrentMds==NULL)!=(ctx->PendingMds==NULL))return FALSE;
    if(ctx->CurrentMds && (Rcd06MdsStoredBytes(ctx->CurrentMds)!=Rcd06MdsStoredBytes(ctx->PendingMds) ||
       !SameBytes((const UCHAR*)ctx->CurrentMds,(const UCHAR*)ctx->PendingMds,
                  Rcd06MdsStoredBytes(ctx->CurrentMds))))return FALSE;
    if((ctx->CurrentCcd==NULL)!=(ctx->PendingCcd==NULL))return FALSE;
    if(ctx->CurrentCcd && (ctx->CurrentCcd->IndexCount!=ctx->PendingCcd->IndexCount ||
       !SameBytes((const UCHAR*)ctx->CurrentCcd,(const UCHAR*)ctx->PendingCcd,
                  RCD06_CCD_META_BYTES(ctx->CurrentCcd->IndexCount))))return FALSE;
    if(x->LeadOutLba!=y->LeadOutLba || x->FileCount!=y->FileCount ||
       x->TrackCount!=y->TrackCount || x->Layout!=y->Layout ||
       !SameBytes((const UCHAR*)x->Offsets,(const UCHAR*)y->Offsets,
                  x->TrackCount*sizeof(RCD_DISC_NRG_OFFSET)) ||
       !SameBytes((const UCHAR*)x->Files,(const UCHAR*)y->Files,
                  x->FileCount*sizeof(RCD06_FILE_GEOMETRY)) ||
       !SameBytes((const UCHAR*)x->Tracks,(const UCHAR*)y->Tracks,
                  x->TrackCount*sizeof(RCD_DISC_TRACK_DESC)))return FALSE;
    for(i=0;i<x->FileCount;++i){
        RtlInitUnicodeString(&p,(PWSTR)a->BackingPath[i]);
        RtlInitUnicodeString(&q,(PWSTR)b->BackingPath[i]);
        if(!RtlEqualUnicodeString(&p,&q,TRUE))return FALSE;
    }
    return TRUE;
}
/* Only administrator-selected absolute local drive paths. Resolve the
 * drive symlink before file open to reject CD-ROM, network and SUBST.
 * NT4 local fixed disks normally map to \Device\HarddiskN\PartitionN.
 * Do not send a filesystem request to our own virtual CD-ROM. */
static BOOLEAN Prefix(PCWSTR s,ULONG n,PCWSTR prefix)
{
    ULONG i;
    for(i=0;prefix[i];++i){
        if(i>=n || RtlUpcaseUnicodeChar(s[i])!=RtlUpcaseUnicodeChar(prefix[i]))return FALSE;
    }
    return TRUE;
}
static NTSTATUS LocalNativePath(PWSTR path,PWSTR native)
{
    WCHAR link[] = L"\\DosDevices\\C:";
    WCHAR target[260];
    UNICODE_STRING name,dest;
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    NTSTATUS st;
    ULONG i,n,j;
    WCHAR drive=path[0];
    if(drive>='a' && drive<='z')drive-=32;
    if(drive<'A' || drive>'Z' || path[1]!=':' || path[2]!='\\' || !path[3])
        return STATUS_INVALID_PARAMETER;
    for(n=3;n<RCD04_PATH_CHARS && path[n];++n){
        if(path[n]==':' || path[n]=='/' || path[n]<32 || path[n]=='*' || path[n]=='?')
            return STATUS_INVALID_PARAMETER;
    }
    if(n==RCD04_PATH_CHARS)return STATUS_INVALID_PARAMETER;
    link[12]=drive;
    RtlInitUnicodeString(&name,link);
    InitializeObjectAttributes(&oa,&name,OBJ_CASE_INSENSITIVE,NULL,NULL);
    st=ZwOpenSymbolicLinkObject(&h,SYMBOLIC_LINK_QUERY,&oa);
    if(st!=STATUS_SUCCESS)return st;
    dest.Buffer=target;dest.Length=0;dest.MaximumLength=sizeof(target);
    st=ZwQuerySymbolicLinkObject(h,&dest,NULL);
    ZwClose(h);
    if(st!=STATUS_SUCCESS)return st;
    j=dest.Length/sizeof(WCHAR);
    if(!Prefix(target,j,L"\\Device\\Harddisk"))return STATUS_INVALID_PARAMETER;
    /* Use the resolved target directly: do not reopen through the drive
       symlink after checking it. Restrict exact disk/partition syntax. */
    i=16; /* length of \Device\Harddisk */
    if(Prefix(target,j,L"\\Device\\HarddiskVolume"))i=22;
    else {
        ULONG start=i;
        while(i<j && target[i]>='0' && target[i]<='9')++i;
        if(i==start || !Prefix(target+i,j-i,L"\\Partition"))return STATUS_INVALID_PARAMETER;
        i+=10;
    }
    if(i>=j)return STATUS_INVALID_PARAMETER;
    while(i<j && target[i]>='0' && target[i]<='9')++i;
    if(i!=j || j+n-1>=520)return STATUS_INVALID_PARAMETER;
    for(i=0;i<j;++i)native[i]=target[i];
    for(i=2;i<=n;++i)native[j+i-2]=path[i];
    return STATUS_SUCCESS;
}
static ULONG Le32(volatile UCHAR *p)
{
    return (ULONG)p[0]|((ULONG)p[1]<<8)|((ULONG)p[2]<<16)|((ULONG)p[3]<<24);
}
static ULONG Be32(volatile UCHAR *p)
{
    return ((ULONG)p[0]<<24)|((ULONG)p[1]<<16)|((ULONG)p[2]<<8)|p[3];
}
/* Failed closes stay in their bank for retry, never in a stale map. */
static NTSTATUS CloseBank(PRCD04_SLOT ctx,ULONG bank)
{
    ULONG i;
    NTSTATUS st,first=STATUS_SUCCESS;
    for(i=0;i<RCD_DISC_MAP_MAX_FILES;++i){
        if(!ctx->Images[bank][i])continue;
        st=ZwClose(ctx->Images[bank][i]);
        if(st==STATUS_SUCCESS)ctx->Images[bank][i]=NULL;
        else if(first==STATUS_SUCCESS)first=st;
    }
    if(ctx->SubFiles[bank]){
        st=ZwClose(ctx->SubFiles[bank]);
        if(st==STATUS_SUCCESS)ctx->SubFiles[bank]=NULL;
        else if(first==STATUS_SUCCESS)first=st;
    }
    return first;
}
static NTSTATUS OpenBacking(PWSTR path,HANDLE *handle,FILE_STANDARD_INFORMATION *info)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK ios;
    WCHAR native[520];
    NTSTATUS st;
    HANDLE h=NULL;
    st=LocalNativePath(path,native);
    if(st!=STATUS_SUCCESS)return st;
    RtlInitUnicodeString(&name,native);
    InitializeObjectAttributes(&oa,&name,OBJ_CASE_INSENSITIVE,NULL,NULL);
    st=ZwCreateFile(&h,FILE_READ_DATA|FILE_READ_ATTRIBUTES|SYNCHRONIZE,
        &oa,&ios,NULL,FILE_ATTRIBUTE_NORMAL,FILE_SHARE_READ,FILE_OPEN,
        FILE_NON_DIRECTORY_FILE|FILE_SYNCHRONOUS_IO_NONALERT,NULL,0);
    if(st!=STATUS_SUCCESS)return st;
    *handle=h;
    st=ZwQueryInformationFile(h,&ios,info,sizeof(*info),FileStandardInformation);
    if(st==STATUS_SUCCESS && info->Directory)st=STATUS_INVALID_PARAMETER;
    return st;
}
/* Recheck the payload/directory boundary on the held NRG handle.
 * The user-mode parser validated the complete catalog. No reparse here. */
static NTSTATUS CheckNrgBacking(HANDLE file,ULONG bytes,ULONG payload)
{
    UCHAR tail[12];
    ULONG actual,format,dir,footer;
    NTSTATUS st;
    if(bytes<12 || bytes>0x7FFFFFFFUL)return STATUS_INVALID_PARAMETER;
    st=ReadExact(file,bytes-12,12,tail,&actual);
    if(st!=STATUS_SUCCESS)return st;
    if(RcdNrgFooter(tail,bytes,&format,&dir,&footer)!=1 || dir!=payload)
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}
static NTSTATUS Mount(PRCD04_SLOT ctx,BOOLEAN cue,ULONG mdx)
{
    UNICODE_STRING oldName,newName;
    FILE_STANDARD_INFORMATION info;
    NTSTATUS st;
    ULONG i,count,pvdCount=0,lba,dataEnd,off,stride,mode,fi,files,stage,old;
    ULONG isoExtent;
    RCD_ISO_DISC_MAP candidate;
    RCD06_CUE_REQUEST *next=NULL,*previous;
    RCD06_CCD_META *nextCcd=NULL,*previousCcd;
    ULONG ccdBytes,mdsBytes;
    RCD06_MDS_META *nextMds=NULL,*previousMds;
    RCD06_MDX_RUNTIME *nextMdx=NULL,*previousMdx;
    const RCD06_MULTI_GEOMETRY *g=NULL;
    BOOLEAN found=FALSE,wasMounted;
    WCHAR native[520];
    RtlInitUnicodeString(&newName,(PWSTR)ctx->Mail.Path);
    RtlInitUnicodeString(&oldName,ctx->CurrentPath);
    stage=ctx->ActiveBank^1;old=ctx->ActiveBank;
    st=CloseBank(ctx,stage);
    if(st!=STATUS_SUCCESS)return st;
    if(!ctx->Mounted){
        st=CloseBank(ctx,old);
        if(st!=STATUS_SUCCESS)return st;
    }
    if(mdx){
        files=1;
        st=mdx==2?Rcd06MdxMultiNew(ctx->PendingMdxMulti,ctx->PendingMdxBytes,&nextMdx):
                  Rcd06MdxNew(ctx->PendingMdx,ctx->PendingMdxBytes,&nextMdx);
        if(st!=STATUS_SUCCESS)return st;
    }else if(cue){
        st=LocalNativePath((PWSTR)ctx->Mail.Path,native);
        if(st!=STATUS_SUCCESS)return st;
        if(ctx->Mounted && ctx->CurrentRequest &&
           RtlEqualUnicodeString(&oldName,&newName,TRUE) &&
           SameCue(ctx,ctx->CurrentRequest,ctx->PendingCue))return STATUS_SUCCESS;
        files=ctx->PendingCue->Geometry.FileCount;
        next=(RCD06_CUE_REQUEST*)ExAllocatePool(NonPagedPool,RCD06_CUE_USED_BYTES(files));
        if(!next)return STATUS_INSUFFICIENT_RESOURCES;
        RtlCopyMemory(next,ctx->PendingCue,RCD06_CUE_USED_BYTES(files));
        g=&next->Geometry;
        if(ctx->PendingCcd){
            ccdBytes=RCD06_CCD_META_BYTES(ctx->PendingCcd->IndexCount);
            nextCcd=(RCD06_CCD_META*)ExAllocatePool(NonPagedPool,ccdBytes);
            if(!nextCcd){st=STATUS_INSUFFICIENT_RESOURCES;goto failed;}
            RtlCopyMemory(nextCcd,ctx->PendingCcd,ccdBytes);
        }
        if(ctx->PendingMds){
            mdsBytes=Rcd06MdsStoredBytes(ctx->PendingMds);
            nextMds=(RCD06_MDS_META*)ExAllocatePool(NonPagedPool,mdsBytes);
            if(!nextMds){st=STATUS_INSUFFICIENT_RESOURCES;goto failed;}
            RtlCopyMemory(nextMds,ctx->PendingMds,mdsBytes);
        }
    }else{
        if(ctx->Mounted && ctx->CurrentMap.ImageType==RCD_IMAGE_TYPE_ISO &&
           RtlEqualUnicodeString(&oldName,&newName,TRUE))return STATUS_SUCCESS;
        files=1;
    }
    for(i=0;i<files;++i){
        st=OpenBacking(cue?next->BackingPath[i]:(PWSTR)ctx->Mail.Path,
                       &ctx->Images[stage][i],&info);
        if(st!=STATUS_SUCCESS)goto failed;
        if(cue){
            if(info.EndOfFile.HighPart){st=STATUS_INVALID_PARAMETER;goto failed;}
            if(g->Layout==RCD06_LAYOUT_NRG_ABS){
                st=CheckNrgBacking(ctx->Images[stage][i],info.EndOfFile.LowPart,
                                   g->Files[i].FileBytes);
                if(st!=STATUS_SUCCESS)goto failed;
            }else if(info.EndOfFile.LowPart!=g->Files[i].FileBytes){
                st=STATUS_INVALID_PARAMETER;goto failed;
            }
        }
    }
    if(nextCcd && nextCcd->SubPath[0]){
        st=OpenBacking(nextCcd->SubPath,&ctx->SubFiles[stage],&info);
        if(st!=STATUS_SUCCESS)goto failed;
        if(info.EndOfFile.HighPart || info.EndOfFile.LowPart!=nextCcd->SubBytes){
            st=STATUS_INVALID_PARAMETER;goto failed;
        }
    }
    if(mdx==2){
        const RCD_MDX_MULTI_DISC *d=nextMdx->Multi->Disc;
        st=Rcd06MdxCheckFile(nextMdx,ctx->Images[stage][0],&info);
        if(st!=STATUS_SUCCESS)goto failed;
        RtlZeroMemory(&candidate,sizeof(candidate));
        candidate.ImageType=RCD_IMAGE_TYPE_MDX_MULTI;
        candidate.FileCount=1;candidate.TrackCount=d->TrackCount;
        candidate.LeadOutLba=d->LeadOutLba;
        candidate.File.SizeLow=d->ImageBytes;
        Rcd06MdxTrack(nextMdx->Multi,0,&candidate.Track);
        if(nextMdx->Multi->AudioMap.Disc){
            if(RcdMultiCheckAudio(nextMdx->Multi,ctx->Images[stage][0])!=RCD_MDX_OK){
                st=STATUS_INVALID_PARAMETER;goto failed;
            }
            found=TRUE; /* no ISO PVD for pure Audio CD */
        }
        candidate.File.SectorSize=candidate.Track.SectorSize;
        candidate.File.FrameCount=d->Tracks[0].Image.SectorCount;
    }else if(mdx){
        st=Rcd06MdxCheckFile(nextMdx,ctx->Images[stage][0],&info);
        if(st!=STATUS_SUCCESS)goto failed;
        RtlZeroMemory(&candidate,sizeof(candidate));
        candidate.ImageType=RCD_IMAGE_TYPE_MDX;
        candidate.FileCount=candidate.TrackCount=1;
        candidate.LeadOutLba=nextMdx->Image.SectorCount;
        candidate.File.SizeLow=nextMdx->Image.ImageBytes;
        candidate.File.FrameCount=candidate.LeadOutLba;
        candidate.File.SectorSize=nextMdx->Image.RawSectorBytes;
        candidate.Track.Number=1;
        candidate.Track.Mode=nextMdx->Image.PayloadOffset?
            RCD_TRACK_MODE_MODE2_2352:RCD_TRACK_MODE_MODE1_2048;
        candidate.Track.Flags=RCD_TRACK_FLAG_DATA;
        if(nextMdx->Image.RawSectorBytes==2144U)
            candidate.Track.Flags|=RCD_TRACK_FLAG_SUBCHANNEL;
        candidate.Track.Index00=RCD_DISC_TIME_NONE;
        candidate.Track.SectorSize=candidate.File.SectorSize;
        candidate.Track.PayloadOffset=nextMdx->Image.PayloadOffset;
        candidate.Track.PayloadSize=2048;
    }else if(cue){
        RtlZeroMemory(&candidate,sizeof(candidate));
        candidate.ImageType=RCD_IMAGE_TYPE_CUE_BIN;
        candidate.FileCount=g->FileCount;candidate.TrackCount=g->TrackCount;
        candidate.LeadOutLba=g->LeadOutLba;
        candidate.File.SizeLow=g->Files[0].FileBytes;
        candidate.File.SectorSize=g->Files[0].SectorSize;
        candidate.File.FrameCount=g->Files[0].FrameCount;
        RtlCopyMemory(&candidate.Track,&g->Tracks[0],sizeof(candidate.Track));
    }else if(!RcdBuildIsoDiscMap(&candidate,info.EndOfFile.LowPart,
                    (ULONG)info.EndOfFile.HighPart,18,RCD04_MAX_SECTORS)){
        st=STATUS_INVALID_PARAMETER;goto failed;
    }
    count=candidate.LeadOutLba;dataEnd=count;
    if(mdx==2)dataEnd=nextMdx->Multi->Disc->Tracks[0].Image.SectorCount;
    if(cue){
        if(candidate.Track.Mode==RCD_TRACK_MODE_AUDIO)found=TRUE;
        else if(!Rcd06MultiDataSpan(g,0,&off,&dataEnd,&stride,&mode,&fi)){
            st=STATUS_INVALID_PARAMETER;goto failed;
        }
    }
    if(!found){
        for(lba=16;lba<dataEnd && lba<80;++lba){
            st=mdx?Rcd06MdxRead(ctx,nextMdx,ctx->Images[stage][0],lba,2048,0):
                   ReadCooked(ctx,ctx->Images[stage],&candidate,g,lba,2048,0,NULL);
            if(st!=STATUS_SUCCESS)goto failed;
            if(ctx->Mail.Data[1]!='C' || ctx->Mail.Data[2]!='D' || ctx->Mail.Data[3]!='0' ||
               ctx->Mail.Data[4]!='0' || ctx->Mail.Data[5]!='1' || ctx->Mail.Data[6]!=1){
                st=STATUS_INVALID_PARAMETER;goto failed;
            }
            if(ctx->Mail.Data[0]==255)break;
            if(ctx->Mail.Data[0]==1){
                pvdCount=Le32(ctx->Mail.Data+80);
                if(pvdCount<18 || pvdCount!=Be32(ctx->Mail.Data+84) ||
                   (candidate.ImageType==RCD_IMAGE_TYPE_ISO ?
                    (!RcdIsoPvdExtent(pvdCount,candidate.File.SizeLow,&isoExtent) ||
                     isoExtent!=dataEnd) : pvdCount>dataEnd) ||
                   ctx->Mail.Data[128]!=0 || ctx->Mail.Data[129]!=8 ||
                   ctx->Mail.Data[130]!=8 || ctx->Mail.Data[131]!=0){
                    st=STATUS_INVALID_PARAMETER;goto failed;
                }
                found=TRUE;break;
            }
        }
        if(!found){st=STATUS_INVALID_PARAMETER;goto failed;}
    }
    /* Preserve single-handle rollback. Multiple closes are not atomic:
     * commit complete new bank, then retire old handles. */
    wasMounted=(BOOLEAN)ctx->Mounted;
    if(wasMounted && ctx->CurrentMap.FileCount==1 && !ctx->SubFiles[old]){
        st=CloseBank(ctx,old);
        if(st!=STATUS_SUCCESS)goto failed;
    }
    previous=ctx->CurrentRequest;ctx->CurrentRequest=next;ctx->ActiveBank=stage;
    previousCcd=ctx->CurrentCcd;ctx->CurrentCcd=nextCcd;
    previousMds=ctx->CurrentMds;ctx->CurrentMds=nextMds;
    previousMdx=ctx->CurrentMdx;ctx->CurrentMdx=nextMdx;
    RtlCopyMemory(&ctx->CurrentMap,&candidate,sizeof(ctx->CurrentMap));
    ctx->DpmUnit.SectorCount=candidate.LeadOutLba;
    RcdDpmAttachUnit(&ctx->DpmUnit,nextMdx?nextMdx->Dpm:
        nextMds && RCD_DISC_HAS_DPM(nextMds->SourceVersion)?
        (PRCD_DPM_PROFILE)(nextMds+1):NULL,NULL);
    ctx->CurrentDataSectors=candidate.ImageType==RCD_IMAGE_TYPE_ISO?
        candidate.LeadOutLba:pvdCount;
    for(lba=0;lba<RCD04_PATH_CHARS;++lba)ctx->CurrentPath[lba]=ctx->Mail.Path[lba];
    ++ctx->Opens;if(wasMounted)++ctx->Closes;
    ++ctx->Generation;ctx->Mounted=1;AudioMediaChanged(ctx);
    if(previous)ExFreePool(previous);
    if(previousCcd)ExFreePool(previousCcd);
    if(previousMds)ExFreePool(previousMds);
    Rcd06MdxFree(previousMdx);
    if(CloseBank(ctx,old)!=STATUS_SUCCESS)++ctx->Unexpected;
    return STATUS_SUCCESS;
failed:
    if(CloseBank(ctx,stage)!=STATUS_SUCCESS)++ctx->Unexpected;
    if(next)ExFreePool(next);
    if(nextCcd)ExFreePool(nextCcd);
    if(nextMds)ExFreePool(nextMds);
    Rcd06MdxFree(nextMdx);
    return st;
}
static NTSTATUS Unmount(PRCD04_SLOT ctx)
{
    NTSTATUS st,retired;
    ULONG old=ctx->ActiveBank;
    if(!ctx->Mounted){
        st=CloseBank(ctx,old);retired=CloseBank(ctx,old^1);
        return st==STATUS_SUCCESS?retired:st;
    }
    if(ctx->CurrentMap.FileCount==1 && !ctx->SubFiles[old]){
        st=CloseBank(ctx,old);
        if(st!=STATUS_SUCCESS)return st;
    }
    RcdDpmDetachUnit(&ctx->DpmUnit);ctx->DpmUnit.SectorCount=0;
    ctx->Mounted=0;ctx->CurrentDataSectors=0;RtlZeroMemory(&ctx->CurrentMap,sizeof(ctx->CurrentMap));
    RtlZeroMemory(ctx->CurrentPath,sizeof(ctx->CurrentPath));
    if(ctx->CurrentRequest){ExFreePool(ctx->CurrentRequest);ctx->CurrentRequest=NULL;}
    if(ctx->CurrentCcd){ExFreePool(ctx->CurrentCcd);ctx->CurrentCcd=NULL;}
    if(ctx->CurrentMds){ExFreePool(ctx->CurrentMds);ctx->CurrentMds=NULL;}
    Rcd06MdxFree(ctx->CurrentMdx);ctx->CurrentMdx=NULL;
    ++ctx->Closes;++ctx->Generation;AudioMediaChanged(ctx);
    st=CloseBank(ctx,old);retired=CloseBank(ctx,old^1);
    if(st!=STATUS_SUCCESS || retired!=STATUS_SUCCESS)++ctx->Unexpected;
    return st==STATUS_SUCCESS?retired:st;
}
/* Worker-only: return recorded main channel without rewriting it. */
static NTSTATUS ReadRawData(PRCD04_SLOT ctx,unsigned int type)
{
    ULONG lba,blocks,off,available,fi,batch,actual,done=0,stride,i,mode,failed;
    int checkIntegrity;
    NTSTATUS st;
    UCHAR *p;
    ctx->Mail.Bytes=0;
    if(!ctx->Mounted || !ctx->CurrentRequest || ctx->CurrentMdx ||
       ctx->CurrentMap.ImageType!=RCD_IMAGE_TYPE_CUE_BIN ||
       ctx->Mail.Generation!=ctx->Generation || !ctx->Mail.Length ||
       ctx->Mail.Length>RCD04_BYTES || ctx->Mail.Length%RCD08_RAW_MODE1_BYTES)
        return STATUS_INVALID_PARAMETER;
    lba=ctx->Mail.Lba;blocks=ctx->Mail.Length/RCD08_RAW_MODE1_BYTES;
    if(lba>=ctx->CurrentMap.LeadOutLba || blocks>ctx->CurrentMap.LeadOutLba-lba)
        return STATUS_INVALID_PARAMETER;
    if(!type && (!Rcd08RawBlockAvailable(&(ctx->CurrentRequest->Geometry),ctx->CurrentDataSectors) ||
       lba>=ctx->CurrentDataSectors || blocks>ctx->CurrentDataSectors-lba))
        return STATUS_INVALID_PARAMETER;
    checkIntegrity=CheckRecordedIntegrity(&(ctx->CurrentRequest->Geometry),ctx->CurrentMds);
    while(blocks){
        if(!Rcd08RawSpanMode(&(ctx->CurrentRequest->Geometry),lba,type,&off,&available,&stride,&fi,&mode) ||
           !available || !ctx->Images[ctx->ActiveBank][fi])
            return STATUS_INVALID_PARAMETER;
        batch=blocks<available?blocks:available;
        if(MdsBadSpan(ctx->CurrentMds,lba,batch,&failed))return ReadMediumError(ctx,failed);
        if(stride==2352UL && (!type || type==RCD08_RAW_TYPE_MODE1)){
            st=ReadExact(ctx->Images[ctx->ActiveBank][fi],off,batch*2352UL,
                         (PVOID)(ctx->Mail.Data+done),&actual);
            if(st!=STATUS_SUCCESS)return st;
            if(checkIntegrity){
                for(i=0;i<batch;++i){
                    p=(UCHAR*)(ctx->Mail.Data+done+i*2352UL);
                    if(RcdSectorErrorRejectRaw(RcdSectorErrorRawIntegrity(NULL,p,
                            mode==RCD_TRACK_MODE_MODE2_2352,1),1))
                        return ReadMediumError(ctx,lba+i);
                }
            }
            done+=batch*2352UL;
        }else{
            if(batch>RCD06_RAW_BATCH)batch=RCD06_RAW_BATCH;
            st=ReadExact(ctx->Images[ctx->ActiveBank][fi],off,batch*stride,ctx->RawBatch,&actual);
            if(st!=STATUS_SUCCESS)return st;
            for(i=0;i<batch;++i){
                p=ctx->RawBatch+i*stride;
                if(type && type!=RCD08_RAW_TYPE_MODE1 && Rcd08RawSectorType(p)!=type)
                    return STATUS_INVALID_PARAMETER;
                if(checkIntegrity && RcdSectorErrorRejectRaw(
                       RcdSectorErrorRawIntegrity(NULL,p,
                           mode==RCD_TRACK_MODE_MODE2_2352,1),1))
                    return ReadMediumError(ctx,lba+i);
                RtlCopyMemory((PVOID)(ctx->Mail.Data+done),p,2352UL);
                done+=2352UL;
            }
        }
        lba+=batch;blocks-=batch;
    }
    ctx->Mail.Bytes=done;++ctx->Reads;
    return STATUS_SUCCESS;
}
static NTSTATUS ReadImage(PRCD04_SLOT ctx)
{
    NTSTATUS st;
    if(!ctx->Mounted || !ctx->Images[ctx->ActiveBank][0] || ctx->Mail.Generation!=ctx->Generation)
        return STATUS_DEVICE_NOT_READY;
    if(ctx->CurrentMdx)
        st=Rcd06MdxRead(ctx,ctx->CurrentMdx,ctx->Images[ctx->ActiveBank][0],ctx->Mail.Lba,ctx->Mail.Length,1);
    else
        st=ReadCooked(ctx,ctx->Images[ctx->ActiveBank],&ctx->CurrentMap,
                      ctx->CurrentRequest?&(ctx->CurrentRequest->Geometry):NULL,ctx->Mail.Lba,ctx->Mail.Length,
                      CheckRecordedIntegrity(ctx->CurrentRequest?&(ctx->CurrentRequest->Geometry):NULL,ctx->CurrentMds),
                      ctx->CurrentMds);
    if(st==STATUS_SUCCESS)++ctx->Reads;
    return st;
}
/* Canonical deinterleaved P-W bytes in mailbox. CCD already uses that
 * representation; MDS and MDX store interleaved symbols in the suffix.
 * Only actual I/O failures reach SCSI hardware-error handling. */
static NTSTATUS ReadSubFrame(PRCD04_SLOT ctx)
{
    ULONG off,fi;
    NTSTATUS st;
    ctx->Mail.Bytes=0;
    if(!ctx->Mounted || ctx->Mail.Generation!=ctx->Generation || ctx->Mail.Length!=96 ||
       ctx->Mail.Lba>=ctx->CurrentMap.LeadOutLba)return STATUS_INVALID_PARAMETER;
    if(ctx->CurrentCcd && ctx->SubFiles[ctx->ActiveBank]){
        if(ctx->Mail.Lba>=ctx->CurrentCcd->SubBytes/96UL)return STATUS_INVALID_PARAMETER;
        return ReadAt(ctx,ctx->SubFiles[ctx->ActiveBank],ctx->Mail.Lba*96UL,96UL);
    }
    if(ctx->CurrentMdx)
        return Rcd06MdxReadSub(ctx,ctx->CurrentMdx,ctx->Images[ctx->ActiveBank][0],ctx->Mail.Lba);
    if(!ctx->CurrentRequest ||
       ctx->CurrentMap.ImageType!=RCD_IMAGE_TYPE_CUE_BIN ||
       !Rcd06MdsSubOffset(&(ctx->CurrentRequest->Geometry),ctx->Mail.Lba,&off,&fi))
        return STATUS_INVALID_PARAMETER;
    if(!ctx->Images[ctx->ActiveBank][fi])return STATUS_INVALID_HANDLE;
    st=ReadAt(ctx,ctx->Images[ctx->ActiveBank][fi],off,96UL);
    if(st==STATUS_SUCCESS)
        RcdSub96Deinterleave((const UCHAR*)ctx->Mail.Data,(UCHAR*)ctx->Mail.Data);
    return st;
}
static VOID Worker(PVOID context)
{
    NTSTATUS st;
    ULONG op,blocks;
    BOOLEAN timed;
    LARGE_INTEGER delay;
    PRCD04_SLOT ctx=(PRCD04_SLOT)context;
    delay.QuadPart=-100000;
    for(;;){
        st=KeWaitForSingleObject(&ctx->RequestEvent,Executive,KernelMode,FALSE,NULL);
        if(st!=STATUS_SUCCESS){++ctx->Unexpected;KeDelayExecutionThread(KernelMode,FALSE,&delay);continue;}
        ++ctx->Wakes;
        if(ctx->Mail.State!=RCD04_REQUESTED){++ctx->Unexpected;continue;}
        op=ctx->Mail.Operation;
        ctx->Mail.Bytes=0;ctx->Mail.FailureKind=RCD08_FAILURE_NONE;ctx->Mail.FailureLba=0;
        ctx->Mail.WorkerIrql=(ULONG)KeGetCurrentIrql();
        blocks=DpmReadBlocks(op,ctx->Mail.Length);
        timed=ctx->Mail.WorkerIrql==PASSIVE_LEVEL && ctx->Mail.Generation==ctx->Generation &&
            RcdDpmReadNeedsTiming(&ctx->DpmUnit,ctx->Mail.Lba,blocks);
        if(ctx->Mail.WorkerIrql!=PASSIVE_LEVEL)st=STATUS_INVALID_DEVICE_STATE;
        else if(op==RCD04_READ)st=ReadImage(ctx);
        else if(op==RCD04_READ_RAW_MODE1)st=ReadRawData(ctx,RCD08_RAW_TYPE_MODE1);
        else if(op==RCD04_READ_RAW_XA1)st=ReadRawData(ctx,RCD08_RAW_TYPE_XA1);
        else if(op==RCD04_READ_RAW_XA2)st=ReadRawData(ctx,RCD08_RAW_TYPE_XA2);
        else if(op==RCD04_READ_RAW_BLOCK)st=ReadRawData(ctx,0);
        else if(op==RCD04_READ_SUB)st=ReadSubFrame(ctx);
        else if(op==RCD04_OPEN)st=Mount(ctx,FALSE,FALSE);
        else if(op==RCD06_OPEN_CUE)st=Mount(ctx,TRUE,FALSE);
        else if(op==RCD06_OPEN_MDX)st=Mount(ctx,FALSE,1);
        else if(op==RCD06_OPEN_MDX_MULTI)st=Mount(ctx,FALSE,2);
        else if(op==RCD04_CLOSE || op==RCD04_EJECT)st=Unmount(ctx);
        else st=STATUS_INVALID_PARAMETER;
        if(st==STATUS_SUCCESS && timed)
            RcdDpmCompleteRead(&ctx->DpmUnit,ctx->DpmRequestMs,ctx->Mail.Lba,blocks);
        ctx->Mail.Status=(ULONG)st;
        ctx->Mail.ResultId=ctx->Mail.Id;ctx->Mail.ResultGeneration=ctx->Generation;
        ++ctx->Processed;
        if(op==RCD04_EJECT){
            /* No synchronous control waiter and no SRB lifetime here.
             * Finish all writes before releasing the transferred Gate. */
            Rcd04Publish(&ctx->Mail.State,RCD04_FREE);
            SlotRelease(ctx);
        }else{
            Rcd04Publish(&ctx->Mail.State,RCD04_RESULT);
            /* No dereference of mailbox after result publication. */
            if(op==RCD04_OPEN || op==RCD06_OPEN_CUE || op==RCD06_OPEN_MDX ||
               op==RCD06_OPEN_MDX_MULTI || op==RCD04_CLOSE)
                KeSetEvent(&ctx->ControlDone,0,FALSE);
        }
    }
}
static ULONG ControlMedia(PRCD04_SLOT ctx,const RCD04_REQUEST *q,const RCD06_CUE_REQUEST *cue,
                          const RCD_MDX_MOUNT *mdx,const RCD_MDX_MULTI_MOUNT *multi,
                          ULONG mdxBytes,RCD04_REPLY *r)
{
    NTSTATUS st=STATUS_SUCCESS;
    ULONG op,i;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL || !ctx->Started)
        return (ULONG)STATUS_DEVICE_NOT_READY;
    if(multi){
        if(!Rcd06MdxMultiWireShape(multi,mdxBytes))return (ULONG)STATUS_INVALID_PARAMETER;
        op=RCD04_MOUNT;
    }else if(mdx){
        if(!Rcd06MdxWireShape(mdx,mdxBytes))return (ULONG)STATUS_INVALID_PARAMETER;
        op=RCD04_MOUNT;
    }else if(cue){
        if(!Rcd06CueWireValid(cue,mdxBytes))return (ULONG)STATUS_INVALID_PARAMETER;
        op=RCD04_MOUNT;
    }else{
        if(!q || q->Abi!=RCD04_ABI || q->Operation>RCD04_UNMOUNT ||
           q->Path[RCD04_PATH_CHARS-1]!=0 ||
           (q->Operation==RCD04_MOUNT && !q->Path[0]))
            return (ULONG)STATUS_INVALID_PARAMETER;
        op=q->Operation;
    }
    if(!SlotAcquire(ctx))return (ULONG)STATUS_DEVICE_BUSY;
    /* A canceled/timed-out SRB may have left an in-flight REQUEST.
       Never close a handle while that request is executing. */
    if(ctx->Mail.State==RCD04_REQUESTED){SlotRelease(ctx);return (ULONG)STATUS_DEVICE_BUSY;}
    if(ctx->Mail.State==RCD04_RESULT)Rcd04Publish(&ctx->Mail.State,RCD04_FREE);
    if(ctx->Mail.State!=RCD04_FREE){SlotRelease(ctx);return (ULONG)STATUS_DEVICE_BUSY;}
    if(op!=RCD04_STATUS){
        ctx->Mail.Id=0;ctx->Mail.Generation=ctx->Generation;
        ctx->Mail.Operation=multi?RCD06_OPEN_MDX_MULTI:mdx?RCD06_OPEN_MDX:cue?RCD06_OPEN_CUE:
                       (op==RCD04_MOUNT?RCD04_OPEN:RCD04_CLOSE);
        ctx->Mail.Length=0;ctx->Mail.Lba=0;
        ctx->PendingCue=cue;ctx->PendingMdx=mdx;ctx->PendingMdxMulti=multi;ctx->PendingMdxBytes=mdxBytes;
        ctx->PendingCcd=cue && cue->Geometry.Layout==RCD06_LAYOUT_CCD?
                   (const RCD06_CCD_META*)(cue+1):NULL;
        ctx->PendingMds=cue && (cue->Geometry.Layout==RCD06_LAYOUT_MDS_REL ||
                          cue->Geometry.Layout==RCD06_LAYOUT_MDS_ABS)?
                   (const RCD06_MDS_META*)(cue+1):NULL;
        for(i=0;i<RCD04_PATH_CHARS;++i)
            ctx->Mail.Path[i]=multi?multi->WidePath[i]:mdx?mdx->WidePath[i]:cue?cue->DescriptorPath[i]:q->Path[i];
        if(!SlotSubmit(ctx)){
            ctx->PendingCue=NULL;ctx->PendingCcd=NULL;ctx->PendingMds=NULL;ctx->PendingMdx=NULL;ctx->PendingMdxMulti=NULL;ctx->PendingMdxBytes=0;
            SlotRelease(ctx);return (ULONG)STATUS_DEVICE_BUSY;
        }
        /* Nonalertable, worker-owned handle; no SRB/port queue dependency.
           Never release the gate on an unfinished control operation. */
        do{
            st=KeWaitForSingleObject(&ctx->ControlDone,Executive,KernelMode,FALSE,NULL);
        }while(st!=STATUS_SUCCESS);
        ctx->PendingCue=NULL;ctx->PendingCcd=NULL;ctx->PendingMds=NULL;ctx->PendingMdx=NULL;ctx->PendingMdxMulti=NULL;ctx->PendingMdxBytes=0; /* worker done */
        st=(ctx->Mail.State==RCD04_RESULT && ctx->Mail.ResultId==0)?
           (NTSTATUS)ctx->Mail.Status:STATUS_UNSUCCESSFUL;
        Rcd04Publish(&ctx->Mail.State,RCD04_FREE);
    }
    r->Abi=RCD04_ABI;r->NativeStatus=(ULONG)st;r->Mounted=ctx->Mounted;
    r->Generation=ctx->Generation;r->Sectors=ctx->CurrentMap.LeadOutLba;
    RtlCopyMemory(r->Path,ctx->CurrentPath,sizeof(ctx->CurrentPath));
    r->Opens=ctx->Opens;r->Closes=ctx->Closes;r->Reads=ctx->Reads;r->Signals=ctx->Signals;
    r->Wakes=ctx->Wakes;r->Processed=ctx->Processed;r->Unexpected=ctx->Unexpected;r->Rejected=ctx->Rejected;
    SlotRelease(ctx);return STATUS_SUCCESS;
}
static ULONG SlotControlB(PRCD04_SLOT ctx,const RCD04_REQUEST *q,RCD04_REPLY *r)
{
    return ControlMedia(ctx,q,NULL,NULL,NULL,0,r);
}
static ULONG SlotMountCue(PRCD04_SLOT ctx,const RCD06_CUE_REQUEST *q,ULONG bytes,RCD04_REPLY *r)
{
    /* Buffered IOCTL input/output may alias. ControlMedia consumes and
     * copies input under Gate before writing the reply. */
    return ControlMedia(ctx,NULL,q,NULL,NULL,bytes,r);
}
static ULONG SlotMountMdx(PRCD04_SLOT ctx,const RCD_MDX_MOUNT *q,ULONG bytes,RCD04_REPLY *r)
{
    return ControlMedia(ctx,NULL,NULL,q,NULL,bytes,r);
}
static ULONG SlotMountMdxMulti(PRCD04_SLOT ctx,const RCD_MDX_MULTI_MOUNT *q,ULONG bytes,RCD04_REPLY *r)
{
    return ControlMedia(ctx,NULL,NULL,NULL,q,bytes,r);
}
static volatile RCD04_MAIL * SlotStart(PRCD04_SLOT ctx)
{
    HANDLE thread;
    NTSTATUS st;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL)return NULL;
    if(ctx->Started)return &ctx->Mail;
    /* Starts are serialized by the miniport at boot. Initialize puff's
     * lazy fixed-Huffman tables before either worker can use them. */
    if(!InflateReady){
        if(!RcdMdxInitInflate())
            return NULL;
        InflateReady=TRUE;
    }
    ctx->Mail.Abi=RCD04_MAIL_ABI;
    KeInitializeSpinLock(&ctx->AudioLock);
    AudioMediaChanged(ctx);
    KeInitializeEvent(&ctx->RequestEvent,SynchronizationEvent,FALSE);
    KeInitializeEvent(&ctx->ControlDone,SynchronizationEvent,FALSE);
    st=PsCreateSystemThread(&thread,THREAD_ALL_ACCESS,NULL,NULL,NULL,Worker,ctx);
    if(st!=STATUS_SUCCESS)return NULL;
    ctx->Started=TRUE;ZwClose(thread);return &ctx->Mail;
}
ULONG __cdecl RcdFileAcquireAt(ULONG target)
{
    if(target>=RCD04_SLOT_COUNT)return 0;
    return SlotAcquire(&Slots[target]);
}
ULONG __cdecl RcdFileAcquire(VOID)
{
    return RcdFileAcquireAt(0);
}
VOID __cdecl RcdFileReleaseAt(ULONG target)
{
    if(target<RCD04_SLOT_COUNT)SlotRelease(&Slots[target]);
}
VOID __cdecl RcdFileRelease(VOID)
{
    RcdFileReleaseAt(0);
}
ULONG __cdecl RcdFileObserveAt(ULONG target,ULONG selector)
{
    if(target>=RCD04_SLOT_COUNT)return 0;
    return SlotObserve(&Slots[target],selector);
}
ULONG __cdecl RcdFileObserve(ULONG selector)
{
    return RcdFileObserveAt(0,selector);
}
ULONG __cdecl RcdFileSubmitAt(ULONG target)
{
    if(target>=RCD04_SLOT_COUNT)return 0;
    return SlotSubmit(&Slots[target]);
}
ULONG __cdecl RcdFileSubmit(VOID)
{
    return RcdFileSubmitAt(0);
}
volatile RCD04_MAIL * __cdecl RcdFileStartAt(ULONG target)
{
    if(target>=RCD04_SLOT_COUNT)return NULL;
    Slots[target].Target=target;
    return SlotStart(&Slots[target]);
}
volatile RCD04_MAIL * __cdecl RcdFileStart(VOID)
{
    return RcdFileStartAt(0);
}
ULONG __cdecl RcdFileControlBAt(ULONG target,const RCD04_REQUEST *q,RCD04_REPLY *r)
{
    if(target>=RCD04_SLOT_COUNT)return STATUS_INVALID_PARAMETER;
    return SlotControlB(&Slots[target],q,r);
}
ULONG __cdecl RcdFileControlB(const RCD04_REQUEST *q,RCD04_REPLY *r)
{
    return RcdFileControlBAt(0,q,r);
}
ULONG __cdecl RcdFileMountCueAt(ULONG target,const RCD06_CUE_REQUEST *q,ULONG bytes,RCD04_REPLY *r)
{
    if(target>=RCD04_SLOT_COUNT)return STATUS_INVALID_PARAMETER;
    return SlotMountCue(&Slots[target],q,bytes,r);
}
ULONG __cdecl RcdFileMountCue(const RCD06_CUE_REQUEST *q,ULONG bytes,RCD04_REPLY *r)
{
    return RcdFileMountCueAt(0,q,bytes,r);
}
ULONG __cdecl RcdFileMountMdxAt(ULONG target,const RCD_MDX_MOUNT *q,ULONG bytes,RCD04_REPLY *r)
{
    if(target>=RCD04_SLOT_COUNT)return STATUS_INVALID_PARAMETER;
    return SlotMountMdx(&Slots[target],q,bytes,r);
}
ULONG __cdecl RcdFileMountMdx(const RCD_MDX_MOUNT *q,ULONG bytes,RCD04_REPLY *r)
{
    return RcdFileMountMdxAt(0,q,bytes,r);
}
ULONG __cdecl RcdFileMountMdxMultiAt(ULONG target,const RCD_MDX_MULTI_MOUNT *q,ULONG bytes,RCD04_REPLY *r)
{
    if(target>=RCD04_SLOT_COUNT)return STATUS_INVALID_PARAMETER;
    return SlotMountMdxMulti(&Slots[target],q,bytes,r);
}
ULONG __cdecl RcdFileMountMdxMulti(const RCD_MDX_MULTI_MOUNT *q,ULONG bytes,RCD04_REPLY *r)
{
    return RcdFileMountMdxMultiAt(0,q,bytes,r);
}
ULONG __cdecl RcdFileAudioScsiAt(ULONG target,ULONG command,ULONG start,ULONG end,RCD_AUDIO_MESSAGE *message)
{
    if(target>=RCD04_SLOT_COUNT)return 0;
    return SlotAudioScsi(&Slots[target],command,start,end,message);
}
ULONG __cdecl RcdFileAudioScsi(ULONG command,ULONG start,ULONG end,RCD_AUDIO_MESSAGE *message)
{
    return RcdFileAudioScsiAt(0,command,start,end,message);
}
ULONG __cdecl RcdFileAudioControlAt(ULONG target,ULONG code,PVOID owner,RCD_AUDIO_MESSAGE *message)
{
    if(target>=RCD04_SLOT_COUNT)return STATUS_INVALID_PARAMETER;
    return SlotAudioControl(&Slots[target],code,owner,message);
}
ULONG __cdecl RcdFileAudioControl(ULONG code,PVOID owner,RCD_AUDIO_MESSAGE *message)
{
    return RcdFileAudioControlAt(0,code,owner,message);
}
ULONG __cdecl RcdFileAudioMapAt(ULONG target,PVOID owner,const RCD_AUDIO_MESSAGE *message,PVOID out)
{
    if(target>=RCD04_SLOT_COUNT)return STATUS_INVALID_PARAMETER;
    return SlotAudioMap(&Slots[target],owner,message,out);
}
ULONG __cdecl RcdFileAudioMap(PVOID owner,const RCD_AUDIO_MESSAGE *message,PVOID out)
{
    return RcdFileAudioMapAt(0,owner,message,out);
}
VOID __cdecl RcdFileQRecordAt(ULONG target,ULONG kind,ULONG lba,ULONG status,int result,const UCHAR *reply)
{
    if(target<RCD04_SLOT_COUNT)SlotQRecord(&Slots[target],kind,lba,status,result,reply);
}
VOID __cdecl RcdFileQRecord(ULONG kind,ULONG lba,ULONG status,int result,const UCHAR *reply)
{
    RcdFileQRecordAt(0,kind,lba,status,result,reply);
}
ULONG __cdecl RcdFileQControlAt(ULONG target,ULONG code,RCD_Q_STATUS *q)
{
    if(target>=RCD04_SLOT_COUNT)return STATUS_INVALID_PARAMETER;
    return SlotQControl(&Slots[target],code,q);
}
ULONG __cdecl RcdFileQControl(ULONG code,RCD_Q_STATUS *q)
{
    return RcdFileQControlAt(0,code,q);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT object,PUNICODE_STRING registry)
{
    (void)object;(void)registry;
    return STATUS_SUCCESS;
}

/* Same compact portable sector mapper and inflater as the Win9x bus.
 * No descriptor crypto or user-mode zlib in kernel. */
#include "../../../FORMATS/MDX/IMAGE.C"
#include "../../../FORMATS/MDX/MOUNT_PACKET.C"
#include "../../../FORMATS/MDX/MULTITRACK.C"
#include "../../../FORMATS/MDX/MULTITRACK_MOUNT.C"
#include "../../../FORMATS/MDX/MULTITRACK_RUNTIME.C"
#if defined(_MSC_VER)
#pragma optimize("gt", on)
#endif
#include "../../../FORMATS/MDX/INFLATE.C"
#define RCD_PUFF_FAST_TABLE 1
#include "../../../THIRD_PARTY/PUFF.C"
#undef RCD_PUFF_FAST_TABLE
#if defined(_MSC_VER)
#pragma optimize("", on)
#endif
