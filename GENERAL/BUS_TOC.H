/* Shared Win95/98 TOC adapter. Normalize committed mount geometry,
 * then call the same byte encoder as NT. No image I/O or parser changes. */
#ifndef RCD_GENERAL_RCD_BUS_TOC_CORE_H
#define RCD_GENERAL_RCD_BUS_TOC_CORE_H
#include "TOC_REPLIES.H"
#include "TOC_ADDRESS.H"

static NTSTATUS
RcdReadDiscToc(PRCD_UNIT_STATE Unit,PVOID Srb,PUCHAR Cdb,ULONG Target)
{
    const RCD_DISC_MAP_HEADER *hdr=NULL;
    const RCD_DISC_TRACK_DESC *src=NULL;
    const RCD_MDX_MULTI_DISC *disc=NULL;
    PRCD_DISC_TRACK_DESC tracks;
    PUCHAR reply;
    ULONG count=1,lead,i,base,cap,size;
    UCHAR format;
    if(!Unit || !Unit->MediaPresent || !Unit->SectorCount){
        RcdScsiCheckUnit(Srb,Target,0x02,0x3A,0);return STATUS_DEVICE_NOT_READY;
    }
    if(((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET]<10)goto invalid;
    format=(UCHAR)RcdTocFormat(Cdb);
    if(format>2)goto invalid;
    lead=Unit->SectorCount;
    if(Unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI){
        const RCD_MDX_MULTI_RUNTIME *rt=(const RCD_MDX_MULTI_RUNTIME*)Unit->DiscMap;
        if(!rt || rt->Magic!=RCD_MDX_MULTI_RUNTIME_MAGIC || !rt->Disc)goto invalid;
        disc=rt->Disc;count=disc->TrackCount;lead=disc->LeadOutLba;
    }else if(Unit->MountedImageType==RCD_IMAGE_TYPE_CUE_BIN){
        hdr=(const RCD_DISC_MAP_HEADER*)Unit->DiscMap;
        if(!hdr || Unit->DiscMapBytes<sizeof(*hdr) ||
           hdr->Signature!=RCD_DISC_MAP_SIGNATURE ||
           (hdr->ImageType!=RCD_IMAGE_TYPE_CUE_BIN &&
            hdr->ImageType!=RCD_IMAGE_TYPE_CCD &&
            hdr->ImageType!=RCD_IMAGE_TYPE_NRG) ||
           !hdr->FileCount || hdr->FileCount>RCD_DISC_MAP_MAX_FILES ||
           !hdr->TrackCount || hdr->TrackCount>RCD_DISC_MAP_MAX_TRACKS)goto invalid;
        base=sizeof(*hdr)+hdr->FileCount*sizeof(RCD_DISC_FILE_DESC);
        if(base+hdr->TrackCount*sizeof(*src)>Unit->DiscMapBytes ||
           base+hdr->TrackCount*sizeof(*src)>hdr->TotalBytes)goto invalid;
        src=(const RCD_DISC_TRACK_DESC*)((const UCHAR*)hdr+base);
        count=hdr->TrackCount;lead=hdr->LeadOutLba;
    }else if(Unit->MountedImageType==RCD_IMAGE_TYPE_MDX){
        const RCD_MDX_RUNTIME *rt=(const RCD_MDX_RUNTIME*)Unit->DiscMap;
        if(!rt)goto invalid;
        lead=rt->Image.SectorCount;
    }else if(Unit->MountedImageType!=RCD_IMAGE_TYPE_ISO)goto invalid;
    if(!count || count>RCD_DISC_MAP_MAX_TRACKS || !lead)goto invalid;
    cap=(ULONG)RcdFullTocRequired(count);
    tracks=(PRCD_DISC_TRACK_DESC)ExAllocatePool(NonPagedPool,count*sizeof(*tracks)+cap);
    if(!tracks){
        RcdScsiCheckUnit(Srb,Target,0x04,0x44,0);return STATUS_INSUFFICIENT_RESOURCES;
    }
    reply=(PUCHAR)(tracks+count);
    RtlZeroMemory(tracks,count*sizeof(*tracks));
    for(i=0;i<count;++i){
        if(src){
            tracks[i].Number=src[i].Number;
            tracks[i].Flags=src[i].Flags;
            tracks[i].DiscStartLba=RcdTocIndex01Lba(src[i].DiscStartLba,src[i].Pregap,
                                        RCD_DISC_IS_MDS_V2_MULTI(hdr->Version));
        }else if(disc){
            tracks[i].Number=disc->Tracks[i].Number;
            tracks[i].Flags=disc->Tracks[i].Audio?RCD_TRACK_FLAG_AUDIO:RCD_TRACK_FLAG_DATA;
            tracks[i].DiscStartLba=disc->Tracks[i].Index01Lba;
        }else{
            tracks[i].Number=1;tracks[i].Flags=RCD_TRACK_FLAG_DATA;
            tracks[i].DiscStartLba=0;
        }
    }
    size=RcdBuildDiscToc(tracks,count,lead,format,Cdb[6],
                         (BOOLEAN)((Cdb[1]&2)!=0),reply,cap);
    if(!size){ExFreePool(tracks);goto invalid;}
    RcdCopyScsiData(Srb,reply,size,RcdGetBe16(Cdb+7));
    ExFreePool(tracks);
    return STATUS_SUCCESS;
invalid:
    RcdScsiCheckUnit(Srb,Target,0x05,0x24,0);return STATUS_INVALID_PARAMETER;
}
#endif
