/* NT06e: shared NT map for relative CUE/CCD/MDS v1 and absolute MDS v2. */
#ifndef RCD_NT06_MULTI_CUE_H
#define RCD_NT06_MULTI_CUE_H
#include "CUE_GEOMETRY.H"
#define RCD06_LAYOUT_CUE 0UL
#define RCD06_LAYOUT_MDS_REL 1UL
#define RCD06_LAYOUT_MDS_ABS 2UL
#define RCD06_LAYOUT_NRG_ABS 3UL
/* CCD uses the same relative geometry, retaining validated format identity. */
#define RCD06_LAYOUT_CCD 4UL
typedef struct _RCD06_FILE_GEOMETRY {
    unsigned long FileBytes,SectorSize,FrameCount,DiscBaseLba;
} RCD06_FILE_GEOMETRY;
typedef struct _RCD06_MULTI_GEOMETRY {
    unsigned long LeadOutLba,FileCount,TrackCount;
    RCD06_FILE_GEOMETRY Files[RCD_DISC_MAP_MAX_FILES];
    RCD_DISC_TRACK_DESC Tracks[RCD_DISC_MAP_MAX_TRACKS];
    unsigned long Layout;
    RCD_DISC_NRG_OFFSET Offsets[RCD_DISC_MAP_MAX_TRACKS];
} RCD06_MULTI_GEOMETRY;

/* 96-byte suffix is transport only; never expose it as cooked data. */
static int Rcd06TrackModeValid(const RCD_DISC_TRACK_DESC *t,unsigned long layout)
{
    unsigned long stride=t->SectorSize,sub=0,main=stride;
    if(layout!=RCD06_LAYOUT_CUE){
        if(stride==2448){main=2352;sub=RCD_TRACK_FLAG_SUBCHANNEL;}
        if(stride==2144 && layout==RCD06_LAYOUT_MDS_ABS){
            main=2048;sub=RCD_TRACK_FLAG_SUBCHANNEL;
        }
    }
    switch(t->Mode){
    case RCD_TRACK_MODE_MODE1_2048:
        return main==2048 && !t->PayloadOffset && t->PayloadSize==2048 &&
               t->Flags==(RCD_TRACK_FLAG_DATA|sub);
    case RCD_TRACK_MODE_MODE1_2352:
        return main==2352 && t->PayloadOffset==16 && t->PayloadSize==2048 &&
               t->Flags==(RCD_TRACK_FLAG_DATA|sub);
    case RCD_TRACK_MODE_MODE2_2352:
        return main==2352 && t->PayloadOffset==24 && !t->PayloadSize &&
               t->Flags==(RCD_TRACK_FLAG_DATA|RCD_TRACK_FLAG_VAR_PAYLOAD|sub);
    case RCD_TRACK_MODE_AUDIO:
        return main==2352 && !t->PayloadOffset && t->PayloadSize==2352 &&
               t->Flags==(RCD_TRACK_FLAG_AUDIO|sub);
    }
    return 0;
}

/* MDS v2 offsets address physical storage start. NRG offsets address
 * INDEX01 and Postgap is excluded from recorded bytes. Both use bounded
 * 32-bit arithmetic so old kernel compilers need no CRT helpers. */
