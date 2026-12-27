/* NT06f: existing NRG RMAP v2 -> NT ABI4 absolute geometry.
 * FileBytes is the payload boundary, NOT the physical NRG file size. */
#ifndef RCD_NT06_NRG_MAP_H
#define RCD_NT06_NRG_MAP_H
#include "MULTI_CUE.H"
static int Rcd06NrgFromPacket(const void *packet,unsigned long bytes,
                              unsigned long min,unsigned long max,
                              RCD06_MULTI_GEOMETRY *out)
{
    const RCD_DISC_MAP_HEADER *h=(const RCD_DISC_MAP_HEADER*)packet;
    const RCD_DISC_NRG_OFFSET *offsets;
    unsigned long base,i;
    if(!h || !out || bytes<sizeof(*h) ||
       h->Version!=RCD_DISC_MAP_VERSION_NRG ||
       h->ImageType!=RCD_IMAGE_TYPE_NRG || h->TotalBytes!=bytes ||
       !h->FileCount || h->FileCount>3 ||
       !h->TrackCount || h->TrackCount>RCD_DISC_MAP_MAX_TRACKS)return 0;
    base=sizeof(*h)+h->FileCount*sizeof(RCD_DISC_FILE_DESC)+
         h->TrackCount*sizeof(RCD_DISC_TRACK_DESC);
    if(bytes!=base+h->TrackCount*sizeof(*offsets) ||
       !Rcd06CopyBase(h,base,out))return 0;
    offsets=(const RCD_DISC_NRG_OFFSET*)((const unsigned char*)h+base);
    out->Layout=RCD06_LAYOUT_NRG_ABS;
    for(i=0;i<h->TrackCount;++i)out->Offsets[i]=offsets[i];
    return Rcd06MultiValid(out,min,max);
}
#endif
