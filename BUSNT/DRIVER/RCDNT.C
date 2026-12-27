/* NT04b: dynamic ISO geometry, same SCSI Port transport, independent control lease.
 * No diagnostic LBA overlays or fault injection in mounted ISO. */
#include <miniport.h>
#include <scsi.h>
/* IOCTL constants not expanded by miniport; shared wire types only. */
#include "WORKER_MAILBOX.H"
#include "../../GENERAL/SCSI_BYTES.H"
#include "../../GENERAL/READ_CD_MSF.H"
#include "../../GENERAL/MODE_BLOCK_SELECT.H"
#include "../../GENERAL/SCSI_REPLIES.H"
#include "../../GENERAL/RCDDISC.H"
#include "../../RCD_RELEASE.H"
#if !RCD_RELEASE_BUILD
__declspec(dllimport) VOID __cdecl RcdFileQRecordAt(ULONG target,ULONG kind,ULONG lba,ULONG status,int result,const UCHAR *reply);
#else
#define RcdFileQRecordAt(target,kind,lba,status,result,reply) ((void)0)
#endif
#include "../../GENERAL/TOC_REPLIES.H"
#include "../../GENERAL/SUB_POSITION.H"
#include "../../SECTOR/SUBCHANNEL.H"
#include "AUDIO_BRIDGE.H"
#include "../SCSI/RAW_READ.H"
#include "../../GENERAL/AUDIO_MESSAGE_CORE.H"
#define RCDNT_BLOCK_SIZE 2048UL
#include "../DRIVES/ADAPTER_CONTROL.H"
/* NT09 experimental state is per adapter, never shared with RCDFILE. */
#include "../DRIVES/TARGET_STATE.H"
#include "../../GENERAL/CD_SPEED.H"
#include "../../GENERAL/MMC_MODE.H"
#include "../../GENERAL/MMC_COMMANDS.H"
#define RCDNT_SENSE_SIZE RCD_MMC_SENSE_BYTES
static volatile RCD04_MAIL *RcdNtMail[RCD04_SLOT_COUNT];
static ULONG BackendTicks;
typedef struct _RCDNT_UNIT {
    PVOID Owner;
    ULONG Target;
    BOOLEAN PreventRemoval;
    PSCSI_REQUEST_BLOCK PendingRead;
    ULONG Id,StartTick,Length,Lba,Generation,SeenGeneration,ReadOperation;
    ULONG ReadBlockBytes,BlockGeneration,ReadSpeedKbps;
    BOOLEAN TimerArmed,Published,Ready;
    UCHAR SenseKey,Asc,Ascq;
    BOOLEAN SenseInformationValid;
    ULONG SenseInformationLba;
    /* Per-adapter nonpaged scratch: avoid a 99-track kernel stack array. */
    RCD_DISC_TRACK_DESC TocTracks[RCD_DISC_MAP_MAX_TRACKS];
    UCHAR TocReply[4+(RCD_DISC_MAP_MAX_TRACKS+3)*11];
    UCHAR SubReply[16];
} RCDNT_UNIT,*PRCDNT_UNIT;
typedef struct _RCDNT_ADAPTER {
    RCDNT_UNIT Units[RCD04_SLOT_COUNT];
    RCD09_PROBE Probe; /* legacy diagnostic ACK/counters only */
} RCDNT_ADAPTER,*PRCDNT_ADAPTER;
static VOID
RcdNtZero(PVOID Buffer, ULONG Size)
{
    PUCHAR p = (PUCHAR)Buffer;
    while (Size--) *p++ = 0;
}

static VOID
RcdNtCopy(PVOID Buffer, const UCHAR *Source, ULONG Size)
{
    PUCHAR p = (PUCHAR)Buffer;
    while (Size--) *p++ = *Source++;
}

static ULONG
RcdNtMin(ULONG A, ULONG B)
{
    return A < B ? A : B;
}

static VOID
RcdNtClearSense(PRCDNT_UNIT Adapter)
{
    Adapter->SenseKey = 0;
    Adapter->Asc = 0;
    Adapter->Ascq = 0;
    Adapter->SenseInformationValid=FALSE;
    Adapter->SenseInformationLba=0;
}

/* Keep the miniport's existing zeroing path, not a new kernel import. */
#define RCD_SENSE_ZERO(Buffer, Length) RcdNtZero((Buffer), (Length))
#include "../../GENERAL/BUS_SENSE_FORMAT.H"
#undef RCD_SENSE_ZERO

static VOID
RcdNtSense(PRCDNT_UNIT Adapter, PUCHAR Buffer)
{
    RcdFillSenseEx(Buffer, RCDNT_SENSE_SIZE, Adapter->SenseKey,
                   Adapter->Asc, Adapter->Ascq,
                   Adapter->SenseInformationValid,Adapter->SenseInformationLba);
}

static VOID
RcdNtCheckEx(PRCDNT_UNIT Adapter, PSCSI_REQUEST_BLOCK Srb,
             UCHAR Key, UCHAR Asc, UCHAR Ascq,
             BOOLEAN valid,ULONG failedLba)
{
    UCHAR sense[RCDNT_SENSE_SIZE];
    ULONG n;

    Adapter->SenseKey = Key;
    Adapter->Asc = Asc;
    Adapter->Ascq = Ascq;
    Adapter->SenseInformationValid=valid;
    Adapter->SenseInformationLba=valid?failedLba:0;
    Srb->ScsiStatus = SCSISTAT_CHECK_CONDITION;
    Srb->SrbStatus = SRB_STATUS_ERROR;
    Srb->DataTransferLength = 0;

    /* SCSI Port may instead issue an explicit REQUEST SENSE. */
    if (!(Srb->SrbFlags & SRB_FLAGS_DISABLE_AUTOSENSE) &&
        Srb->SenseInfoBuffer != NULL &&
        Srb->SenseInfoBufferLength >= RCDNT_SENSE_SIZE) {
        RcdNtSense(Adapter, sense);
        n = RcdNtMin(sizeof(sense), Srb->SenseInfoBufferLength);
        RcdNtCopy(Srb->SenseInfoBuffer, sense, n);
        Srb->SrbStatus |= SRB_STATUS_AUTOSENSE_VALID;
        RcdNtClearSense(Adapter);
    }
}

