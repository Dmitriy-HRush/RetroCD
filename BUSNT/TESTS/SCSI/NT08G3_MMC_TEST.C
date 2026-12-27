/* C89 portable mode/audio/status core regression; no device access. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
#ifdef _MSC_VER
#include <windows.h>
#else
typedef unsigned char UCHAR,*PUCHAR,BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned int ULONG,*PULONG;
typedef void VOID;
#define TRUE 1
#define FALSE 0
#endif
#include "../../../GENERAL/RCDDISC.H"
#include "../../../GENERAL/MMC_MODE.H"
#include "../../../GENERAL/CCD_MODE_SENSE_2A.H"
#include "../../../GENERAL/MMC_COMMANDS.H"
#include "../../../GENERAL/SCSI_BOUNDS.H"
#define RCD_SENSE_ZERO(b,n) memset(b,0,n)
#include "../../../GENERAL/BUS_SENSE_FORMAT.H"

static unsigned long count;
#define CHECK(x) do { ++count; if(!(x)){printf("FAIL line %d\n",__LINE__);return 0;} } while(0)

static int Modes(void)
{
    UCHAR buf[66],*p=buf+1,pc;
    ULONG n,h,i,j,k,b;
    for(i=0;i<2;++i)for(j=0;j<2;++j)for(k=0;k<4;++k){
        pc=(UCHAR)(k<<6);b=j?2352:2048;
        memset(buf,0xA5,sizeof(buf));
        h=RcdMmcModeHeader(p,i,j,b);
        CHECK(h==(i?8UL:4UL)+(j?8UL:0UL));
        CHECK(p[i?3:2]==0x80 && p[i?7:3]==(j?8:0));
        if(j)CHECK(RcdGetBe32(p+h-4)==b);
        n=h+RcdMmcMode2a(p+h,pc,1411,0);
        RcdMmcModeFinish(p,i,n);
        CHECK(n==(i?2UL+RcdGetBe16(p):1UL+p[0]));
        CHECK(p[h]==0x2A && p[h+1]==0x12);
        CHECK(p[h+4]==(k==1?0:1));
        CHECK(RcdGetBe16(p+h+8)==(k==1?0:2880));
        CHECK(RcdGetBe16(p+h+14)==(k==1?0:k==0?1411:2880));
        CHECK(buf[0]==0xA5 && p[n]==0xA5);
        for(b=0;b<=64;++b)CHECK(RcdScsiReplyLength(n,64,b)==(n<b?n:b));
        RcdMmcMode2a(p+h,pc,99999,1);
        CHECK(p[h+6]==(k==1?0:0x20));
    }
    return 1;
}
/* Golden FNV-1a fingerprints of protocol bytes from paired G2 Quake logs,
 * not ASPI residual/padding. Match the legacy PC0 profiles exactly. */
