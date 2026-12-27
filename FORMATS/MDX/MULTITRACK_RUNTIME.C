/* Included in either RCDBUS.C only. Windows 95 uses the older ExAllocatePool
 * entry point already linked by the stable driver; no new kernel imports. */
#include "SECTOR_55_PATTERN.H"
static VOID RcdMultiFreeRuntime(RCD_MDX_MULTI_RUNTIME *rt)
{
    if (!rt) return;
    if (rt->Groups) ExFreePool(rt->Groups);
    if (rt->Table) ExFreePool(rt->Table);
    if (rt->Packed) ExFreePool(rt->Packed);
    if (rt->Cache) ExFreePool(rt->Cache);
    if (rt->Compressed) ExFreePool(rt->Compressed);
    if (rt->ErrorLbas) ExFreePool(rt->ErrorLbas);
    if (rt->Disc) ExFreePool(rt->Disc);
    rt->Magic=0;
    ExFreePool(rt);
}

static RCD_MDX_MULTI_RUNTIME *RcdMultiNewRuntime(
    const RCD_MDX_MULTI_MOUNT *packet,RCD_MDX_U32 packetBytes,
    RCD_MDX_READ_AT readAt)
{
    RCD_MDX_MULTI_RUNTIME *rt;
    RCD_MDX_U32 i,maxGroups,maxPacked,base;
    int result;
    if(!packet || packetBytes<RCD_MDX_MULTI_MOUNT_HEAD_BYTES)return NULL;
    rt=(RCD_MDX_MULTI_RUNTIME *)ExAllocatePool(NonPagedPool,sizeof(*rt));
    if (!rt) return NULL;
    RtlZeroMemory(rt,sizeof(*rt));
    rt->Disc=(RCD_MDX_MULTI_DISC *)ExAllocatePool(NonPagedPool,
                                                 sizeof(*rt->Disc));
    if (!rt->Disc) goto fail;
    if(packet->Version==RCD_MDX_MULTI_AUDIO_VERSION)
        result=RcdMdxAudioValidatePacket(packet,packetBytes,rt->Disc,&rt->AudioMap);
    else result=RcdMdxMultiValidatePacket(packet,packetBytes,rt->Disc);
    if (result!=RCD_MDX_OK) goto fail;
    if (RCD_MDX_MULTI_HAS_ERRORS(packet->Version)) {
        const RCD_MDX_U8 *tail;
        base=RCD_MDX_MULTI_MOUNT_HEAD_BYTES+
             packet->TrackCount*sizeof(RCD_MDX_MULTI_MOUNT_TRACK);
        if (RCD_MDX_MULTI_HAS_INDEX(packet->Version))
            base+=packet->TrackCount*4U;
        tail=(const RCD_MDX_U8 *)packet+base;
        rt->ErrorCount=(RCD_MDX_U32)tail[0] |
             ((RCD_MDX_U32)tail[1]<<8) |
             ((RCD_MDX_U32)tail[2]<<16) |
             ((RCD_MDX_U32)tail[3]<<24);
        rt->ErrorLbas=(RCD_MDX_U32 *)ExAllocatePool(NonPagedPool,
                                       rt->ErrorCount*sizeof(RCD_MDX_U32));
        if (!rt->ErrorLbas) goto fail;
        /* The validated v4 tail consists entirely of 32-bit LE LBAs.
         * Win9x x86 has the required native little-endian layout. */
        RtlCopyMemory(rt->ErrorLbas,tail+4U,
                      rt->ErrorCount*sizeof(RCD_MDX_U32));
    }
    RtlCopyMemory(rt->AnsiPath,packet->AnsiPath,sizeof(rt->AnsiPath));
    maxGroups=0;maxPacked=0;
    for (i=0;i<rt->Disc->TrackCount;++i) {
        const RCD_MDX_MULTI_TRACK *t=&rt->Disc->Tracks[i];
        if (t->Image.TableOffset) {
            if (maxGroups<t->Image.GroupCount)
                maxGroups=t->Image.GroupCount;
            if (maxPacked<t->TableBytes)
                maxPacked=t->TableBytes;
        }
    }
    /* Allocate independently: no contiguous 150-KiB pool request.
     * All sizes have been bounded by the v3 packet validator. */
    rt->Groups=(RCD_MDX_GROUP *)ExAllocatePool(NonPagedPool,
             (maxGroups?maxGroups:1U)*sizeof(RCD_MDX_GROUP));
    rt->Table=(RCD_MDX_U8 *)ExAllocatePool(NonPagedPool,
              maxGroups?maxGroups*2U:1U);
    rt->Packed=(RCD_MDX_U8 *)ExAllocatePool(NonPagedPool,
               maxPacked?maxPacked:1U);
    rt->Cache=(RCD_MDX_U8 *)ExAllocatePool(NonPagedPool,RCD_MDX_GROUP_BUFFER);
    rt->Compressed=(RCD_MDX_U8 *)ExAllocatePool(NonPagedPool,
                                                  RCD_MDX_GROUP_BUFFER);
    if (!rt->Groups || !rt->Table || !rt->Packed ||
        !rt->Cache || !rt->Compressed) goto fail;
    result=RcdMdxMultiAttach(&rt->Reader,rt->Disc,rt->Groups,maxGroups,
                             rt->Table,maxGroups*2U,rt->Packed,maxPacked,
                             rt->Cache,rt->Compressed,NULL,readAt,
                             RcdMdxInflateRaw,RcdMdxInflateZlib);
    if (result!=RCD_MDX_OK) goto fail;
    rt->Magic=RCD_MDX_MULTI_RUNTIME_MAGIC;
    return rt;
fail:
    RcdMultiFreeRuntime(rt);
    return NULL;
}

