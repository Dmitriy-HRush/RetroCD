#include "MULTITRACK_MOUNT.H"
#include "BYTES.H"
#include <string.h>

static int multi_path_terminated(const char *path,RCD_MDX_U32 len)
{
    RCD_MDX_U32 i;
    for (i=0;i<len;++i) if (!path[i]) return i!=0;
    return 0;
}

/* Offset computation is shared by packet validation and kernel MOUNT.
 * All variable-length sections are checked before their contents are read. */
static int multi_packet_prefix_bytes(const RCD_MDX_MULTI_MOUNT *p,
                                     RCD_MDX_U32 bytes,
                                     RCD_MDX_U32 *offset)
{
    RCD_MDX_U32 base, count;
    if (!p || !offset || !p->TrackCount ||
        p->TrackCount > RCD_MDX_MULTI_MAX_TRACKS ||
        p->TrackCount > (0xFFFFFFFFU-RCD_MDX_MULTI_MOUNT_HEAD_BYTES)/
                         sizeof(RCD_MDX_MULTI_MOUNT_TRACK))
        return 0;
    base = RCD_MDX_MULTI_MOUNT_HEAD_BYTES +
           p->TrackCount * sizeof(RCD_MDX_MULTI_MOUNT_TRACK);
    if (RCD_MDX_MULTI_HAS_INDEX(p->Version)) {
        if (base > bytes || p->TrackCount > (bytes-base)/4U) return 0;
        base += p->TrackCount*4U;
    }
    if (RCD_MDX_MULTI_HAS_ERRORS(p->Version)) {
        if (base > bytes || bytes-base < 4U) return 0;
        count = RcdMdxLe32((const RCD_MDX_U8 *)p+base);
        if (!count || count > RCD_MDX_MULTI_MAX_ERROR_LBAS ||
            count > (bytes-base-4U)/4U) return 0;
        base += 4U + count*4U;
    }
    if (base > bytes) return 0;
    *offset = base;
    return 1;
}

const RCD_MDX_U8 *RcdMdxMultiDpmSuffix(
    const RCD_MDX_MULTI_MOUNT *p, RCD_MDX_U32 bytes,
    RCD_MDX_U32 *profileBytes)
{
    RCD_MDX_U32 offset;
    if (profileBytes) *profileBytes=0;
    if (!p || !RCD_MDX_MULTI_HAS_DPM(p->Version) ||
        !multi_packet_prefix_bytes(p, bytes, &offset))
        return NULL;
    if (profileBytes) *profileBytes = bytes-offset;
    return (const RCD_MDX_U8 *)p+offset;
}

int RcdMdxMultiAppendDpm(RCD_MDX_MULTI_MOUNT *p,
                         RCD_MDX_U32 capacity, RCD_MDX_U32 *written,
                         const RCD_MDX_U8 *profile, RCD_MDX_U32 profileBytes)
{
    RCD_MDX_U32 prefix, version;
    if (!p || !written || !profile || profileBytes < 24U ||
        profileBytes > 16U+8192U*4U ||
        !multi_packet_prefix_bytes(p,*written,&prefix) ||
        prefix != *written || p->TotalBytes != *written ||
        *written > capacity || profileBytes > capacity-*written ||
        p->Version < 3U || p->Version > 6U)
        return RCD_MDX_BAD_FORMAT;
    version = p->Version + 4U;
    memcpy((RCD_MDX_U8 *)p+*written,profile,profileBytes);
    p->Version = version;
    *written += profileBytes;
    p->TotalBytes = *written;
    return RCD_MDX_OK;
}

