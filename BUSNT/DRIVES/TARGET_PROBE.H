/* Empty enumeration-only Target 1. Never call RCDFILE, audio, media gate,
 * or touch Target 0 sense/geometry. Include after RcdNtReply and sense encoder. */
#ifndef RCD09_PROBE_H
#define RCD09_PROBE_H
#include "ADAPTER_CONTROL.H"

#include "TARGET_STATE.H"

/* Adapter-wide control and exactly one LUN; do not capture Target 0. */
static int Rcd09OwnsSrb(PSCSI_REQUEST_BLOCK s)
{
    return s->Function==SRB_FUNCTION_IO_CONTROL ||
           (s->PathId==0 && s->TargetId==RCD09_TARGET && s->Lun==0);
}

static VOID Rcd09ClearSense(RCD09_PROBE *probe)
{
    probe->Key=probe->Asc=0;
}

static VOID Rcd09Control(RCD09_PROBE *probe,PSCSI_REQUEST_BLOCK s)
{
    RCD09_CONTROL c;
    ULONG i;
    s->SrbStatus=SRB_STATUS_INVALID_REQUEST;
    if(!s->DataBuffer || s->DataTransferLength!=sizeof(c))goto invalid;
    RcdNtCopy(&c,(const UCHAR*)s->DataBuffer,sizeof(c));
    if(c.HeaderLength!=RCD09_HEADER_BYTES || c.Length!=RCD09_PAYLOAD_BYTES ||
       c.ReturnCode!=RCD09_PENDING || c.Version!=RCD09_VERSION)goto invalid;
    for(i=0;i<8;++i)if(c.Signature[i]!=(UCHAR)RCD09_SIGNATURE[i])goto invalid;
    /* Boot pool is immutable until reboot. Reject even idempotent legacy
     * enable/disable commands; the class may already own the target. */
    if(c.ControlCode!=RCD09_QUERY || !probe->Enabled)goto invalid;
    c.ReturnCode=RCD09_ACK;
    c.Enabled=probe->Enabled;
    c.InquiryEnabled=probe->InquiryEnabled;
    c.InquiryDisabled=probe->InquiryDisabled;
    c.Commands=probe->Commands;
    RcdNtCopy(s->DataBuffer,(const UCHAR*)&c,sizeof(c));
    s->SrbStatus=SRB_STATUS_SUCCESS;
    return;
invalid:
    s->DataTransferLength=0;
}

static VOID Rcd09Check(RCD09_PROBE *probe,PSCSI_REQUEST_BLOCK s,UCHAR key,UCHAR asc)
{
    probe->Key=key;probe->Asc=asc;
    s->ScsiStatus=SCSISTAT_CHECK_CONDITION;
    s->SrbStatus=SRB_STATUS_ERROR;s->DataTransferLength=0;
    if(!(s->SrbFlags&SRB_FLAGS_DISABLE_AUTOSENSE) && s->SenseInfoBuffer &&
       s->SenseInfoBufferLength>=RCD_MMC_SENSE_BYTES){
        RcdFillSenseEx((PUCHAR)s->SenseInfoBuffer,RCD_MMC_SENSE_BYTES,key,asc,0,FALSE,0);
        s->SrbStatus|=SRB_STATUS_AUTOSENSE_VALID;
        Rcd09ClearSense(probe);
    }
}

static VOID Rcd09Target(RCD09_PROBE *probe,PSCSI_REQUEST_BLOCK s)
{
    static const UCHAR inquiry[36]=RCD_CD_INQUIRY_BYTES("RETROCD ","NT09 Probe CD   ","0001");
    UCHAR op,page,pc,reply[64];
    ULONG size,allocation;
    if(s->Function==SRB_FUNCTION_EXECUTE_SCSI && s->CdbLength>=6 && s->Cdb[0]==0x12){
        if(probe->Enabled)++probe->InquiryEnabled;
        else ++probe->InquiryDisabled;
    }
    if(!probe->Enabled){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_NO_DEVICE;return;
    }
    if(s->Function==SRB_FUNCTION_FLUSH || s->Function==SRB_FUNCTION_SHUTDOWN){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_SUCCESS;return;
    }
    if(s->Function!=SRB_FUNCTION_EXECUTE_SCSI){
        s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_INVALID_REQUEST;return;
    }
    ++probe->Commands;
    if(s->CdbLength<6)goto bad;
    op=s->Cdb[0];
    /* Exactly the shared empty-media policy, with no worker consultation. */
    if(RcdMmcNtNeedsMedia(op)){
        Rcd09Check(probe,s,0x02,RCD_MMC_NO_MEDIA);return;
    }
    switch(op){
    case 0x12:
        if(!RcdScsiInquiryValid(s->Cdb,s->CdbLength))goto bad;
        RcdNtReply(s,inquiry,sizeof(inquiry),s->Cdb[4]);return;
    case 0x03:
        RcdFillSenseEx(reply,RCD_MMC_SENSE_BYTES,probe->Key,probe->Asc,0,FALSE,0);
        RcdNtReply(s,reply,RCD_MMC_SENSE_BYTES,s->Cdb[4]);
        if(s->SrbStatus==SRB_STATUS_SUCCESS || s->SrbStatus==SRB_STATUS_DATA_OVERRUN)
            Rcd09ClearSense(probe);
        return;
    case 0x1A:case 0x5A:
        if(!RcdMmcModeCdbValid(s->Cdb,s->CdbLength))goto bad;
        page=s->Cdb[2]&0x3F;pc=s->Cdb[2]&0xC0;
        if(pc==0xC0 || (page!=0 && page!=0x2A && page!=0x3F &&
                        !(op==0x1A && page==0x0E)))goto bad;
        if(page==0x0E){Rcd09Check(probe,s,0x02,RCD_MMC_NO_MEDIA);return;}
        size=RcdMmcModeHeader(reply,op==0x5A,!(s->Cdb[1]&8),2048UL);
        if(page==0x2A || page==0x3F)size+=RcdMmcMode2a(reply+size,pc,0,1);
        RcdMmcModeFinish(reply,op==0x5A,size);
        allocation=op==0x1A?s->Cdb[4]:RcdGetBe16(s->Cdb+7);
        RcdNtReply(s,reply,size,allocation);return;
    case 0x46:
        if(!RcdScsiConfigurationValid(s->CdbLength))goto bad;
        size=RcdBuildCdConfiguration(reply);
        RcdNtReply(s,reply,size,RcdGetBe16(s->Cdb+7));return;
    case 0x1E:
        if(s->Cdb[4]&0xFE)goto bad;
        break; /* empty probe has no media to lock */
    case 0x1B:break; /* no medium, no worker eject or audio */
    case 0x4E:
        if(s->CdbLength<10)goto bad;
        break;
    default:Rcd09Check(probe,s,0x05,RCD_MMC_ILLEGAL_OPCODE);return;
    }
    s->DataTransferLength=0;s->SrbStatus=SRB_STATUS_SUCCESS;return;
bad:
    Rcd09Check(probe,s,0x05,RCD_MMC_BAD_FIELD);
}
#endif
