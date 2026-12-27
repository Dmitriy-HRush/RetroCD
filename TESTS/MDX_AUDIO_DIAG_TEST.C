/* C89 pure parser regression; no Windows headers or image contents.
 * gcc -std=c89 TESTS/MDX_AUDIO_DIAG_TEST.C -o mdx_audio_diag_test
 * or cl /nologo TESTS\MDX_AUDIO_DIAG_TEST.C
 */
#include <stdio.h>
#include <string.h>
#include "../FORMATS/MDX/IMAGE.C"
#define RCD_MDX_ENABLE_AUDIO_DIAG 1
#include "../FORMATS/MDX/MULTITRACK.C"
#undef RCD_MDX_ENABLE_AUDIO_DIAG

static RCD_MDX_U8 desc[2080];
static RCD_MDX_MULTI_DISC disc;
static unsigned failures,checks;
static const RCD_MDX_U32 counts[14]={
15535,16092,32418,21610,19682,15550,15638,25010,19285,17135,22710,20212,21820,16638};
static const RCD_MDX_U32 bases[14]={
0x40,0x020F9953,0x04360CF7,0x088EE8CA,0x0B727CF8,0x0E05E570,0x1021AB82,
0x1238595D,0x15881832,0x18223226,0x1A64AA94,0x1D62C5D6,0x2015A7C5,0x22F9F7CA};
static const RCD_MDX_U32 tables[14]={
0x020F9165,0x02266BD2,0x0458CC02,0x02E38991,0x02935E45,0x021BBECD,0x0216A62B,
0x034FB257,0x029A10D5,0x02426FCA,0x02FE0FAC,0x02B2D7C8,0x02E444F3,0x02367EC5};
static void put32(RCD_MDX_U8 *p,RCD_MDX_U32 v)
{
    unsigned i;for(i=0;i<4;++i)p[i]=(RCD_MDX_U8)(v>>(i*8));
}
static void msf(RCD_MDX_U8 *p,RCD_MDX_U32 lba)
{
    lba+=150U;p[9]=(RCD_MDX_U8)(lba/4500U);
    p[10]=(RCD_MDX_U8)(lba/75U%60U);p[11]=(RCD_MDX_U8)(lba%75U);
}
static RCD_MDX_U8 *rec(unsigned i){return desc+0x170+i*0x50;}
static void init(void)
{
    unsigned i;
    RCD_MDX_U32 lba=0;
    RCD_MDX_U8 *r,*f;
    memset(desc,0,sizeof(desc));memcpy(desc,"MEDIA DESCRIPTOR",16);
    desc[16]=2;desc[17]=1;desc[0x14]=1;
    put32(desc+0x50,0x60);desc[0x6a]=17;put32(desc+0x74,0x80);
    desc[0x84]=0xa0;desc[0xd4]=0xa1;desc[0x124]=0xa2;
    msf(desc+0x120,279325);
    for(i=0;i<14;++i){
        r=rec(i);f=desc+0x660+i*0x20;
        r[0]=0xe9;r[1]=8;r[4]=(RCD_MDX_U8)(i+1);
        msf(r,lba+(i==0?10U:i==13?20U:120U));
        r[0x10]=0x90;r[0x11]=9;
        put32(r+0x28,bases[i]);put32(r+0x30,1);
        put32(r+0x34,0x660+i*0x20);put32(r+0x38,lba);
        f[4]=1;put32(f+0x0c,13);put32(f+0x10,counts[i]);
        put32(f+0x18,tables[i]);lba+=counts[i];
    }
}
static int parse(int audio)
{
    if(audio)return RcdMdxMultiParseAudioDiagnostic(desc,sizeof(desc),623936306U,0x25307EE2U,&disc);
    return RcdMdxMultiParse(desc,sizeof(desc),623936306U,0x25307EE2U,&disc);
}
static void check(int ok,const char *label)
{
    ++checks;if(!ok){++failures;printf("FAIL %s\n",label);}
}
int main(void)
{
    init();
    check(parse(0)!=RCD_MDX_OK,"strict mount still rejects audio-first");
    check(parse(1)==RCD_MDX_OK,"audio diagnostic accepts observed geometry");
    check(disc.TrackCount==14 && disc.LeadOutLba==279325U,"logical A2 unchanged");
    check(disc.Tracks[0].Index01Lba==10 && disc.Tracks[1].Index01Lba==15655,"index01 preserved");
    check(disc.Tracks[13].Image.SectorCount==16638U &&
          disc.Tracks[13].Image.GroupCount==(16638U+12U)/13U &&
          disc.Tracks[13].Image.GroupSectors==13U,"physical final group preserved");
    init();msf(desc+0x120,279335);
    check(parse(1)==RCD_MDX_OK,"ordinary exact audio tail");
    init();msf(desc+0x120,279324);
    check(parse(1)!=RCD_MDX_OK,"reject arbitrary tail");
    init();rec(0)[0]=2;rec(0)[0x10]=0x60;rec(0)[0x11]=8;
    check(parse(1)!=RCD_MDX_OK,"reject DATA track in audio policy");
    check(parse(0)!=RCD_MDX_OK,"strict mixed rejects same excess tail");
    msf(desc+0x120,279335);
    check(parse(0)==RCD_MDX_OK,"strict valid mixed geometry unchanged");
    init();put32(rec(1)+0x38,15534);
    check(parse(1)!=RCD_MDX_OK,"reject overlapping physical tracks");
    init();put32(desc+0x660+0x0c,14);
    check(parse(1)!=RCD_MDX_OK,"reject oversized compressed group");
    printf("Audio diagnostic parser checks: %u; failures: %u\n",checks,failures);
    return failures?1:0;
}
