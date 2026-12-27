/* NT06d: CloneCD base map adapter. Shared parser and extension validator.
 * User-mode only. NT ABI5 retains CCD identity with relative IMG geometry.
 * SUB and extra INDEX metadata are validated, not sent to the driver yet.
 * Full TOC uses the retained track map; real subchannel responses remain NT08d. */
#ifndef RCD_NT06_CCD_MAP_H
#define RCD_NT06_CCD_MAP_H
#include "CUE_CONTROL.H"
#include "../../SECTOR/SUBCHANNEL.H"

static int Rcd06CcdFromPacket(const void *packet,unsigned long bytes,
                              unsigned long min,unsigned long max,
                              RCD06_MULTI_GEOMETRY *out)
{
    const RCD_DISC_MAP_HEADER *h=(const RCD_DISC_MAP_HEADER*)packet;
    const RCD_DISC_FILE_DESC *f;
    const RCD_DISC_TRACK_DESC *t;
    unsigned long base,i;
    if(!h || !out || bytes<sizeof(*h) || h->FileCount!=1 ||
       !h->TrackCount || h->TrackCount>RCD_DISC_MAP_MAX_TRACKS ||
       h->Version!=RCD_DISC_MAP_VERSION_CCD ||
       h->ImageType!=RCD_IMAGE_TYPE_CCD)return 0;
    /* RcdCcdExtraAt only inspects the packet, despite its legacy
     * non-const signature. The shared helper checks total length,
     * sorted INDEX records, ranges and optional 96-byte SUB size. */
    if(!RcdCcdExtraAt((PRCD_DISC_MAP_HEADER)h,bytes))return 0;
    base=sizeof(*h)+sizeof(*f)+h->TrackCount*sizeof(*t);
    f=(const RCD_DISC_FILE_DESC*)(h+1);
    t=(const RCD_DISC_TRACK_DESC*)(f+1);
    if(f->SectorSize!=2352UL || f->FrameCount!=h->LeadOutLba)return 0;
    for(i=0;i<h->TrackCount;++i)
        if(t[i].Pregap || t[i].Postgap)return 0;
    if(!Rcd06MultiFromBase(h,base,min,max,out))return 0;
    out->Layout=RCD06_LAYOUT_CCD;
    return Rcd06MultiValid(out,min,max);
}
/* User-mode: reuse validated RMAP extension, converting just the path. */
static int Rcd06CcdFillMeta(const RCD_DISC_CCD_EXTRA *x,RCD06_CCD_META *m,ULONG bytes)
{
    ULONG n;
    if(!x || !m || x->IndexCount>RCD_CCD_MAX_INDEX_RECORDS)return 0;
    n=RCD06_CCD_META_BYTES(x->IndexCount);
    if(bytes!=n)return 0;
    memset(m,0,n);
    if(x->SubPath[0] && !MultiByteToWideChar(CP_ACP,0,x->SubPath,-1,
                                  m->SubPath,RCD04_PATH_CHARS))return 0;
    m->SubBytes=x->SubBytes;m->IndexCount=x->IndexCount;
    memcpy(m+1,x+1,x->IndexCount*sizeof(RCD_DISC_CCD_INDEX));
    return 1;
}
#endif
