/* Stage 6 user-mode, bounded 8.3-named audio metadata handoff.
 * The cache is merely a hint: a bad or outdated file never prevents the
 * normal authenticated MDX descriptor decoder from running.  All packet
 * fields are revalidated before any use by the audio reader. C89/486. */
#include "AUDIO_CACHE.H"
#include "BYTES.H"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RCD_MDX_AUDIO_CACHE_MAGIC 0x36434452U /* RCD6 */
#define RCD_MDX_AUDIO_CACHE_VERSION 1U
#define RCD_MDX_AUDIO_CACHE_MAX_PACKET \
    (RCD_MDX_MULTI_MOUNT_HEAD_BYTES+RCD_MDX_MULTI_MAX_TRACKS* \
     (sizeof(RCD_MDX_MULTI_MOUNT_TRACK)+4U)+4U)

typedef struct RCD_MDX_AUDIO_CACHE_HEADER_TAG {
    RCD_MDX_U32 Magic;
    RCD_MDX_U32 Version;
    RCD_MDX_U32 PacketBytes;
    RCD_MDX_U32 ImageBytes;
    RCD_MDX_U32 Leadout;
    RCD_MDX_U32 Target;
    RCD_MDX_U8 Front[64];
    RCD_MDX_U8 CryptHeader[512];
} RCD_MDX_AUDIO_CACHE_HEADER;

static const char * const rcdMdxAudioNames[8]={
    "R75MC0.BIN","R75MC1.BIN","R75MC2.BIN","R75MC3.BIN",
    "R75MC4.BIN","R75MC5.BIN","R75MC6.BIN","R75MC7.BIN"
};
static const char * const rcdMdxAudioTemps[8]={
    "R75MC0.TMP","R75MC1.TMP","R75MC2.TMP","R75MC3.TMP",
    "R75MC4.TMP","R75MC5.TMP","R75MC6.TMP","R75MC7.TMP"
};

static int rcd_audio_read_at(FILE *fp,RCD_MDX_U32 at,
                             RCD_MDX_U8 *dest,RCD_MDX_U32 bytes)
{
    return at<=0x7fffffffU && fseek(fp,(long)at,SEEK_SET)==0 &&
           fread(dest,1,(size_t)bytes,fp)==(size_t)bytes;
}

/* Identical physical fingerprint inputs to RcdPlayerMdxOpen. The 512-byte
 * encrypted metadata header changes when the disc metadata/key changes. */
static int rcd_audio_identity(FILE *fp,RCD_MDX_U32 expected,
                              RCD_MDX_U8 front[64],
                              RCD_MDX_U8 crypt[512])
{
    RCD_MDX_U32 footer,footerLen,keyPos;
    long size;
    if (!fp || fseek(fp,0,SEEK_END)!=0 ||
        (size=ftell(fp))<0 || (RCD_MDX_U32)size!=expected ||
        !rcd_audio_read_at(fp,0,front,64U)) return 0;
    footer=RcdMdxLe32(front+48);
    footerLen=RcdMdxLe32(front+56);
    if (memcmp(front,"MEDIA DESCRIPTOR",16)!=0 ||
        front[16]!=2 || front[17]>1 || footer>=expected ||
        footerLen<80U || footerLen>expected-footer) return 0;
    keyPos=footer+footerLen-64U;
    return keyPos<=expected && 512U<=expected-keyPos &&
           rcd_audio_read_at(fp,keyPos,crypt,512U);
}

static int rcd_audio_cache_path(char out[260],const char *exePath,
                                RCD_MDX_U32 target,int temporary)
{
    const char *p,*last;
    size_t prefix,len;
    if (!exePath || target>=8U) return 0;
    last=NULL;
    for (p=exePath;*p;++p)
        if (*p=='\\' || *p=='/') last=p;
    if (!last) return 0;
    prefix=(size_t)(last-exePath)+1U;
    len=strlen(temporary?rcdMdxAudioTemps[target]:
                         rcdMdxAudioNames[target]);
    if (prefix+len>=260U) return 0;
    memcpy(out,exePath,prefix);
    memcpy(out+prefix,temporary?rcdMdxAudioTemps[target]:
                               rcdMdxAudioNames[target],len+1U);
    return 1;
}

/* Deliberately do not overwrite a non-RetroCD file, even if it happens
 * to have our 8.3 cache basename. A damaged/truncated old file is ours
 * only if its first four bytes still contain the private signature. */
static int rcd_audio_owned_or_absent(const char *path)
{
    FILE *fp;
    RCD_MDX_U32 magic;
    fp=fopen(path,"rb");
    if (!fp) return errno==ENOENT;
    magic=0;
    if (fread(&magic,1,sizeof(magic),fp)!=sizeof(magic)) magic=0;
    fclose(fp);
    return magic==RCD_MDX_AUDIO_CACHE_MAGIC;
}

