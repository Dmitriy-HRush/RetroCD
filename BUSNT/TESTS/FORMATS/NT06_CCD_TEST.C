/* Synthetic RMAP v3, independent of the parser. Exercises conversion
 * and shared extension checks, not installed CD-ROM I/O. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include "../../FORMATS/CUE_CONTROL.H"
#include "../../FORMATS/CCD_MAP.H"

typedef struct _CCD_PACKET {
    RCD_DISC_MAP_HEADER H;
    RCD_DISC_FILE_DESC F;
    RCD_DISC_TRACK_DESC T[2];
    RCD_DISC_CCD_EXTRA X;
    RCD_DISC_CCD_INDEX I[4];
} CCD_PACKET;
static CCD_PACKET p,original;
static union {RCD06_CUE_REQUEST Align; UCHAR Bytes[sizeof(RCD06_CUE_REQUEST)+sizeof(RCD06_CCD_META)+4*sizeof(RCD_DISC_CCD_INDEX)];} wire;
static RCD06_CUE_REQUEST q;
static unsigned cases,failures;
static void Check(int ok,const char *name)
{
    ++cases;if(!ok){++failures;printf("FAIL %s\n",name);}
}
static int Convert(ULONG bytes)
{
    return Rcd06CcdFromPacket(&p,bytes,18,RCD04_MAX_SECTORS,&q.Geometry);
}
static void Init(void)
{
    RCD_DISC_TRACK_DESC *t=p.T;
    memset(&p,0,sizeof(p));memset(&q,0,sizeof(q));
    p.H.Signature=RCD_DISC_MAP_SIGNATURE;p.H.Version=RCD_DISC_MAP_VERSION_CCD;
    p.H.ImageType=RCD_IMAGE_TYPE_CCD;p.H.TotalBytes=sizeof(p);
    p.H.FileCount=1;p.H.TrackCount=2;p.H.LeadOutLba=1000;
    strcpy(p.H.CuePath,"D:\\DISC.CCD");strcpy(p.F.Path,"D:\\DISC.IMG");
    strcpy(p.F.Type,"BINARY");p.F.SizeLow=2352000;p.F.FrameCount=1000;p.F.SectorSize=2352;
    t[0].Number=1;t[0].Mode=RCD_TRACK_MODE_MODE1_2352;t[0].Flags=RCD_TRACK_FLAG_DATA;
    t[0].Index00=0;t[0].SectorSize=2352;t[0].PayloadOffset=16;t[0].PayloadSize=2048;
    t[1]=t[0];t[1].Number=2;t[1].Mode=RCD_TRACK_MODE_AUDIO;
    t[1].Flags=RCD_TRACK_FLAG_AUDIO;t[1].Index00=300;t[1].Index01=311;
    t[1].DiscStartLba=311;t[1].PayloadOffset=0;t[1].PayloadSize=2352;
    p.X.IndexCount=4;
    p.I[0].Track=1;p.I[0].Index=1;p.I[0].Lba=0;
    p.I[1].Track=2;p.I[1].Index=0;p.I[1].Lba=300;
    p.I[2].Track=2;p.I[2].Index=1;p.I[2].Lba=311;
    p.I[3].Track=2;p.I[3].Index=2;p.I[3].Lba=500;
    q.Abi=RCD06_CUE_ABI;q.TotalBytes=sizeof(q);
    q.DescriptorPath[0]='C';q.BackingPath[0][0]='C';
}
/* Geometry copied from AudioCD.ccd; synthetic packet, no IMG I/O. */
typedef struct _AUDIO_CCD_PACKET {
    RCD_DISC_MAP_HEADER H;
    RCD_DISC_FILE_DESC F;
    RCD_DISC_TRACK_DESC T[14];
    RCD_DISC_CCD_EXTRA X;
    RCD_DISC_CCD_INDEX I[14];
} AUDIO_CCD_PACKET;
static AUDIO_CCD_PACKET audioCcd;
static void CheckAudioPrefix(void)
{
    static const ULONG starts[14]={10,15655,31747,64165,85775,105457,
        121007,136645,161655,180940,198075,220785,240997,262717};
    ULONG i,off,n,stride,mode,fi;
    RCD_DISC_TRACK_DESC *t=audioCcd.T;
    memset(&audioCcd,0,sizeof(audioCcd));
    audioCcd.H=original.H;
    audioCcd.H.TotalBytes=sizeof(audioCcd);
    audioCcd.H.TrackCount=14;audioCcd.H.LeadOutLba=279325;
    audioCcd.F=original.F;
    audioCcd.F.SizeLow=279325UL*2352UL;
    audioCcd.F.FrameCount=279325;
    strcpy(audioCcd.X.SubPath,"D:\\DISC.SUB");
    audioCcd.X.SubBytes=279325UL*96UL;audioCcd.X.IndexCount=14;
    for(i=0;i<14;++i){
        t[i].Number=i+1;t[i].Mode=RCD_TRACK_MODE_AUDIO;
        t[i].Flags=RCD_TRACK_FLAG_AUDIO;t[i].Index00=RCD_DISC_TIME_NONE;
        t[i].Index01=t[i].DiscStartLba=starts[i];
        t[i].SectorSize=t[i].PayloadSize=2352;
        audioCcd.I[i].Track=i+1;audioCcd.I[i].Index=1;
        audioCcd.I[i].Lba=starts[i];
    }
    Check(Rcd06CcdFromPacket(&audioCcd,sizeof(audioCcd),18,
          RCD04_MAX_SECTORS,&q.Geometry),"14-track CCD first INDEX01=10");
    Check(Rcd06CueRequestValid(&q),"audio prefix accepted on NT wire");
    Check(q.Geometry.LeadOutLba==279325 &&
          q.Geometry.Files[0].FrameCount==279325 &&
          q.Geometry.Tracks[0].Index01==10 &&
          q.Geometry.Tracks[0].DiscStartLba==10 &&
          q.Geometry.Tracks[13].DiscStartLba==262717,
          "preserve physical INDEX01, file size and lead-out");
    Check(!Rcd06MultiDataSpan(&q.Geometry,0,&off,&n,&stride,&mode,&fi),
          "prefix is not cooked data");
    Check(!Rcd06MultiDataSpan(&q.Geometry,10,&off,&n,&stride,&mode,&fi),
          "first audio sector is not cooked data");
    q.Geometry.Layout=RCD06_LAYOUT_MDS_REL;
    Check(!Rcd06CueRequestValid(&q),"MDS zero-start restriction unchanged");
    q.Geometry.Layout=RCD06_LAYOUT_CCD;
    q.Geometry.Tracks[0].DiscStartLba=0;
    Check(!Rcd06CueRequestValid(&q),"reject inconsistent prefix LBA");
    q.Geometry.Tracks[0].DiscStartLba=10;
    q.Geometry.Tracks[0].Mode=RCD_TRACK_MODE_MODE1_2352;
    q.Geometry.Tracks[0].Flags=RCD_TRACK_FLAG_DATA;
    q.Geometry.Tracks[0].PayloadOffset=16;
    q.Geometry.Tracks[0].PayloadSize=2048;
    Check(!Rcd06CueRequestValid(&q),"reject DATA-first nonzero start");
    q.Geometry.Tracks[0]=t[0];
    q.Geometry.Tracks[1].Mode=RCD_TRACK_MODE_MODE1_2352;
    q.Geometry.Tracks[1].Flags=RCD_TRACK_FLAG_DATA;
    q.Geometry.Tracks[1].PayloadOffset=16;
    q.Geometry.Tracks[1].PayloadSize=2048;
    Check(!Rcd06CueRequestValid(&q),"reject audio-first mixed disc");
}
int main(void)
{
    ULONG off,n,stride,mode,fi,i;
    Init();
    original=p;
    Check(sizeof(p)==1000,"RMAP v3 wire layout");
    Check(Convert(sizeof(p)),"CCD without SUB");
    Check(!memcmp(&p,&original,sizeof(p)),"input not modified");
    Check(Rcd06CueRequestValid(&q),"NT ABI6 base");
    Check(q.Geometry.Layout==RCD06_LAYOUT_CCD,"retain CCD identity");
    q.Geometry.Files[0].SectorSize=2048;
    Check(!Rcd06CueRequestValid(&q),"reject invalid CCD stride");
    q.Geometry.Files[0].SectorSize=2352;
    Check(q.Geometry.Tracks[1].Index01==311 &&
          q.Geometry.Tracks[1].DiscStartLba==311,"INDEX01 not shifted to INDEX00");
    Check(Rcd06MultiDataSpan(&q.Geometry,16,&off,&n,&stride,&mode,&fi) &&
          off==16*2352UL && n==284 && mode==RCD_TRACK_MODE_MODE1_2352 && fi==0,"PVD frame");
    Check(!Rcd06MultiDataSpan(&q.Geometry,300,&off,&n,&stride,&mode,&fi),"reject audio pregap as data");
    Check(!Rcd06MultiDataSpan(&q.Geometry,311,&off,&n,&stride,&mode,&fi),"reject audio as data");
    strcpy(p.X.SubPath,"D:\\DISC.SUB");p.X.SubBytes=96000;
    Check(Convert(sizeof(p)),"CCD with valid SUB metadata");
    {
        RCD06_CUE_REQUEST *w=(RCD06_CUE_REQUEST*)wire.Bytes;
        RCD06_CCD_META *m=(RCD06_CCD_META*)(w+1);
        RCD_DISC_CCD_INDEX *idx=(RCD_DISC_CCD_INDEX*)(m+1);
        memcpy(w,&q,sizeof(q));
        Check(Rcd06CcdFillMeta(&p.X,m,sizeof(wire.Bytes)-sizeof(q)),"copy CCD suffix");
        Check(Rcd06CueWireValid(w,sizeof(wire.Bytes)),"valid CCD wire");
        Check(m->SubBytes==96000 && m->SubPath[0]=='D' && m->IndexCount==4,"retain SUB and indices");
        Check(RcdCcdIndexRecordsAt(idx,m->IndexCount,2,500,255)==2,"INDEX02");
        Check(!Rcd06CueWireValid(w,sizeof(q)),"reject absent CCD suffix");
        Check(!Rcd06CueWireValid(w,sizeof(wire.Bytes)-1),"reject short suffix");
        m->SubBytes--;Check(!Rcd06CueWireValid(w,sizeof(wire.Bytes)),"reject bad SUB length");m->SubBytes++;
        idx[3].Lba=1000;Check(!Rcd06CueWireValid(w,sizeof(wire.Bytes)),"reject bad INDEX LBA");
        idx[3].Lba=500;idx[3].Index=1;Check(!Rcd06CueWireValid(w,sizeof(wire.Bytes)),"reject duplicate index");
    }
    original=p;
    for(i=0;i<sizeof(p);++i)Check(!Convert(i),"truncated packet");
    Check(!Convert(sizeof(p)+1),"trailing bytes");
    p.X.SubBytes--;Check(!Convert(sizeof(p)),"bad SUB size");p=original;
    p.X.IndexCount=RCD_CCD_MAX_INDEX_RECORDS+1;
    Check(!Convert(sizeof(p)),"index count limit");p=original;
    p.I[3].Lba=1000;Check(!Convert(sizeof(p)),"index past lead-out");p=original;
    p.I[3].Index=1;Check(!Convert(sizeof(p)),"duplicate index");p=original;
    p.F.FrameCount--;Check(!Convert(sizeof(p)),"IMG frame mismatch");p=original;
    p.T[0].Mode=RCD_TRACK_MODE_MODE2_2352;
    p.T[0].Flags=RCD_TRACK_FLAG_DATA|RCD_TRACK_FLAG_VAR_PAYLOAD;
    p.T[0].PayloadOffset=24;p.T[0].PayloadSize=0;
    Check(Convert(sizeof(p)),"MODE2 mixed CCD");
    p=original;p.T[0].Mode=RCD_TRACK_MODE_AUDIO;
    p.T[0].Flags=RCD_TRACK_FLAG_AUDIO;p.T[0].PayloadOffset=0;p.T[0].PayloadSize=2352;
    Check(Convert(sizeof(p)),"pure audio CCD");
    p=original;p.T[1].Index01=300;
    Check(!Convert(sizeof(p)),"inconsistent track geometry");
    /* Legacy CUE validator is still exact and rejects CCD packet. */
    p=original;Check(!Rcd06MultiFromPacket(&p,sizeof(p),18,RCD04_MAX_SECTORS,&q.Geometry),"CCD not CUE v1");
    CheckAudioPrefix();
    printf("Comparisons: %u; failures: %u\n",cases,failures);
    if(failures){puts("NT06D CCD CHECK FAIL");return 1;}
    puts("NT06D CCD CHECK PASS");return 0;
}