static ULONG Hash(const UCHAR *p,ULONG n)
{
    ULONG h=2166136261UL;
    while(n--)h=(h^*p++)*16777619UL;
    return h;
}
static int Golden(void)
{
    UCHAR p[64],channel[4]={1,2,0,0},volume[4]={255,255,0,0};
    ULONG n;
    n=RcdMmcModeHeader(p,0,1,2048);
    n+=RcdMmcMode2a(p+n,0,0,1);RcdMmcModeFinish(p,0,n);
    CHECK(Hash(p,n)==0xBE9993FFUL);
    n=RcdMmcModeHeader(p,0,1,2048);
    n+=RcdMmcMode2a(p+n,0,0,0);RcdMmcModeFinish(p,0,n);
    CHECK(Hash(p,n)==0xB02DD0DFUL);
    n=RcdMmcModeHeader(p,1,1,2048);
    n+=RcdMmcMode2a(p+n,0,0,1);RcdMmcModeFinish(p,1,n);
    CHECK(Hash(p,n)==0x0BDEDE96UL);
    n=RcdMmcModeHeader(p,1,0,2048);
    n+=RcdMmcMode2a(p+n,0,0,0);RcdMmcModeFinish(p,1,n);
    CHECK(Hash(p,n)==0x25C493EEUL);
    n=RcdMmcModeHeader(p,0,1,2048);
    n+=RcdMmcModeAudio(p+n,0,channel,volume);RcdMmcModeFinish(p,0,n);
    CHECK(Hash(p,n)==0x4CB4633CUL);
    n=RcdMmcModeHeader(p,1,0,2048);RcdMmcModeFinish(p,1,n);
    CHECK(Hash(p,n)==0xB5852503UL);
    return 1;
}
static int Audio(void)
{
    RCD_AUDIO_MESSAGE m;
    UCHAR p[40],c[10];
    ULONG n,at,a,b,i;
    memset(&m,0,sizeof(m));RcdAudioMessageReset(&m);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_IDLE);
    CHECK(m.AudioChannel[0]==1 && m.AudioChannel[1]==2);
    n=RcdMmcModeHeader(p,0,1,2048);
    CHECK(n==12);
    n+=RcdMmcModeAudio(p+n,0,m.AudioChannel,m.AudioVolume);
    CHECK(n==28 && p[12]==0x0E && p[20]==1 && p[21]==255);
    CHECK(!RcdMmcAudioSelect6(p,n,&at) && at==12);
    p[21]=127;RcdAudioMessagePorts(&m,p+at);
    CHECK(m.AudioVolume[0]==127 && m.Sequence==1 && m.VolumeSequence==2);
    p[20]=4;at=99;
    CHECK(RcdMmcAudioSelect6(p,n,&at)==0x26 && at==99);
    p[20]=1;
    for(i=0;i<n;++i)CHECK(RcdMmcAudioSelect6(p,i,&at)!=0);
    CHECK(RcdMmcAudioSelect6(p,n+1,&at)==0x26);
    CHECK(RcdMmcModeAudio(p,0x40,NULL,NULL)==16 && p[8]==3 && p[9]==255 && p[12]==0);
    CHECK(RcdMmcModeAudio(p,0x80,NULL,NULL)==16 && p[8]==1 && p[10]==2 && p[9]==255);
    RcdMmcModeHeader(p,0,0,0);RcdMmcModeAudio(p+4,0,m.AudioChannel,m.AudioVolume);
    CHECK(!RcdMmcAudioSelect6(p,20,&at) && at==4);
    memset(c,0,sizeof(c));c[0]=0x45;
    CHECK(RcdMmcPlayRange(c,9,&a,&b)==0x24);
    CHECK(RcdMmcPlayRange(c,10,&a,&b)==1);
    RcdPutBe32(c+2,100);RcdPutBe16(c+7,150);
    CHECK(!RcdMmcPlayRange(c,10,&a,&b) && a==100 && b==250);
    RcdPutBe32(c+2,0xFFFFFFFFUL);
    CHECK(RcdMmcPlayRange(c,10,&a,&b)==0x24);
    memset(c,0,sizeof(c));c[0]=0x47;c[4]=2;c[7]=4;
    CHECK(!RcdMmcPlayRange(c,10,&a,&b) && a==0 && b==150);
    c[8]=75;CHECK(RcdMmcPlayRange(c,10,&a,&b)==0x24);
    c[8]=0;c[7]=2;CHECK(RcdMmcPlayRange(c,10,&a,&b)==0x24);
    c[7]=1;CHECK(RcdMmcPlayRange(c,10,&a,&b)==0x24);
    RcdAudioMessageReset(&m);CHECK(m.AudioVolume[0]==255 && m.AudioStatus==RCD_AUDIO_ST_IDLE);
    return 1;
}
static int Corrections(void)
{
    RCD_AUDIO_MESSAGE m,old,report;
    UCHAR c[10],p[35],q[35];
    ULONG i,seq;
    memset(&m,0,sizeof(m));RcdAudioMessageReset(&m);
    RcdAudioMessageCommand(&m,RCD_AUDIO_CMD_PAUSE,0,0);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_IDLE);
    RcdAudioMessageCommand(&m,RCD_AUDIO_CMD_RESUME,0,0);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_IDLE);
    RcdAudioMessageCommand(&m,RCD_AUDIO_CMD_PLAY,100,475);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_PLAYING && m.CurrentLba==100);
    old=m;old.CurrentLba=110;
    RcdAudioMessageReport(&m,&old);
    CHECK(m.CurrentLba==110);
    RcdAudioMessageCommand(&m,RCD_AUDIO_CMD_PAUSE,0,0);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_PAUSED && m.CurrentLba==110);
    RcdAudioMessageReport(&m,&old);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_PAUSED && m.CurrentLba==110);
    old=m;RcdAudioMessageCommand(&m,RCD_AUDIO_CMD_RESUME,0,0);
    RcdAudioMessageReport(&m,&old);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_PLAYING);
    old=m;seq=m.VolumeSequence;
    RcdAudioMessageCommand(&m,RCD_AUDIO_CMD_STOP,0,0);
    RcdAudioMessageReport(&m,&old);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_IDLE && m.VolumeSequence==seq);
    CHECK(m.AudioChannel[0]==1 && m.AudioVolume[0]==255);
    m.Sequence=~0UL;RcdAudioMessageCommand(&m,RCD_AUDIO_CMD_STOP,0,0);
    CHECK(m.Sequence==1 && m.AudioStatus==RCD_AUDIO_ST_IDLE);
    report=m;report.AudioStatus=RCD_AUDIO_ST_FAILED;
    RcdAudioMessageReport(&m,&report);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_FAILED);
    old=m;RcdAudioMessageReset(&m);RcdAudioMessageReport(&m,&old);
    CHECK(m.AudioStatus==RCD_AUDIO_ST_IDLE && m.CurrentLba==0);
    for(i=0;i<256;++i)CHECK(RcdMmcDuringMediaUpdate((UCHAR)i)==(i==0x12 || i==3 || i==0x4E));
    memset(c,0,sizeof(c));c[0]=0x1A;
    CHECK(!RcdMmcModeCdbValid(c,5) && RcdMmcModeCdbValid(c,6));
    c[3]=1;CHECK(!RcdMmcModeCdbValid(c,6));
    c[0]=0x5A;c[3]=0;
    CHECK(!RcdMmcModeCdbValid(c,9) && RcdMmcModeCdbValid(c,10));
    c[3]=0xFF;CHECK(!RcdMmcModeCdbValid(c,10));
    c[0]=0x12;c[3]=0;CHECK(!RcdMmcModeCdbValid(c,10));
    memset(p,0xA5,sizeof(p));memset(q,0xA5,sizeof(q));
    CHECK(RcdCcdMode2aEncode(p,34)==34);
    CHECK(RcdCcdMode2aEncodePc(q,34,0)==34 && !memcmp(p,q,35));
    CHECK(RcdCcdMode2aEncodePc(q,33,0x40)==0);
    CHECK(RcdCcdMode2aEncodePc(q,34,0x40)==34 && !memcmp(p,q,10));
    for(i=10;i<34;++i)CHECK(!q[i]);
    CHECK(q[34]==0xA5 && RcdCcdMode2aEncodePc(q,34,0x80)==34 && !memcmp(p,q,35));
    return 1;
}
static int Sense(void)
{
    UCHAR p[20];ULONG i;
    CHECK(RcdMmcMediaAsc(1,0)==0x28 && RcdMmcMediaAsc(1,1)==0x28);
    CHECK(RcdMmcMediaAsc(0,0)==0x3A && RcdMmcMediaAsc(0,1)==0);
    CHECK(RcdMmcNtNeedsMedia(0x00) && RcdMmcNtNeedsMedia(0x45));
    CHECK(!RcdMmcNtNeedsMedia(0x51) && !RcdMmcNtNeedsMedia(0x4E));
    for(i=0;i<=19;++i){
        memset(p,0xA5,sizeof(p));RcdFillSenseEx(p,i,5,0x21,0,TRUE,123);
        CHECK(p[i<18?i:18]==0xA5);
        if(i)CHECK(p[0]==(i>=7?0xF0:0x70));
        if(i>=7)CHECK(RcdGetBe32(p+3)==123);
        if(i>=13)CHECK(p[12]==0x21);
    }
    return 1;
}
int main(void)
{
    if(!Modes() || !Golden() || !Audio() || !Corrections() || !Sense())return 1;
    printf("NT08G3 MMC CORE PASS (%lu checks)\n",count);
    return 0;
}
