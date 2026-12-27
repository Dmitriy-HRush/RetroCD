/* Synthetic NRG map, exact shared audio source and footer decoder. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include "../../FORMATS/CUE_CONTROL.H"
#include "../../FORMATS/NRG_MAP.H"
#include "../../../FORMATS/NRG/NRG_FOOTER.H"
#include "../../../AUDIO/CDDA_PLAYER.H"
#include "../../../AUDIO/SOURCE_RUN.H"
#include "../../../FORMATS/NRG/NRG_AUDIO_SOURCE.H"

typedef struct {
    RCD_DISC_MAP_HEADER H;
    RCD_DISC_FILE_DESC F[3];
    RCD_DISC_TRACK_DESC T[3];
    RCD_DISC_NRG_OFFSET O[3];
} PACKET;
static PACKET p,original;
static RCD06_CUE_REQUEST q;
static RCD_CDDA_SOURCE source;
static unsigned cases,failures;
static void Check(int ok,const char *name)
{
    ++cases;if(!ok){++failures;printf("FAIL %s\n",name);}
}
static int Convert(ULONG bytes)
{
    return Rcd06NrgFromPacket(&p,bytes,18,RCD04_MAX_SECTORS,&q.Geometry);
}
static int Audio(DWORD start,DWORD end)
{
    return RcdBuildNrgMapAudioSource(&p.H,p.F,p.T,p.O,start,end,&source);
}
static void Init(void)
{
    DWORD i,payload=300*2048UL+100*2352UL+200*2448UL;
    memset(&p,0,sizeof(p));memset(&q,0,sizeof(q));
    p.H.Signature=RCD_DISC_MAP_SIGNATURE;p.H.Version=RCD_DISC_MAP_VERSION_NRG;
    p.H.ImageType=RCD_IMAGE_TYPE_NRG;p.H.TotalBytes=sizeof(p);
    p.H.FileCount=p.H.TrackCount=3;p.H.LeadOutLba=950;
    strcpy(p.H.CuePath,"D:\\DISC.NRG");
    q.Abi=RCD06_CUE_ABI;q.TotalBytes=sizeof(q);
    q.DescriptorPath[0]='D';
    for(i=0;i<3;++i){
        strcpy(p.F[i].Path,p.H.CuePath);strcpy(p.F[i].Type,"BINARY");
        p.F[i].SectorSize=i==0?2048:i==1?2352:2448;
        p.F[i].SizeLow=payload;p.F[i].FrameCount=payload/p.F[i].SectorSize;
        p.T[i].Number=i+1;p.T[i].FileIndex=i;p.T[i].SectorSize=p.F[i].SectorSize;
        p.T[i].Mode=i?RCD_TRACK_MODE_AUDIO:RCD_TRACK_MODE_MODE1_2048;
        p.T[i].Flags=i?RCD_TRACK_FLAG_AUDIO:RCD_TRACK_FLAG_DATA;
        if(i==2)p.T[i].Flags|=RCD_TRACK_FLAG_SUBCHANNEL;
        p.T[i].PayloadSize=i?2352:2048;
        p.T[i].Index00=RCD_DISC_TIME_NONE;
        q.BackingPath[i][0]='D';
    }
    p.T[0].Postgap=150;
    p.T[1].DiscStartLba=450;p.T[1].Index00=300;p.T[1].Pregap=150;p.T[1].Postgap=150;
    p.T[2].DiscStartLba=700;p.T[2].Index00=600;p.T[2].Pregap=100;p.T[2].Postgap=50;
    p.O[1].Index1ByteLow=300*2048UL;
    p.O[2].Index1ByteLow=300*2048UL+100*2352UL;
}
int main(void)
{
    DWORD off,n,stride,mode,fi,i,format,payload,footer;
    BYTE tail[12];
    Init();original=p;
    Check(Convert(sizeof(p)),"NRG mixed-stride map");
    Check(Rcd06CueRequestValid(&q),"ABI4 unchanged");
    Check(!memcmp(&p,&original,sizeof(p)),"input not modified");
    q.BackingPath[1][0]='X';Check(!Rcd06CueRequestValid(&q),"single NRG container");q.BackingPath[1][0]='D';
    for(i=0;i<300;++i)
        Check(Rcd06MultiDataSpan(&q.Geometry,i,&off,&n,&stride,&mode,&fi) &&
              off==i*2048UL && n==300-i && stride==2048 && fi==0,"cooked payload span");
    for(i=300;i<951;++i)
        Check(!Rcd06MultiDataSpan(&q.Geometry,i,&off,&n,&stride,&mode,&fi),"reject gap/audio/lead-out");
    Check(Audio(450,950),"shared audio builder");
    Check(source.Kind==RCD_CDDA_SOURCE_KIND_NRG && source.FileCount==2 &&
          source.RunCount==6,"compact audio runs");
    Check(source.Runs[1].DiscBegin==450 && source.Runs[1].DiscEnd==550 &&
          source.Runs[1].FileBegin==p.O[1].Index1ByteLow,"first PCM exact byte offset");
    Check(source.Runs[2].DiscBegin==550 && source.Runs[2].DiscEnd==600 &&
          source.Runs[2].FileIndex==RCD_CDDA_SOURCE_GAP,"postgap silence");
    Check(source.Runs[3].DiscBegin==600 && source.Runs[3].DiscEnd==700 &&
          source.Runs[3].FileIndex==RCD_CDDA_SOURCE_GAP,"pregap silence");
    Check(source.Runs[4].DiscBegin==700 && source.Runs[4].DiscEnd==900 &&
          source.Runs[4].FileBegin==p.O[2].Index1ByteLow &&
          source.Files[source.Runs[4].FileIndex].SectorSize==2448,"PW96 audio");
    Check(source.Runs[5].DiscBegin==900 && source.Runs[5].DiscEnd==950 &&
          source.Runs[5].FileIndex==RCD_CDDA_SOURCE_GAP,"final postgap silence");
    Check(!Audio(0,950),"reject data as audio");
    for(i=0;i<sizeof(p);++i)Check(!Convert(i),"truncated map");
    Check(!Convert(sizeof(p)+1),"trailing bytes");
    p.T[0].Postgap=149;Check(!Convert(sizeof(p)),"overlap logical pregap");p=original;
    p.T[1].Postgap=250;Check(!Convert(sizeof(p)),"empty track");p=original;
    p.O[1].Index1ByteLow--;Check(!Convert(sizeof(p)),"overlap bytes");p=original;
    p.O[2].Index1ByteHigh=1;Check(!Convert(sizeof(p)),"large offset");p=original;
    p.O[2].Index1ByteLow++;Check(!Convert(sizeof(p)),"metadata boundary");p=original;
    /* Shared footer helper: 12-byte tail, NERO and NER5. */
    memset(tail,0,sizeof(tail));memcpy(tail+4,"NERO",4);
    tail[10]=0x10;
    Check(RcdNrgFooter(tail,4352,&format,&payload,&footer)==1 &&
          format==1 && payload==4096 && footer==8,"NERO footer");
    memset(tail,0,sizeof(tail));memcpy(tail,"NER5",4);tail[10]=0x10;
    Check(RcdNrgFooter(tail,4352,&format,&payload,&footer)==1 &&
          format==2 && payload==4096 && footer==12,"NER5 footer");
    tail[7]=1;Check(RcdNrgFooter(tail,4352,&format,&payload,&footer)<0,"wide offset");tail[7]=0;
    Check(!RcdNrgFooter(tail,4096,&format,&payload,&footer),"directory outside file");
    tail[0]='X';Check(!RcdNrgFooter(tail,4352,&format,&payload,&footer),"bad footer");
    printf("Comparisons: %u; failures: %u\n",cases,failures);
    if(failures){puts("NT06F NRG CHECK FAIL");return 1;}
    puts("NT06F NRG CHECK PASS");return 0;
}
