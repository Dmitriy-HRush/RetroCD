#include "MULTITRACK.H"
#include "BYTES.H"
#include "../../SECTOR/SUB96.H"
#include <string.h>

static int multi_range(RCD_MDX_U32 off,RCD_MDX_U32 bytes,
                        RCD_MDX_U32 length)
{
    return off<=length && bytes<=length-off;
}

static RCD_MDX_U32 multi_leadout(const RCD_MDX_U8 *p)
{
    RCD_MDX_U32 m=p[9],s=p[10],f=p[11],total;
    if (m>90 || s>=60 || f>=75) return 0;
    total=(m*60U+s)*75U+f;
    return total>=150U ? total-150U : 0;
}

/* Alcohol v2 encodes the INDEX 01 CD address independently of the
 * track's first stored-sector LBA.  Some images store pregap payload,
 * others omit it entirely.  Never synthesize a fixed 150-frame offset. */
static int multi_index01(const RCD_MDX_U8 *p,RCD_MDX_U32 *lba)
{
    RCD_MDX_U32 m=p[9],s=p[10],f=p[11],frames;
    if (!lba || m>99U || s>=60U || f>=75U) return 0;
    frames=(m*60U+s)*75U+f;
    if (frames<150U) return 0;
    *lba=frames-150U;
    return 1;
}

int RcdMdxMultiErrorMap(const RCD_MDX_U8 *desc,RCD_MDX_U32 descBytes,
                        const RCD_MDX_MULTI_DISC *disc,
                        RCD_MDX_U32 *errorOffset,RCD_MDX_U32 *errorCount)
{
    RCD_MDX_U32 prefix,record,count,offset,i,lba,previous,trackIndex;
    if (!desc || !disc || !errorOffset || !errorCount ||
        !multi_range(0,88U,descBytes)) return RCD_MDX_BAD_FORMAT;
    *errorOffset=0;
    *errorCount=0;
    prefix=RcdMdxLe32(desc+84U);
    if (!prefix || !multi_range(prefix,8U,descBytes) ||
        RcdMdxLe32(desc+prefix)!=1U) return RCD_MDX_OK;
    record=RcdMdxLe32(desc+prefix+4U);
    if (!multi_range(record,16U,descBytes)) return RCD_MDX_BOUNDS;
    if (RcdMdxLe32(desc+record)!=2U ||
        RcdMdxLe32(desc+record+4U)!=4U ||
        RcdMdxLe32(desc+record+8U)!=1U)
        return RCD_MDX_OK; /* a different, unrelated metadata extension */
    count=RcdMdxLe32(desc+record+12U);
    offset=record+16U;
    if (!count || count>RCD_MDX_MULTI_MAX_ERROR_LBAS ||
        !multi_range(offset,count*4U,descBytes)) return RCD_MDX_BOUNDS;
    previous=0;
    for (i=0;i<count;++i) {
        lba=RcdMdxLe32(desc+offset+i*4U);
        if ((i && lba<=previous) ||
            RcdMdxMultiFindTrack(disc,lba,&trackIndex)!=RCD_MDX_OK ||
            disc->Tracks[trackIndex].Audio) return RCD_MDX_BAD_FORMAT;
        previous=lba;
    }
    *errorOffset=offset;
    *errorCount=count;
    return RCD_MDX_OK;
}

/* Keep the legacy DATA/Mixed Mode parser strict. Pure-audio callers
 * explicitly opt in and must separately validate logical mapping. */
