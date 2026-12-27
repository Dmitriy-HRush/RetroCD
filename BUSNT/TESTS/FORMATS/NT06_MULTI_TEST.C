#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include "../../FORMATS/CUE_CONTROL.H"
#include "../../SCSI/RAW_MAP.H"
#include "../../../SECTOR/XA_HEADER.H"
static RCD06_CUE_REQUEST q;
static unsigned failures,cases;
static void Check(int ok,const char *label)
{
    ++cases;if(!ok){++failures;printf("FAIL %s\n",label);}
}
int main(void)
{
    RCD06_MULTI_GEOMETRY *g=&q.Geometry;
    RCD_DISC_TRACK_DESC *t=g->Tracks;
    ULONG off,n,stride,i,mode,fi;
    UCHAR raw[24],cdb[12]={0xBE,8,0,0,0,16,0,0,1,0xF8,0,0};
    static const ULONG bnb[8]={0,117958,123040,131249,138777,153904,158458,164186};
    memset(&q,0,sizeof(q));q.Abi=RCD06_CUE_ABI;q.TotalBytes=sizeof(q);
    q.DescriptorPath[0]='C';q.BackingPath[0][0]='C';
    g->FileCount=1;g->TrackCount=3;g->Files[0].FileBytes=1000*2352UL;
    g->Files[0].SectorSize=2352;g->Files[0].FrameCount=1000;g->LeadOutLba=1150;
    t[0].Number=1;t[0].Mode=RCD_TRACK_MODE_MODE1_2352;
    t[0].Flags=RCD_TRACK_FLAG_DATA;t[0].Index00=RCD_DISC_TIME_NONE;
    t[0].SectorSize=2352;t[0].PayloadOffset=16;t[0].PayloadSize=2048;
    t[1]=t[0];t[1].Number=2;t[1].Mode=RCD_TRACK_MODE_AUDIO;
    t[1].Flags=RCD_TRACK_FLAG_AUDIO;t[1].Index00=300;t[1].Index01=450;
    t[1].Pregap=150;t[1].DiscStartLba=600;t[1].PayloadOffset=0;t[1].PayloadSize=2352;
    t[2]=t[1];t[2].Number=3;t[2].Index00=RCD_DISC_TIME_NONE;
    t[2].Index01=700;t[2].Pregap=0;t[2].DiscStartLba=850;
    Check(sizeof(q)==59152,"wire size");
    Check(Rcd06CueRequestValid(&q),"valid mixed mode");
    Check(Rcd08RawMode1Cdb(cdb,12) && Rcd08RawMode1Blocks(cdb)==1,
          "explicit MODE1 raw CDB");
    Check(!Rcd08RawMode1Cdb(cdb,11),"short raw CDB");
    cdb[10]=1;Check(!Rcd08RawMode1Cdb(cdb,12),"no SUB in first raw slice");cdb[10]=0;
    cdb[9]=0x10;Check(!Rcd08RawMode1Cdb(cdb,12),"cooked CDB unchanged");cdb[9]=0xF8;
    cdb[1]=0;Check(!Rcd08RawMode1Cdb(cdb,12),"ambiguous sector type deferred");cdb[1]=8;
    Check(Rcd08RawMode1Span(g,16,&off,&n,&fi) &&
          off==16*2352UL && n==284 && fi==0,"raw MODE1 physical span");
    Check(Rcd08RawMode1Span(g,299,&off,&n,&fi) &&
          off==299*2352UL && n==1,"raw last data frame");
    Check(!Rcd08RawMode1Span(g,300,&off,&n,&fi),"raw gap rejected");
    Check(!Rcd08RawMode1Span(g,600,&off,&n,&fi),"raw audio rejected");
    Check(!Rcd08RawMode1Span(g,1150,&off,&n,&fi),"raw leadout rejected");
    for(i=0;i<300;++i)
        Check(Rcd06MultiDataSpan(g,i,&off,&n,&stride,&mode,&fi) &&
          off==i*2352UL && n==300-i && stride==2352,"data span");
    for(i=300;i<1151;++i)
        Check(!Rcd06MultiDataSpan(g,i,&off,&n,&stride,&mode,&fi),"reject gap/audio/lead-out");
    ++t[2].DiscStartLba;Check(!Rcd06CueRequestValid(&q),"bad LBA");--t[2].DiscStartLba;
    ++g->LeadOutLba;Check(!Rcd06CueRequestValid(&q),"bad lead-out");--g->LeadOutLba;
    t[1].FileIndex=1;Check(!Rcd06CueRequestValid(&q),"bad file index");t[1].FileIndex=0;
    t[1].PayloadSize=2048;Check(!Rcd06CueRequestValid(&q),"bad audio payload");t[1].PayloadSize=2352;
    t[1].Pregap=0xFFFFFFFFUL;Check(!Rcd06CueRequestValid(&q),"overflow gap");
    /* Track starts from the supplied Beasts & Bumpkins descriptor.
     * Synthetic lead-out: actual BIN size was not supplied. */
    memset(g,0,sizeof(*g));g->FileCount=1;g->TrackCount=8;
    g->LeadOutLba=bnb[7]+1000;g->Files[0].FileBytes=g->LeadOutLba*2352UL;
    g->Files[0].SectorSize=2352;g->Files[0].FrameCount=g->LeadOutLba;
    for(i=0;i<8;++i){
        t[i].Number=i+1;t[i].Index00=RCD_DISC_TIME_NONE;
        t[i].Index01=t[i].DiscStartLba=bnb[i];t[i].SectorSize=2352;
        t[i].Mode=i?RCD_TRACK_MODE_AUDIO:RCD_TRACK_MODE_MODE2_2352;
        t[i].Flags=i?RCD_TRACK_FLAG_AUDIO:(RCD_TRACK_FLAG_DATA|RCD_TRACK_FLAG_VAR_PAYLOAD);
        t[i].PayloadOffset=i?0:24;t[i].PayloadSize=i?2352:0;
    }
    Check(Rcd06CueRequestValid(&q),"MODE2 + seven audio tracks");
    Check(!Rcd08RawMode1Span(g,16,&off,&n,&fi),"raw MODE2 deferred");
    Check(Rcd06MultiDataSpan(g,16,&off,&n,&stride,&mode,&fi) &&
        off==16*2352UL && n==bnb[1]-16 && mode==RCD_TRACK_MODE_MODE2_2352,
        "XA PVD frame");
    Check(Rcd06MultiDataSpan(g,bnb[1]-1,&off,&n,&stride,&mode,&fi) &&
        n==1 && off==(bnb[1]-1)*2352UL,"last data frame");
    Check(!Rcd06MultiDataSpan(g,bnb[1],&off,&n,&stride,&mode,&fi),"first audio frame");
    t[0].PayloadOffset=16;Check(!Rcd06CueRequestValid(&q),"XA bad offset");t[0].PayloadOffset=24;
    t[0].PayloadSize=2048;Check(!Rcd06CueRequestValid(&q),"XA wrong map size");t[0].PayloadSize=0;
    t[0].Flags=RCD_TRACK_FLAG_DATA;Check(!Rcd06CueRequestValid(&q),"XA missing variable flag");
    t[0].Flags|=RCD_TRACK_FLAG_VAR_PAYLOAD;
    memset(raw,0,sizeof(raw));raw[15]=2;raw[18]=raw[22]=8;
    Check(RcdXaHeaderForm(raw)==1,"XA Form 1");
    raw[18]=raw[22]=0x28;Check(RcdXaHeaderForm(raw)==2,"XA Form 2");
    raw[22]=8;Check(!RcdXaHeaderForm(raw),"XA mismatched subheader");
    raw[15]=1;Check(!RcdXaHeaderForm(raw),"XA wrong mode");
    /* Mixed strides across FILEs, local INDEX01 resets, virtual pregap. */
    memset(g,0,sizeof(*g));g->FileCount=g->TrackCount=3;
    g->LeadOutLba=1350;
    for(i=0;i<3;++i){
        g->Files[i].SectorSize=i?2352:2048;
        g->Files[i].FrameCount=300+100*i;
        g->Files[i].FileBytes=g->Files[i].FrameCount*g->Files[i].SectorSize;
        g->Files[i].DiscBaseLba=i==0?0:i==1?300:700;
        q.BackingPath[i][0]='C';
        t[i].Number=i+1;t[i].FileIndex=i;t[i].Index00=RCD_DISC_TIME_NONE;
        t[i].Mode=i?RCD_TRACK_MODE_AUDIO:RCD_TRACK_MODE_MODE1_2048;
        t[i].Flags=i?RCD_TRACK_FLAG_AUDIO:RCD_TRACK_FLAG_DATA;
        t[i].SectorSize=g->Files[i].SectorSize;t[i].PayloadSize=t[i].SectorSize;
        t[i].DiscStartLba=g->Files[i].DiscBaseLba+(i?150:0);
    }
    t[1].Pregap=150;
    Check(Rcd06CueRequestValid(&q),"three FILEs mixed mode");
    Check(!Rcd08RawMode1Span(g,16,&off,&n,&fi),"no raw synthesis from 2048");
    Check(Rcd06MultiDataSpan(g,299,&off,&n,&stride,&mode,&fi) &&
          fi==0 && off==299*2048UL && n==1,"last FILE 0 sector");
    Check(!Rcd06MultiDataSpan(g,300,&off,&n,&stride,&mode,&fi),"virtual gap");
    Check(!Rcd06MultiDataSpan(g,450,&off,&n,&stride,&mode,&fi),"audio FILE");
    t[1].Mode=RCD_TRACK_MODE_MODE1_2352;t[1].Flags=RCD_TRACK_FLAG_DATA;
    t[1].PayloadOffset=16;t[1].PayloadSize=2048;
    Check(Rcd06CueRequestValid(&q),"second data FILE");
    Check(Rcd06MultiDataSpan(g,450,&off,&n,&stride,&mode,&fi) &&
          fi==1 && off==0 && n==400 && stride==2352,"FILE 1 INDEX01 reset");
    Check(Rcd06MultiDataSpan(g,849,&off,&n,&stride,&mode,&fi) &&
          fi==1 && off==399*2352UL && n==1,"FILE 1 last sector");
    ++g->Files[1].DiscBaseLba;Check(!Rcd06CueRequestValid(&q),"bad FILE base");--g->Files[1].DiscBaseLba;
    ++g->Files[1].FileBytes;Check(!Rcd06CueRequestValid(&q),"bad FILE size");--g->Files[1].FileBytes;
    t[1].FileIndex=2;Check(!Rcd06CueRequestValid(&q),"skipped FILE");t[1].FileIndex=1;
    q.BackingPath[2][0]=0;Check(!Rcd06CueRequestValid(&q),"missing FILE path");q.BackingPath[2][0]='C';
    Check(RCD06_CUE_USED_BYTES(1)==8192 && RCD06_CUE_USED_BYTES(99)==sizeof(q),"resident prefix size");
    printf("Comparisons: %u; failures: %u\n",cases,failures);
    if(failures){puts("NT06C MULTI CHECK FAIL");return 1;}
    puts("NT06C MULTI CHECK PASS");return 0;
}
