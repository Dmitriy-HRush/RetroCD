/* Included once by CDDA_PLAYER.C. CRT and portable MDX functions plus
 * existing Win9x GetTickCount timing in the user-mode AudioWorker.
 * No new DLLs, filesystem driver calls or DirectSound dependencies. */
#include "AUDIO_CACHE.H"
#include "BYTES.H"
#include "FAST_INFLATE.H"
struct RCD_PLAYER_MDX_TAG {
    FILE *File;
    RCD_MDX_MULTI_DISC *Disc;
    RCD_MDX_MULTI_READER Reader;
    RCD_MDX_AUDIO_MAP AudioMap;
    RCD_MDX_GROUP *Groups;
    RCD_MDX_U8 *Table;
    RCD_MDX_U8 *Packed;
    RCD_MDX_U8 *Cache;
    RCD_MDX_U8 *Compressed;
};

/* PLAY/STOP can occur repeatedly when games use CDDA as a music playlist.
 * A new MDX open formerly repeated all 8,000 PBKDF2/HMAC iterations before
 * DirectSound could start.  Cache ONLY the validated disc description, not
 * a FILE*, a decoded PCM buffer or a physical sector mapping.
 *
 * Compare both the 64-byte public header and the complete 512-byte encrypted
 * key/descriptor header on every reopen.  This prevents a path reused for a
 * different image (even one with the same length) from matching the cache.
 * Sector payload and compressed block tables are always read from the newly
 * opened file.  A failed/changed image still executes the full validator. */
typedef struct RCD_PLAYER_MDX_DESC_CACHE_TAG {
    int Valid;
    RCD_MDX_U32 FileBytes;
    RCD_MDX_U32 Leadout;
    int PureAudio;
    RCD_MDX_U32 Shift;
    RCD_MDX_U8 Front[64];
    RCD_MDX_U8 CryptHeader[512];
    RCD_MDX_MULTI_DISC Disc;
} RCD_PLAYER_MDX_DESC_CACHE;
static RCD_PLAYER_MDX_DESC_CACHE gRcdPlayerMdxDescCache;
#if !RCD_RELEASE_BUILD
static unsigned long gRcdPlayerMdxDescCacheHits;
static unsigned long gRcdPlayerMdxDescCacheMisses;
static unsigned long gRcdPlayerMdxMountCacheHits;
#endif

static int RcdPlayerMdxReadAt(void *opaque,RCD_MDX_U32 at,
                              RCD_MDX_U8 *buf,RCD_MDX_U32 size)
{
#if RCD_RELEASE_BUILD
    FILE *fp=(FILE *)opaque;
    return at<=0x7fffffffU && fseek(fp,(long)at,SEEK_SET)==0 &&
           fread(buf,1,(size_t)size,fp)==(size_t)size;
#else
    FILE *fp=(FILE *)opaque;
    DWORD t,ms;
    int ok;
    t=GetTickCount();
    ok=at<=0x7fffffffU && fseek(fp,(long)at,SEEK_SET)==0 &&
       fread(buf,1,(size_t)size,fp)==(size_t)size;
    ms=GetTickCount()-t;
    gpd.D76MdxFileReadMs+=ms;
    ++gpd.D76MdxFileReadCalls;
    if (ms>gpd.D76MdxFileReadMaxMs) gpd.D76MdxFileReadMaxMs=ms;
    return ok;
#endif
}

static int RcdPlayerMdxInflateRawTimed(const RCD_MDX_U8 *src,
                                      RCD_MDX_U32 srcBytes,
                                      RCD_MDX_U8 *dst,
                                      RCD_MDX_U32 dstBytes)
{
#if RCD_RELEASE_BUILD
    int rc=RcdMdxFastInflateRaw(src,srcBytes,dst,dstBytes);
    if (!rc) rc=RcdMdxInflateRaw(src,srcBytes,dst,dstBytes);
    return rc;
#else
    DWORD t,ms;
    int rc;
    t=GetTickCount();
    rc=RcdMdxFastInflateRaw(src,srcBytes,dst,dstBytes);
    if (rc) ++gpd.D77MdxZlibGroups;
    else {
        /* A bad or unsupported stream still has the prior tested path.
         * The original puff validates exact input/output lengths too. */
        ++gpd.D77MdxPuffFallbacks;
        rc=RcdMdxInflateRaw(src,srcBytes,dst,dstBytes);
    }
    ms=GetTickCount()-t;
    gpd.D76MdxRawInflateMs+=ms;
    ++gpd.D76MdxRawInflateCalls;
    gpd.D76MdxRawInflateBytes+=dstBytes;
    if (ms>gpd.D76MdxRawInflateMaxMs) gpd.D76MdxRawInflateMaxMs=ms;
    return rc;
#endif
}