static int RcdMdxMultiParseCore(const RCD_MDX_U8 *desc, RCD_MDX_U32 descBytes,
                     RCD_MDX_U32 imageBytes, RCD_MDX_U32 footerOffset,
                     RCD_MDX_MULTI_DISC *disc, int audioDiagnostic)
{
    RCD_MDX_U32 sess,records,count,pos,i,j,footer,tableRel,group;
    RCD_MDX_U32 number,bytes,sectorCount,next,mode,firstControl;
    RCD_MDX_MULTI_TRACK *track;
    RCD_MDX_IMAGE *image;

    if (!desc || !disc || sizeof(RCD_MDX_U32)!=4 ||
        !multi_range(0,0x60,descBytes) ||
        !RcdMdxHasMagic(desc) || desc[16]!=2 || desc[17]>1 ||
        RcdMdxLe16(desc+0x14)!=1 || RcdMdxLe16(desc+0x12)>2 ||
        footerOffset>=imageBytes || footerOffset<64)
        return RCD_MDX_BAD_FORMAT;
    sess=RcdMdxLe32(desc+0x50);
    if (!multi_range(sess,0x20,descBytes)) return RCD_MDX_BOUNDS;
    count=desc[sess+10];
    records=RcdMdxLe32(desc+sess+0x14);
    if (count<4 || count>RCD_MDX_MULTI_MAX_TRACKS+3U ||
        !multi_range(records,count*0x50U,descBytes))
        return RCD_MDX_BOUNDS;
    memset(disc,0,sizeof(*disc));
    disc->ImageBytes=imageBytes;
    disc->FooterOffset=footerOffset;
    firstControl=0;
    for (i=0;i<count;++i) {
        pos=records+i*0x50U;
        number=desc[pos+4];
        if (number==0xa2U) {
            if (firstControl) return RCD_MDX_UNSUPPORTED;
            disc->LeadOutLba=multi_leadout(desc+pos);
            firstControl=1;
            continue;
        }
        if (number==0xa0U || number==0xa1U) continue;
        if (number<1 || number>99) return RCD_MDX_UNSUPPORTED;
        if (disc->TrackCount>=RCD_MDX_MULTI_MAX_TRACKS ||
            number!=disc->TrackCount+1U ||
            (desc[pos+1]!=0 &&
             !(desc[pos]==2U && desc[pos+1]==8U &&
               RcdMdxLe16(desc+pos+0x10)==2144U) &&
             !(desc[pos]==0xe9U && desc[pos+1]==8U &&
               RcdMdxLe16(desc+pos+0x10)==2448U) &&
             /* Mode 2 Form 2 (4Dh): 2336 main bytes + PW96 subchannel. */
             !(desc[pos]==0x4dU && desc[pos+1]==8U &&
               RcdMdxLe16(desc+pos+0x10)==2432U)) ||
            RcdMdxLe32(desc+pos+0x2c)!=0 ||
            RcdMdxLe32(desc+pos+0x30)!=1 ||
            RcdMdxLe32(desc+pos+0x3c)!=0)
            return RCD_MDX_UNSUPPORTED;
        footer=RcdMdxLe32(desc+pos+0x34);
        if (!multi_range(footer,0x20U,descBytes))
            return RCD_MDX_BOUNDS;
        track=&disc->Tracks[disc->TrackCount];
        image=&track->Image;
        mode=desc[pos];
        bytes=RcdMdxLe16(desc+pos+0x10);
        if (mode==0xe9U && bytes==2352U)
            track->Audio=1;
        else if (mode==0xe9U && bytes==2448U && desc[pos+1]==8U)
            track->Audio=1; /* 2352 CD-DA bytes plus trailing 96-byte SUB */
        else if (mode==2U && bytes==2048U)
            track->Audio=0;
        else if (mode==2U && bytes==2144U && desc[pos+1]==8U)
            track->Audio=0;  /* 2048 user bytes + 96 subchannel bytes */
        else if (mode==4U && bytes==2048U)
            track->Audio=0;  /* cooked Mode 2 Form 1 */
        else if ((mode&7U)==4U && bytes==2336U)
            track->Audio=0;  /* cooked Mode 2 Form 1 + XA */
        else if (mode==0x4dU && bytes==2432U && desc[pos+1]==8U)
            track->Audio=0;  /* 2336 cooked bytes + PW96 */
        else return RCD_MDX_UNSUPPORTED;
        if (audioDiagnostic && !track->Audio)
            return RCD_MDX_UNSUPPORTED;
        track->Number=number;
        track->DiscLba=RcdMdxLe32(desc+pos+0x38);
        if (!multi_index01(desc+pos,&track->Index01Lba) ||
            track->Index01Lba<track->DiscLba)
            return RCD_MDX_UNSUPPORTED;
        sectorCount=RcdMdxLe32(desc+footer+0x10);
        if (RcdMdxLe32(desc+footer+0x14)!=0 || !sectorCount ||
            sectorCount>0x7fffffffU/bytes)
            return RCD_MDX_UNSUPPORTED;
        if (track->Index01Lba-track->DiscLba>=sectorCount)
            return RCD_MDX_UNSUPPORTED;
        image->ImageBytes=imageBytes;
        image->BaseOffset=RcdMdxLe32(desc+pos+0x28);
        image->SectorCount=sectorCount;
        image->SectorBytes=(track->Audio ? 2352U : 2048U);
        image->RawSectorBytes=bytes;
        /* 2432-byte main channel may begin with XA subheader or
         * user data. CLI checks ISO9660 PVD to resolve the ambiguity. */
        image->PayloadOffset=(bytes==2336U || bytes==2432U ? 8U : 0U);
        if (image->BaseOffset<64 || image->BaseOffset>=footerOffset ||
            track->DiscLba>0x7fffffffU-sectorCount)
            return RCD_MDX_BOUNDS;
        if (desc[footer+4]&~1U) return RCD_MDX_UNSUPPORTED;
        if (desc[footer+4]&1U) {
            /* The shared group cache holds complete physical frames.
             * MODE2/2432 still needs a compressed-aware XA layout probe. */
            if (bytes==2432U)
                return RCD_MDX_UNSUPPORTED;
            group=RcdMdxLe32(desc+footer+0x0c);
            tableRel=RcdMdxLe32(desc+footer+0x18);
            if (!group || group>RCD_MDX_GROUP_BUFFER/bytes ||
                RcdMdxLe32(desc+footer+0x1c)!=0 ||
                tableRel>footerOffset-image->BaseOffset)
                return RCD_MDX_UNSUPPORTED;
            image->GroupSectors=group;
            image->GroupCount=sectorCount/group+(sectorCount%group!=0);
            image->TableOffset=image->BaseOffset+tableRel;
            if (!image->GroupCount || image->GroupCount>16384U ||
                image->TableOffset<=image->BaseOffset ||
                image->TableOffset>=footerOffset)
                return RCD_MDX_UNSUPPORTED;
        } else {
            image->GroupSectors=1;
            image->GroupCount=sectorCount;
        }
        ++disc->TrackCount;
    }
    if (!firstControl || disc->TrackCount<1 || disc->LeadOutLba<17 ||
        disc->Tracks[0].DiscLba!=0 ||
        (!audioDiagnostic && disc->Tracks[0].Audio))
        return RCD_MDX_UNSUPPORTED;
    for (j=0;j<disc->TrackCount;++j) {
        track=&disc->Tracks[j];
        image=&track->Image;
        next=(j+1<disc->TrackCount) ?
            disc->Tracks[j+1].Image.BaseOffset : footerOffset;
        if (audioDiagnostic &&
            (track->DiscLba>=disc->LeadOutLba ||
             track->Index01Lba>=disc->LeadOutLba))
            return RCD_MDX_UNSUPPORTED;
        if ((track->DiscLba+image->SectorCount>disc->LeadOutLba &&
             (!audioDiagnostic || j+1U!=disc->TrackCount)) ||
            (j && (track->DiscLba<disc->Tracks[j-1].DiscLba+
                       disc->Tracks[j-1].Image.SectorCount ||
                   track->DiscLba>disc->LeadOutLba)))
            return RCD_MDX_UNSUPPORTED;
        if (image->TableOffset) {
            if (image->TableOffset>=next) return RCD_MDX_BOUNDS;
            track->TableBytes=next-image->TableOffset;
            if (track->TableBytes>65536U ||
                image->GroupCount>32768U/2U)
                return RCD_MDX_UNSUPPORTED;
        } else if (!multi_range(image->BaseOffset,
                                image->SectorCount*image->RawSectorBytes,
                                next)) return RCD_MDX_BOUNDS;
    }
    track=&disc->Tracks[disc->TrackCount-1];
    if (track->DiscLba+track->Image.SectorCount!=disc->LeadOutLba) {
        /* Narrow diagnostic exception observed on AudioCD_shrink.mdx:
         * physical tail exceeds A2 by exactly the initial stored pregap.
         * No truncation of SectorCount, GroupCount or compressed index.
         * Do not infer this layout for data/mixed discs or arbitrary tails. */
        RCD_MDX_U32 physicalEnd=track->DiscLba+track->Image.SectorCount;
        RCD_MDX_U32 initial=disc->Tracks[0].Index01Lba;
        if (!audioDiagnostic || physicalEnd<disc->LeadOutLba ||
            !initial || initial>150U ||
            physicalEnd-disc->LeadOutLba!=initial)
            return RCD_MDX_UNSUPPORTED;
    }
    return RCD_MDX_OK;
}