static int Rcd06AbsoluteValid(const RCD06_MULTI_GEOMETRY *g)
{
    const RCD_DISC_TRACK_DESC *t;
    const RCD06_FILE_GEOMETRY *f;
    unsigned long i,end,count,off,previousEnd=0,stride;
    int nrg=g->Layout==RCD06_LAYOUT_NRG_ABS;
    if(g->FileCount>3 || g->Tracks[0].DiscStartLba ||
       (nrg && (g->Tracks[0].Mode==RCD_TRACK_MODE_AUDIO ||
                g->Files[0].FileBytes>0x7FFFFFFFUL)))return 0;
    for(i=0;i<g->FileCount;++i){
        f=&g->Files[i];stride=f->SectorSize;
        if((stride!=2048 && stride!=2352 && stride!=2448 &&
            !(stride==2144 && !nrg)) ||
           !f->FileBytes || !f->FrameCount || f->FrameCount!=f->FileBytes/stride ||
           f->DiscBaseLba || f->FileBytes!=g->Files[0].FileBytes)return 0;
    }
    for(i=0;i<g->TrackCount;++i){
        t=&g->Tracks[i];
        end=i+1<g->TrackCount?g->Tracks[i+1].DiscStartLba:g->LeadOutLba;
        if(t->Number!=i+1 || t->FileIndex>=g->FileCount ||
           t->Index01 || end<=t->DiscStartLba ||
           end>g->LeadOutLba || !Rcd06TrackModeValid(t,g->Layout) ||
           g->Offsets[i].Index1ByteHigh)return 0;
        if(nrg){
            /* INDEX00 is a logical LBA, not a file-relative frame.
             * The next pregap must fit in the preceding unrecorded span. */
            if(t->Postgap>=end-t->DiscStartLba ||
               t->Pregap>t->DiscStartLba ||
               (t->Index00==RCD_DISC_TIME_NONE?t->Pregap!=0:
                t->Index00!=t->DiscStartLba-t->Pregap) ||
               (i && t->Pregap>g->Tracks[i-1].Postgap))return 0;
        }else{
            if(t->Postgap || t->Pregap>=end-t->DiscStartLba ||
               t->Index00!=(t->Pregap?t->DiscStartLba:RCD_DISC_TIME_NONE) ||
               (t->Mode!=RCD_TRACK_MODE_AUDIO &&
                (g->Tracks[0].Mode==RCD_TRACK_MODE_AUDIO ||
                 t->Mode==RCD_TRACK_MODE_MODE2_2352 || t->SectorSize==2448)))return 0;
        }
        f=&g->Files[t->FileIndex];off=g->Offsets[i].Index1ByteLow;
        count=end-t->DiscStartLba-(nrg?t->Postgap:0);
        if(t->SectorSize!=f->SectorSize || off<previousEnd ||
           off>f->FileBytes || count>(f->FileBytes-off)/t->SectorSize)return 0;
        previousEnd=off+count*t->SectorSize;
    }
    return !nrg || previousEnd==g->Files[0].FileBytes;
}

/* Verify the existing builder's cumulative virtual-gap layout.
 * DATA and MDS retain the zero-start restriction. A pure audio CUE/CCD
 * may have a recorded prefix before the first INDEX01. */
static int Rcd06MultiValid(const RCD06_MULTI_GEOMETRY *g,
                           unsigned long min,unsigned long max)
{
    const RCD_DISC_TRACK_DESC *t,*prev;
    const RCD06_FILE_GEOMETRY *f;
    unsigned long i,stride,base=0,gaps=0,fi=0,physical,layout;
    int data=0;
    if(!g || !g->FileCount || g->FileCount>RCD_DISC_MAP_MAX_FILES ||
       !g->TrackCount || g->TrackCount>RCD_DISC_MAP_MAX_TRACKS ||
       g->LeadOutLba<min || g->LeadOutLba>max)return 0;
    if(g->Layout==RCD06_LAYOUT_MDS_ABS || g->Layout==RCD06_LAYOUT_NRG_ABS)
        return Rcd06AbsoluteValid(g);
    layout=g->Layout;
    if(layout==RCD06_LAYOUT_CCD){
        if(g->FileCount!=1 || g->Files[0].SectorSize!=2352UL ||
           g->Files[0].FrameCount!=g->LeadOutLba)return 0;
        for(i=0;i<g->TrackCount;++i)
            if(g->Tracks[i].Pregap || g->Tracks[i].Postgap)return 0;
        layout=RCD06_LAYOUT_CUE;
    }
    if(layout!=RCD06_LAYOUT_CUE &&
       (layout!=RCD06_LAYOUT_MDS_REL || g->FileCount!=1))return 0;
    for(i=0;i<g->FileCount;++i){
        f=&g->Files[i];stride=f->SectorSize;
        if((stride!=2048 && stride!=2352 &&
            !(layout==RCD06_LAYOUT_MDS_REL && stride==2448)) ||
           !f->FileBytes || !f->FrameCount ||
           f->FrameCount>f->FileBytes/stride ||
           (layout==RCD06_LAYOUT_CUE &&
            (f->FileBytes%stride || f->FrameCount!=f->FileBytes/stride)) ||
           f->DiscBaseLba!=base || f->FrameCount>g->LeadOutLba-base)
            return 0;
        base+=f->FrameCount;
    }
    for(i=0;i<g->TrackCount;++i){
        t=&g->Tracks[i];prev=i?&g->Tracks[i-1]:0;
        if(t->Number!=i+1 || t->FileIndex>=g->FileCount)return 0;
        if(t->FileIndex!=fi){
            if(!i || t->FileIndex!=fi+1)return 0;
            fi=t->FileIndex;
        }
        f=&g->Files[fi];stride=f->SectorSize;
        if(t->SectorSize!=stride || t->Index01>=f->FrameCount ||
           (prev && prev->FileIndex==fi && t->Index01<=prev->Index01) ||
           (t->Index00!=RCD_DISC_TIME_NONE &&
            (t->Index00>t->Index01 ||
             (prev && prev->FileIndex==fi && t->Index00<=prev->Index01))))
            return 0;
        if(!Rcd06TrackModeValid(t,layout))return 0;
        if(t->Mode!=RCD_TRACK_MODE_AUDIO)data=1;
        if(t->Pregap>g->LeadOutLba-gaps)return 0;
        gaps+=t->Pregap;
        physical=f->DiscBaseLba+t->Index01;
        if(physical>=g->LeadOutLba-gaps ||
           t->DiscStartLba!=physical+gaps ||
           (prev && t->DiscStartLba<=prev->DiscStartLba))return 0;
        if(t->Postgap>g->LeadOutLba-gaps)return 0;
        gaps+=t->Postgap;
    }
    if(fi+1!=g->FileCount || base!=g->LeadOutLba-gaps)return 0;
    if(g->Tracks[0].DiscStartLba &&
       (data || layout!=RCD06_LAYOUT_CUE))return 0;
    if(data && g->Tracks[0].Mode==RCD_TRACK_MODE_AUDIO)return 0;
    return 1;
}
/* Shared base conversion. Caller validates the version/type and the
 * complete packet, including any extension, before passing baseBytes. */