static VOID
RcdNtCheck(PRCDNT_UNIT Adapter, PSCSI_REQUEST_BLOCK Srb,
           UCHAR Key, UCHAR Asc, UCHAR Ascq)
{
    RcdNtCheckEx(Adapter,Srb,Key,Asc,Ascq,FALSE,0);
}

static VOID
RcdNtReply(PSCSI_REQUEST_BLOCK Srb, const UCHAR *Data,
           ULONG Size, ULONG Allocation)
{
    ULONG requested = Srb->DataTransferLength;
    ULONG n = RcdScsiReplyLength(Size, requested, Allocation);

    if (n != 0 && Srb->DataBuffer == NULL) {
        Srb->SrbStatus = SRB_STATUS_INVALID_REQUEST;
        Srb->DataTransferLength = 0;
        return;
    }
    if (n != 0) RcdNtCopy(Srb->DataBuffer, Data, n);
    Srb->DataTransferLength = n;
    Srb->SrbStatus = (n < requested) ?
        SRB_STATUS_DATA_OVERRUN : SRB_STATUS_SUCCESS;
}

#include "../DRIVES/TARGET_PROBE.H"

static VOID
RcdNtAddress(PUCHAR p, ULONG lba, BOOLEAN msf)
{
    if (msf) {
        RcdLbaToMsf(lba, p);
    } else {
        RcdPutBe32(p, lba);
    }
}


/* Called under the existing Gate, independently of UNIT ATTENTION. */
static VOID RcdNtSyncBlockMode(PRCDNT_UNIT a)
{
    ULONG gen=RcdNtMail[a->Target]?RcdFileObserveAt(a->Target,9):0;
    if(gen!=a->BlockGeneration){
        a->BlockGeneration=gen;
        a->ReadBlockBytes=2048UL;
        a->ReadSpeedKbps=0;
    }
}
static ULONG RcdNtBlockBytes(PRCDNT_UNIT a)
{
    return a->ReadBlockBytes==2352UL?2352UL:2048UL;
}
static BOOLEAN RcdNtMediaReady(PRCDNT_UNIT a,PSCSI_REQUEST_BLOCK s)
{
    ULONG gen=RcdNtMail[a->Target]?RcdFileObserveAt(a->Target,9):0;
    UCHAR asc=RcdMmcMediaAsc(gen!=a->SeenGeneration,gen==a->SeenGeneration && RcdNtMail[a->Target] && RcdFileObserveAt(a->Target,8));
    if(asc==RCD_MMC_MEDIA_CHANGED){
        a->SeenGeneration=gen;
        RcdNtCheck(a,s,0x06,asc,0);return FALSE;
    }
    if(asc){RcdNtCheck(a,s,0x02,asc,0);return FALSE;}
    return TRUE;
}
static ULONG RcdNtTraceLba(PRCDNT_UNIT a,PSCSI_REQUEST_BLOCK Srb)
{
    const UCHAR *c=Srb->Cdb;
    ULONG lba,blocks;
    if(c[0]==0xB9){
        if(RcdReadCdMsfDecode(c,Srb->CdbLength,
               RcdFileObserveAt(a->Target,RCD04_OBSERVE_DATA_SECTORS),&lba,&blocks)==RCD_MSF_DATA_OK)
            return lba;
        return 0xFFFFFFFFUL;
    }
    if(c[0]==0x08 && Srb->CdbLength>=6)
        return ((ULONG)(c[1]&31)<<16)|((ULONG)c[2]<<8)|c[3];
    if(Srb->CdbLength>=10)return RcdGetBe32(c+2);
    return 0xFFFFFFFFUL;
}
static VOID RcdNtRead(PRCDNT_UNIT a,PSCSI_REQUEST_BLOCK s,ULONG lba,ULONG blocks,ULONG unit)
{
    ULONG bytes,i;
    PUCHAR dst;
    if(!blocks){s->SrbStatus=SRB_STATUS_SUCCESS;s->DataTransferLength=0;return;}
    if(!RcdScsiRangeFits(lba,blocks,RcdFileObserveAt(a->Target,10))){
        RcdNtCheck(a,s,0x05,0x21,0);return;
    }
    if(blocks>RCD04_BYTES/unit || !s->DataBuffer || s->DataTransferLength<blocks*unit){
        RcdNtCheck(a,s,0x05,0x24,0);return;
    }
    bytes=blocks*unit;
    if(!a->Ready || !RcdNtMail[a->Target] || RcdNtMail[a->Target]->Bytes!=bytes){
        RcdNtCheck(a,s,0x04,0x44,0);return;
    }
    dst=(PUCHAR)s->DataBuffer;
    for(i=0;i<bytes;i++)dst[i]=RcdNtMail[a->Target]->Data[i];
    s->SrbStatus=s->DataTransferLength==bytes?SRB_STATUS_SUCCESS:SRB_STATUS_DATA_OVERRUN;
    s->DataTransferLength=bytes;
}
static VOID
RcdNtToc(PRCDNT_UNIT Adapter, PSCSI_REQUEST_BLOCK Srb)
{
    ULONG count=RcdFileObserveAt(Adapter->Target,11),i,size;
    if(Srb->CdbLength<10 || !count || count>RCD_DISC_MAP_MAX_TRACKS){
        RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
    }
    for(i=0;i<count;++i){
        Adapter->TocTracks[i].Number=i+1;
        Adapter->TocTracks[i].Flags=RcdFileObserveAt(Adapter->Target,0x200+i);
        Adapter->TocTracks[i].DiscStartLba=RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_TOC_LBA+i);
    }
    size=RcdBuildDiscToc(Adapter->TocTracks,count,RcdFileObserveAt(Adapter->Target,10),
        (UCHAR)RcdTocFormat(Srb->Cdb),Srb->Cdb[6],
        (BOOLEAN)((Srb->Cdb[1]&2)!=0),Adapter->TocReply,sizeof(Adapter->TocReply));
    if(!size){RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;}
    RcdNtReply(Srb,Adapter->TocReply,size,RcdGetBe16(Srb->Cdb+7));
}

