/* NT06a: pure geometry adapter for the first supported CUE subset.
 * Input is an aligned, caller-owned RMAP packet. No path conversion,
 * file open, kernel state or IOCTL dispatch here. x86 unsigned long.
 * This deliberately accepts only one BINARY file and one MODE1 track
 * starting at INDEX 01 00:00:00, without gaps or extensions. */
#ifndef RCD_NT06_CUE_GEOMETRY_H
#define RCD_NT06_CUE_GEOMETRY_H
#include "../../GENERAL/RCDDISC.H"
#include "../../GENERAL/TRACK_ADDRESS.H"

typedef struct _RCD06_CUE_GEOMETRY {
    unsigned long LeadOutLba;
    unsigned long FileBytes;
    RCD_DISC_TRACK_DESC Track;
} RCD06_CUE_GEOMETRY;
#define RCD06_CUE_PACKET_BYTES (sizeof(RCD_DISC_MAP_HEADER)+ \
    sizeof(RCD_DISC_FILE_DESC)+sizeof(RCD_DISC_TRACK_DESC))
typedef char RCD06_CUE_PACKET_636[(RCD06_CUE_PACKET_BYTES==636)?1:-1];
typedef char RCD06_CUE_GEOMETRY_56[(sizeof(RCD06_CUE_GEOMETRY)==56)?1:-1];

static int Rcd06Terminated(const char *s,unsigned long n)
{
    unsigned long i;
    if(!n || !s[0])return 0;
    for(i=1;i<n;++i)if(!s[i])return 1;
    return 0;
}
static int Rcd06BinaryType(const char *s)
{
    const char *b="BINARY";
    unsigned long i;
    for(i=0;i<6;++i){
        char c=s[i];
        if(c>='a' && c<='z')c=(char)(c-'a'+'A');
        if(c!=b[i])return 0;
    }
    return s[6]==0;
}
static int Rcd06CueGeometry(const void *packet,unsigned long bytes,
                           unsigned long min,unsigned long max,
                           RCD06_CUE_GEOMETRY *out)
{
    const RCD_DISC_MAP_HEADER *h;
    const RCD_DISC_FILE_DESC *f;
    const RCD_DISC_TRACK_DESC *t;
    unsigned long stride,payload,count;
    if(!packet || !out || bytes!=RCD06_CUE_PACKET_BYTES)return 0;
    h=(const RCD_DISC_MAP_HEADER *)packet;
    if(h->Signature!=RCD_DISC_MAP_SIGNATURE ||
       h->Version!=RCD_DISC_MAP_VERSION || h->TotalBytes!=bytes ||
       h->ImageType!=RCD_IMAGE_TYPE_CUE_BIN || h->Target!=0 ||
       h->FileCount!=1 || h->TrackCount!=1 ||
       !Rcd06Terminated(h->CuePath,sizeof(h->CuePath)))return 0;
    f=(const RCD_DISC_FILE_DESC *)(h+1);
    t=(const RCD_DISC_TRACK_DESC *)(f+1);
    if(!Rcd06Terminated(f->Path,sizeof(f->Path)) ||
       !Rcd06BinaryType(f->Type) || f->SizeHigh || f->DiscBaseLba ||
       t->Number!=1 || t->FileIndex || t->Flags!=RCD_TRACK_FLAG_DATA ||
       t->Index00!=RCD_DISC_TIME_NONE || t->Index01 ||
       t->Pregap || t->Postgap || t->DiscStartLba)return 0;
    if(t->Mode==RCD_TRACK_MODE_MODE1_2048){stride=2048;payload=0;}
    else if(t->Mode==RCD_TRACK_MODE_MODE1_2352){stride=2352;payload=16;}
    else return 0;
    if(f->SectorSize!=stride || t->SectorSize!=stride ||
       t->PayloadOffset!=payload || t->PayloadSize!=2048 ||
       !f->SizeLow || f->SizeLow%stride)return 0;
    count=f->SizeLow/stride;
    if(count<min || count>max || count!=f->FrameCount ||
       count!=h->LeadOutLba)return 0;
    out->LeadOutLba=count;
    out->FileBytes=f->SizeLow;
    out->Track=*t;
    return 1;
}

/* Return physical address of a single cooked sector.
 * Only call with validated geometry; still check all arithmetic bounds.
 * Raw-sector integrity and exact read count belong to the I/O layer. */
static int Rcd06CuePayloadAt(const RCD06_CUE_GEOMETRY *g,
                             unsigned long lba,unsigned long *offset)
{
    unsigned long stride,base,payload;
    if(!g || !offset || lba>=g->LeadOutLba)return 0;
    stride=g->Track.SectorSize;payload=g->Track.PayloadOffset;
    if((stride!=2048 && stride!=2352) ||
       payload!=(stride==2048?0UL:16UL) ||
       g->Track.Index01 || g->Track.DiscStartLba ||
       g->FileBytes%stride || g->FileBytes/stride!=g->LeadOutLba)
        return 0;
    base=RCD_TRACK_INDEX01_BYTE_OFFSET((&g->Track),lba,unsigned long);
    if(g->FileBytes-base<stride || payload>stride-2048)return 0;
    *offset=base+payload;
    return 1;
}
#endif
