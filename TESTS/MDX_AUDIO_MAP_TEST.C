/* C89 portable test of opt-in logical mapping and unchanged legacy reads.
 * No Windows SDK. Compressed track uses a synthetic RLE index with an
 * identity table decoder; real compressed tables are covered by MDXCOMPARE. */
#include <stdio.h>
#include <string.h>
#include "../FORMATS/MDX/IMAGE.C"
#include "../FORMATS/MDX/MULTITRACK.C"
#include "../FORMATS/MDX/MULTITRACK_MOUNT.C"
#include "../FORMATS/MDX/AUDIO_FRAMES.C"
static RCD_MDX_MULTI_DISC disc,decoded;
static union {
    RCD_MDX_MULTI_MOUNT p;
    RCD_MDX_U8 bytes[RCD_MDX_MULTI_MOUNT_HEAD_BYTES+2U*sizeof(RCD_MDX_MULTI_MOUNT_TRACK)+12U];
} wire;
static RCD_MDX_MULTI_READER reader;
static RCD_MDX_AUDIO_MAP map;
static RCD_MDX_U8 backing[65536],out[4704],table[16],packed[16];
static RCD_MDX_U8 cache[RCD_MDX_GROUP_BUFFER],compressed[RCD_MDX_GROUP_BUFFER];
static RCD_MDX_GROUP groups[8];
static unsigned checks,failures;
static void check(int ok,const char *label)
{
    ++checks;if(!ok){++failures;printf("FAIL %s\n",label);}
}
static int readAt(void *ctx,RCD_MDX_U32 at,RCD_MDX_U8 *dst,RCD_MDX_U32 n)
{
    (void)ctx;
    if(at>sizeof(backing)||n>sizeof(backing)-at)return 0;
    memcpy(dst,backing+at,n);return 1;
}
static int identity(const RCD_MDX_U8 *src,RCD_MDX_U32 n,RCD_MDX_U8 *dst,RCD_MDX_U32 size)
{
    if(n!=size)return 0;
    memcpy(dst,src,n);return 1;
}
static void init(void)
{
    unsigned i;
    RCD_MDX_MULTI_TRACK *t;
    memset(&disc,0,sizeof(disc));
    memset(backing,0,sizeof(backing));
    disc.TrackCount=2;disc.LeadOutLba=20;disc.ImageBytes=sizeof(backing);disc.FooterOffset=60000;
    for(i=0;i<2;++i){
        t=&disc.Tracks[i];t->Number=i+1;t->Audio=1;
        t->DiscLba=i?12:0;t->Index01Lba=i?13:2;
        t->Image.ImageBytes=sizeof(backing);t->Image.BaseOffset=i?40000:64;
        t->Image.SectorCount=i?10:12;
        t->Image.RawSectorBytes=2448;t->Image.SectorBytes=2352;
        t->Image.GroupSectors=i?4:1;t->Image.GroupCount=i?3:12;
    }
    for(i=0;i<12;++i)memset(backing+64+i*2448U,(int)(i+1),2448);
    disc.Tracks[1].Image.TableOffset=50000;disc.Tracks[1].TableBytes=6;
    backing[50000]=0x31;backing[50001]=0x80;
    backing[50002]=0x32;backing[50003]=0x80;
    backing[50004]=0x33;backing[50005]=0x80;
}
static int attach(void)
{
    return RcdMdxMultiAttach(&reader,&disc,groups,8,table,sizeof(table),
                    packed,sizeof(packed),cache,compressed,NULL,readAt,identity,identity);
}
static int aligned(unsigned lba,unsigned value)
{
    RCD_MDX_U32 n;
    return RcdMdxAudioMapRead(&map,&reader,lba,out,sizeof(out),&n)==RCD_MDX_OK &&
           n==disc.Tracks[reader.ActiveTrack].Image.SectorBytes && out[0]==value && out[n-1]==value;
}
static unsigned bcd(unsigned v){return ((v/10U)<<4)|(v%10U);}
static void qframe(unsigned physical,unsigned absoluteLba)
{
    RCD_MDX_U8 q[12],*raw;
    unsigned i,j,crc=0,msf=absoluteLba+150U;
    memset(q,0,sizeof(q));q[0]=1;q[1]=physical<12?1:2;q[2]=1;
    q[7]=(RCD_MDX_U8)bcd(msf/4500U);
    q[8]=(RCD_MDX_U8)bcd((msf/75U)%60U);
    q[9]=(RCD_MDX_U8)bcd(msf%75U);
    for(i=0;i<10;++i){
        crc^=(unsigned)q[i]<<8;
        for(j=0;j<8;++j)
            crc=(crc&0x8000U)?((crc<<1)^0x1021U)&0xffffU:(crc<<1)&0xffffU;
    }
    crc^=0xffffU;q[10]=(RCD_MDX_U8)(crc>>8);q[11]=(RCD_MDX_U8)crc;
    raw=backing+64U+physical*2448U+2352U;
    for(i=0;i<12;++i)for(j=0;j<8;++j)
        raw[i*8U+j]=(q[i]&(0x80U>>j))?0x40U:0;
}
static void initRawQ(void)
{
    unsigned i;
    init();disc.Tracks[1].Image.BaseOffset=64U+12U*2448U;
    disc.Tracks[1].Image.TableOffset=0;disc.Tracks[1].TableBytes=0;
    disc.Tracks[1].Image.GroupSectors=1;disc.Tracks[1].Image.GroupCount=10;
    for(i=0;i<22;++i){
        memset(backing+64U+i*2448U,(int)(i+1),2448U);
        qframe(i,i>=2?i-2:i);
    }
}
int main(void)
{
    RCD_MDX_U32 shift,n,start,good,ignored;
    RCD_MDX_AUDIO_MAP parsed;
    init();
    check(RcdMdxAudioMapCandidate(&disc,&shift)==RCD_MDX_OK && shift==2,"candidate from geometry");
    check(RcdMdxAudioMapInit(&disc,0,&map)!=RCD_MDX_OK && !map.Disc,"no implicit correction");
    check(RcdMdxAudioMapInit(&disc,2,&map)==RCD_MDX_OK && map.LogicalEnd==20 && map.PhysicalEnd==22,"confirmed shift");
    check(attach()==RCD_MDX_OK,"attach");
    check(RcdMdxAudioMapTrackStart(&map,1,&start)==RCD_MDX_OK && start==10,"logical stored switch");
    check(aligned(0,3) && aligned(9,12),"first physical track");
    check(aligned(10,0x31) && reader.ActiveTrack==1,"physical switch before INDEX01");
    check(aligned(14,0x32) && aligned(19,0x33),"compressed partial final group");
    check(RcdMdxAudioReadMappedFrames(&map,&reader,9,2,out,sizeof(out))==RCD_MDX_OK &&
          out[0]==12 && out[2351]==12 && out[2352]==0x31 && out[4703]==0x31,
          "PCM refill crosses physical track boundary");
    check(RcdMdxAudioReadMappedFrames(&map,&reader,19,2,out,sizeof(out))!=RCD_MDX_OK,
          "PCM refill rejects logical end overflow");
    check(RcdMdxAudioMapRead(&map,&reader,20,out,sizeof(out),&n)!=RCD_MDX_OK && n==0,"reject logical lead-out");
    check(RcdMdxMultiReadSector(&reader,0,out,sizeof(out),&n)==RCD_MDX_OK && out[0]==1,"legacy unshifted read");
    check(RcdMdxMultiReadSector(&reader,20,out,sizeof(out),&n)!=RCD_MDX_OK,"legacy limit unchanged");
    check(disc.LeadOutLba==20 && disc.Tracks[1].Image.SectorCount==10,"no geometry mutation");
    init();disc.Tracks[0].Image.SectorBytes=2448;disc.Tracks[1].Image.SectorBytes=2448;
    check(RcdMdxAudioMapInit(&disc,2,&map)==RCD_MDX_OK && attach()==RCD_MDX_OK &&
          aligned(19,0x33),"full frame incl SUB uses same mapping");
    init();disc.Tracks[1].Audio=0;
    check(RcdMdxAudioMapCandidate(&disc,&shift)!=RCD_MDX_OK,"mixed rejected");
    init();disc.Tracks[1].DiscLba++;
    check(RcdMdxAudioMapCandidate(&disc,&shift)!=RCD_MDX_OK,"gap rejected");
    init();disc.LeadOutLba=19;
    check(RcdMdxAudioMapCandidate(&disc,&shift)!=RCD_MDX_OK,"unrelated excess rejected");
    init();disc.Tracks[0].Image.RawSectorBytes=2352;
    check(RcdMdxAudioMapCandidate(&disc,&shift)!=RCD_MDX_OK,"shift without SUB rejected");
    init();disc.LeadOutLba=22;
    check(RcdMdxAudioMapInit(&disc,0,&map)==RCD_MDX_OK && attach()==RCD_MDX_OK &&
          aligned(0,1) && aligned(21,0x33),"ordinary audio zero shift");
    check(RcdMdxAudioMapProbe(&reader,&map,&good,&ignored)==RCD_MDX_OK &&
          !map.Shift && aligned(21,0x33),"zero shift verifies final compressed group");
    init();disc.LeadOutLba=22;backing[50005]=0xff;
    check(attach()==RCD_MDX_OK &&
          RcdMdxAudioMapProbe(&reader,&map,&good,&ignored)!=RCD_MDX_OK &&
          !map.Disc,"zero shift rejects invalid group index");
    initRawQ();
    check(attach()==RCD_MDX_OK &&
          RcdMdxAudioMapProbe(&reader,&map,&good,&ignored)==RCD_MDX_OK &&
          map.Shift==2 && good>=6 && ignored==0,"Q probe confirms shifted PCM");
    check(aligned(19,22),"PCM view restored after SUB probe");
    check(RcdMdxMultiHasSub(&disc,&map,19) &&
          !RcdMdxMultiHasSub(&disc,&map,20),"v11 logical tail SUB availability");
    check(RcdMdxAudioMapReadSub(&map,&reader,19,out)==RCD_MDX_OK &&
          !memcmp(out,backing+64U+21U*2448U+2352U,96U) &&
          aligned(19,22),"v11 final logical SUB uses final physical frame");
    check(RcdMdxAudioMapReadSub(&map,&reader,9,out)==RCD_MDX_OK &&
          !memcmp(out,backing+64U+11U*2448U+2352U,96U) &&
          RcdMdxAudioMapReadSub(&map,&reader,10,out)==RCD_MDX_OK &&
          !memcmp(out,backing+64U+12U*2448U+2352U,96U),
          "v11 SUB crosses mapped physical track boundary");
    check(RcdMdxAudioBuildPacket(&map,0,"C:\\A.MDX",&wire.p,sizeof(wire),&n)==RCD_MDX_OK &&
          wire.p.Version==11U && n==sizeof(wire.bytes),"isolated audio packet");
    check(RcdMdxMultiValidatePacket(&wire.p,n,&decoded)!=RCD_MDX_OK,"legacy packet validator rejects audio ABI");
    check(RcdMdxAudioValidatePacket(&wire.p,n,&decoded,&parsed)==RCD_MDX_OK &&
          parsed.Shift==2 && decoded.LeadOutLba==20 &&
          decoded.Tracks[1].Image.SectorCount==10,"audio packet round trip");
    check(RcdMdxAudioValidatePacket(&wire.p,n-1,&decoded,&parsed)!=RCD_MDX_OK,"truncated shift rejected");
    wire.bytes[n-4]=1;
    check(RcdMdxAudioValidatePacket(&wire.p,n,&decoded,&parsed)!=RCD_MDX_OK,"wrong shift rejected");
    wire.bytes[n-4]=2;wire.p.Tracks[1].Audio=0;
    check(RcdMdxAudioValidatePacket(&wire.p,n,&decoded,&parsed)!=RCD_MDX_OK,"data rejected in v11");
    initRawQ();qframe(21,18);
    check(attach()==RCD_MDX_OK &&
          RcdMdxAudioMapProbe(&reader,&map,&good,&ignored)!=RCD_MDX_OK &&
          !map.Disc,"short track final contradictory Q rejected");
    initRawQ();qframe(2,1);
    check(attach()==RCD_MDX_OK &&
          RcdMdxAudioMapProbe(&reader,&map,&good,&ignored)!=RCD_MDX_OK &&
          !map.Disc,"valid wrong Q rejects shift");
    initRawQ();memset(backing+64U+2U*2448U+2352U,0,96);
    check(attach()==RCD_MDX_OK &&
          RcdMdxAudioMapProbe(&reader,&map,&good,&ignored)==RCD_MDX_OK &&
          ignored>0,"isolated bad Q ignored");
    initRawQ();
    for(start=2;start<10;++start)memset(backing+64U+start*2448U+2352U,0,96);
    check(attach()==RCD_MDX_OK &&
          RcdMdxAudioMapProbe(&reader,&map,&good,&ignored)!=RCD_MDX_OK &&
          !map.Disc,"insufficient Q evidence rejected");
    printf("Audio map checks=%u failures=%u\n",checks,failures);
    return failures?1:0;
}