int RcdMdxMultiAppendIndexes(RCD_MDX_MULTI_MOUNT *packet,
                              RCD_MDX_U32 capacity,RCD_MDX_U32 *written,
                              const RCD_MDX_MULTI_DISC *disc)
{
    RCD_MDX_U32 base,i,needed;
    RCD_MDX_U8 *tail;
    int differs=0;
    if (!packet || !written || !disc ||
        packet->Version!=RCD_MDX_MULTI_MOUNT_VERSION ||
        packet->TrackCount!=disc->TrackCount || !disc->TrackCount ||
        disc->TrackCount>RCD_MDX_MULTI_MAX_TRACKS)
        return RCD_MDX_BAD_FORMAT;
    base=RCD_MDX_MULTI_MOUNT_HEAD_BYTES+
         packet->TrackCount*sizeof(RCD_MDX_MULTI_MOUNT_TRACK);
    if (*written!=base || packet->TotalBytes!=base)
        return RCD_MDX_BOUNDS;
    for (i=0;i<disc->TrackCount;++i) {
        const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[i];
        if (t->Index01Lba<t->DiscLba ||
            t->Index01Lba-t->DiscLba>=t->Image.SectorCount)
            return RCD_MDX_BAD_FORMAT;
        if (t->Index01Lba!=t->DiscLba) differs=1;
    }
    if (!differs) return RCD_MDX_OK;
    needed=base+disc->TrackCount*4U;
    if (needed>capacity) return RCD_MDX_BOUNDS;
    tail=(RCD_MDX_U8 *)packet+base;
    for (i=0;i<disc->TrackCount;++i)
        RcdMdxPutLe32(tail+4U*i,disc->Tracks[i].Index01Lba);
    packet->Version=RCD_MDX_MULTI_MOUNT_INDEX_VERSION;
    packet->TotalBytes=needed;
    *written=needed;
    return RCD_MDX_OK;
}

int RcdMdxMultiAppendErrors(RCD_MDX_MULTI_MOUNT *packet,
                             RCD_MDX_U32 capacity,RCD_MDX_U32 *written,
                             const RCD_MDX_U8 *descriptor,
                             RCD_MDX_U32 descBytes,
                             RCD_MDX_U32 errorOffset,
                             RCD_MDX_U32 errorCount)
{
    RCD_MDX_U32 base,needed,i;
    RCD_MDX_U8 *tail;
    if (!packet || !written || !descriptor ||
        (packet->Version!=RCD_MDX_MULTI_MOUNT_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_INDEX_VERSION) ||
        !packet->TrackCount ||
        packet->TrackCount>RCD_MDX_MULTI_MAX_TRACKS ||
        errorCount>RCD_MDX_MULTI_MAX_ERROR_LBAS)
        return RCD_MDX_BAD_FORMAT;
    base=RCD_MDX_MULTI_MOUNT_HEAD_BYTES+
         packet->TrackCount*sizeof(RCD_MDX_MULTI_MOUNT_TRACK);
    if (packet->Version==RCD_MDX_MULTI_MOUNT_INDEX_VERSION)
        base+=packet->TrackCount*4U;
    if (*written!=base || packet->TotalBytes!=base ||
        errorOffset>descBytes || errorCount>(descBytes-errorOffset)/4U)
        return RCD_MDX_BOUNDS;
    if (!errorCount) return RCD_MDX_OK;
    needed=base+4U+errorCount*4U;
    if (needed>capacity) return RCD_MDX_BOUNDS;
    tail=(RCD_MDX_U8 *)packet+base;
    RcdMdxPutLe32(tail,errorCount);
    for (i=0;i<errorCount;++i)
        RcdMdxPutLe32(tail+4U+i*4U,
                 RcdMdxLe32(descriptor+errorOffset+i*4U));
    packet->Version=(packet->Version==RCD_MDX_MULTI_MOUNT_INDEX_VERSION) ?
        RCD_MDX_MULTI_MOUNT_INDEX_ERRORS_VERSION :
        RCD_MDX_MULTI_MOUNT_ERRORS_VERSION;
    packet->TotalBytes=needed;
    *written=needed;
    return RCD_MDX_OK;
}