int RcdMdxMultiParse(const RCD_MDX_U8 *desc, RCD_MDX_U32 descBytes,
                     RCD_MDX_U32 imageBytes, RCD_MDX_U32 footerOffset,
                     RCD_MDX_MULTI_DISC *disc)
{
    return RcdMdxMultiParseCore(desc,descBytes,imageBytes,footerOffset,disc,0);
}

int RcdMdxMultiParseAudio(const RCD_MDX_U8 *desc,RCD_MDX_U32 descBytes,
                          RCD_MDX_U32 imageBytes,RCD_MDX_U32 footerOffset,
                          RCD_MDX_MULTI_DISC *disc)
{
    return RcdMdxMultiParseCore(desc,descBytes,imageBytes,footerOffset,disc,1);
}

#ifdef RCD_MDX_ENABLE_AUDIO_DIAG
/* Existing offline diagnostic entry point. */
static int RcdMdxMultiParseAudioDiagnostic(const RCD_MDX_U8 *desc,
                     RCD_MDX_U32 descBytes,RCD_MDX_U32 imageBytes,
                     RCD_MDX_U32 footerOffset,RCD_MDX_MULTI_DISC *disc)
{
    return RcdMdxMultiParseCore(desc,descBytes,imageBytes,footerOffset,disc,1);
}
#endif