static int Rcd06CopyBase(const RCD_DISC_MAP_HEADER *h,
                         unsigned long baseBytes,RCD06_MULTI_GEOMETRY *out)
{
    const RCD_DISC_FILE_DESC *f;
    const RCD_DISC_TRACK_DESC *t;
    unsigned long i;
    if(!h || !out || baseBytes<sizeof(*h) ||
       h->Signature!=RCD_DISC_MAP_SIGNATURE || h->Target ||
       !h->FileCount || h->FileCount>RCD_DISC_MAP_MAX_FILES ||
       !h->TrackCount || h->TrackCount>RCD_DISC_MAP_MAX_TRACKS ||
       baseBytes!=sizeof(*h)+h->FileCount*sizeof(*f)+h->TrackCount*sizeof(*t) ||
       !Rcd06Terminated(h->CuePath,sizeof(h->CuePath)))return 0;
    f=(const RCD_DISC_FILE_DESC*)(h+1);t=(const RCD_DISC_TRACK_DESC*)(f+h->FileCount);
    out->LeadOutLba=h->LeadOutLba;out->FileCount=h->FileCount;
    out->TrackCount=h->TrackCount;
    out->Layout=RCD06_LAYOUT_CUE;
    for(i=0;i<RCD_DISC_MAP_MAX_TRACKS;++i){
        out->Offsets[i].Index1ByteLow=0;out->Offsets[i].Index1ByteHigh=0;
    }
    for(i=0;i<h->FileCount;++i){
        if(!Rcd06Terminated(f[i].Path,sizeof(f[i].Path)) ||
           !Rcd06BinaryType(f[i].Type) || f[i].SizeHigh)return 0;
        out->Files[i].FileBytes=f[i].SizeLow;
        out->Files[i].SectorSize=f[i].SectorSize;
        out->Files[i].FrameCount=f[i].FrameCount;
        out->Files[i].DiscBaseLba=f[i].DiscBaseLba;
    }
    for(i=0;i<h->TrackCount;++i)out->Tracks[i]=t[i];
    return 1;
}

static int Rcd06MultiFromBase(const RCD_DISC_MAP_HEADER *h,
                             unsigned long baseBytes,
                             unsigned long min,unsigned long max,
                             RCD06_MULTI_GEOMETRY *out)
{
    return Rcd06CopyBase(h,baseBytes,out) && Rcd06MultiValid(out,min,max);
}

static int Rcd06MultiFromPacket(const void *packet,unsigned long bytes,
                                unsigned long min,unsigned long max,
                                RCD06_MULTI_GEOMETRY *out)
{
    const RCD_DISC_MAP_HEADER *h=(const RCD_DISC_MAP_HEADER*)packet;
    if(!h || bytes<sizeof(*h) || h->Version!=RCD_DISC_MAP_VERSION ||
       h->ImageType!=RCD_IMAGE_TYPE_CUE_BIN || h->TotalBytes!=bytes)return 0;
    return Rcd06MultiFromBase(h,bytes,min,max,out);
}

