/* NT06a standalone VC5 x86 probe: existing RMAP v1 subset. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../../FORMATS/CUE_GEOMETRY.H"
#include "../../DRIVER/CONTROL_ABI.H"
typedef struct _PACKET {
    RCD_DISC_MAP_HEADER H;
    RCD_DISC_FILE_DESC F;
    RCD_DISC_TRACK_DESC T;
} PACKET;
static unsigned long cases,failures;
static void Check(int ok,const char *label)
{
    ++cases;
    if(!ok){if(failures<20)printf("FAIL %s\n",label);++failures;}
}
static void Init(PACKET *p,ULONG count,ULONG stride)
{
    memset(p,0,sizeof(*p));
    p->H.Signature=RCD_DISC_MAP_SIGNATURE;p->H.Version=RCD_DISC_MAP_VERSION;
    p->H.TotalBytes=sizeof(*p);p->H.ImageType=RCD_IMAGE_TYPE_CUE_BIN;
    p->H.FileCount=p->H.TrackCount=1;p->H.LeadOutLba=count;
    strcpy(p->H.CuePath,"D:\\DISC.CUE");
    strcpy(p->F.Path,"D:\\DISC.BIN");strcpy(p->F.Type,"BINARY");
    p->F.SizeLow=count*stride;p->F.SectorSize=stride;p->F.FrameCount=count;
    p->T.Number=1;p->T.Mode=stride==2048?RCD_TRACK_MODE_MODE1_2048:RCD_TRACK_MODE_MODE1_2352;
    p->T.Flags=RCD_TRACK_FLAG_DATA;p->T.Index00=RCD_DISC_TIME_NONE;
    p->T.SectorSize=stride;p->T.PayloadOffset=stride==2048?0:16;p->T.PayloadSize=2048;
}
static void Bad(const PACKET *p,ULONG bytes)
{
    RCD06_CUE_GEOMETRY g,old;
    memset(&g,0xA5,sizeof(g));memcpy(&old,&g,sizeof(g));
    Check(!Rcd06CueGeometry(p,bytes,18,RCD04_MAX_SECTORS,&g),"reject packet");
    Check(memcmp(&g,&old,sizeof(g))==0,"unchanged output");
}
static void Good(ULONG n,ULONG stride,ULONG lba)
{
    PACKET p;RCD06_CUE_GEOMETRY g;ULONG off=0xA5A5A5A5UL;
    Init(&p,n,stride);
    if(!Rcd06CueGeometry(&p,sizeof(p),18,RCD04_MAX_SECTORS,&g)){
        Check(0,"valid packet");return;
    }
    Check(g.LeadOutLba==n && g.FileBytes==n*stride &&
          memcmp(&g.Track,&p.T,sizeof(p.T))==0,"geometry");
    Check(Rcd06CuePayloadAt(&g,lba,&off) &&
          off==lba*stride+(stride==2048?0:16),"payload address");
    off=0xA5A5A5A5UL;
    Check(!Rcd06CuePayloadAt(&g,n,&off) && off==0xA5A5A5A5UL,"lead-out rejection");
}
int main(void)
{
    PACKET p,b;ULONG i,v=0x12345678UL,n;
    Check(sizeof(PACKET)==636,"packet ABI");
    Good(18,2048,0);Good(18,2352,17);
    Good(RCD04_MAX_SECTORS,2048,RCD04_MAX_SECTORS-1);
    Good(RCD04_MAX_SECTORS,2352,RCD04_MAX_SECTORS-1);
    for(i=0;i<65536UL;++i){
        v=v*1664525UL+1013904223UL;
        n=18+v%(RCD04_MAX_SECTORS-17);
        Good(n,2048,v%n);Good(n,2352,v%n);
    }
    Init(&p,300,2352);
    for(i=0;i<sizeof(p);++i)Bad(&p,i);
    Bad(&p,sizeof(p)+1);Bad(NULL,sizeof(p));
    b=p;b.H.Signature=0;Bad(&b,sizeof(b));
    b=p;b.H.Version=2;Bad(&b,sizeof(b));
    b=p;b.H.TotalBytes--;Bad(&b,sizeof(b));
    b=p;b.H.FileCount=2;Bad(&b,sizeof(b));
    b=p;b.H.TrackCount=2;Bad(&b,sizeof(b));
    b=p;b.H.Target=1;Bad(&b,sizeof(b));
    b=p;b.H.ImageType=RCD_IMAGE_TYPE_ISO;Bad(&b,sizeof(b));
    b=p;b.H.LeadOutLba++;Bad(&b,sizeof(b));
    b=p;memset(b.H.CuePath,'A',sizeof(b.H.CuePath));Bad(&b,sizeof(b));
    b=p;memset(b.F.Path,'A',sizeof(b.F.Path));Bad(&b,sizeof(b));
    b=p;strcpy(b.F.Type,"WAVE");Bad(&b,sizeof(b));
    b=p;b.F.SizeHigh=1;Bad(&b,sizeof(b));
    b=p;b.F.SizeLow--;Bad(&b,sizeof(b));
    b=p;b.F.FrameCount++;Bad(&b,sizeof(b));
    b=p;b.F.DiscBaseLba=1;Bad(&b,sizeof(b));
    b=p;b.T.Index01=1;Bad(&b,sizeof(b));
    b=p;b.T.Index00=0;Bad(&b,sizeof(b));
    b=p;b.T.Pregap=150;Bad(&b,sizeof(b));
    b=p;b.T.Postgap=1;Bad(&b,sizeof(b));
    b=p;b.T.FileIndex=1;Bad(&b,sizeof(b));
    b=p;b.T.Number=2;Bad(&b,sizeof(b));
    b=p;b.T.DiscStartLba=1;Bad(&b,sizeof(b));
    b=p;b.T.Mode=RCD_TRACK_MODE_MODE2_2352;Bad(&b,sizeof(b));
    b=p;b.T.Flags=RCD_TRACK_FLAG_AUDIO;Bad(&b,sizeof(b));
    b=p;b.T.PayloadOffset=24;Bad(&b,sizeof(b));
    b=p;b.T.PayloadSize=2352;Bad(&b,sizeof(b));
    b=p;b.T.SectorSize=2448;Bad(&b,sizeof(b));
    Init(&b,17,2048);Bad(&b,sizeof(b));
    Init(&b,RCD04_MAX_SECTORS+1,2352);Bad(&b,sizeof(b));
    printf("Comparisons: %lu; failures: %lu\n",cases,failures);
    if(failures){puts("NT06A CUE GEOMETRY CHECK FAIL");return 1;}
    puts("NT06A CUE GEOMETRY CHECK PASS");return 0;
}