int RcdMdxMultiBuildPacket(const RCD_MDX_MULTI_DISC *disc,
                           RCD_MDX_U32 target, const char *path,
                           RCD_MDX_MULTI_MOUNT *packet,
                           RCD_MDX_U32 capacity,
                           RCD_MDX_U32 *written)
{
    RCD_MDX_U32 i,j,needed;
    if (!disc || !packet || !path || !written ||
        disc->TrackCount==0 ||
        disc->TrackCount>RCD_MDX_MULTI_MAX_TRACKS ||
        !multi_path_terminated(path,RCD_MDX_MULTI_MOUNT_PATH))
        return RCD_MDX_BAD_FORMAT;
    *written=0;
    needed=RCD_MDX_MULTI_MOUNT_HEAD_BYTES+
           disc->TrackCount*sizeof(RCD_MDX_MULTI_MOUNT_TRACK);
    if (needed>capacity) return RCD_MDX_BOUNDS;
    memset(packet,0,needed);
    packet->Signature=RCD_MDX_MULTI_MOUNT_SIGNATURE;
    packet->Version=RCD_MDX_MULTI_MOUNT_VERSION;
    packet->TotalBytes=needed;
    packet->Target=target;
    packet->ImageBytes=disc->ImageBytes;
    packet->FooterOffset=disc->FooterOffset;
    packet->LeadOutLba=disc->LeadOutLba;
    packet->TrackCount=disc->TrackCount;
    for (i=0;path[i];++i) {
        packet->AnsiPath[i]=path[i];
        packet->WidePath[i]=(RCD_MDX_U16)(unsigned char)path[i];
    }
    for (j=0;j<disc->TrackCount;++j) {
        const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[j];
        RCD_MDX_MULTI_MOUNT_TRACK *dst=&packet->Tracks[j];
        dst->Number=t->Number;
        dst->DiscLba=t->DiscLba;
        dst->SectorCount=t->Image.SectorCount;
        dst->Audio=t->Audio;
        dst->BaseOffset=t->Image.BaseOffset;
        dst->RawSectorBytes=t->Image.RawSectorBytes;
        dst->PayloadOffset=t->Image.PayloadOffset;
        dst->GroupSectors=t->Image.GroupSectors;
        dst->GroupCount=t->Image.GroupCount;
        dst->TableOffset=t->Image.TableOffset;
        dst->TableBytes=t->TableBytes;
    }
    *written=needed;
    return RCD_MDX_OK;
}