static int rcd_audio_equal_path(const char *a,const char *b)
{
    unsigned char ca,cb;
    if (!a || !b) return 0;
    for (;;) {
        ca=(unsigned char)*a++;
        cb=(unsigned char)*b++;
        if (ca>='A' && ca<='Z') ca=(unsigned char)(ca+('a'-'A'));
        if (cb>='A' && cb<='Z') cb=(unsigned char)(cb+('a'-'A'));
        if (ca!=cb) return 0;
        if (!ca) return 1;
    }
}

int RcdMdxAudioCacheStoreAt(const char *exePath,
                            const RCD_MDX_MULTI_MOUNT *packet,
                            RCD_MDX_U32 packetBytes)
{
    RCD_MDX_AUDIO_CACHE_HEADER header;
    RCD_MDX_MULTI_DISC *checked;
    RCD_MDX_AUDIO_MAP map;
    char cachePath[260],tempPath[260];
    FILE *image,*out;
    int valid,ok;
    if (!packet || packet->Target>=8U ||
        packetBytes<RCD_MDX_MULTI_MOUNT_HEAD_BYTES ||
        packetBytes>RCD_MDX_AUDIO_CACHE_MAX_PACKET ||
        !rcd_audio_cache_path(cachePath,exePath,packet->Target,0) ||
        !rcd_audio_cache_path(tempPath,exePath,packet->Target,1) ||
        !rcd_audio_owned_or_absent(cachePath) ||
        !rcd_audio_owned_or_absent(tempPath)) return 0;
    checked=(RCD_MDX_MULTI_DISC *)malloc(sizeof(*checked));
    if (!checked) return 0;
    if(packet->Version==RCD_MDX_MULTI_AUDIO_VERSION)
        valid=RcdMdxAudioValidatePacket(packet,packetBytes,checked,&map)==RCD_MDX_OK;
    else valid=RcdMdxMultiValidatePacket(packet,packetBytes,checked)==RCD_MDX_OK;
    free(checked);
    if (!valid) return 0;
    image=fopen(packet->AnsiPath,"rb");
    if (!image) return 0;
    memset(&header,0,sizeof(header));
    header.Magic=RCD_MDX_AUDIO_CACHE_MAGIC;
    header.Version=RCD_MDX_AUDIO_CACHE_VERSION;
    header.PacketBytes=packetBytes;
    header.ImageBytes=packet->ImageBytes;
    header.Leadout=packet->LeadOutLba;
    header.Target=packet->Target;
    valid=rcd_audio_identity(image,packet->ImageBytes,
                             header.Front,header.CryptHeader);
    fclose(image);
    if (!valid) return 0;
    /* Write a complete temporary record first. Readers never see it. */
    out=fopen(tempPath,"wb");
    if (!out) return 0;
    ok=fwrite(&header,1,sizeof(header),out)==sizeof(header) &&
       fwrite(packet,1,(size_t)packetBytes,out)==(size_t)packetBytes;
    if (fclose(out)!=0) ok=0;
    if (!ok) {
        remove(tempPath);
        return 0;
    }
    /* Win9x FAT rename cannot replace an existing file. Do not delete any
     * foreign file, and treat sharing violations as a harmless cache miss. */
    if (!rcd_audio_owned_or_absent(cachePath)) {
        remove(tempPath);
        return 0;
    }
    if (remove(cachePath)!=0) {
        FILE *existing=fopen(cachePath,"rb");
        if (existing) {
            fclose(existing);
            remove(tempPath);
            return 0;
        }
    }
    if (rename(tempPath,cachePath)!=0) {
        remove(tempPath);
        return 0;
    }
    return 1;
}

