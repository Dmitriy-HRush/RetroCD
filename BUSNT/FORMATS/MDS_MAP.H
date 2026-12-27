/* NT06e: consume the existing MDS map, not the descriptor bytes.
 * Metadata suffixes validated using the Win9x helpers. Never interpret absolute MDF offsets as CUE. */
#ifndef RCD_NT06_MDS_MAP_H
#define RCD_NT06_MDS_MAP_H
#include "CUE_CONTROL.H"
#include "../../GENERAL/DPM_PROFILE_VALID.H"
#include "../../FORMATS/MDS/DPM_MAP.H"
#include "../../FORMATS/MDS/ERROR_MAP.H"

static int Rcd06MdsFromPacket(const void *packet,unsigned long bytes,
                              unsigned long min,unsigned long max,
                              RCD06_MULTI_GEOMETRY *out)
{
    const RCD_DISC_MAP_HEADER *h=(const RCD_DISC_MAP_HEADER*)packet;
    const RCD_DISC_NRG_OFFSET *offsets;
    unsigned long base,expected,i;
    int absolute,legacy;
    if(!h || !out || bytes<sizeof(*h) ||
       h->Signature!=RCD_DISC_MAP_SIGNATURE || h->Target ||
       h->ImageType!=RCD_IMAGE_TYPE_CUE_BIN || h->TotalBytes!=bytes ||
       !h->FileCount || h->FileCount>3 ||
       !h->TrackCount || h->TrackCount>RCD_DISC_MAP_MAX_TRACKS)return 0;
    absolute=RCD_DISC_IS_MDS_V2_MULTI(h->Version);
    legacy=h->Version==RCD_DISC_MAP_VERSION_MDS_V2 ||
           h->Version==RCD_DISC_MAP_VERSION_MDS_V2_DPM;
    if(!absolute && !legacy && h->Version!=RCD_DISC_MAP_VERSION &&
       h->Version!=RCD_DISC_MAP_VERSION_MDS_ERR &&
       h->Version!=RCD_DISC_MAP_VERSION_MDS_DPM)return 0;
    if(!absolute && h->FileCount!=1)return 0;
    base=sizeof(*h)+h->FileCount*sizeof(RCD_DISC_FILE_DESC)+
         h->TrackCount*sizeof(RCD_DISC_TRACK_DESC);
    expected=base+(absolute?h->TrackCount*sizeof(*offsets):0);
    if(bytes<expected)return 0;
    if(RCD_DISC_HAS_DPM(h->Version)){
        if(!RcdMdsDpmValid((PRCD_DISC_MAP_HEADER)h,bytes))return 0;
    }else if(h->Version==RCD_DISC_MAP_VERSION_MDS_ERR){
        if(!RcdMdsErrorsValid((PRCD_DISC_MAP_HEADER)h,bytes))return 0;
    }else if(bytes!=expected)return 0;
    if(!Rcd06CopyBase(h,base,out))return 0;
    out->Layout=(absolute || legacy)?RCD06_LAYOUT_MDS_ABS:RCD06_LAYOUT_MDS_REL;
    if(absolute){
        offsets=(const RCD_DISC_NRG_OFFSET*)((const unsigned char*)h+base);
        for(i=0;i<h->TrackCount;++i)out->Offsets[i]=offsets[i];
    }else if(legacy){
        /* RMAP v5/v8 is one 2144-byte track, offset zero. */
        if(h->TrackCount!=1 || out->Tracks[0].SectorSize!=2144 ||
           out->Tracks[0].Mode!=RCD_TRACK_MODE_MODE1_2048 ||
           out->Files[0].FileBytes%2144 ||
           out->Files[0].FrameCount!=h->LeadOutLba)return 0;
    }
    return Rcd06MultiValid(out,min,max);
}

/* Called after successful Rcd06MdsFromPacket. Preserve read-error or DPM
 * metadata and source version. */
static ULONG Rcd06MdsMetaSize(const RCD_DISC_MAP_HEADER *h,ULONG bytes)
{
    const RCD_DISC_MDS_ERRORS *e;
    const RCD_DPM_PROFILE *dpm;
    if(!h || bytes<sizeof(*h) || h->TotalBytes!=bytes)return 0;
    if(RCD_DISC_HAS_DPM(h->Version)){
        if(!RcdMdsDpmValid((PRCD_DISC_MAP_HEADER)h,bytes))return 0;
        dpm=RcdMdsDpmAt((PRCD_DISC_MAP_HEADER)h,bytes);
        return sizeof(RCD06_MDS_META)+sizeof(*dpm)+dpm->EntryCount*sizeof(ULONG);
    }
    if(h->Version!=RCD_DISC_MAP_VERSION_MDS_ERR)return RCD06_MDS_META_BYTES(0);
    if(!RcdMdsErrorsValid((PRCD_DISC_MAP_HEADER)h,bytes))return 0;
    e=RcdMdsErrorsAt((PRCD_DISC_MAP_HEADER)h,bytes);
    return RCD06_MDS_META_BYTES(e->ErrorCount);
}
static int Rcd06MdsFillMeta(const RCD_DISC_MAP_HEADER *h,ULONG bytes,
                             RCD06_MDS_META *m,ULONG capacity)
{
    ULONG size,i;
    const UCHAR *dpm;
    UCHAR *out;
    const RCD_DISC_MDS_ERRORS *e;
    const ULONG *src;
    ULONG *dst;
    size=Rcd06MdsMetaSize(h,bytes);
    if(!m || !size || capacity!=size)return 0;
    m->SourceVersion=h->Version;m->ErrorCount=0;
    if(h->Version==RCD_DISC_MAP_VERSION_MDS_ERR){
        e=RcdMdsErrorsAt((PRCD_DISC_MAP_HEADER)h,bytes);
        m->ErrorCount=e->ErrorCount;
        src=(const ULONG*)(e+1);dst=(ULONG*)(m+1);
        for(i=0;i<e->ErrorCount;++i)dst[i]=src[i];
    }else if(RCD_DISC_HAS_DPM(h->Version)){
        dpm=(const UCHAR*)RcdMdsDpmAt((PRCD_DISC_MAP_HEADER)h,bytes);
        out=(UCHAR*)(m+1);
        for(i=0;i<size-sizeof(*m);++i)out[i]=dpm[i];
    }
    return 1;
}
#endif