static int multi_validate_packet(const RCD_MDX_MULTI_MOUNT *packet,
                              RCD_MDX_U32 bytes,RCD_MDX_MULTI_DISC *disc,
                              RCD_MDX_AUDIO_MAP *audioMap)
{
    RCD_MDX_U32 i,expected,next,priorEnd,indexBytes,limit,shift=0;
    int audio=audioMap!=NULL;
    RCD_MDX_MULTI_TRACK *t;
    RCD_MDX_IMAGE *image;
    if (audioMap) memset(audioMap,0,sizeof(*audioMap));
    if (!packet || !disc ||
        bytes<RCD_MDX_MULTI_MOUNT_HEAD_BYTES ||
        packet->Signature!=RCD_MDX_MULTI_MOUNT_SIGNATURE ||
        (audio?packet->Version!=RCD_MDX_MULTI_AUDIO_VERSION:
         (packet->Version!=RCD_MDX_MULTI_MOUNT_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_ERRORS_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_INDEX_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_INDEX_ERRORS_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_DPM_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_ERRORS_DPM_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_INDEX_DPM_VERSION &&
         packet->Version!=RCD_MDX_MULTI_MOUNT_INDEX_ERRORS_DPM_VERSION)) ||
        packet->TrackCount==0 ||
        packet->TrackCount>RCD_MDX_MULTI_MAX_TRACKS ||
        packet->ImageBytes>0x7fffffffU ||
        packet->FooterOffset<64 ||
        packet->FooterOffset>=packet->ImageBytes ||
        packet->LeadOutLba<17 ||
        !multi_path_terminated(packet->AnsiPath,RCD_MDX_MULTI_MOUNT_PATH) ||
        packet->WidePath[0]==0)
        return RCD_MDX_BAD_FORMAT;
    for (i=0;i<RCD_MDX_MULTI_MOUNT_PATH;++i)
        if (!packet->WidePath[i]) break;
    if (i==RCD_MDX_MULTI_MOUNT_PATH) return RCD_MDX_BAD_FORMAT;
    expected=RCD_MDX_MULTI_MOUNT_HEAD_BYTES+
             packet->TrackCount*sizeof(RCD_MDX_MULTI_MOUNT_TRACK);
    indexBytes=(audio || RCD_MDX_MULTI_HAS_INDEX(packet->Version)) ?
                packet->TrackCount*4U : 0U;
    if (bytes<expected+indexBytes) return RCD_MDX_BAD_FORMAT;
    expected+=indexBytes;
    limit=packet->LeadOutLba;
    if (audio) {
        if (bytes-expected!=4U) return RCD_MDX_BAD_FORMAT;
        shift=RcdMdxLe32((const RCD_MDX_U8 *)packet+expected);
        if (shift>150U || limit>0x7fffffffU-shift)
            return RCD_MDX_UNSUPPORTED;
        limit+=shift;expected+=4U;
    }
    if (RCD_MDX_MULTI_HAS_ERRORS(packet->Version)) {
        const RCD_MDX_U8 *tail=(const RCD_MDX_U8 *)packet+expected;
        RCD_MDX_U32 count,j,previous,lba,track;
        if (bytes<expected+4U) return RCD_MDX_BAD_FORMAT;
        count=RcdMdxLe32(tail);
        if (!count || count>RCD_MDX_MULTI_MAX_ERROR_LBAS ||
            count>(bytes-expected-4U)/4U) return RCD_MDX_BAD_FORMAT;
        expected+=4U+count*4U;
        previous=0;
        for (j=0;j<count;++j) {
            lba=RcdMdxLe32(tail+4U+j*4U);
            if (lba>=packet->LeadOutLba || (j && lba<=previous))
                return RCD_MDX_BAD_FORMAT;
            for (track=0;track<packet->TrackCount;++track) {
                const RCD_MDX_MULTI_MOUNT_TRACK *t=&packet->Tracks[track];
                if (!t->Audio && lba>=t->DiscLba &&
                    lba-t->DiscLba<t->SectorCount) break;
            }
            if (track==packet->TrackCount) return RCD_MDX_BAD_FORMAT;
            previous=lba;
        }
    }
    if (RCD_MDX_MULTI_HAS_DPM(packet->Version)) {
        const RCD_MDX_U8 *d;
        RCD_MDX_U32 n;
        if (expected>bytes || bytes-expected<24U)
            return RCD_MDX_BAD_FORMAT;
        d=(const RCD_MDX_U8 *)packet+expected;
        n=RcdMdxLe32(d+8U);
        if (n<2U || n>8192U || bytes-expected!=16U+n*4U)
            return RCD_MDX_BAD_FORMAT;
        expected=bytes;
    }
    if (bytes!=expected) return RCD_MDX_BAD_FORMAT;
    if (packet->TotalBytes!=bytes)
        return RCD_MDX_BAD_FORMAT;
    memset(disc,0,sizeof(*disc));
    disc->ImageBytes=packet->ImageBytes;
    disc->FooterOffset=packet->FooterOffset;
    disc->LeadOutLba=packet->LeadOutLba;
    disc->TrackCount=packet->TrackCount;
    priorEnd=0;
    for (i=0;i<packet->TrackCount;++i) {
        const RCD_MDX_MULTI_MOUNT_TRACK *src=&packet->Tracks[i];
        t=&disc->Tracks[i];
        image=&t->Image;
        if (src->Number!=i+1U || src->Audio>1 ||
            (audio && (!src->Audio || src->DiscLba!=priorEnd)) ||
            (!audio && i==0 && (src->Audio || src->DiscLba)) ||
            (i>0 && src->DiscLba<priorEnd) ||
            !src->SectorCount || src->DiscLba>=limit ||
            src->SectorCount>limit-src->DiscLba ||
            !((!src->Audio &&
               ((src->RawSectorBytes==2048U && src->PayloadOffset==0U) ||
                (src->RawSectorBytes==2144U && src->PayloadOffset==0U) ||
                (src->RawSectorBytes==2336U && src->PayloadOffset==8U) ||
                 (src->RawSectorBytes==2432U &&
                  (src->PayloadOffset==0U || src->PayloadOffset==8U)))) ||
              (src->Audio &&
               (src->RawSectorBytes==2352U ||
                src->RawSectorBytes==2448U) &&
               src->PayloadOffset==0U)) ||
            src->BaseOffset<64 ||
            src->BaseOffset>=packet->FooterOffset ||
            src->SectorCount>0x7fffffffU/src->RawSectorBytes)
            return RCD_MDX_UNSUPPORTED;
        t->Number=src->Number;
        t->DiscLba=src->DiscLba;
        t->Index01Lba=indexBytes ?
            RcdMdxLe32((const RCD_MDX_U8 *)packet+
                RCD_MDX_MULTI_MOUNT_HEAD_BYTES+
                packet->TrackCount*sizeof(RCD_MDX_MULTI_MOUNT_TRACK)+
                i*4U) : src->DiscLba;
        if ((!audio && (t->Index01Lba<t->DiscLba ||
            t->Index01Lba-t->DiscLba>=src->SectorCount)) ||
            (i && t->Index01Lba<=disc->Tracks[i-1].Index01Lba))
            return RCD_MDX_BAD_FORMAT;
        t->Audio=src->Audio;
        t->TableBytes=src->TableBytes;
        image->ImageBytes=packet->ImageBytes;
        image->BaseOffset=src->BaseOffset;
        image->SectorCount=src->SectorCount;
        image->SectorBytes=(src->Audio ? 2352U:2048U);
        image->RawSectorBytes=src->RawSectorBytes;
        image->PayloadOffset=src->PayloadOffset;
        image->GroupSectors=src->GroupSectors;
        image->GroupCount=src->GroupCount;
        image->TableOffset=src->TableOffset;
        next=(i+1U<packet->TrackCount) ?
              packet->Tracks[i+1U].BaseOffset : packet->FooterOffset;
        if (next<=src->BaseOffset) return RCD_MDX_BOUNDS;
        if (image->TableOffset) {
            if (src->RawSectorBytes==2432U ||
                src->RawSectorBytes>RCD_MDX_GROUP_BUFFER ||
                !src->GroupSectors ||
                src->GroupSectors>RCD_MDX_GROUP_BUFFER/src->RawSectorBytes ||
                src->GroupCount!=src->SectorCount/src->GroupSectors+
                    (src->SectorCount%src->GroupSectors!=0) ||
                src->GroupCount>16384U ||
                image->TableOffset<=image->BaseOffset ||
                image->TableOffset>=next ||
                src->TableBytes!=next-image->TableOffset ||
                src->TableBytes>65536U)
                return RCD_MDX_BOUNDS;
        } else {
            if (src->TableBytes || src->GroupSectors!=1 ||
                src->GroupCount!=src->SectorCount ||
                src->SectorCount*src->RawSectorBytes>next-src->BaseOffset)
                return RCD_MDX_BOUNDS;
        }
        priorEnd=src->DiscLba+src->SectorCount;
    }
    if (priorEnd!=limit) return RCD_MDX_UNSUPPORTED;
    if (audio) return RcdMdxAudioMapInit(disc,shift,audioMap);
    return RCD_MDX_OK;
}