int RcdMdxMultiAttach(RCD_MDX_MULTI_READER *reader,
                      const RCD_MDX_MULTI_DISC *disc,
                      RCD_MDX_GROUP *groups, RCD_MDX_U32 groupCapacity,
                      RCD_MDX_U8 *table, RCD_MDX_U32 tableCapacity,
                      RCD_MDX_U8 *packedTable, RCD_MDX_U32 packedCapacity,
                      RCD_MDX_U8 *cache, RCD_MDX_U8 *compressed,
                      void *context, RCD_MDX_READ_AT readAt,
                      RCD_MDX_INFLATE_RAW inflateRaw,
                      RCD_MDX_INFLATE_ZLIB inflateZlib)
{
    RCD_MDX_U32 i;
    if (!reader || !disc || !groups || !table || !packedTable ||
        !cache || !compressed || !readAt || !inflateRaw || !inflateZlib)
        return RCD_MDX_BOUNDS;
    for (i=0;i<disc->TrackCount;++i) {
        const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[i];
        if (t->Image.TableOffset &&
            (t->Image.GroupCount>groupCapacity ||
             t->Image.GroupCount*2U>tableCapacity ||
             t->TableBytes>packedCapacity))
            return RCD_MDX_BOUNDS;
    }
    memset(reader,0,sizeof(*reader));
    reader->Disc=disc;
    reader->ActiveTrack=RCD_MDX_MULTI_NO_TRACK;
    reader->Groups=groups;
    reader->GroupCapacity=groupCapacity;
    reader->Table=table;
    reader->TableCapacity=tableCapacity;
    reader->PackedTable=packedTable;
    reader->PackedCapacity=packedCapacity;
    reader->Cache=cache;
    reader->Compressed=compressed;
    reader->Context=context;
    reader->ReadAt=readAt;
    reader->InflateRaw=inflateRaw;
    reader->InflateZlib=inflateZlib;
    return RCD_MDX_OK;
}