static VOID TryPublish(PRCDNT_UNIT a);
static VOID RcdNtReadTimer(PVOID extension);
static VOID
RcdNtExecute(PRCDNT_UNIT Adapter, PSCSI_REQUEST_BLOCK Srb)
{
    static const UCHAR inquiry[36] =
        RCD_CD_INQUIRY_BYTES("RETROCD ", "Virtual CD-ROM  ", "0001");
    static const UCHAR second[36]=RCD_CD_INQUIRY_BYTES("RETROCD ","Virtual CD-ROM 2","0001");
    static const UCHAR third[36]=RCD_CD_INQUIRY_BYTES("RETROCD ","Virtual CD-ROM 3","0001");
    static const UCHAR fourth[36]=RCD_CD_INQUIRY_BYTES("RETROCD ","Virtual CD-ROM 4","0001");
    static const UCHAR *ids[RCD04_SLOT_COUNT]={inquiry,second,third,fourth};
    UCHAR reply[64];
    RCD_AUDIO_MESSAGE audio;
    ULONG i,count,rel;
    ULONG allocation, size, lba, blocks;
    const UCHAR *params;
    UCHAR pc;
    UCHAR op, page;

    if (Srb->CdbLength < 6) {
        RcdNtCheck(Adapter, Srb, 0x05, 0x24, 0);
        return;
    }
    op = Srb->Cdb[0];
    if(RcdMmcNtNeedsMedia(op)){
        if(!RcdNtMediaReady(Adapter,Srb))return;
    }

    switch (op) {
    case 0x12: /* INQUIRY: a connected removable CD-ROM */
        if (!RcdScsiInquiryValid(Srb->Cdb, Srb->CdbLength)) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x24, 0);
            return;
        }
        RcdNtReply(Srb, ids[Adapter->Target], sizeof(inquiry), Srb->Cdb[4]);
        return;

    case 0x03: /* REQUEST SENSE */
        RcdNtSense(Adapter, reply);
        RcdNtReply(Srb, reply, RCDNT_SENSE_SIZE, Srb->Cdb[4]);
        if (Srb->SrbStatus == SRB_STATUS_SUCCESS ||
            Srb->SrbStatus == SRB_STATUS_DATA_OVERRUN)
            RcdNtClearSense(Adapter);
        return;

    case 0x15: /* MODE SELECT(6), block descriptor or audio ports */
        allocation=Srb->Cdb[4];
        if(!(Srb->Cdb[1]&0x10) || (Srb->Cdb[1]&1)){
            RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
        }
        params=(const UCHAR*)Srb->DataBuffer;
        if(!params || Srb->DataTransferLength<allocation || allocation<12){
            RcdNtCheck(Adapter,Srb,0x05,0x1A,0);return;
        }
        if(allocation==12 && params[3]==8){
            rel=RcdModeBlockSelect6(Srb->Cdb[1],params,allocation,1,&size);
            if(!rel && size==2352UL && !RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_RAW_BLOCK))
                rel=0x26;
            if(rel){RcdNtCheck(Adapter,Srb,0x05,(UCHAR)rel,0);return;}
            Adapter->ReadBlockBytes=size;
        }else{
            rel=RcdMmcAudioSelect6(params,allocation,&size);
            if(rel){RcdNtCheck(Adapter,Srb,0x05,(UCHAR)rel,0);return;}
            RcdNtZero(&audio,sizeof(audio));
            for(i=0;i<4;++i){
                audio.AudioChannel[i]=params[size+8+2*i];
                audio.AudioVolume[i]=params[size+9+2*i];
            }
            if(!RcdFileAudioScsiAt(Adapter->Target,RCD06_AUDIO_PORTS,0,0,&audio)){
                RcdNtCheck(Adapter,Srb,0x02,0x04,0);return;
            }
        }
        Srb->DataTransferLength=allocation;
        Srb->SrbStatus=SRB_STATUS_SUCCESS;
        return;

    case 0x1A: /* MODE SENSE(6) */
    case 0x5A: /* MODE SENSE(10) */
        pc=Srb->Cdb[2]&0xC0;
        page=Srb->Cdb[2]&0x3F;
        if (!RcdMmcModeCdbValid(Srb->Cdb,Srb->CdbLength) || pc==0xC0 ||
            (page!=0 && page!=0x2A && page!=0x3F &&
                               !(op==0x1A && page==0x0E))) {
            RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
        }
        /* Audio page is implemented by the existing mailbox/worker, not
         * a synthetic volume state. Keep NT descriptor/tray policy. */
        if(page==0x0E && (!RcdNtMail[Adapter->Target] || !RcdFileObserveAt(Adapter->Target,8))){
            RcdNtCheck(Adapter,Srb,0x02,RCD_MMC_NO_MEDIA,0);return;
        }
        size=RcdMmcModeHeader(reply,op==0x5A,!(Srb->Cdb[1]&8),
                              RcdNtBlockBytes(Adapter));
        if(page==0x2A || page==0x3F)
            size+=RcdMmcMode2a(reply+size,pc,Adapter->ReadSpeedKbps,1);
        if(page==0x0E || (op==0x1A && page==0x3F && RcdNtMail[Adapter->Target] && RcdFileObserveAt(Adapter->Target,8))){
            if(pc!=0x40 && pc!=0x80 &&
               !RcdFileAudioScsiAt(Adapter->Target,RCD06_AUDIO_SNAPSHOT,0,0,&audio)){
                RcdNtCheck(Adapter,Srb,0x02,0x04,0);return;
            }
            size+=RcdMmcModeAudio(reply+size,pc,audio.AudioChannel,audio.AudioVolume);
        }
        RcdMmcModeFinish(reply,op==0x5A,size);
        allocation=op==0x1A?Srb->Cdb[4]:RcdGetBe16(Srb->Cdb+7);
        RcdNtReply(Srb,reply,size,allocation);
        return;

    case 0xBB: /* SET CD SPEED: same state semantics as Win9x. */
        if(!RcdMmcSetCdSpeed(Srb->Cdb,Srb->CdbLength,&Adapter->ReadSpeedKbps)){
            RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
        }
        break;

    case 0x00: /* TEST UNIT READY */
        break;
    case 0x1E: /* PREVENT/ALLOW MEDIUM REMOVAL */
        if(Srb->Cdb[4]&0xFE){RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;}
        Adapter->PreventRemoval=(BOOLEAN)(Srb->Cdb[4]&1);
        break;

    case 0x1B: /* START STOP UNIT: eject is intercepted by StartIo under Gate */
        if ((Srb->Cdb[4] & 3) == 2) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x53, 0x00);
            return;
        }
        if((Srb->Cdb[4]&3)==0)RcdFileAudioScsiAt(Adapter->Target,RCD_AUDIO_CMD_STOP,0,0,NULL);
        break;

    case 0x25: /* READ CAPACITY(10) */
        if (!RcdScsiCapacity10Valid(Srb->Cdb, Srb->CdbLength)) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x24, 0);
            return;
        }
        RcdBuildCapacity10(reply, RcdNtBlockBytes(Adapter)==2352UL?
            RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_DATA_SECTORS):RcdFileObserveAt(Adapter->Target,10),
            RcdNtBlockBytes(Adapter));
        RcdNtReply(Srb, reply, 8, 8);
        return;

    case 0x08: /* READ(6) */
        lba = ((ULONG)(Srb->Cdb[1] & 0x1F) << 16) |
              ((ULONG)Srb->Cdb[2] << 8) | Srb->Cdb[3];
        blocks = Srb->Cdb[4] ? Srb->Cdb[4] : 256UL;
        RcdNtRead(Adapter, Srb, lba, blocks, 2048UL);
        return;

    case 0x28: /* READ(10) */
    case 0xA8: /* READ(12) */
        if (Srb->CdbLength < (op == 0x28 ? 10 : 12)) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x24, 0);
            return;
        }
        lba = RcdGetBe32(Srb->Cdb + 2);
        blocks = (op == 0x28) ? RcdGetBe16(Srb->Cdb + 7) :
                               RcdGetBe32(Srb->Cdb + 6);
        if(RcdNtBlockBytes(Adapter)==2352UL && blocks){
            count=RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_DATA_SECTORS);
            if(!RcdScsiRangeFits(lba,blocks,count)){
                RcdNtCheck(Adapter,Srb,0x05,0x21,0);return;
            }
        }
        RcdNtRead(Adapter, Srb, lba, blocks, RcdNtBlockBytes(Adapter));
        return;

    case 0x2B: /* SEEK(10) */
        if(Srb->CdbLength<10){RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;}
        if (RcdGetBe32(Srb->Cdb + 2) >= RcdFileObserveAt(Adapter->Target,10)) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x21, 0);
            return;
        }
        RcdFileAudioScsiAt(Adapter->Target,RCD_AUDIO_CMD_STOP,0,0,NULL);
        break;

    case 0x46: /* GET CONFIGURATION: shared minimal Win9x reply */
        if(!RcdScsiConfigurationValid(Srb->CdbLength)){
            RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
        }
        size=RcdBuildCdConfiguration(reply);
        RcdNtReply(Srb,reply,size,RcdGetBe16(Srb->Cdb+7));
        return;

    case 0x43: /* READ TOC */
        RcdNtToc(Adapter, Srb);
        return;

    case 0x44: /* READ HEADER */
        if (Srb->CdbLength < 10) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x24, 0);
            return;
        }
        lba = RcdGetBe32(Srb->Cdb + 2);
        if (lba >= RcdFileObserveAt(Adapter->Target,10)) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x21, 0);
            return;
        }
        RcdNtZero(reply, 8);
        count=RcdFileObserveAt(Adapter->Target,11);
        for(i=1;i<count && RcdFileObserveAt(Adapter->Target,0x100+i)<=lba;++i){}
        rel=RcdFileObserveAt(Adapter->Target,0x300+i-1);
        if(rel==RCD_TRACK_MODE_AUDIO){
            RcdNtCheck(Adapter,Srb,0x05,0x64,0);return;
        }
        reply[0]=(UCHAR)(rel==RCD_TRACK_MODE_MODE2_2352?2:1);
        RcdNtAddress(reply + 4, lba, (Srb->Cdb[1] & 2) != 0);
        RcdNtReply(Srb, reply, 8, RcdGetBe16(Srb->Cdb + 7));
        return;

    case 0xB9: /* Shared Win9x READ CD MSF: cooked DATA only. */
        count=RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_DATA_SECTORS);
        if(!count){RcdNtCheck(Adapter,Srb,0x02,0x3A,0);return;}
        rel=RcdReadCdMsfDecode(Srb->Cdb,Srb->CdbLength,count,&lba,&blocks);
        if(rel!=RCD_MSF_DATA_OK){
            RcdNtCheck(Adapter,Srb,0x05,
                (UCHAR)(rel==RCD_MSF_DATA_BAD_ADDRESS?0x21:0x24),0);return;
        }
        RcdNtRead(Adapter,Srb,lba,blocks,2048UL);
        return;

    case 0xBE: /* READ CD: cooked or explicit MODE1/XA raw main channel */
        if(Rcd08RawCdbType(Srb->Cdb,Srb->CdbLength)){
            blocks=Rcd08RawMode1Blocks(Srb->Cdb);
            RcdNtRead(Adapter,Srb,RcdGetBe32(Srb->Cdb+2),blocks,
                      RCD08_RAW_MODE1_BYTES);
            return;
        }
        if (Srb->CdbLength < 12 ||
            ((Srb->Cdb[1] & 0x1C) != 0 &&
             (Srb->Cdb[1] & 0x1C) != 0x08) ||
            Srb->Cdb[9] != 0x10 || Srb->Cdb[10] != 0) {
            RcdNtCheck(Adapter, Srb, 0x05, 0x24, 0);
            return;
        }
        blocks = ((ULONG)Srb->Cdb[6] << 16) |
                 ((ULONG)Srb->Cdb[7] << 8) | Srb->Cdb[8];
        RcdNtRead(Adapter, Srb, RcdGetBe32(Srb->Cdb + 2), blocks,2048UL);
        return;

    case 0x0A: /* WRITE(6) */
    case 0x2A: /* WRITE(10) */
    case 0xAA: /* WRITE(12) */
        RcdNtCheck(Adapter, Srb, 0x07, 0x27, 0);
        return;

    case 0x42: /* Current-position subchannel */
        if(Srb->CdbLength<10 || ((Srb->Cdb[2]&0x40) && Srb->Cdb[3]!=1) ||
           !RcdFileAudioScsiAt(Adapter->Target,RCD06_AUDIO_SNAPSHOT,0,0,&audio)){
            RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
        }
        RcdNtZero(reply,16);
        reply[1]=(UCHAR)(audio.AudioStatus?audio.AudioStatus:RCD_AUDIO_ST_IDLE);
        size=4;
        if(Srb->Cdb[2]&0x40){
            count=RcdFileObserveAt(Adapter->Target,11);
            if(!count || count>RCD_DISC_MAP_MAX_TRACKS){
                RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
            }
            for(i=0;i<count;++i){
                Adapter->TocTracks[i].Number=i+1;
                Adapter->TocTracks[i].Flags=RcdFileObserveAt(Adapter->Target,0x200+i);
                Adapter->TocTracks[i].DiscStartLba=RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_TOC_LBA+i);
                Adapter->TocTracks[i].Index00=RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_INDEX00+i);
            }
            size=RcdBuildSubPosition(Adapter->TocTracks,count,RcdFileObserveAt(Adapter->Target,10),
                audio.CurrentLba,audio.StartLba>=audio.EndLba,
                (UCHAR)audio.AudioStatus,(BOOLEAN)((Srb->Cdb[1]&2)!=0),reply);
            if(!size){RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;}
            /* Decode the absolute LBA from the captured synthetic reply;
             * do not sample audio position a second time in the worker. */
            lba=(Srb->Cdb[1]&2)?
                ((ULONG)reply[9]*60UL+reply[10])*75UL+reply[11]-150UL:
                RcdGetBe32(reply+8);
            if(RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_IS_CCD)){
                rel=RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_CCD_INDEX|
                    ((ULONG)reply[6]<<21)|lba);
                if(rel<=99)reply[7]=(UCHAR)rel;
            }
            if(RcdGetBe16(Srb->Cdb+7)>=16 && Srb->DataBuffer &&
               Srb->DataTransferLength>=16 &&
               lba<=RCD04_OBSERVE_SUB_LBA_MASK &&
               RcdFileObserveAt(Adapter->Target,RCD04_OBSERVE_SUB_AT|lba)){
                RcdFileQRecordAt(Adapter->Target,1,lba,0,RCD_SUB_Q_OTHER,NULL);
                RcdNtCopy(Adapter->SubReply,reply,16);
                Adapter->PendingRead=Srb;Adapter->TimerArmed=TRUE;
                ++Adapter->Id;if(!Adapter->Id)++Adapter->Id;
                Adapter->Lba=lba;Adapter->Length=96;
                Adapter->Generation=RcdFileObserveAt(Adapter->Target,9);
                Adapter->ReadOperation=RCD04_READ_SUB;
                Adapter->StartTick=RcdFileObserveAt(Adapter->Target,6);
                Adapter->Published=FALSE;Adapter->Ready=FALSE;
                Srb->SrbStatus=SRB_STATUS_PENDING;TryPublish(Adapter);
                ScsiPortNotification(RequestTimerCall,Adapter->Owner,RcdNtReadTimer,RCDNT_READ_DELAY_US);
                return;
            }
            if(RcdGetBe16(Srb->Cdb+7)>=16 && Srb->DataBuffer &&
               Srb->DataTransferLength>=16)
                RcdFileQRecordAt(Adapter->Target,0,lba,0,RCD_SUB_Q_OTHER,reply);
        }
        RcdNtReply(Srb,reply,size,RcdGetBe16(Srb->Cdb+7));return;
    case 0x45:
    case 0x47:
    case 0x48:
        if(Srb->CdbLength<10){RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;}
        if(op!=0x48){
            rel=RcdMmcPlayRange(Srb->Cdb,Srb->CdbLength,&lba,&blocks);
            if(rel==1)break;
            if(rel){RcdNtCheck(Adapter,Srb,0x05,(UCHAR)rel,0);return;}
        }else{
            count=RcdFileObserveAt(Adapter->Target,11);i=Srb->Cdb[4];rel=Srb->Cdb[7];
            if(!i || i>count || rel<i || rel>count ||
               Srb->Cdb[5]!=1 || Srb->Cdb[8]!=1){
                RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;
            }
            lba=RcdFileObserveAt(Adapter->Target,0x100+i-1);
            blocks=rel==count?RcdFileObserveAt(Adapter->Target,10):RcdFileObserveAt(Adapter->Target,0x100+rel);
        }
        rel=RcdFileAudioScsiAt(Adapter->Target,RCD06_AUDIO_PLAY_RESULT,lba,blocks,NULL);
        if(rel==RCD06_AUDIO_NOT_READY){
            RcdNtCheck(Adapter,Srb,0x02,0x04,0);return;
        }
        if(!rel){RcdNtCheck(Adapter,Srb,0x05,RCD_MMC_ILLEGAL_TRACK,0);return;}
        break;
    case 0x4B:
        if(Srb->CdbLength<10){RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;}
        if(!RcdFileAudioScsiAt(Adapter->Target,(Srb->Cdb[8]&1)?RCD_AUDIO_CMD_RESUME:
            RCD_AUDIO_CMD_PAUSE,0,0,NULL)){
            RcdNtCheck(Adapter,Srb,0x02,0x04,0);return;
        }
        break;
    case 0x4E: /* idempotent STOP, also with no medium or no owner */
        if(Srb->CdbLength<10){RcdNtCheck(Adapter,Srb,0x05,0x24,0);return;}
        (VOID)RcdFileAudioScsiAt(Adapter->Target,RCD_AUDIO_CMD_STOP,0,0,NULL);
        break;

    default:
        RcdNtCheck(Adapter, Srb, 0x05, 0x20, 0);
        return;
    }

    Srb->DataTransferLength = 0;
    Srb->SrbStatus = SRB_STATUS_SUCCESS;
}

