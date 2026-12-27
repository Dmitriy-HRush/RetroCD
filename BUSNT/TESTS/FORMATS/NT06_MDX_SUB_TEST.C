/* NT06g.5: portable synthetic compressed MDX physical-frame regression.
 * No encrypted image, driver, Windows headers or external zlib required. */
#include <stdio.h>
#include <string.h>
#include "../../../GENERAL/RCDDISC.H"
#include "../../../FORMATS/MDX/MULTI_METADATA.H"
#include "../../../FORMATS/MDX/IMAGE.C"
#include "../../../FORMATS/MDX/MULTITRACK.C"
#include "../../../FORMATS/MDX/MOUNT_PACKET.C"
#include "../../../FORMATS/MDX/MULTITRACK_MOUNT.C"
#include "../../../FORMATS/MDX/AUDIO_FRAMES.C"
#include "../../../FORMATS/MDX/INFLATE.C"
#ifdef MDX_TEST_FAST
#define RCD_PUFF_FAST_TABLE 1
#endif
#include "../../../THIRD_PARTY/PUFF.C"

static const RCD_MDX_U8 dataDeflate[]={
0xed,0xc1,0x47,0x01,0x02,0x01,0x00,0x03,0x30,0x6b,0xc7,0xde,0x68,0x64,0x6f,0xd0,
0x88,0x8a,0xbe,0x9a,0x64,0x18,0x00,0x80,0x36,0x87,0xb0,0x11,0x00,0x50,0xe7,0x18,
0x36,0x06,0x00,0xea,0x9c,0xc2,0x26,0x00,0x40,0x9d,0x73,0xd8,0x14,0x00,0xa8,0x73,
0x09,0x9b,0x01,0x00,0x75,0xae,0x61,0x73,0x00,0xa0,0xce,0x2d,0x6c,0x01,0x00,0xd4,
0xb9,0x87,0x2d,0x01,0x80,0x3a,0x8f,0xb0,0x15,0x00,0x50,0xe7,0x19,0xb6,0x06,0x00,
0xea,0xbc,0xc2,0x36,0x00,0x40,0x9d,0x77,0xd8,0x16,0x00,0xa8,0xf3,0x09,0xdb,0x01,
0x00,0x75,0xbe,0x61,0x7b,0x00,0xa0,0xce,0x2f,0xec,0x0f};
static const RCD_MDX_U8 audioDeflate[]={
0xed,0xc1,0xc7,0x01,0x82,0x00,0x00,0x04,0xb0,0xd5,0xb0,0x62,0x1b,0xd2,0x82,0x0a,
0xea,0x90,0x6e,0x70,0xbf,0xfb,0x25,0x19,0x06,0x00,0x00,0x92,0x6b,0xd9,0x0a,0x00,
0x80,0xe8,0x56,0xb6,0x06,0x00,0x20,0xba,0x97,0x6d,0x00,0x00,0x88,0x1e,0x65,0x5b,
0x00,0x00,0xa2,0xa9,0x6c,0x07,0x00,0x40,0xf4,0x2c,0xdb,0x03,0x00,0x10,0xbd,0xca,
0x46,0x00,0x00,0xa2,0x77,0xd9,0x01,0x00,0x80,0x68,0x2e,0x3b,0x02,0x00,0x10,0x2d,
0x65,0x27,0x00,0x00,0xa2,0x4f,0xd9,0x19,0x00,0x80,0xe8,0x5b,0x76,0x01,0x00,0x20,
0xfa,0x95,0xfd,0x01};
static RCD_MDX_U8 backing[200000],desc[0x250],table[6],packed[32];
static RCD_MDX_U8 cache[RCD_MDX_GROUP_BUFFER+2],compressed[RCD_MDX_GROUP_BUFFER+2];
static RCD_MDX_U8 out[2*2352U+2],raw[RCD_MDX_GROUP_BUFFER];
static RCD_MDX_GROUP groups[3];
static RCD_MDX_IMAGE single;
static RCD_MDX_MULTI_DISC disc,validated;
static RCD_MDX_MULTI_READER reader;
static union {
    RCD_MDX_MULTI_MOUNT align;
    RCD_MDX_U8 bytes[RCD_MDX_MULTI_MOUNT_HEAD_BYTES+2*sizeof(RCD_MDX_MULTI_MOUNT_TRACK)];
} wire;
static union {
    RCD_MDX_MOUNT align;
    RCD_MDX_U8 bytes[RCD_MDX_MOUNT_HEAD_BYTES+6];
} singleWire;
static unsigned checks,failures,readCalls;
static void check(int ok,const char *label)
{
    ++checks;if(!ok){++failures;printf("FAIL %s\n",label);}
}
static int readMem(void *ctx,RCD_MDX_U32 at,RCD_MDX_U8 *dst,RCD_MDX_U32 n)
{
    (void)ctx;
    ++readCalls;
    if(at>sizeof(backing)||n>sizeof(backing)-at)return 0;
    memcpy(dst,backing+at,n);return 1;
}
static void put16(RCD_MDX_U8 *p,unsigned n)
{
    p[0]=(RCD_MDX_U8)n;p[1]=(RCD_MDX_U8)(n>>8);
}
static void put32(RCD_MDX_U8 *p,unsigned n)
{
    put16(p,n);put16(p+2,n>>16);
}
static int filled(const RCD_MDX_U8 *p,unsigned n,unsigned v)
{
    unsigned i;for(i=0;i<n;++i)if(p[i]!=v)return 0;return 1;
}
static void msf(RCD_MDX_U8 *p,unsigned lba)
{
    unsigned n=lba+150U;
    p[9]=(RCD_MDX_U8)(n/4500U);p[10]=(RCD_MDX_U8)(n/75U%60U);p[11]=(RCD_MDX_U8)(n%75U);
}
static unsigned storedDeflate(RCD_MDX_U8 *p,const RCD_MDX_U8 *src,unsigned n)
{
    p[0]=1;put16(p+1,n);put16(p+3,(~n)&0xffffU);
    memcpy(p+5,src,n);return n+5U;
}
static unsigned ztable(RCD_MDX_U8 *p,const RCD_MDX_U8 *src)
{
    unsigned a=1,b=0,i;
    p[0]=0x78;p[1]=0x01;storedDeflate(p+2,src,6U);
    for(i=0;i<6;++i){a=(a+src[i])%65521U;b=(b+a)%65521U;}
    p[13]=(RCD_MDX_U8)(b>>8);p[14]=(RCD_MDX_U8)b;
    p[15]=(RCD_MDX_U8)(a>>8);p[16]=(RCD_MDX_U8)a;return 17U;
}
/* Full STORED, full dynamic DEFLATE (SUB) or stored DEFLATE (baseline),
 * final partial RLE. Group positions must include physical stride. */