static int rcd_audio_cache_load_at(const char *exePath,const char *imagePath,
                           RCD_MDX_U32 imageBytes,RCD_MDX_U32 leadout,
                           const RCD_MDX_U8 *front,
                           const RCD_MDX_U8 *cryptHeader,
                           RCD_MDX_MULTI_DISC *disc,RCD_MDX_AUDIO_MAP *map)
{
    RCD_MDX_AUDIO_CACHE_HEADER header;
    RCD_MDX_MULTI_MOUNT *packet;
    RCD_MDX_U32 target;
    char cachePath[260];
    FILE *fp;
    int valid,ok;
    if(map)memset(map,0,sizeof(*map));
    if (!imagePath || !front || !cryptHeader || !disc) return 0;
    packet=(RCD_MDX_MULTI_MOUNT *)malloc(RCD_MDX_AUDIO_CACHE_MAX_PACKET);
    if (!packet) return 0;
    ok=0;
    for (target=0;target<8U;++target) {
        if (!rcd_audio_cache_path(cachePath,exePath,target,0)) continue;
        fp=fopen(cachePath,"rb");
        if (!fp) continue;
        valid=fread(&header,1,sizeof(header),fp)==sizeof(header) &&
              header.Magic==RCD_MDX_AUDIO_CACHE_MAGIC &&
              header.Version==RCD_MDX_AUDIO_CACHE_VERSION &&
              header.Target==target &&
              header.ImageBytes==imageBytes &&
              header.Leadout==leadout &&
              header.PacketBytes>=RCD_MDX_MULTI_MOUNT_HEAD_BYTES &&
              header.PacketBytes<=RCD_MDX_AUDIO_CACHE_MAX_PACKET &&
              memcmp(header.Front,front,64U)==0 &&
              memcmp(header.CryptHeader,cryptHeader,512U)==0;
        if (valid)
            valid=fread(packet,1,(size_t)header.PacketBytes,fp)==
                  (size_t)header.PacketBytes && fgetc(fp)==EOF;
        fclose(fp);
        if (!valid)continue;
        if(map)memset(map,0,sizeof(*map));
        if(map && packet->Version==RCD_MDX_MULTI_AUDIO_VERSION)
            valid=RcdMdxAudioValidatePacket(packet,header.PacketBytes,disc,map)==RCD_MDX_OK;
        else valid=RcdMdxMultiValidatePacket(packet,header.PacketBytes,disc)==RCD_MDX_OK;
        if (!valid ||
            packet->Target!=target ||
            packet->ImageBytes!=imageBytes ||
            packet->LeadOutLba!=leadout ||
            !rcd_audio_equal_path(packet->AnsiPath,imagePath)) continue;
        ok=1;
        break;
    }
    free(packet);
    if(!ok && map)memset(map,0,sizeof(*map));
    return ok;
}

int RcdMdxAudioCacheLoadAt(const char *exePath,const char *imagePath,
                           RCD_MDX_U32 imageBytes,RCD_MDX_U32 leadout,
                           const RCD_MDX_U8 *front,const RCD_MDX_U8 *cryptHeader,
                           RCD_MDX_MULTI_DISC *disc)
{
    return rcd_audio_cache_load_at(exePath,imagePath,imageBytes,leadout,
                                   front,cryptHeader,disc,NULL);
}

/* Keep the actual executable directory identical in the MOUNT process
 * and the detached AUDIOWORKER, including spaces and Win95 8.3 paths. */
#if defined(RCD_MDX_AUDIO_CACHE_NATIVE_TEST)
const char *gRcdMdxAudioCacheTestExePath;

static int rcd_audio_exe_path(char path[260])
{
    size_t len;
    if (!gRcdMdxAudioCacheTestExePath) return 0;
    len=strlen(gRcdMdxAudioCacheTestExePath);
    if (!len || len>=260U) return 0;
    memcpy(path,gRcdMdxAudioCacheTestExePath,len+1U);
    return 1;
}
#else
static int rcd_audio_exe_path(char path[260])
{
    DWORD len=GetModuleFileNameA(NULL,path,260U);
    return len>0 && len<260U;
}
#endif

int RcdMdxAudioCacheStore(const RCD_MDX_MULTI_MOUNT *packet,
                          RCD_MDX_U32 packetBytes)
{
    char exe[260];
    return rcd_audio_exe_path(exe) &&
           RcdMdxAudioCacheStoreAt(exe,packet,packetBytes);
}

int RcdMdxAudioCacheLoad(const char *imagePath,RCD_MDX_U32 imageBytes,
                         RCD_MDX_U32 leadout,const RCD_MDX_U8 *front,
                         const RCD_MDX_U8 *cryptHeader,
                         RCD_MDX_MULTI_DISC *disc)
{
    char exe[260];
    return rcd_audio_exe_path(exe) &&
           RcdMdxAudioCacheLoadAt(exe,imagePath,imageBytes,leadout,
                                  front,cryptHeader,disc);
}


int RcdMdxAudioCacheLoadEx(const char *imagePath,RCD_MDX_U32 imageBytes,
                         RCD_MDX_U32 leadout,const RCD_MDX_U8 *front,
                         const RCD_MDX_U8 *cryptHeader,
                         RCD_MDX_MULTI_DISC *disc,RCD_MDX_AUDIO_MAP *map)
{
    char exe[260];
    if(!map)return 0;
    memset(map,0,sizeof(*map));
    return rcd_audio_exe_path(exe) &&
        rcd_audio_cache_load_at(exe,imagePath,imageBytes,leadout,
                               front,cryptHeader,disc,map);
}