static BOOLEAN
RcdNtIsRead(PSCSI_REQUEST_BLOCK Srb)
{
    if (Srb->CdbLength < 6) return FALSE;
    switch (Srb->Cdb[0]) {
    case 0x08: /* READ(6) */
    case 0x28: /* READ(10) */
    case 0xA8: /* READ(12) */
    case 0xBE: /* READ CD */
    case 0xB9: /* READ CD MSF */
        return TRUE;
    }
    return FALSE;
}

/* Return exact payload length for cooked or explicit MODE1 raw reads. */
static ULONG
RcdNtBackendLength(PRCDNT_UNIT a, PSCSI_REQUEST_BLOCK Srb, ULONG lba)
{
    ULONG blocks,decodedLba,unit=RCDNT_BLOCK_SIZE,limit=RcdFileObserveAt(a->Target,10);
    const UCHAR *c = Srb->Cdb;
    switch (c[0]) {
    case 0x08:
        if (Srb->CdbLength < 6) return FALSE;
        blocks = c[4] ? c[4] : 256UL; break;
    case 0x28:
        if (Srb->CdbLength < 10) return FALSE;
        unit=RcdNtBlockBytes(a);blocks = RcdGetBe16(c + 7); break;
    case 0xA8:
        if (Srb->CdbLength < 12) return FALSE;
        unit=RcdNtBlockBytes(a);blocks = RcdGetBe32(c + 6); break;
    case 0xB9:
        if(RcdReadCdMsfDecode(c,Srb->CdbLength,
                RcdFileObserveAt(a->Target,RCD04_OBSERVE_DATA_SECTORS),&decodedLba,&blocks)!=RCD_MSF_DATA_OK ||
           decodedLba!=lba)return 0;
        break;
    case 0xBE:
        if(Rcd08RawCdbType(c,Srb->CdbLength)){
            unit=RCD08_RAW_MODE1_BYTES;blocks=Rcd08RawMode1Blocks(c);break;
        }
        if (Srb->CdbLength < 12 ||
            ((c[1] & 0x1C) != 0 && (c[1] & 0x1C) != 0x08) ||
            c[9] != 0x10 || c[10] != 0) return FALSE;
        blocks = ((ULONG)c[6] << 16) | ((ULONG)c[7] << 8) | c[8]; break;
    default: return FALSE;
    }
    if(unit==2352UL && (c[0]==0x28 || c[0]==0xA8))
        limit=RcdFileObserveAt(a->Target,RCD04_OBSERVE_DATA_SECTORS);
    if (blocks == 0 || !RcdScsiRangeFits(lba,blocks,limit) || blocks > RCD04_BYTES/unit ||
        Srb->DataBuffer == NULL ||
        Srb->DataTransferLength < blocks * unit) return 0;
    return blocks * unit;
}