static unsigned track(unsigned number,unsigned lba,unsigned base,unsigned stride,
                      unsigned payload,unsigned count,unsigned isAudio)
{
    unsigned i,at,n,rec=0x80U+(number+2U)*0x50U,foot=0x210U+(number-1U)*0x20U;
    RCD_MDX_U8 *r=desc+rec,*f=desc+foot;
    r[0]=(RCD_MDX_U8)(isAudio?0xe9:2);r[1]=(RCD_MDX_U8)(stride!=payload?8:0);
    r[4]=(RCD_MDX_U8)number;msf(r,lba);put16(r+0x10,stride);
    put32(r+0x28,base);put32(r+0x30,1);put32(r+0x34,foot);put32(r+0x38,lba);
    f[4]=1;put32(f+0x0c,count);put32(f+0x10,2U*count+2U);
    for(i=0;i<count;++i){
        memset(backing+base+i*stride,0x10+i,payload);
        memset(backing+base+i*stride+payload,0xe0+i,stride-payload);
        memset(raw+i*stride,0x40+i,payload);
        memset(raw+i*stride+payload,0xa0+i,stride-payload);
    }
    at=base+count*stride;
    if(stride==2144U){n=sizeof(dataDeflate);memcpy(backing+at,dataDeflate,n);}
    else if(stride==2448U){n=sizeof(audioDeflate);memcpy(backing+at,audioDeflate,n);}
    else n=storedDeflate(backing+at,raw,count*stride);
    memset(table,0,6);put16(table+2,n);put16(table+4,0x805aU);
    at+=n;put32(f+0x18,at-base);
    return at+ztable(backing+at,table);
}
static void run(int sub)
{
    unsigned dataStride=sub?2144U:2048U,audioStride=sub?2448U:2352U;
    unsigned audioBase,footer,i,j,n,bytes,expected,broken,calls,subExpected;
    RCD_MDX_MULTI_MOUNT *p=(RCD_MDX_MULTI_MOUNT*)wire.bytes;
    RCD_MDX_MOUNT *s=(RCD_MDX_MOUNT*)singleWire.bytes;
    memset(desc,0,sizeof(desc));memset(backing,0,sizeof(backing));
    memcpy(desc,"MEDIA DESCRIPTOR",16);desc[16]=2;desc[17]=1;desc[0x14]=1;
    put32(desc+0x50,0x60);desc[0x6a]=5;put32(desc+0x74,0x80);
    desc[0x84]=0xa0;desc[0xd4]=0xa1;desc[0x124]=0xa2;msf(desc+0x120,60);
    audioBase=track(1,0,64,dataStride,2048,15,0);
    footer=track(2,32,audioBase,audioStride,2352,13,1);
    check(RcdMdxMultiParse(desc,sizeof(desc),footer+512U,footer,&disc)==RCD_MDX_OK,"multi descriptor");
    if(disc.TrackCount!=2U){check(0,"track count");return;}
    check(RcdMdxMultiBuildPacket(&disc,0,"C:\\DISC.MDX",p,sizeof(wire.bytes),&n)==RCD_MDX_OK,"build packet");
    check(RcdMdxMultiValidatePacket(p,n,&validated)==RCD_MDX_OK,"validate packet");
    if(validated.TrackCount!=2U){check(0,"validated track count");return;}
    check(RcdMdxMultiAttach(&reader,&validated,groups,3,table,sizeof(table),
          packed,sizeof(packed),cache+1,compressed+1,NULL,readMem,
          RcdMdxInflateRaw,RcdMdxInflateZlib)==RCD_MDX_OK,"attach");
    memset(cache,0xcd,sizeof(cache));memset(compressed,0xcd,sizeof(compressed));
    for(j=0;j<2;++j){
        unsigned start=j?32:0,count=j?13:15,payload=j?2352:2048;
        for(i=0;i<2U*count+2U;++i){
            expected=i<count?0x10+i:(i<2U*count?0x40+i-count:0x5a);
            memset(out,0xcc,sizeof(out));
            check(RcdMdxMultiReadSector(&reader,start+i,out+1,payload,&bytes)==RCD_MDX_OK &&
                  bytes==payload && filled(out+1,payload,expected) &&
                  out[0]==0xcc && out[payload+1]==0xcc,"full payload / no SUB");
            calls=readCalls;
            check(RcdMdxMultiHasSub(&validated,NULL,start+i)==sub,
                  "per-track SUB availability");
            check(readCalls==calls,"availability no I/O");
            if(sub){
                subExpected=i<count?0xe0+i:(i<2U*count?0xa0+i-count:0x5a);
                memset(out,0xcc,sizeof(out));
                check(RcdMdxMultiReadSub(&reader,start+i,out+1)==RCD_MDX_OK &&
                      filled(out+1,96,subExpected) && out[0]==0xcc && out[97]==0xcc,
                      "original PW96 suffix");
                check(readCalls==calls && reader.Image.CacheValid &&
                      reader.Image.SectorBytes==payload &&
                      reader.Image.PayloadOffset==validated.Tracks[j].Image.PayloadOffset,
                      "SUB uses same physical cache and restores payload view");
                check(RcdMdxMultiReadSector(&reader,start+i,out+1,payload,&bytes)==RCD_MDX_OK &&
                      filled(out+1,payload,expected) && readCalls==calls,
                      "payload after SUB still cache hit");
            }else{
                check(RcdMdxMultiReadSub(&reader,start+i,out+1)==RCD_MDX_UNSUPPORTED &&
                      readCalls==calls,"missing SUB no I/O");
            }
        }
        check(groups[1].Position==validated.Tracks[j].Image.BaseOffset+
              count*validated.Tracks[j].Image.RawSectorBytes,"physical stored length");
    }
    /* The final RLE group covers DATA LBAs 30 and 31. They are
     * stored sectors, not a gap; AUDIO begins immediately at 32. */
    check(RcdMdxMultiHasSub(&validated,NULL,30)==sub &&
          RcdMdxMultiHasSub(&validated,NULL,31)==sub,
          "final DATA group SUB availability");
    check(!RcdMdxMultiHasSub(&validated,NULL,60),"lead-out no SUB");
    check(RcdMdxMultiReadSub(&reader,60,out+1)==RCD_MDX_BOUNDS,"lead-out SUB rejected");
    check(RcdMdxAudioReadFrames(&reader,44,2,out+1,4704U)==RCD_MDX_OK &&
          filled(out+1,2352U,0x1c) && filled(out+2353,2352U,0x40),"CDDA group boundary");
    check(RcdMdxMultiReadSector(&reader,0,out+1,2048,&bytes)==RCD_MDX_OK &&
          filled(out+1,2048,0x10),"switch back to data");
    broken=64+15*dataStride;expected=backing[broken];backing[broken]=7;
    check(RcdMdxMultiReadSector(&reader,15,out+1,2048,&bytes)!=RCD_MDX_OK &&
          !reader.Image.CacheValid,"failed inflate invalidates previous cache");
    backing[broken]=(RCD_MDX_U8)expected;
    check(RcdMdxMultiReadSector(&reader,0,out+1,2048,&bytes)==RCD_MDX_OK &&
          filled(out+1,2048,0x10),"reload after error");
    check(cache[0]==0xcd && cache[sizeof(cache)-1]==0xcd &&
          compressed[0]==0xcd && compressed[sizeof(compressed)-1]==0xcd,"cache canaries");
    /* A separate, validated geometry with a genuine 2-frame gap:
     * keep both physical tracks unchanged, move AUDIO to LBA 34.
     * Its last stored frame is now 61 and logical lead-out is 62. */
    p->Tracks[1].DiscLba=34;
    p->LeadOutLba=62;
    if(RcdMdxMultiValidatePacket(p,n,&validated)==RCD_MDX_OK){
        check(1,"validate real gap fixture");
        check(RcdMdxMultiAttach(&reader,&validated,groups,3,table,sizeof(table),
              packed,sizeof(packed),cache+1,compressed+1,NULL,readMem,
              RcdMdxInflateRaw,RcdMdxInflateZlib)==RCD_MDX_OK,"attach gap fixture");
        calls=readCalls;
        check(RcdMdxMultiHasSub(&validated,NULL,31)==sub &&
              !RcdMdxMultiHasSub(&validated,NULL,32) &&
              !RcdMdxMultiHasSub(&validated,NULL,33) &&
              RcdMdxMultiHasSub(&validated,NULL,34)==sub &&
              RcdMdxMultiHasSub(&validated,NULL,61)==sub &&
              !RcdMdxMultiHasSub(&validated,NULL,62),
              "real gap, adjacent stored frames and lead-out");
        check(RcdMdxMultiReadSub(&reader,32,out+1)==RCD_MDX_UNSUPPORTED &&
              RcdMdxMultiReadSub(&reader,33,out+1)==RCD_MDX_UNSUPPORTED &&
              RcdMdxMultiReadSub(&reader,62,out+1)==RCD_MDX_BOUNDS &&
              readCalls==calls,"gap/lead-out reads rejected without I/O");
    }else check(0,"validate real gap fixture");
    p->Tracks[1].DiscLba=32;
    p->LeadOutLba=60;
    p->Tracks[0].GroupSectors=RCD_MDX_GROUP_BUFFER/dataStride+1;
    check(RcdMdxMultiValidatePacket(p,n,&validated)!=RCD_MDX_OK,"reject oversize group");
    /* Single-track path: same data track, no audio descriptor. */
    desc[0x6a]=4;msf(desc+0x120,32);
    check(RcdMdxParsePlainDescriptor(desc,sizeof(desc),audioBase+512U,&single)==RCD_MDX_OK,"single descriptor");
    memset(&singleWire,0,sizeof(singleWire));
    s->Signature=RCD_MDX_MOUNT_SIGNATURE;s->Version=RCD_MDX_MOUNT_VERSION;
    s->TotalBytes=sizeof(singleWire.bytes);s->ImageBytes=audioBase+512U;
    s->SectorCount=32;s->BaseOffset=64;s->RawSectorBytes=dataStride;
    s->GroupSectors=15;s->GroupCount=3;s->TableOffset=single.TableOffset;
    strcpy(s->AnsiPath,"C:\\DISC.MDX");s->WidePath[0]='C';
    check(RcdMdxInflateZlib(backing+s->TableOffset,17,s->Table,6),"single table");
    check(RcdMdxValidateMount(s,s->TotalBytes,&single,groups,3)==RCD_MDX_OK,"single packet");
    RcdMdxSetBuffers(&single,cache+1,compressed+1);
    check(RcdMdxReadSector(&single,16,out+1,NULL,readMem,RcdMdxInflateRaw)==RCD_MDX_OK &&
          filled(out+1,2048,0x41),"single compressed read");
    calls=readCalls;
    if(sub)
        check(RcdMdxReadSub(&single,16,out+1,NULL,readMem,RcdMdxInflateRaw)==RCD_MDX_OK &&
              filled(out+1,96,0xa1) && readCalls==calls &&
              single.SectorBytes==2048U && single.PayloadOffset==0,
              "single compressed SUB shares cached group");
    else
        check(RcdMdxReadSub(&single,16,out+1,NULL,readMem,RcdMdxInflateRaw)==RCD_MDX_UNSUPPORTED &&
              readCalls==calls,"single missing SUB no I/O");
    /* Partial final STORED group, separate from the RLE fixture. */
    single.TableOffset+=2U*dataStride;
    s->TableOffset=single.TableOffset;s->ImageBytes=single.TableOffset+512U;
    memset(backing+groups[2].Position,0x77,2U*dataStride);
    put16(s->Table+4,0);
    check(RcdMdxValidateMount(s,s->TotalBytes,&single,groups,3)==RCD_MDX_OK &&
          groups[2].StoredBytes==2U*dataStride,"partial stored physical length");
    RcdMdxSetBuffers(&single,cache+1,compressed+1);
    check(RcdMdxReadSector(&single,31,out+1,NULL,readMem,RcdMdxInflateRaw)==RCD_MDX_OK &&
          filled(out+1,2048,0x77),"partial stored last sector");
}
static void plainSub(void)
{
    RCD_MDX_U32 i,stride,n;
    const RCD_MDX_U32 strides[3]={2144U,2432U,2448U};
    for(i=0;i<3U;++i){
        stride=strides[i];
        memset(&single,0,sizeof(single));
        single.ImageBytes=64U+stride*2U;single.BaseOffset=64U;
        single.SectorCount=2;single.RawSectorBytes=stride;
        single.SectorBytes=stride==2448U?2352U:2048U;
        single.PayloadOffset=stride==2432U?8U:0U;
        memset(backing+64U,0x32,stride*2U);
        memset(backing+64U+stride*2U-96U,0x6d,96);
        n=readCalls;
        check(RcdMdxImageHasSub(&single) &&
              RcdMdxReadSub(&single,1,out+1,NULL,readMem,RcdMdxInflateRaw)==RCD_MDX_OK &&
              filled(out+1,96,0x6d) && readCalls==n+1U &&
              single.SectorBytes==(stride==2448U?2352U:2048U) &&
              single.PayloadOffset==(stride==2432U?8U:0U),"plain 2144/2432/2448 suffix");
        single.ImageBytes--;
        n=readCalls;
        check(RcdMdxReadSub(&single,1,out+1,NULL,readMem,RcdMdxInflateRaw)==RCD_MDX_BOUNDS &&
              readCalls==n,"plain partial suffix no I/O");
    }
}
/* Exact CLI dispatch, not just independent map and DPM parser tests. */
static void metadata(void)
{
    RCD_MDX_DPM_VIEW dpm;
    RCD_MDX_U32 offset,count;
    int ds,rc;
    memset(&disc,0,sizeof(disc));memset(desc,0,sizeof(desc));
    disc.TrackCount=2;disc.LeadOutLba=278;
    disc.Tracks[0].Image.SectorCount=128;
    disc.Tracks[1].DiscLba=128;disc.Tracks[1].Audio=1;
    disc.Tracks[1].Image.SectorCount=150;
    rc=RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds);
    check(rc==RCD_MDX_OK && !ds && !count && !offset && !dpm.Count,"no extension");
    put32(desc+84,96);put32(desc+96,1);put32(desc+100,104);
    put32(desc+104,2);put32(desc+108,4);put32(desc+112,1);put32(desc+116,3);
    put32(desc+120,41);put32(desc+124,56);put32(desc+128,57);
    rc=RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds);
    check(rc==RCD_MDX_OK && !ds && count==3 && offset==120 && !dpm.Count,
          "type 2 map accepted without DPM extraction");
    put32(desc+128,56);
    check(RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds)
          !=RCD_MDX_OK,"duplicate LBA rejected");
    put32(desc+128,128);
    check(RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds)
          !=RCD_MDX_OK,"audio LBA rejected");
    put32(desc+128,278);
    check(RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds)
          !=RCD_MDX_OK,"leadout LBA rejected");
    put32(desc+128,57);
    check(RcdMdxMultiMetadata(desc,128,&disc,&offset,&count,&dpm,&ds)
          !=RCD_MDX_OK,"truncated list rejected");
    put32(desc+116,0);
    check(RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds)
          !=RCD_MDX_OK,"empty list rejected");
    put32(desc+104,1);put32(desc+108,0);put32(desc+112,8);put32(desc+116,2);
    put32(desc+120,10);put32(desc+124,20);
    rc=RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds);
    check(rc==RCD_MDX_OK && ds==1 && !count && dpm.Count==2 &&
          dpm.StartLba==0 && dpm.Resolution==8,"type 1 DPM unchanged");
    put32(desc+124,10);
    rc=RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds);
    check(rc==RCD_MDX_OK && ds<0 && !count,"malformed DPM rejected");
    put32(desc+104,3);
    rc=RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds);
    check(rc==RCD_MDX_OK && ds<0 && !count,"unknown extension rejected");
    put32(desc+100,sizeof(desc));
    rc=RcdMdxMultiMetadata(desc,sizeof(desc),&disc,&offset,&count,&dpm,&ds);
    check(rc!=RCD_MDX_OK,"invalid extension pointer rejected");
}
int main(void)
{
    run(0);run(1);plainSub();metadata();
    printf("Comparisons: %u; failures: %u\n",checks,failures);
    if(failures){puts("NT06G5 MDX SUB CHECK FAIL");return 1;}
    puts("NT06G5 MDX SUB CHECK PASS");return 0;
}