static int RcdPlayerMdxInflateTableTimed(const RCD_MDX_U8 *src,
                                        RCD_MDX_U32 srcBytes,
                                        RCD_MDX_U8 *dst,
                                        RCD_MDX_U32 dstBytes)
{
#if RCD_RELEASE_BUILD
    return RcdMdxInflateZlib(src,srcBytes,dst,dstBytes);
#else
    DWORD t,ms;
    int rc;
    t=GetTickCount();
    rc=RcdMdxInflateZlib(src,srcBytes,dst,dstBytes);
    ms=GetTickCount()-t;
    gpd.D76MdxTableInflateMs+=ms;
    ++gpd.D76MdxTableInflateCalls;
    return rc;
#endif
}

static void RcdPlayerMdxClose(RCD_PLAYER_MDX *mdx)
{
    if (!mdx) return;
    RcdMdxFastInflateShutdown();
    if (mdx->File) fclose(mdx->File);
    if (mdx->Disc) free(mdx->Disc);
    if (mdx->Groups) free(mdx->Groups);
    if (mdx->Table) free(mdx->Table);
    if (mdx->Packed) free(mdx->Packed);
    if (mdx->Cache) free(mdx->Cache);
    if (mdx->Compressed) free(mdx->Compressed);
    free(mdx);
}