/* Input geometry is already validated. The optional stored-frame
 * view admits audio but never invents missing frames in virtual gaps.
 * Both DATA and SUB use the same INDEX01/absolute offset arithmetic. */
static int Rcd06MultiStoredSpan(const RCD06_MULTI_GEOMETRY *g,
                             unsigned long lba,unsigned long *off,
                             unsigned long *available,unsigned long *strideOut,
                             unsigned long *modeOut,unsigned long *fileOut,
                             int allowAudio)
{
    unsigned long i,end,physicalEnd,frame,stride,delta;
    const RCD_DISC_TRACK_DESC *t,*next;
    const RCD06_FILE_GEOMETRY *f;
    if(!g || !off || !available || !strideOut || !modeOut || !fileOut ||
       lba>=g->LeadOutLba)return 0;
    for(i=0;i<g->TrackCount;++i){
        end=i+1<g->TrackCount?g->Tracks[i+1].DiscStartLba:g->LeadOutLba;
        t=&g->Tracks[i];
        if(lba>=t->DiscStartLba && lba<end)break;
    }
    if(i==g->TrackCount || (!allowAudio && t->Mode==RCD_TRACK_MODE_AUDIO))return 0;
    f=&g->Files[t->FileIndex];stride=f->SectorSize;
    if(g->Layout==RCD06_LAYOUT_MDS_ABS || g->Layout==RCD06_LAYOUT_NRG_ABS){
        if(g->Layout==RCD06_LAYOUT_NRG_ABS){
            end-=t->Postgap;
            if(lba>=end)return 0;
        }
        *off=RCD_TRACK_ABSOLUTE_BYTE_OFFSET(g->Offsets[i].Index1ByteLow,t,lba,unsigned long);
        *available=end-lba;*strideOut=stride;*modeOut=t->Mode;*fileOut=t->FileIndex;
        return 1;
    }
    physicalEnd=f->FrameCount;
    if(i+1<g->TrackCount && g->Tracks[i+1].FileIndex==t->FileIndex){
        next=&g->Tracks[i+1];
        physicalEnd=next->Index00!=RCD_DISC_TIME_NONE?next->Index00:next->Index01;
    }
    delta=lba-t->DiscStartLba;
    if(t->Index01>=physicalEnd || delta>=physicalEnd-t->Index01)return 0;
    frame=t->Index01+delta;
    *off=RCD_TRACK_INDEX01_BYTE_OFFSET(t,lba,unsigned long);
    *available=physicalEnd-frame;
    if(*available>end-lba)*available=end-lba;
    *strideOut=stride;
    *modeOut=t->Mode;*fileOut=t->FileIndex;
    return 1;
}

static int Rcd06MultiDataSpan(const RCD06_MULTI_GEOMETRY *g,
                             unsigned long lba,unsigned long *off,
                             unsigned long *available,unsigned long *strideOut,
                             unsigned long *modeOut,unsigned long *fileOut)
{
    return Rcd06MultiStoredSpan(g,lba,off,available,strideOut,modeOut,fileOut,0);
}

/* Exact 96-byte suffix in a validated MDS map, for this LBA only.
 * Do not interpret CCD/NRG/CUE bytes as Alcohol PW96.
 * In relative maps, no speculative mapping of INDEX00/virtual gaps:
 * if the existing recorded span does not cover LBA, use synthetic Q. */
static int Rcd06MdsSubOffset(const RCD06_MULTI_GEOMETRY *g,
                            unsigned long lba,unsigned long *off,
                            unsigned long *fi)
{
    unsigned long base,available,stride,mode,file,bytes;
    const RCD06_FILE_GEOMETRY *f;
    if(!g || !off || !fi ||
       (g->Layout!=RCD06_LAYOUT_MDS_REL && g->Layout!=RCD06_LAYOUT_MDS_ABS))
        return 0;
    if(!Rcd06MultiStoredSpan(g,lba,&base,&available,&stride,&mode,&file,1) ||
       !available || file>=g->FileCount ||
       (stride!=2448UL && stride!=2144UL))return 0;
    /* Rcd06MultiValid guarantees SUBCHANNEL for these strides.
     * Absolute map can have a different stride for every track. */
    f=&g->Files[file];bytes=f->FileBytes;
    if(base>bytes || stride>bytes-base)return 0;
    *off=base+stride-96UL;*fi=file;
    return 1;
}
#endif
