#ifndef RCD_MDS_SUB_OFFSET_H
#define RCD_MDS_SUB_OFFSET_H
#include "../NRG/TRACK_BYTE_OFFSETS.H"

/* Validated Win9x RMAP; v1 with SUBCHANNEL/2448 is MDS v1.
 * Relative gaps are excluded, exactly as in the NT stored-frame view.
 * v5/v8 single cooked tracks have zero-based relative addressing. */
static int RcdMdsMapSubOffset(PRCD_DISC_MAP_HEADER h,ULONG bytes,ULONG lba,
                              PULONG off,PULONG fi,PULONG fileBytes)
{
    PRCD_DISC_FILE_DESC files,f;
    PRCD_DISC_TRACK_DESC tracks,t,next;
    ULONG i,end,physicalEnd,delta,base;
    ULONGLONG pos;
    if(!h || !off || !fi || !fileBytes || bytes<sizeof(*h) ||
       h->Signature!=RCD_DISC_MAP_SIGNATURE ||
       h->ImageType!=RCD_IMAGE_TYPE_CUE_BIN ||
       !h->FileCount || h->FileCount>RCD_DISC_MAP_MAX_FILES ||
       !h->TrackCount || h->TrackCount>RCD_DISC_MAP_MAX_TRACKS ||
       lba>=h->LeadOutLba)return 0;
    if(h->Version!=RCD_DISC_MAP_VERSION &&
       h->Version!=RCD_DISC_MAP_VERSION_MDS_ERR &&
       h->Version!=RCD_DISC_MAP_VERSION_MDS_DPM &&
       !RCD_DISC_IS_MDS_V2(h->Version))return 0;
    base=sizeof(*h)+h->FileCount*sizeof(*files)+h->TrackCount*sizeof(*tracks);
    if(bytes<base || (RCD_DISC_IS_MDS_V2_MULTI(h->Version) &&
       bytes-base<h->TrackCount*sizeof(RCD_DISC_NRG_OFFSET)))return 0;
    files=(PRCD_DISC_FILE_DESC)((PUCHAR)h+sizeof(*h));
    tracks=(PRCD_DISC_TRACK_DESC)(files+h->FileCount);
    for(i=0;i<h->TrackCount;++i){
        t=&tracks[i];
        end=i+1<h->TrackCount?tracks[i+1].DiscStartLba:h->LeadOutLba;
        if(lba>=t->DiscStartLba && lba<end)break;
    }
    if(i==h->TrackCount || t->FileIndex>=h->FileCount ||
       !(t->Flags&RCD_TRACK_FLAG_SUBCHANNEL) ||
       (t->SectorSize!=2448UL &&
        !(t->SectorSize==2144UL && RCD_DISC_IS_MDS_V2(h->Version))))return 0;
    f=&files[t->FileIndex];
    if(f->SizeHigh || f->SectorSize!=t->SectorSize)return 0;
    if(!RCD_DISC_IS_MDS_V2_MULTI(h->Version)){
        physicalEnd=f->FrameCount;
        if(i+1<h->TrackCount && tracks[i+1].FileIndex==t->FileIndex){
            next=&tracks[i+1];
            physicalEnd=next->Index00!=RCD_DISC_TIME_NONE?next->Index00:next->Index01;
        }
        delta=lba-t->DiscStartLba;
        if(t->Index01>=physicalEnd || delta>=physicalEnd-t->Index01)return 0;
    }
    pos=RcdDiscTrackByteOffset(h,t,lba);
    if(pos>(ULONGLONG)f->SizeLow ||
       t->SectorSize>f->SizeLow-(ULONG)pos)return 0;
    *off=(ULONG)pos+t->SectorSize-96UL;*fi=t->FileIndex;*fileBytes=f->SizeLow;
    return 1;
}
#endif
