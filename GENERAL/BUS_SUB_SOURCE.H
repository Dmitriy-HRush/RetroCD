/* Geometry-only source selection; same media lifetime as TOC lookup.
 * Worker repeats selection under existing file/queue ownership. */
#ifndef RCD_BUS_SUB_SOURCE_H
#define RCD_BUS_SUB_SOURCE_H
#include "../FORMATS/MDS/SUB_OFFSET.H"
#define RCD_BUS_SUB_NONE 0
#define RCD_BUS_SUB_CCD 1
#define RCD_BUS_SUB_MDS 2
#define RCD_BUS_SUB_MDX 3
#define RCD_BUS_SUB_MULTI 4
static int RcdBusSubSource(PRCD_UNIT_STATE unit,ULONG lba,
                            PULONG offset,PULONG fi,PULONG fileBytes)
{
    PRCD_MDX_RUNTIME mdx;
    RCD_MDX_MULTI_RUNTIME *multi;
    if(!unit || !unit->Active || !unit->MediaPresent)return RCD_BUS_SUB_NONE;
    if(unit->CcdSubHandle && lba<unit->CcdSubBytes/96UL){
        *offset=lba*96UL;*fileBytes=unit->CcdSubBytes;*fi=0;
        return RCD_BUS_SUB_CCD;
    }
    if(!unit->DiscMap)return RCD_BUS_SUB_NONE;
    if(unit->MountedImageType==RCD_IMAGE_TYPE_CUE_BIN &&
       RcdMdsMapSubOffset((PRCD_DISC_MAP_HEADER)unit->DiscMap,
                           unit->DiscMapBytes,lba,offset,fi,fileBytes))
        return RCD_BUS_SUB_MDS;
    if(unit->MountedImageType==RCD_IMAGE_TYPE_MDX){
        mdx=(PRCD_MDX_RUNTIME)unit->DiscMap;
        if(lba<mdx->Image.SectorCount && RcdMdxImageHasSub(&mdx->Image))
            return RCD_BUS_SUB_MDX;
    }
    if(unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI){
        multi=(RCD_MDX_MULTI_RUNTIME*)unit->DiscMap;
        if(RcdMultiHasSub(multi,lba))return RCD_BUS_SUB_MULTI;
    }
    return RCD_BUS_SUB_NONE;
}
static int RcdBusHasSubAt(PRCD_UNIT_STATE unit,ULONG lba)
{
    ULONG off,fi,size;
    return RcdBusSubSource(unit,lba,&off,&fi,&size)!=RCD_BUS_SUB_NONE;
}
/* Mount-time diagnostic capability, not per-LBA admission. */
static int RcdBusHasAnySub(PRCD_UNIT_STATE unit)
{
    PRCD_DISC_MAP_HEADER h;
    PRCD_DISC_TRACK_DESC t;
    RCD_MDX_MULTI_RUNTIME *multi;
    ULONG i;
    if(unit->CcdSubHandle)return 1;
    if(!unit->DiscMap)return 0;
    if(unit->MountedImageType==RCD_IMAGE_TYPE_MDX)
        return RcdMdxImageHasSub(&((PRCD_MDX_RUNTIME)unit->DiscMap)->Image);
    if(unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI){
        multi=(RCD_MDX_MULTI_RUNTIME*)unit->DiscMap;
        for(i=0;i<multi->Disc->TrackCount;++i)
            if(RcdMdxImageHasSub(&multi->Disc->Tracks[i].Image))return 1;
    }else if(unit->MountedImageType==RCD_IMAGE_TYPE_CUE_BIN){
        h=(PRCD_DISC_MAP_HEADER)unit->DiscMap;
        if(h->Signature!=RCD_DISC_MAP_SIGNATURE ||
           h->ImageType!=RCD_IMAGE_TYPE_CUE_BIN)return 0;
        t=(PRCD_DISC_TRACK_DESC)((PUCHAR)(h+1)+
                                h->FileCount*sizeof(RCD_DISC_FILE_DESC));
        for(i=0;i<h->TrackCount;++i)
            if((t[i].Flags&RCD_TRACK_FLAG_SUBCHANNEL) &&
               (t[i].SectorSize==2448UL || t[i].SectorSize==2144UL))return 1;
    }
    return 0;
}
#endif
