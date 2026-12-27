/* Independent NT08a.2 checks, VC5 x86, synthetic geometry. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../../SCSI/RAW_MAP.H"
static RCD06_MULTI_GEOMETRY g;
static unsigned fails;
static void Check(int pass,const char *name)
{
    if(!pass){++fails;printf("FAIL: %s\n",name);}
}
static void Init(unsigned long layout,unsigned long stride,unsigned long mode)
{
    RCD_DISC_TRACK_DESC *t;
    memset(&g,0,sizeof(g));g.Layout=layout;
    g.FileCount=g.TrackCount=1;g.LeadOutLba=300;
    g.Files[0].SectorSize=stride;g.Files[0].FileBytes=300*stride;
    g.Files[0].FrameCount=300;
    t=g.Tracks;t->Number=1;t->Mode=mode;t->SectorSize=stride;
    t->Flags=RCD_TRACK_FLAG_DATA|(stride==2448?RCD_TRACK_FLAG_SUBCHANNEL:0);
    t->Index00=RCD_DISC_TIME_NONE;
    t->PayloadOffset=mode==RCD_TRACK_MODE_MODE1_2352?16:24;
    t->PayloadSize=mode==RCD_TRACK_MODE_MODE1_2352?2048:0;
    if(mode==RCD_TRACK_MODE_MODE2_2352)t->Flags|=RCD_TRACK_FLAG_VAR_PAYLOAD;
}
int main(void)
{
    unsigned long off,n,stride,fi,mode;
    unsigned char raw[24],cdb[12]={0xBE,8,0,0,0,16,0,0,1,0xF8,0,0};
    Init(RCD06_LAYOUT_CUE,2352,RCD_TRACK_MODE_MODE1_2352);
    Check(Rcd06MultiValid(&g,18,400000),"valid MODE1");
    Check(Rcd08RawSpan(&g,16,8,&off,&n,&stride,&fi)&&off==16*2352UL&&n==284,"MODE1");
    Check(!Rcd08RawSpan(&g,300,8,&off,&n,&stride,&fi),"lead-out");
    Check(Rcd08RawSpanMode(&g,16,0,&off,&n,&stride,&fi,&mode) &&
          mode==RCD_TRACK_MODE_MODE1_2352,"untyped raw MODE1 track mode");
    Init(RCD06_LAYOUT_CUE,2352,RCD_TRACK_MODE_MODE2_2352);
    Check(Rcd06MultiValid(&g,18,400000),"valid XA");
    Check(Rcd08RawSpan(&g,16,16,&off,&n,&stride,&fi)&&stride==2352,"XA1");
    Check(Rcd08RawSpan(&g,16,20,&off,&n,&stride,&fi),"XA2");
    Check(!Rcd08RawSpan(&g,16,8,&off,&n,&stride,&fi),"wrong type");
    Check(Rcd08RawSpanMode(&g,16,0,&off,&n,&stride,&fi,&mode) &&
          mode==RCD_TRACK_MODE_MODE2_2352,"untyped raw XA track mode");
    Init(RCD06_LAYOUT_MDS_REL,2448,RCD_TRACK_MODE_MODE1_2352);
    Check(Rcd06MultiValid(&g,18,400000),"valid relative MDF");
    Check(Rcd08RawSpan(&g,16,8,&off,&n,&stride,&fi)&&off==16*2448UL&&stride==2448,"MDF PW96");
    Init(RCD06_LAYOUT_MDS_ABS,2352,RCD_TRACK_MODE_MODE1_2352);
    g.Offsets[0].Index1ByteLow=2352;
    g.Files[0].FileBytes+=2352;g.Files[0].FrameCount++;
    Check(Rcd06MultiValid(&g,18,400000),"valid absolute MDF");
    Check(Rcd08RawSpan(&g,16,8,&off,&n,&stride,&fi)&&off==17*2352UL,"MDF absolute offset");
    g.Layout=RCD06_LAYOUT_NRG_ABS;
    Check(Rcd06MultiValid(&g,18,400000),"valid absolute NRG");
    Check(Rcd08RawSpan(&g,16,8,&off,&n,&stride,&fi)&&off==17*2352UL,"NRG absolute offset");
    Check(Rcd08RawCdbType(cdb,12)==8,"MODE1 CDB");
    cdb[1]=16;Check(Rcd08RawCdbType(cdb,12)==16,"XA1 CDB");
    cdb[1]=20;Check(Rcd08RawCdbType(cdb,12)==20,"XA2 CDB");
    cdb[10]=1;Check(!Rcd08RawCdbType(cdb,12),"SUB deferred");
    memset(raw,0,sizeof(raw));memset(raw+1,0xFF,10);raw[15]=2;
    Check(Rcd08RawSectorType(raw)==16,"XA1 header");
    raw[18]=raw[22]=0x20;Check(Rcd08RawSectorType(raw)==20,"XA2 header");
    raw[22]=0;Check(!Rcd08RawSectorType(raw),"bad XA");
    printf("NT08 RAW MAP %s (failures=%u)\n",fails?"FAIL":"PASS",fails);
    return fails?1:0;
}