static int multi_find_stored(const RCD_MDX_MULTI_DISC *disc,
                              RCD_MDX_U32 discLba,RCD_MDX_U32 limit,
                              RCD_MDX_U32 *trackIndex)
{
    RCD_MDX_U32 i;
    if (!disc || !trackIndex || discLba>=limit)
        return RCD_MDX_BOUNDS;
    for (i=0;i<disc->TrackCount;++i) {
        const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[i];
        if (discLba>=t->DiscLba &&
            discLba-t->DiscLba<t->Image.SectorCount) {
            *trackIndex=i;
            return RCD_MDX_OK;
        }
    }
    return RCD_MDX_UNSUPPORTED; /* gap / pregap without stored payload */
}

int RcdMdxMultiFindTrack(const RCD_MDX_MULTI_DISC *disc,
                         RCD_MDX_U32 discLba,RCD_MDX_U32 *trackIndex)
{
    return multi_find_stored(disc,discLba,disc?disc->LeadOutLba:0,trackIndex);
}

static int multi_read_stored(RCD_MDX_MULTI_READER *reader,
                          RCD_MDX_U32 discLba,RCD_MDX_U32 limit,
                          RCD_MDX_U8 *dest,RCD_MDX_U32 destCapacity,
                          RCD_MDX_U32 *written,int subOnly)
{
    RCD_MDX_U32 index,bytes;
    const RCD_MDX_MULTI_TRACK *t;
    int code;
    if (!reader || !reader->Disc || !dest || !written)
        return RCD_MDX_BAD_FORMAT;
    *written=0;
    code=multi_find_stored(reader->Disc,discLba,limit,&index);
    if (code!=RCD_MDX_OK) return code;
    t=&reader->Disc->Tracks[index];
    if (subOnly && !RcdMdxImageHasSub(&t->Image))
        return RCD_MDX_UNSUPPORTED;
    bytes=subOnly?96U:t->Image.SectorBytes;
    if (destCapacity<bytes) return RCD_MDX_BOUNDS;
    if (reader->ActiveTrack!=index) {
        reader->ActiveTrack=RCD_MDX_MULTI_NO_TRACK;
        reader->Image=t->Image;
        if (reader->Image.TableOffset) {
            RCD_MDX_U32 tableBytes=reader->Image.GroupCount*2U;
            if (reader->Image.GroupCount>reader->GroupCapacity ||
                tableBytes>reader->TableCapacity ||
                t->TableBytes>reader->PackedCapacity ||
                !reader->ReadAt(reader->Context,reader->Image.TableOffset,
                                reader->PackedTable,t->TableBytes) ||
                !reader->InflateZlib(reader->PackedTable,t->TableBytes,
                                     reader->Table,tableBytes))
                return RCD_MDX_INFLATE;
            code=RcdMdxBuildIndex(&reader->Image,reader->Table,tableBytes,
                                   reader->Groups,reader->GroupCapacity);
            if (code!=RCD_MDX_OK) return code;
            RcdMdxSetBuffers(&reader->Image,reader->Cache,reader->Compressed);
        }
        reader->ActiveTrack=index;
    }
    if (subOnly)
        code=RcdMdxReadSub(&reader->Image,discLba-t->DiscLba,
                          dest,reader->Context,reader->ReadAt,reader->InflateRaw);
    else
        code=RcdMdxReadSector(&reader->Image,discLba-t->DiscLba,
                              dest,reader->Context,
                              reader->ReadAt,reader->InflateRaw);
    if (code==RCD_MDX_OK) *written=bytes;
    return code;
}