static VOID TryPublish(PRCDNT_UNIT a)
{
    volatile RCD04_MAIL *m=RcdNtMail[a->Target];
    if(a->Published)return;
    if(m->State==RCD04_RESULT)Rcd04Publish(&m->State,RCD04_FREE);
    if(m->State!=RCD04_FREE)return;
    m->Operation=a->ReadOperation;m->Id=a->Id;m->Lba=a->Lba;
    m->Length=a->Length;m->Generation=a->Generation;
    if(RcdFileSubmitAt(a->Target))a->Published=TRUE;
}
/* Gate belongs to timer until completion or canceled timer drain.
 * Never touch SRB after RequestComplete, never free worker REQUEST. */
static PRCDNT_UNIT RcdNtTimerUnit(PRCDNT_ADAPTER adapter)
{
    ULONG i;
    for(i=0;i<RCD04_SLOT_COUNT;++i)if(adapter->Units[i].TimerArmed)return &adapter->Units[i];
    return NULL;
}
static VOID RcdNtReadTimer(PVOID extension)
{
    PRCDNT_ADAPTER adapter=(PRCDNT_ADAPTER)extension;
    PRCDNT_UNIT a=RcdNtTimerUnit(adapter);
    PSCSI_REQUEST_BLOCK s;
    volatile RCD04_MAIL *m;
    ULONG expired,unit;
    int matches;
    if(!a)return;
    s=a->PendingRead;m=RcdNtMail[a->Target];
    if(s){
        expired=RCDNT_ELAPSED(RcdFileObserveAt(a->Target,6),a->StartTick)>=BackendTicks;
        if(!expired)TryPublish(a);
        if(a->Published && m->State==RCD04_RESULT){
            matches=Rcd08ResultMatches(a->Id,a->Generation,m->ResultId,
                                      m->ResultGeneration,m->WorkerIrql);
            a->Ready=matches && m->Status==0 && m->Bytes==a->Length &&
                     m->FailureKind==RCD08_FAILURE_NONE;
            unit=a->ReadOperation==RCD04_READ?2048UL:RCD08_RAW_MODE1_BYTES;
            if(a->Ready && a->ReadOperation==RCD04_READ_SUB){
                /* Failed Q validation leaves the captured synthetic reply
                 * intact. Real I/O failure remains a SCSI hardware error. */
                int qResult=RcdSubQApplyEx(a->SubReply,(const UCHAR*)m->Data,a->Lba,
                              (s->Cdb[1]&2)!=0);
                RcdFileQRecordAt(a->Target,2,a->Lba,0,qResult,a->SubReply);
                RcdNtReply(s,a->SubReply,16,RcdGetBe16(s->Cdb+7));
            }else if(a->Ready)RcdNtRead(a,s,a->Lba,a->Length/unit,unit);
            else if(matches && a->ReadOperation!=RCD04_READ_SUB &&
                    Rcd08MediumResultValid(m->FailureKind,m->Status,m->Bytes,
                              m->FailureLba,a->Lba,a->Length,unit)){
                RcdNtCheckEx(a,s,0x03,0x11,0,TRUE,m->FailureLba);
            }else{
                if(a->ReadOperation==RCD04_READ_SUB)
                    RcdFileQRecordAt(a->Target,2,a->Lba,1,RCD_SUB_Q_OTHER,a->SubReply);
                RcdNtCheck(a,s,0x04,0x44,0);
            }
            Rcd04Publish(&m->State,RCD04_FREE);
        }else if(expired){
            if(a->ReadOperation==RCD04_READ_SUB)
                RcdFileQRecordAt(a->Target,2,a->Lba,1,RCD_SUB_Q_OTHER,a->SubReply);
            RcdNtCheck(a,s,0x04,0x44,0);
        }
        else{
            ScsiPortNotification(RequestTimerCall,extension,RcdNtReadTimer,RCDNT_READ_DELAY_US);
            return;
        }
    }
    a->PendingRead=NULL;a->TimerArmed=FALSE;a->Ready=FALSE;
    RcdFileReleaseAt(a->Target);
    if(s)ScsiPortNotification(RequestComplete,extension,s);
    ScsiPortNotification(NextRequest,extension);
}
static VOID Cancel(PRCDNT_UNIT a,UCHAR status)
{
    PSCSI_REQUEST_BLOCK s=a->PendingRead;
    if(!s)return;
    if(a->ReadOperation==RCD04_READ_SUB)
        RcdFileQRecordAt(a->Target,2,a->Lba,1,RCD_SUB_Q_OTHER,a->SubReply);
    a->PendingRead=NULL;
    s->DataTransferLength=0;s->SrbStatus=status;
    /* Timer still owns gate, even if worker finished. */
    ScsiPortNotification(RequestComplete,a->Owner,s);
}
/* Transfer the already acquired lease to the file worker on success.
 * No wait, file closure, allocation, or SRB pointer passed to worker.
 * GOOD acknowledges queue acceptance, not finished file closure. */
