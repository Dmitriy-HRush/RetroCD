/* Synthetic packets: v1 relative, v5 legacy and v6 absolute MDF. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include "../../FORMATS/CUE_CONTROL.H"
#include "../../FORMATS/MDS_MAP.H"
#include "../../../FORMATS/MDS/SUB_OFFSET.H"
typedef struct {
    RCD_DISC_MAP_HEADER H;
    RCD_DISC_FILE_DESC F[2];
    RCD_DISC_TRACK_DESC T[2];
    RCD_DISC_NRG_OFFSET O[2];
} PACKET;
static PACKET p,original;
static RCD06_CUE_REQUEST q;
static unsigned cases,failures;
static struct {
    RCD06_CUE_REQUEST Request;
    RCD06_MDS_META Meta;
    ULONG Lbas[6]; /* also holds 16-byte DPM header and two samples */
} wire;
static void Check(int ok,const char *name)
{
    ++cases;if(!ok){++failures;printf("FAIL %s\n",name);}
}
static void Init(void)
{
    DWORD i;
    memset(&p,0,sizeof(p));memset(&q,0,sizeof(q));
    p.H.Signature=RCD_DISC_MAP_SIGNATURE;p.H.Version=RCD_DISC_MAP_VERSION_MDS_V2_MULTI;
    p.H.ImageType=RCD_IMAGE_TYPE_CUE_BIN;p.H.TotalBytes=sizeof(p);
    p.H.FileCount=p.H.TrackCount=2;p.H.LeadOutLba=1000;
    strcpy(p.H.CuePath,"D:\\DISC.MDS");
    for(i=0;i<2;++i){
        strcpy(p.F[i].Path,"D:\\DISC.MDF");strcpy(p.F[i].Type,"BINARY");
        p.F[i].SectorSize=i?2448:2144;
        p.F[i].SizeLow=300*2144UL+700*2448UL;
        p.F[i].FrameCount=p.F[i].SizeLow/p.F[i].SectorSize;
        p.T[i].Number=i+1;p.T[i].FileIndex=i;
        p.T[i].SectorSize=p.F[i].SectorSize;
        p.T[i].Index00=RCD_DISC_TIME_NONE;
        p.T[i].Mode=i?RCD_TRACK_MODE_AUDIO:RCD_TRACK_MODE_MODE1_2048;
        p.T[i].Flags=(i?RCD_TRACK_FLAG_AUDIO:RCD_TRACK_FLAG_DATA)|RCD_TRACK_FLAG_SUBCHANNEL;
        p.T[i].PayloadSize=i?2352:2048;
        q.BackingPath[i][0]='D';
    }
    p.T[1].DiscStartLba=300;p.T[1].Index00=300;p.T[1].Pregap=150;
    p.O[1].Index1ByteLow=300*2144UL;
    q.Abi=RCD06_CUE_ABI;q.TotalBytes=sizeof(q);q.DescriptorPath[0]='D';
}
static int Convert(ULONG bytes)
{
    return Rcd06MdsFromPacket(&p,bytes,18,RCD04_MAX_SECTORS,&q.Geometry);
}
/* All three MDS DPM RMAP variants preserve an exact validated profile. */
static void CheckDpm(ULONG version)
{
    static ULONG buffer[(sizeof(PACKET)+24)/sizeof(ULONG)];
    RCD_DISC_MAP_HEADER *h=(RCD_DISC_MAP_HEADER*)buffer;
    RCD_DPM_PROFILE *dpm;
    ULONG *samples,bytes=p.H.TotalBytes,metaBytes=sizeof(wire.Meta)+24;
    memcpy(h,&p,bytes);
    h->Version=version;h->TotalBytes=bytes+24;
    dpm=(RCD_DPM_PROFILE*)((UCHAR*)h+bytes);
    dpm->StartLba=0;dpm->Resolution=75;dpm->EntryCount=2;dpm->Reserved=0;
    samples=(ULONG*)(dpm+1);samples[0]=256;samples[1]=512;
    Check(Rcd06MdsFromPacket(h,h->TotalBytes,18,RCD04_MAX_SECTORS,&wire.Request.Geometry),
          "DPM map geometry");
    Check(Rcd06MdsMetaSize(h,h->TotalBytes)==metaBytes &&
          Rcd06MdsFillMeta(h,h->TotalBytes,&wire.Meta,metaBytes),"DPM NT suffix copy");
    Check(!memcmp(wire.Lbas,dpm,24) && Rcd06MdsStoredBytes(&wire.Meta)==metaBytes,
          "DPM profile exact bytes");
    Check(Rcd06CueWireValid(&wire.Request,sizeof(q)+metaBytes),"DPM valid NT packet");
    Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)+sizeof(wire.Meta)),"reject missing DPM");
    Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)+metaBytes-1),"reject truncated DPM");
    Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)+metaBytes+1),"reject trailing DPM");
    wire.Lbas[5]=wire.Lbas[4];
    Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)+metaBytes),"reject nonmonotone DPM");
    wire.Lbas[5]=512;wire.Lbas[2]=RCD_MDS_DPM_MAX_ENTRIES+1;
    Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)+metaBytes),"reject oversized DPM");
    samples[1]=samples[0];
    Check(!Rcd06MdsMetaSize(h,h->TotalBytes),"reject invalid RMAP profile");
}
int main(void)
{
    ULONG off,n,stride,mode,fi,i,winOff,winFi,winSize;
    RCD_DISC_TRACK_DESC *t;
    RCD_DISC_FILE_DESC *f;
    Init();original=p;
    Check(Convert(sizeof(p)),"v6 2144+2448");
    Check(Rcd06CueRequestValid(&q),"ABI4");
    Check(!memcmp(&p,&original,sizeof(p)),"input unchanged");
    Check(q.Geometry.Layout==RCD06_LAYOUT_MDS_ABS,"absolute layout");
    wire.Request=q;
    Check(Rcd06MdsFillMeta(&p.H,sizeof(p),&wire.Meta,sizeof(wire.Meta)) &&
          Rcd06CueWireValid(&wire.Request,sizeof(q)+sizeof(wire.Meta)),
          "v6 source version preserved");
    Check(wire.Meta.SourceVersion==RCD_DISC_MAP_VERSION_MDS_V2_MULTI &&
          !wire.Meta.ErrorCount,"v6 no map");
    CheckDpm(RCD_DISC_MAP_VERSION_MDS_V2_MULTI_DPM);
    wire.Request=q;
    Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)),"reject absent MDS suffix");
    wire.Meta.SourceVersion=RCD_DISC_MAP_VERSION_MDS_V2;
    Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)+sizeof(wire.Meta)),
          "legacy version cannot describe mixed geometry");
    for(i=0;i<300;++i)
        Check(Rcd06MultiDataSpan(&q.Geometry,i,&off,&n,&stride,&mode,&fi) &&
              off==i*2144UL && n==300-i && stride==2144 && fi==0,"2144 cooked span");
    Check(!Rcd06MultiDataSpan(&q.Geometry,300,&off,&n,&stride,&mode,&fi),"audio storage");
    Check(q.Geometry.Offsets[1].Index1ByteLow==300*2144UL,"audio byte offset retained");
    for(i=0;i<1000;++i)
        Check(Rcd06MdsSubOffset(&q.Geometry,i,&off,&fi) &&
              fi==(i<300?0UL:1UL) &&
              off==(i<300?i*2144UL+2048UL:
                    300*2144UL+(i-300)*2448UL+2352UL),
              "v6 SUB exact offset including stored pregap");
    for(i=0;i<1000;++i)
        Check(Rcd06MdsSubOffset(&q.Geometry,i,&off,&fi) &&
              RcdMdsMapSubOffset(&p.H,sizeof(p),i,&winOff,&winFi,&winSize) &&
              off==winOff && fi==winFi && winSize==p.F[fi].SizeLow,
              "Win9x/NT absolute SUB parity");
    Check(!RcdMdsMapSubOffset(&p.H,sizeof(p),1000,&winOff,&winFi,&winSize),
          "Win9x lead-out");
    Check(!Rcd06MdsSubOffset(&q.Geometry,1000,&off,&fi),"reject lead-out");
    q.Geometry.Layout=RCD06_LAYOUT_NRG_ABS;
    Check(!Rcd06MdsSubOffset(&q.Geometry,0,&off,&fi),"reject non-MDS layout");
    q.Geometry.Layout=RCD06_LAYOUT_MDS_ABS;
    q.Geometry.Files[1].FileBytes--;
    Check(!Rcd06MdsSubOffset(&q.Geometry,999,&off,&fi),"reject partial final PW96");
    q.Geometry.Files[1].FileBytes++;
    q.Geometry.Files[1].SectorSize=2352;
    q.Geometry.Tracks[1].SectorSize=2352;
    q.Geometry.Tracks[1].Flags=RCD_TRACK_FLAG_AUDIO;
    Check(!Rcd06MdsSubOffset(&q.Geometry,300,&off,&fi),"track without SUB");
    Check(Rcd06MdsSubOffset(&q.Geometry,299,&off,&fi),"previous SUB track unaffected");
    for(i=0;i<sizeof(p);++i)Check(!Convert(i),"truncated v6");
    p.O[1].Index1ByteLow--;Check(!Convert(sizeof(p)),"overlap");p=original;
    p.O[1].Index1ByteHigh=1;Check(!Convert(sizeof(p)),"large offset");p=original;
    p.O[1].Index1ByteLow++;Check(!Convert(sizeof(p)),"past EOF");p=original;
    p.T[1].Pregap=700;Check(!Convert(sizeof(p)),"invalid pregap");p=original;
    /* Build exact single-file packet in the same aligned buffer. */
    memset(&p,0,sizeof(p));p.H=original.H;p.H.FileCount=p.H.TrackCount=1;
    p.H.Version=RCD_DISC_MAP_VERSION_MDS_V2;p.H.LeadOutLba=300;
    p.H.TotalBytes=sizeof(p.H)+sizeof(p.F[0])+sizeof(p.T[0]);
    f=(RCD_DISC_FILE_DESC*)(&p.H+1);*f=original.F[0];
    f->SizeLow=300*2144UL;f->FrameCount=300;
    t=(RCD_DISC_TRACK_DESC*)(f+1);*t=original.T[0];
    Check(Convert(p.H.TotalBytes),"v5 2144");
    Check(Rcd06MultiDataSpan(&q.Geometry,299,&off,&n,&stride,&mode,&fi) &&
          off==299*2144UL && n==1,"v5 last sector");
    Check(Rcd06MdsSubOffset(&q.Geometry,299,&off,&fi) &&
          off==299*2144UL+2048UL && fi==0,"v5 legacy SUB");
    Check(RcdMdsMapSubOffset(&p.H,p.H.TotalBytes,299,&winOff,&winFi,&winSize) &&
          winOff==off && winFi==fi,"Win9x v5 parity");
    wire.Request=q;CheckDpm(RCD_DISC_MAP_VERSION_MDS_V2_DPM);
    p.H.Version=RCD_DISC_MAP_VERSION;
    f->SectorSize=2448;f->SizeLow=301*2448UL+1;
    t->SectorSize=2448;t->Mode=RCD_TRACK_MODE_MODE1_2352;t->PayloadOffset=16;
    Check(Convert(p.H.TotalBytes),"v1 2448 with trailing MDF bytes");
    Check(Rcd06MultiDataSpan(&q.Geometry,16,&off,&n,&stride,&mode,&fi) &&
          off==16*2448UL && stride==2448,"v1 raw span");
    Check(Rcd06MdsSubOffset(&q.Geometry,16,&off,&fi) &&
          off==16*2448UL+2352UL && fi==0,"v1 SUB");
    Check(RcdMdsMapSubOffset(&p.H,p.H.TotalBytes,16,&winOff,&winFi,&winSize) &&
          winOff==off && winFi==fi,"Win9x v1 parity");
    wire.Request=q;CheckDpm(RCD_DISC_MAP_VERSION_MDS_DPM);
    {
        ULONG base=p.H.TotalBytes,wireBytes=sizeof(q)+RCD06_MDS_META_BYTES(3);
        RCD_DISC_MDS_ERRORS *e=(RCD_DISC_MDS_ERRORS*)((UCHAR*)&p+base);
        ULONG *list=(ULONG*)(e+1);
        ULONG bad;
        p.H.Version=RCD_DISC_MAP_VERSION_MDS_ERR;
        e->ErrorCount=3;list[0]=0;list[1]=123;list[2]=299;
        p.H.TotalBytes=base+sizeof(*e)+3*sizeof(ULONG);
        Check(Convert(p.H.TotalBytes),"v4 authoritative map geometry");
        wire.Request=q;
        Check(Rcd06MdsMetaSize(&p.H,p.H.TotalBytes)==RCD06_MDS_META_BYTES(3) &&
              Rcd06MdsFillMeta(&p.H,p.H.TotalBytes,&wire.Meta,RCD06_MDS_META_BYTES(3)),
              "copy full error list");
        Check(Rcd06CueWireValid(&wire.Request,wireBytes),"valid NT map suffix");
        Check(wire.Meta.SourceVersion==RCD_DISC_MAP_VERSION_MDS_ERR &&
              wire.Meta.ErrorCount==3 && !memcmp(wire.Lbas,list,3*sizeof(ULONG)),
              "map exact copy");
        Check(RcdMdsFirstBadLba(wire.Lbas,3,120,5,&bad) && bad==123,
              "first failing LBA within batch");
        Check(RcdMdsFirstBadLba(wire.Lbas,3,0,300,&bad) && bad==0,"LBA zero");
        Check(RcdMdsFirstBadLba(wire.Lbas,3,124,176,&bad) && bad==299,"last LBA");
        Check(!RcdMdsFirstBadLba(wire.Lbas,3,124,175,&bad),"end exclusive");
        Check(!RcdMdsFirstBadLba(wire.Lbas,3,0xffffffffUL,2,&bad),"no wrap");
        Check(!Rcd06CueWireValid(&wire.Request,wireBytes-1),"truncated map");
        Check(!Rcd06CueWireValid(&wire.Request,wireBytes+1),"trailing map byte");
        wire.Lbas[1]=0;Check(!Rcd06CueWireValid(&wire.Request,wireBytes),"duplicate LBA");
        wire.Lbas[1]=300;Check(!Rcd06CueWireValid(&wire.Request,wireBytes),"out-of-range LBA");
        wire.Lbas[1]=123;wire.Meta.ErrorCount=RCD_MDS_MAX_ERROR_LBAS+1;
        Check(!Rcd06CueWireValid(&wire.Request,wireBytes),"oversized list");
        wire.Meta.ErrorCount=0;
        Check(!Rcd06CueWireValid(&wire.Request,sizeof(q)+sizeof(wire.Meta)),"v4 empty list");
        wire.Meta.ErrorCount=3;wire.Meta.SourceVersion=RCD_DISC_MAP_VERSION;
        Check(!Rcd06CueWireValid(&wire.Request,wireBytes),"map only for v4");
        p.H.Version=RCD_DISC_MAP_VERSION;p.H.TotalBytes=base;
        Check(Convert(base),"restore v1 geometry");
    }
    /* Valid relative geometry: 300 data + 100 audio frames, virtual
     * 150-frame gap before audio. Last data LBA 299; first audio 450. */
    q.Geometry.LeadOutLba=550;q.Geometry.TrackCount=2;
    q.Geometry.Files[0].FileBytes=400*2448UL;
    q.Geometry.Files[0].FrameCount=400;
    q.Geometry.Tracks[1]=q.Geometry.Tracks[0];
    q.Geometry.Tracks[1].Number=2;
    q.Geometry.Tracks[1].Mode=RCD_TRACK_MODE_AUDIO;
    q.Geometry.Tracks[1].Flags=RCD_TRACK_FLAG_AUDIO|RCD_TRACK_FLAG_SUBCHANNEL;
    q.Geometry.Tracks[1].PayloadOffset=0;q.Geometry.Tracks[1].PayloadSize=2352;
    q.Geometry.Tracks[1].Index01=300;q.Geometry.Tracks[1].Index00=RCD_DISC_TIME_NONE;
    q.Geometry.Tracks[1].Pregap=150;q.Geometry.Tracks[1].DiscStartLba=450;
    Check(Rcd06MultiValid(&q.Geometry,18,RCD04_MAX_SECTORS),"relative gap fixture");
    Check(Rcd06MdsSubOffset(&q.Geometry,299,&off,&fi) &&
          off==299*2448UL+2352UL,"last data before gap");
    Check(!Rcd06MdsSubOffset(&q.Geometry,300,&off,&fi) &&
          !Rcd06MdsSubOffset(&q.Geometry,449,&off,&fi),"virtual gap no SUB");
    Check(Rcd06MdsSubOffset(&q.Geometry,450,&off,&fi) &&
          off==300*2448UL+2352UL,"first audio after gap");
    Check(Rcd06MdsSubOffset(&q.Geometry,549,&off,&fi) &&
          off==399*2448UL+2352UL,"relative final frame");
    Check(!Rcd06MultiDataSpan(&q.Geometry,450,&off,&n,&stride,&mode,&fi),
          "cooked path still rejects audio");
    Check(!Rcd06MultiFromPacket(&p,p.H.TotalBytes,18,RCD04_MAX_SECTORS,&q.Geometry),"CUE still strict");
    printf("Comparisons: %u; failures: %u\n",cases,failures);
    if(failures){puts("NT06E MDS CHECK FAIL");return 1;}
    puts("NT06E MDS CHECK PASS");return 0;
}