int RcdMdxMultiReadSector(RCD_MDX_MULTI_READER *reader,
                          RCD_MDX_U32 discLba,RCD_MDX_U8 *dest,
                          RCD_MDX_U32 destCapacity,RCD_MDX_U32 *written)
{
    return multi_read_stored(reader,discLba,
                 reader && reader->Disc?reader->Disc->LeadOutLba:0,
                 dest,destCapacity,written,0);
}

int RcdMdxMultiHasSub(const RCD_MDX_MULTI_DISC *disc,
                      const RCD_MDX_AUDIO_MAP *map,RCD_MDX_U32 logicalLba)
{
    RCD_MDX_U32 physical,limit,index;
    if(!disc || logicalLba>=disc->LeadOutLba)return 0;
    physical=logicalLba;limit=disc->LeadOutLba;
    if(map){
        if(map->Disc!=disc || map->LogicalEnd!=disc->LeadOutLba ||
           map->Shift>0xffffffffU-logicalLba)return 0;
        physical+=map->Shift;limit=map->PhysicalEnd;
    }
    return multi_find_stored(disc,physical,limit,&index)==RCD_MDX_OK &&
           RcdMdxImageHasSub(&disc->Tracks[index].Image);
}

int RcdMdxMultiReadSub(RCD_MDX_MULTI_READER *reader,
                       RCD_MDX_U32 discLba,RCD_MDX_U8 *sub96)
{
    RCD_MDX_U32 written;
    return multi_read_stored(reader,discLba,
                 reader && reader->Disc?reader->Disc->LeadOutLba:0,
                 sub96,96U,&written,1);
}

/* This validator is intentionally narrower than the diagnostic parser.
 * Pure audio, contiguous physical frames, monotonic logical INDEX01s,
 * no arbitrary tail or gap. Geometry alone only proposes a shift. */
int RcdMdxAudioMapCandidate(const RCD_MDX_MULTI_DISC *disc,
                            RCD_MDX_U32 *shift)
{
    RCD_MDX_U32 i,end=0,delta,logicalStart,logicalEnd;
    const RCD_MDX_MULTI_TRACK *t;
    if (!shift) return RCD_MDX_BAD_FORMAT;
    *shift=0;
    if (!disc || !disc->TrackCount ||
        disc->TrackCount>RCD_MDX_MULTI_MAX_TRACKS ||
        disc->LeadOutLba<17U || disc->LeadOutLba>0x7fffffffU)
        return RCD_MDX_BAD_FORMAT;
    for (i=0;i<disc->TrackCount;++i) {
        t=&disc->Tracks[i];
        if (t->Number!=i+1U || t->Audio!=1U ||
            t->DiscLba!=end || !t->Image.SectorCount ||
            t->Image.SectorCount>0x7fffffffU-end ||
            (t->Image.RawSectorBytes!=2352U &&
             t->Image.RawSectorBytes!=2448U) ||
            t->Index01Lba>=disc->LeadOutLba ||
            (i && t->Index01Lba<=disc->Tracks[i-1].Index01Lba))
            return RCD_MDX_UNSUPPORTED;
        end+=t->Image.SectorCount;
    }
    if (end<disc->LeadOutLba) return RCD_MDX_UNSUPPORTED;
    delta=end-disc->LeadOutLba;
    if (delta && (delta>150U || delta!=disc->Tracks[0].Index01Lba ||
                  disc->Tracks[0].Image.SectorCount<=delta))
        return RCD_MDX_UNSUPPORTED;
    for (i=0;i<disc->TrackCount;++i) {
        t=&disc->Tracks[i];
        if (delta && t->Image.RawSectorBytes!=2448U)
            return RCD_MDX_UNSUPPORTED; /* no SUB, no alignment evidence */
        logicalStart=t->DiscLba>delta?t->DiscLba-delta:0;
        logicalEnd=t->DiscLba+t->Image.SectorCount-delta;
        if (t->Index01Lba<logicalStart || t->Index01Lba>=logicalEnd)
            return RCD_MDX_UNSUPPORTED;
    }
    *shift=delta;
    return RCD_MDX_OK;
}

