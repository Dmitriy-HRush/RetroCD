#include "AUDIO_FRAMES.H"
#include <string.h>

int RcdMdxAudioReadFrames(RCD_MDX_MULTI_READER *reader,
                          RCD_MDX_U32 discLba,RCD_MDX_U32 count,
                          RCD_MDX_U8 *output,RCD_MDX_U32 capacity)
{
    RCD_MDX_U32 i,track,bytes;
    int code;
    if (!reader || !reader->Disc || !output ||
        count>0xffffffffU/2352U || count*2352U>capacity ||
        discLba>reader->Disc->LeadOutLba ||
        count>reader->Disc->LeadOutLba-discLba)
        return RCD_MDX_BOUNDS;
    for (i=0;i<count;++i) {
        code=RcdMdxMultiFindTrack(reader->Disc,discLba+i,&track);
        if (code==RCD_MDX_UNSUPPORTED) {
            RCD_MDX_U32 j;
            int silent=0;
            for (j=1;j<reader->Disc->TrackCount;++j) {
                const RCD_MDX_MULTI_TRACK *prev=&reader->Disc->Tracks[j-1];
                const RCD_MDX_MULTI_TRACK *next=&reader->Disc->Tracks[j];
                RCD_MDX_U32 end=prev->DiscLba+prev->Image.SectorCount;
                if (next->Audio && discLba+i>=end &&
                    discLba+i<next->DiscLba) {
                    silent=1;
                    break;
                }
            }
            if (!silent) return RCD_MDX_BOUNDS;
            memset(output+i*2352U,0,2352U);
            continue;
        }
        if (code!=RCD_MDX_OK || !reader->Disc->Tracks[track].Audio)
            return RCD_MDX_UNSUPPORTED;
        {
            const RCD_MDX_MULTI_TRACK *t=&reader->Disc->Tracks[track];
            /* D80: Raw MDX CDDA is physically contiguous.  The old
             * sector reader issued a separate fseek + fread for EVERY
             * 2352-byte sector (about 290 calls just to prime the ring).
             * Batch only a validated span wholly inside ONE raw track.
             * Compressed groups, pregaps and unusual sector layouts keep
             * the established per-sector path below. */
            if (!t->Image.TableOffset &&
                t->Image.RawSectorBytes==2352U &&
                t->Image.SectorBytes==2352U &&
                t->Image.PayloadOffset==0U) {
                RCD_MDX_U32 relative=discLba+i-t->DiscLba;
                RCD_MDX_U32 take=t->Image.SectorCount-relative;
                RCD_MDX_U32 available,position;
                if (take>count-i) take=count-i;
                if (!reader->ReadAt ||
                    t->Image.BaseOffset>=reader->Disc->FooterOffset)
                    return RCD_MDX_BOUNDS;
                available=(reader->Disc->FooterOffset-
                           t->Image.BaseOffset)/2352U;
                if (relative>available || take>available-relative)
                    return RCD_MDX_BOUNDS;
                position=t->Image.BaseOffset+relative*2352U;
                if (!reader->ReadAt(reader->Context,position,
                                    output+i*2352U,take*2352U))
                    return RCD_MDX_IO;
                /* Preserve the reader's normal raw-track state so a
                 * subsequent compressed/other-track read reloads its
                 * own group index and never reuses stale PCM. */
                reader->Image=t->Image;
                reader->ActiveTrack=track;
                i+=take-1U;
                continue;
            }
        }
        code=RcdMdxMultiReadSector(reader,discLba+i,output+i*2352U,
                                   capacity-i*2352U,&bytes);
        if (code!=RCD_MDX_OK || bytes!=2352U)
            return code==RCD_MDX_OK ? RCD_MDX_BAD_FORMAT : code;
    }
    return RCD_MDX_OK;
}


/* Pure-audio path only. Preserve the existing batched raw path for zero
 * shift; for shifted PW96 images use the shared physical group cache. */
int RcdMdxAudioReadMappedFrames(const RCD_MDX_AUDIO_MAP *map,
                          RCD_MDX_MULTI_READER *reader,
                          RCD_MDX_U32 discLba,RCD_MDX_U32 count,
                          RCD_MDX_U8 *output,RCD_MDX_U32 capacity)
{
    RCD_MDX_U32 i,bytes;
    int code;
    if(!map || !reader || !map->Disc || reader->Disc!=map->Disc || !output ||
       count>0xffffffffU/2352U || count*2352U>capacity ||
       discLba>map->LogicalEnd || count>map->LogicalEnd-discLba)
        return RCD_MDX_BOUNDS;
    if(!map->Shift)
        return RcdMdxAudioReadFrames(reader,discLba,count,output,capacity);
    for(i=0;i<count;++i){
        code=RcdMdxAudioMapRead(map,reader,discLba+i,output+i*2352U,2352U,&bytes);
        if(code!=RCD_MDX_OK || bytes!=2352U)
            return code==RCD_MDX_OK?RCD_MDX_BAD_FORMAT:code;
    }
    return RCD_MDX_OK;
}