/* Recheck the bounded alignment probe against the actual opened handle,
 * not merely the user-mode packet. Never publish an unconfirmed shift.
 * No probing of ordinary data/mixed images. */
static int RcdMultiCheckAudio(RCD_MDX_MULTI_RUNTIME *rt,void *io)
{
    RCD_MDX_AUDIO_MAP map;
    RCD_MDX_U32 good,ignored;
    int rc;
    if(!rt || rt->Magic!=RCD_MDX_MULTI_RUNTIME_MAGIC || !rt->AudioMap.Disc)
        return RCD_MDX_BAD_FORMAT;
    rt->Reader.Context=io;
    rc=RcdMdxAudioMapProbe(&rt->Reader,&map,&good,&ignored);
    rt->Reader.Context=NULL;
    if(rc!=RCD_MDX_OK)return rc;
    return map.Shift==rt->AudioMap.Shift?RCD_MDX_OK:RCD_MDX_UNSUPPORTED;
}

static RCD_MDX_U32 RcdMultiLogicalStart(const RCD_MDX_MULTI_RUNTIME *rt,
                                       RCD_MDX_U32 track)
{
    RCD_MDX_U32 start=rt->Disc->Tracks[track].DiscLba;
    if(rt->AudioMap.Disc)
        (void)RcdMdxAudioMapTrackStart(&rt->AudioMap,track,&start);
    return start;
}

static int RcdMultiReadData(RCD_MDX_MULTI_RUNTIME *rt,
                            RCD_MDX_U32 lba,RCD_MDX_U8 *dest,
                            void *io)
{
    RCD_MDX_U32 bytes=0;
    int rc;
    if (!rt || rt->Magic!=RCD_MDX_MULTI_RUNTIME_MAGIC)
        return RCD_MDX_BAD_FORMAT;
    if (rt->AudioMap.Disc) return RCD_MDX_UNSUPPORTED;
    if (RcdMultiBadLba(rt,lba)) return RCD_MDX_MAPPED_ERROR;
    rt->Reader.Context=io;
    rc=RcdMdxMultiReadSector(&rt->Reader,lba,dest,2048U,&bytes);
    if (rc!=RCD_MDX_OK || bytes!=2048U)
        return RCD_MDX_UNSUPPORTED;
    /* Cooked MODE1/2144 images may retain the 55h read-error marker.
     * Apply the same established predicate regardless of track count;
     * no hardcoded game or LBA, no full-image scan. */
    if (rt->Reader.ActiveTrack<rt->Disc->TrackCount &&
        RcdMdxDev31Bad55(&rt->Disc->Tracks[rt->Reader.ActiveTrack].Image,
                         dest))
        return RCD_MDX_MAPPED_ERROR;
    return RCD_MDX_OK;
}

static int RcdMultiHasSub(const RCD_MDX_MULTI_RUNTIME *rt,RCD_MDX_U32 lba)
{
    return rt && rt->Magic==RCD_MDX_MULTI_RUNTIME_MAGIC &&
           RcdMdxMultiHasSub(rt->Disc,rt->AudioMap.Disc?&rt->AudioMap:NULL,lba);
}

static int RcdMultiReadSub(RCD_MDX_MULTI_RUNTIME *rt,RCD_MDX_U32 lba,
                           RCD_MDX_U8 *sub96,void *io)
{
    int rc;
    if(!RcdMultiHasSub(rt,lba))return RCD_MDX_UNSUPPORTED;
    rt->Reader.Context=io;
    if(rt->AudioMap.Disc)
        rc=RcdMdxAudioMapReadSub(&rt->AudioMap,&rt->Reader,lba,sub96);
    else
        rc=RcdMdxMultiReadSub(&rt->Reader,lba,sub96);
    rt->Reader.Context=NULL;
    if(rc!=RCD_MDX_OK)rt->Reader.Image.CacheValid=0;
    return rc;
}

/* O(log N) lookup, no sector scanning or additional I/O at read time. */
static int RcdMultiBadLba(const RCD_MDX_MULTI_RUNTIME *rt,RCD_MDX_U32 lba)
{
    RCD_MDX_U32 lo,hi,mid,value;
    if (!rt || !rt->ErrorCount) return 0;
    lo=0;
    hi=rt->ErrorCount;
    while (lo<hi) {
        mid=lo+(hi-lo)/2U;
        value=rt->ErrorLbas[mid];
        if (value==lba) return 1;
        if (value<lba) lo=mid+1U;
        else hi=mid;
    }
    return 0;
}