static BOOLEAN RcdNtQueueEject(PRCDNT_UNIT a,PSCSI_REQUEST_BLOCK s)
{
    volatile RCD04_MAIL *m=RcdNtMail[a->Target];
    if(!RcdFileObserveAt(a->Target,8)){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_SUCCESS;
        return FALSE;
    }
    if(a->PreventRemoval){
        RcdNtCheck(a,s,0x05,0x53,0x02);return FALSE;
    }
    if(m->State==RCD04_RESULT)Rcd04Publish(&m->State,RCD04_FREE);
    if(m->State!=RCD04_FREE){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_BUSY;
        return FALSE;
    }
    m->Operation=RCD04_EJECT;m->Id=0;m->Generation=RcdFileObserveAt(a->Target,9);
    m->Lba=0;m->Length=0;
    if(!RcdFileSubmitAt(a->Target)){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_BUSY;
        return FALSE;
    }
    s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_SUCCESS;
    return TRUE;
}
static BOOLEAN RcdNtStartIo(PVOID extension,PSCSI_REQUEST_BLOCK s)
{
    PRCDNT_ADAPTER adapter=(PRCDNT_ADAPTER)extension;
    PRCDNT_UNIT a=NULL;
    ULONG i;
    ULONG length,lba;
    BOOLEAN leased=FALSE;
    s->ScsiStatus=SCSISTAT_GOOD;s->SrbStatus=SRB_STATUS_INVALID_REQUEST;
    if(s->TargetId<RCD04_SLOT_COUNT)a=&adapter->Units[s->TargetId];
    if(s->Function==SRB_FUNCTION_RESET_BUS && s->PathId==0){
        for(i=0;i<RCD04_SLOT_COUNT;++i){
            adapter->Units[i].ReadBlockBytes=2048UL;
            RcdNtClearSense(&adapter->Units[i]);Cancel(&adapter->Units[i],SRB_STATUS_BUS_RESET);
        }
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_SUCCESS;
    }else if(s->Function==SRB_FUNCTION_IO_CONTROL){
        if(RcdNtTimerUnit(adapter)!=NULL){
            s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_BUSY;
        }else Rcd09Control(&adapter->Probe,s);
    }else if(s->PathId!=0 || !a || s->Lun!=0){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_NO_DEVICE;
    }else if(s->Function==SRB_FUNCTION_ABORT_COMMAND){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_ABORT_FAILED;
        if(a->PendingRead && s->NextSrb==a->PendingRead){
            Cancel(a,SRB_STATUS_ABORTED);s->SrbStatus=SRB_STATUS_SUCCESS;
        }
    }else if(RcdNtTimerUnit(adapter)!=NULL){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_BUSY;
    }else if(s->Function==SRB_FUNCTION_EXECUTE_SCSI){
        if(a->Target){++adapter->Probe.Commands;
            if(s->CdbLength>=6 && s->Cdb[0]==0x12)++adapter->Probe.InquiryEnabled;
        }
        if(RcdNtMail[a->Target])leased=(BOOLEAN)RcdFileAcquireAt(a->Target);
        if(leased)RcdNtSyncBlockMode(a);
        if(RcdNtMail[a->Target] && !leased){
            s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_BUSY;
        }else if(leased && s->CdbLength>=6 && s->Cdb[0]==0x1B &&
                 (s->Cdb[4]&3)==2){
            if(RcdNtQueueEject(a,s))leased=FALSE; /* worker now owns Gate */
        }else if(RcdNtIsRead(s) && RcdNtMediaReady(a,s)){
            lba=RcdNtTraceLba(a,s);length=RcdNtBackendLength(a,s,lba);
            if(length && leased){
                a->PendingRead=s;a->TimerArmed=TRUE;
                ++a->Id;if(!a->Id)++a->Id;
                a->Lba=lba;a->Length=length;a->Generation=RcdFileObserveAt(a->Target,9);
                switch(Rcd08RawCdbType(s->Cdb,s->CdbLength)){
                case RCD08_RAW_TYPE_MODE1:a->ReadOperation=RCD04_READ_RAW_MODE1;break;
                case RCD08_RAW_TYPE_XA1:a->ReadOperation=RCD04_READ_RAW_XA1;break;
                case RCD08_RAW_TYPE_XA2:a->ReadOperation=RCD04_READ_RAW_XA2;break;
                default:a->ReadOperation=(RcdNtBlockBytes(a)==2352UL &&
                    (s->Cdb[0]==0x28 || s->Cdb[0]==0xA8))?
                    RCD04_READ_RAW_BLOCK:RCD04_READ;break;
                }
                a->StartTick=RcdFileObserveAt(a->Target,6);a->Published=FALSE;a->Ready=FALSE;
                s->SrbStatus=SRB_STATUS_PENDING;TryPublish(a);
                ScsiPortNotification(RequestTimerCall,extension,RcdNtReadTimer,RCDNT_READ_DELAY_US);
                return TRUE;
            }
            RcdNtExecute(a,s);
        }else if(!RcdNtIsRead(s))RcdNtExecute(a,s);
        if(a->PendingRead==s && a->TimerArmed)return TRUE; /* SUB owns Gate */
        if(leased)RcdFileReleaseAt(a->Target);
    }else if(s->Function==SRB_FUNCTION_FLUSH || s->Function==SRB_FUNCTION_SHUTDOWN){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_SUCCESS;
    }else s->DataTransferLength=0;
    ScsiPortNotification(RequestComplete,extension,s);
    if(!RcdNtTimerUnit(adapter))ScsiPortNotification(NextRequest,extension);
    return TRUE;
}
static BOOLEAN RcdNtInitialize(PVOID extension)
{
    PRCDNT_ADAPTER a=(PRCDNT_ADAPTER)extension;ULONG i;
    RcdNtZero(extension,sizeof(RCDNT_ADAPTER));
    for(i=0;i<RCD04_SLOT_COUNT;++i){
        a->Units[i].Owner=extension;a->Units[i].Target=i;
        a->Units[i].ReadBlockBytes=2048UL;
    }
    Rcd09Boot(&a->Probe);
    return TRUE;
}
static BOOLEAN RcdNtResetBus(PVOID extension,ULONG path)
{
    PRCDNT_ADAPTER a=(PRCDNT_ADAPTER)extension;ULONG i;
    if(path)return FALSE;
    for(i=0;i<RCD04_SLOT_COUNT;++i){
        a->Units[i].ReadBlockBytes=2048UL;
        RcdNtClearSense(&a->Units[i]);Cancel(&a->Units[i],SRB_STATUS_BUS_RESET);
    }
    return TRUE;
}
static ULONG
RcdNtFindAdapter(PVOID DeviceExtension, PVOID HwContext,
                 PVOID BusInformation, PCHAR ArgumentString,
                 PPORT_CONFIGURATION_INFORMATION ConfigInfo,
                 PBOOLEAN Again)
{
    (void)DeviceExtension;
    (void)HwContext;
    (void)BusInformation;
    (void)ArgumentString;

    *Again = FALSE;
    /* Register exactly one software adapter on the first ISA bus.
       Do not probe, map or reserve any physical hardware resources. */
    if (ConfigInfo->SystemIoBusNumber != 0) return SP_RETURN_NOT_FOUND;
    ConfigInfo->NumberOfBuses = 1;
    ConfigInfo->MaximumNumberOfTargets = 8;
    ConfigInfo->InitiatorBusId[0] = 7;
    ConfigInfo->MaximumTransferLength = 64 * 1024UL;
    ConfigInfo->AlignmentMask = 0;
    ConfigInfo->ScatterGather = FALSE;
    ConfigInfo->Master = FALSE;
    ConfigInfo->CachesData = FALSE;
    return SP_RETURN_FOUND;
}


ULONG DriverEntry(PVOID object,PVOID registry)
{
    HW_INITIALIZATION_DATA init;
    ULONG status,inc,i;
    volatile RCD04_MAIL *m;
    RcdNtZero(&init,sizeof(init));
    init.HwInitializationDataSize=sizeof(init);
    init.AdapterInterfaceType=Isa;
    init.DeviceExtensionSize=sizeof(RCDNT_ADAPTER);
    init.MapBuffers=TRUE;
    init.HwFindAdapter=RcdNtFindAdapter;init.HwInitialize=RcdNtInitialize;
    init.HwStartIo=RcdNtStartIo;init.HwResetBus=RcdNtResetBus;
    status=ScsiPortInitialize(object,registry,&init,NULL);
    if(status==0){
        for(i=0;i<RCD04_SLOT_COUNT;++i){
            m=RcdFileStartAt(i);
            if(m && m->Abi==RCD04_MAIL_ABI){
                inc=RcdFileObserveAt(i,7);
                if(inc && inc<=1000000UL){
                    BackendTicks=RCDNT_TICKS(RCDNT_BACKEND_MS,inc);RcdNtMail[i]=m;
                }
            }
        }
    }
    return status;
}