static RCD_PLAYER_MDX *RcdPlayerMdxOpen(const char *path,
                                       RCD_MDX_U32 leadout)
{
    RCD_PLAYER_MDX *mdx;
    RCD_MDX_U8 *desc,front[64],cryptHeader[512];
    RCD_MDX_U32 bytes,footer,footerLen,keyPos,maxGroups,maxPacked,i;
    long size;
    int rc,cacheHit,fromMount,pureAudio=0;
    RCD_MDX_U32 good,ignored,expectedShift=0;
    mdx=(RCD_PLAYER_MDX *)malloc(sizeof(*mdx));
    if (!mdx) return NULL;
    memset(mdx,0,sizeof(*mdx));
    desc=(RCD_MDX_U8 *)malloc(32768U);
    mdx->Disc=(RCD_MDX_MULTI_DISC *)malloc(sizeof(*mdx->Disc));
    mdx->File=fopen(path,"rb");
    if (!desc || !mdx->Disc || !mdx->File ||
        fseek(mdx->File,0,SEEK_END)!=0 ||
        (size=ftell(mdx->File))<0 ||
        !RcdPlayerMdxReadAt(mdx->File,0,front,sizeof(front))) goto fail;
    footer=RcdMdxLe32(front+48);
    footerLen=RcdMdxLe32(front+56);
    if (memcmp(front,"MEDIA DESCRIPTOR",16)!=0 || front[16]!=2 ||
        front[17]>1 || footer>(RCD_MDX_U32)size ||
        footerLen<80U || footerLen>(RCD_MDX_U32)size-footer)
        goto fail;
    keyPos=footer+footerLen-64U;
    if (keyPos>(RCD_MDX_U32)size ||
        512U>(RCD_MDX_U32)size-keyPos ||
        !RcdPlayerMdxReadAt(mdx->File,keyPos,cryptHeader,
                            sizeof(cryptHeader))) goto fail;
    cacheHit=gRcdPlayerMdxDescCache.Valid &&
        gRcdPlayerMdxDescCache.FileBytes==(RCD_MDX_U32)size &&
        gRcdPlayerMdxDescCache.Leadout==leadout &&
        memcmp(gRcdPlayerMdxDescCache.Front,front,sizeof(front))==0 &&
        memcmp(gRcdPlayerMdxDescCache.CryptHeader,cryptHeader,
               sizeof(cryptHeader))==0;
    fromMount=0;
    if (cacheHit) {
        memcpy(mdx->Disc,&gRcdPlayerMdxDescCache.Disc,sizeof(*mdx->Disc));
        pureAudio=gRcdPlayerMdxDescCache.PureAudio;
        expectedShift=gRcdPlayerMdxDescCache.Shift;
#if !RCD_RELEASE_BUILD
        ++gRcdPlayerMdxDescCacheHits;
#endif
    } else {
#if !RCD_RELEASE_BUILD
        ++gRcdPlayerMdxDescCacheMisses;
#endif
        /* The mount process already paid for PBKDF2 before starting us.
         * Accept only its fully revalidated v3 packet for this exact MDX
         * identity; otherwise fall back to authenticated decryption. */
        fromMount=RcdMdxAudioCacheLoadEx(path,(RCD_MDX_U32)size,leadout,
                                       front,cryptHeader,mdx->Disc,&mdx->AudioMap);
        if(fromMount && mdx->AudioMap.Disc){
            pureAudio=1;expectedShift=mdx->AudioMap.Shift;
        }
#if !RCD_RELEASE_BUILD
        if (fromMount) ++gRcdPlayerMdxMountCacheHits;
#endif
        if (!fromMount) {
            rc=RcdMdxDecodeDescriptor(RcdPlayerMdxReadAt,mdx->File,
                                      (RCD_MDX_U32)size,desc,32768U,&bytes);
            if(rc!=RCD_MDX_OK)goto fail;
            rc=RcdMdxMultiParse(desc,bytes,(RCD_MDX_U32)size,footer,mdx->Disc);
            if(rc!=RCD_MDX_OK){
                rc=RcdMdxMultiParseAudio(desc,bytes,(RCD_MDX_U32)size,footer,mdx->Disc);
                if(rc!=RCD_MDX_OK ||
                   RcdMdxAudioMapCandidate(mdx->Disc,&expectedShift)!=RCD_MDX_OK)goto fail;
                pureAudio=1;
            }
            if(mdx->Disc->LeadOutLba!=leadout)goto fail;
        }
    }
    free(desc);
    desc=NULL;
    maxGroups=0;
    maxPacked=0;
    for (i=0;i<mdx->Disc->TrackCount;++i) {
        const RCD_MDX_MULTI_TRACK *t=&mdx->Disc->Tracks[i];
        if (t->Image.TableOffset) {
            if (maxGroups<t->Image.GroupCount) maxGroups=t->Image.GroupCount;
            if (maxPacked<t->TableBytes) maxPacked=t->TableBytes;
        }
    }
    mdx->Groups=(RCD_MDX_GROUP *)malloc((maxGroups?maxGroups:1U)*
                                            sizeof(RCD_MDX_GROUP));
    mdx->Table=(RCD_MDX_U8 *)malloc(maxGroups?maxGroups*2U:1U);
    mdx->Packed=(RCD_MDX_U8 *)malloc(maxPacked?maxPacked:1U);
    mdx->Cache=(RCD_MDX_U8 *)malloc(RCD_MDX_GROUP_BUFFER);
    mdx->Compressed=(RCD_MDX_U8 *)malloc(RCD_MDX_GROUP_BUFFER);
    if (!mdx->Groups || !mdx->Table || !mdx->Packed ||
        !mdx->Cache || !mdx->Compressed ||
        RcdMdxMultiAttach(&mdx->Reader,mdx->Disc,
                          mdx->Groups,maxGroups,mdx->Table,maxGroups*2U,
                          mdx->Packed,maxPacked,mdx->Cache,mdx->Compressed,
                          mdx->File,RcdPlayerMdxReadAt,
                          RcdPlayerMdxInflateRawTimed,
                          RcdPlayerMdxInflateTableTimed)!=RCD_MDX_OK)
        goto fail;
    if(pureAudio){
        /* Persistent cache is only a hint. Re-probe the actual image once
         * per in-process descriptor identity, even after a v11 cache hit. */
        if(cacheHit)
            rc=RcdMdxAudioMapInit(mdx->Disc,expectedShift,&mdx->AudioMap);
        else
            rc=RcdMdxAudioMapProbe(&mdx->Reader,&mdx->AudioMap,&good,&ignored);
        if(rc!=RCD_MDX_OK || mdx->AudioMap.Shift!=expectedShift)goto fail;
    }
    if (!cacheHit) {
        gRcdPlayerMdxDescCache.Valid=0;
        gRcdPlayerMdxDescCache.FileBytes=(RCD_MDX_U32)size;
        gRcdPlayerMdxDescCache.Leadout=leadout;
        gRcdPlayerMdxDescCache.PureAudio=pureAudio;
        gRcdPlayerMdxDescCache.Shift=expectedShift;
        memcpy(gRcdPlayerMdxDescCache.Front,front,sizeof(front));
        memcpy(gRcdPlayerMdxDescCache.CryptHeader,cryptHeader,
               sizeof(cryptHeader));
        memcpy(&gRcdPlayerMdxDescCache.Disc,mdx->Disc,sizeof(*mdx->Disc));
        gRcdPlayerMdxDescCache.Valid=1;
    }
    return mdx;
fail:
    if (desc) free(desc);
    RcdPlayerMdxClose(mdx);
    return NULL;
}

static int RcdPlayerMdxRead(RCD_PLAYER_MDX *mdx,
                            RCD_MDX_U32 lba,RCD_MDX_U32 count,
                            RCD_MDX_U8 *dest,RCD_MDX_U32 bytes)
{
    if(!mdx)return 0;
    if(mdx->AudioMap.Disc)
        return RcdMdxAudioReadMappedFrames(&mdx->AudioMap,&mdx->Reader,lba,count,dest,bytes)
                   ==RCD_MDX_OK;
    return RcdMdxAudioReadFrames(&mdx->Reader,lba,count,dest,bytes)==RCD_MDX_OK;
}