int RcdMdxAudioMapInit(const RCD_MDX_MULTI_DISC *disc,
                      RCD_MDX_U32 confirmedShift,RCD_MDX_AUDIO_MAP *map)
{
    RCD_MDX_U32 candidate;
    int code;
    if (!map) return RCD_MDX_BAD_FORMAT;
    memset(map,0,sizeof(*map));
    code=RcdMdxAudioMapCandidate(disc,&candidate);
    if (code!=RCD_MDX_OK) return code;
    if (confirmedShift!=candidate) return RCD_MDX_UNSUPPORTED;
    map->Disc=disc;
    map->LogicalEnd=disc->LeadOutLba;
    map->PhysicalEnd=disc->LeadOutLba+candidate;
    map->Shift=candidate;
    return RCD_MDX_OK;
}

int RcdMdxAudioMapTrackStart(const RCD_MDX_AUDIO_MAP *map,
                             RCD_MDX_U32 track,RCD_MDX_U32 *logicalStart)
{
    RCD_MDX_U32 physical;
    if (!map || !map->Disc || !logicalStart ||
        track>=map->Disc->TrackCount) return RCD_MDX_BOUNDS;
    physical=map->Disc->Tracks[track].DiscLba;
    *logicalStart=physical>map->Shift?physical-map->Shift:0;
    return RCD_MDX_OK;
}

int RcdMdxAudioMapRead(const RCD_MDX_AUDIO_MAP *map,
                       RCD_MDX_MULTI_READER *reader,RCD_MDX_U32 logicalLba,
                       RCD_MDX_U8 *dest,RCD_MDX_U32 destCapacity,
                       RCD_MDX_U32 *written)
{
    if (written) *written=0;
    if (!map || !reader || !map->Disc || reader->Disc!=map->Disc ||
        !dest || !written || map->LogicalEnd!=map->Disc->LeadOutLba)
        return RCD_MDX_BAD_FORMAT;
    if (logicalLba>=map->LogicalEnd) return RCD_MDX_BOUNDS;
    return multi_read_stored(reader,logicalLba+map->Shift,map->PhysicalEnd,
                             dest,destCapacity,written,0);
}


int RcdMdxAudioMapReadSub(const RCD_MDX_AUDIO_MAP *map,
                          RCD_MDX_MULTI_READER *reader,RCD_MDX_U32 logicalLba,
                          RCD_MDX_U8 *sub96)
{
    RCD_MDX_U32 written;
    if (!map || !reader || !map->Disc || reader->Disc!=map->Disc ||
        !sub96 || map->LogicalEnd!=map->Disc->LeadOutLba)
        return RCD_MDX_BAD_FORMAT;
    if (logicalLba>=map->LogicalEnd) return RCD_MDX_BOUNDS;
    return multi_read_stored(reader,logicalLba+map->Shift,map->PhysicalEnd,
                             sub96,96U,&written,1);
}

/* 0: unusable Q, 1: exact position, -1: valid contradictory position.
 * Interleaved PW96, complemented CRC16 and BCD absolute MSF. */