int RcdMdxMultiValidatePacket(const RCD_MDX_MULTI_MOUNT *packet,
                              RCD_MDX_U32 bytes,RCD_MDX_MULTI_DISC *disc)
{
    return multi_validate_packet(packet,bytes,disc,NULL);
}

int RcdMdxAudioValidatePacket(const RCD_MDX_MULTI_MOUNT *packet,
                              RCD_MDX_U32 bytes,RCD_MDX_MULTI_DISC *disc,
                              RCD_MDX_AUDIO_MAP *map)
{
    if (!map) return RCD_MDX_BAD_FORMAT;
    return multi_validate_packet(packet,bytes,disc,map);
}

int RcdMdxAudioBuildPacket(const RCD_MDX_AUDIO_MAP *map,
                           RCD_MDX_U32 target,const char *path,
                           RCD_MDX_MULTI_MOUNT *packet,
                           RCD_MDX_U32 capacity,RCD_MDX_U32 *written)
{
    RCD_MDX_AUDIO_MAP checked;
    RCD_MDX_U32 i,base,extra;
    RCD_MDX_U8 *tail;
    int code;
    if (!map || !map->Disc || !written) return RCD_MDX_BAD_FORMAT;
    *written=0;
    code=RcdMdxAudioMapInit(map->Disc,map->Shift,&checked);
    if (code!=RCD_MDX_OK || checked.LogicalEnd!=map->LogicalEnd ||
        checked.PhysicalEnd!=map->PhysicalEnd) return RCD_MDX_BAD_FORMAT;
    extra=4U+4U*map->Disc->TrackCount;
    if (capacity<extra) return RCD_MDX_BOUNDS;
    code=RcdMdxMultiBuildPacket(map->Disc,target,path,packet,capacity-extra,&base);
    if (code!=RCD_MDX_OK) return code;
    tail=(RCD_MDX_U8 *)packet+base;
    for (i=0;i<map->Disc->TrackCount;++i)
        RcdMdxPutLe32(tail+i*4U,map->Disc->Tracks[i].Index01Lba);
    RcdMdxPutLe32(tail+i*4U,map->Shift);
    packet->Version=RCD_MDX_MULTI_AUDIO_VERSION;
    packet->TotalBytes=base+extra;*written=packet->TotalBytes;
    return RCD_MDX_OK;
}