static int multi_audio_q_position(const RCD_MDX_U8 *raw,RCD_MDX_U32 lba)
{
    RCD_MDX_U8 q[12];
    RCD_MDX_U32 absolute;
    int m,s,f;
    RcdSub96GetChannel(raw,1,q);
    if (!RcdSubQCrcValid(q) || (q[0]&15U)!=1U) return 0;
    m=RcdSubBcd(q[7]);s=RcdSubBcd(q[8]);f=RcdSubBcd(q[9]);
    if (m<0 || s<0 || f<0 || s>=60 || f>=75) return 0;
    absolute=((RCD_MDX_U32)m*60U+(RCD_MDX_U32)s)*75U+(RCD_MDX_U32)f;
    return absolute>=150U && absolute-150U==lba?1:-1;
}

int RcdMdxAudioMapProbe(RCD_MDX_MULTI_READER *reader,
                        RCD_MDX_AUDIO_MAP *confirmed,
                        RCD_MDX_U32 *validQ,RCD_MDX_U32 *ignoredQ)
{
    RCD_MDX_AUDIO_MAP candidate;
    RCD_MDX_U32 shift,i,first,end,span,n,window,at,j,good,written,windows;
    RCD_MDX_U8 raw[96];
    int code,q;
    if (!confirmed || !validQ || !ignoredQ) return RCD_MDX_BAD_FORMAT;
    memset(confirmed,0,sizeof(*confirmed));*validQ=0;*ignoredQ=0;
    if (!reader || !reader->Disc) return RCD_MDX_BAD_FORMAT;
    code=RcdMdxAudioMapCandidate(reader->Disc,&shift);
    if (code!=RCD_MDX_OK) return code;
    code=RcdMdxAudioMapInit(reader->Disc,shift,&candidate);
    if (code!=RCD_MDX_OK) return code;
    /* For zero shift, check that each physical track can actually be
     * read at both ends, including the final compressed group. Use an
     * existing scratch buffer, not a 2352-byte kernel stack object.
     * RcdMdxReadSector finishes input decompression before copying PCM. */
    if (!shift) {
        if (!reader->Compressed) return RCD_MDX_BAD_FORMAT;
        for (i=0;i<reader->Disc->TrackCount;++i) {
            first=reader->Disc->Tracks[i].DiscLba;
            end=first+reader->Disc->Tracks[i].Image.SectorCount;
            code=RcdMdxAudioMapRead(&candidate,reader,first,
                        reader->Compressed,RCD_MDX_GROUP_BUFFER,&written);
            if(code!=RCD_MDX_OK)return code;
            if(end-first>1U){
                code=RcdMdxAudioMapRead(&candidate,reader,end-1U,
                        reader->Compressed,RCD_MDX_GROUP_BUFFER,&written);
                if(code!=RCD_MDX_OK)return code;
            }
        }
        *confirmed=candidate;return RCD_MDX_OK;
    }
    /* Up to 24 frames per track. Short tracks are checked in full,
     * so an overlapping window cannot hide a contradictory final Q.
     * Each window needs min(3,length) valid exact Qs. */
    for (i=0;i<reader->Disc->TrackCount;++i) {
        code=RcdMdxAudioMapTrackStart(&candidate,i,&first);
        if (code!=RCD_MDX_OK) return code;
        end=reader->Disc->Tracks[i].DiscLba+
            reader->Disc->Tracks[i].Image.SectorCount-shift;
        span=end-first;
        n=span<=24U?span:8U;
        windows=span<=24U?1U:3U;
        for (window=0;window<windows;++window) {
            at=window==0?first:window==1?first+(span-n)/2U:end-n;
            good=0;
            for (j=0;j<n;++j) {
                code=RcdMdxAudioMapReadSub(&candidate,reader,at+j,raw);
                if (code!=RCD_MDX_OK) return code;
                q=multi_audio_q_position(raw,at+j);
                if (q<0) return RCD_MDX_UNSUPPORTED;
                if (q) {++good;++*validQ;} else ++*ignoredQ;
            }
            if (good<(n<3U?n:3U)) return RCD_MDX_UNSUPPORTED;
        }
    }
    if (*validQ<3U) return RCD_MDX_UNSUPPORTED;
    *confirmed=candidate;
    return RCD_MDX_OK;
}
